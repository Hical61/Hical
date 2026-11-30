#!/usr/bin/env python3
"""
HttpArena 长连接档（CON-1M / CON-1M-TLS）的本机冒烟脚本

官方长连接档把 100 万连接摊到 127.0.0.1 ~ 127.0.0.32 共 32 个地址，每地址约 3 万条。
它有两条硬前提，本机先验证掉，别等 Linux 真机跑百万才发现：

  1. 服务端必须监听 0.0.0.0。CON-1M 会挨个连这 32 个地址，绑 127.0.0.1 只接住 1/32。
  2. 连接上限必须能调过百万。默认 65535 不够，本仓库已把上限改成读
     HICAL_MAX_CONNECTIONS 环境变量（commit ae7a2bc），脚本启动服务端时带上它。

脚本干三件事：
  - 起一个带上限环境变量的 httparena_server（端口已被别人听着就复用，不重复起）
  - 向 127.0.0.2 和 127.0.0.32 各发一次 /baseline11?a=13&b=42，断言回 "55"
  - 按 --conns 建一批空闲 keep-alive 连接并保持住，统计成功数和进程 RSS

用法:
  # 先跑通小规模
  python docker/HttpArena/smoke_conn.py --conns 2000

  # 只验多地址覆盖，不建大量连接
  python docker/HttpArena/smoke_conn.py --skip-conn

  # 默认 5 万（别默认百万：本机自连接既吃内存又要几十万 fd，见下方端口池说明）
  python docker/HttpArena/smoke_conn.py

Windows 动态端口池的坑（必读）:
  Windows 的动态端口池是【整机全局共享】的，默认只有 49152-65535 共 16384 个，
  不论绑几个源 IP 都只有这么一份，所以本机单客户端对单服务端最多约 1.6 万连接。
  要先扩容（管理员 PowerShell，重启后仍保留）:
      netsh int ipv4 set dynamicport tcp start=1024 num=64511
  扩完约 6.4 万，够本脚本默认的 5 万档。Linux 没有这个全局池，端口墙是
  每个 (源IP, 目标ip:port) 独立一份，多源 IP 可线性叠加（--src-ips）。
"""

import argparse
import ctypes
import errno
import os
import re
import socket
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


# ── 参数默认值 / 常量 ───────────────────────────────────────────────────────

# 默认建 5 万：本机 Windows 扩完端口池后约 6.4 万可用，留点余量；
# 再往上就要多源 IP（Linux）或换 Linux 客户端，本机硬怼百万只会得到一堆连接失败。
kDefaultConns = 50_000
kDefaultPort = 8080
# 默认把连接摊到 127.0.0.1 ~ 127.0.0.32，和官方 CON-1M 的地址分布对齐
kDefaultAddressCount = 32
kLocalhostPrefix = "127.0.0."

# 分批建连，每批一批并发打出去，批间留一点空隙让服务端 accept 队列消化。
# 这里踩过一个坑：并发建连太快会把 listen backlog 灌满，表现为 refused
# （内核 RST）或 timeout（SYN 排队被丢），不是端口池耗尽、也不是服务端限流。
# 串行慢速从没失败过，所以关键不在并发本身，而在失败后要等队列腾空再重试。
kBatchSize = 1000
kBatchConcurrency = 64
kBatchPauseSeconds = 0.1
# 单条连接建立超时（秒）。超时而非阻塞，避免一条卡死整个脚本
kConnectTimeoutSeconds = 5.0
# backlog 满（refused / timeout）时重试的次数和退避。退避给服务端时间把积压
# accept 掉，不然一次失败就少一条，规模越大失败率越高
kConnectRetries = 6
kConnectRetryBackoffSeconds = 0.3
# 等端口就绪的上限（秒），轮询 socket connect，不硬 sleep
kReadyTimeoutSeconds = 30.0
# 建连完成后等服务端把缓冲分配稳定再采 RSS
kSettleSeconds = 1.5
# RSS 多次采样取均值，平掉内存池伸缩的抖动
kRssSampleCount = 5
kRssSampleInterval = 0.2

# 本机实测空闲明文连接 ~11.1 KiB/条（见 main.cpp 注释），用来对照冒烟结果
kExpectedIdleKiBPerConnection = 11.1
# 每连接内存偏离期望超过这个比例才提示，避免采样抖动天天报警
kRssDeviationWarnRatio = 0.30
kBytesPerKiB = 1024.0

# 服务端连接上限：比 fleet 高一截，保证测的是端口墙而不是框架限流
kMaxConnectionsEnv = "HICAL_MAX_CONNECTIONS"
kDefaultBenchMaxConnections = 65535
kConnectionHeadroomRatio = 1.1

# 多地址覆盖验证用的首尾两个回环地址，最能暴露「只绑了 127.0.0.1」
kCoverageProbeIndexes = (2, 32)
kBaselineQuery = "/baseline11?a=13&b=42"
kBaselineExpected = "55"

kServerExeNames = ("httparena_server.exe", "httparena_server")
kBannerWidth = 68

# 连续这么多批全败就认为端口池打满，提前收手，不再空转
kMaxConsecutiveEmptyBatches = 3


# ── 基础工具 ───────────────────────────────────────────────────────────────

def log(msg: str):
    """带时间戳的日志输出，跟 conn_mem_extrapolate.py 保持一致"""
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def human_bytes(n: float) -> str:
    """字节数转 KB/MB/GB"""
    for unit in ("B", "KB", "MB", "GB", "TB"):
        if abs(n) < 1024.0:
            return f"{n:.2f} {unit}"
        n /= 1024.0
    return f"{n:.2f} PB"


def project_root() -> Path:
    """脚本在 docker/HttpArena/ 下，往上三层是仓库根"""
    return Path(__file__).resolve().parent.parent.parent


def resolve_server_path(explicit: str):
    """
    定位 httparena_server 可执行文件。
    显式给了 --server-path 就用它；否则按 name 去 build/ 下依次找。
    找不到返回 None（注意不能返回空 Path——Path('.') 是真值，`if not` 拦不住）。
    """
    if explicit:
        p = Path(explicit)
        return p if p.is_file() else None
    for name in kServerExeNames:
        p = project_root() / "build" / name
        if p.is_file():
            return p
    return None


# ── 服务端进程管理 ─────────────────────────────────────────────────────────

def port_is_open(host: str, port: int, timeout: float = 0.5) -> bool:
    """探一下端口能不能连上，只用于判断「服务端是否已就绪 / 是否已有人听」"""
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def wait_server_ready(proc: subprocess.Popen, port: int, log_file) -> bool:
    """
    轮询端口直到就绪或超时。子进程中途退出就立刻报错并吐日志尾部，
    不要让用户盯着一个永远不会开的端口干等。
    """
    deadline = time.monotonic() + kReadyTimeoutSeconds
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            log(f"[FATAL] 服务端进程启动后立即退出（code={proc.returncode}）")
            print_tail(log_file)
            return False
        if port_is_open("127.0.0.1", port):
            return True
        time.sleep(0.2)
    log(f"[FATAL] 等了 {kReadyTimeoutSeconds:.0f}s 端口 {port} 仍未就绪")
    print_tail(log_file)
    return False


def print_tail(log_file, limit: int = 3000):
    """打印服务端输出末尾，启动失败时用来看原因"""
    if log_file is None:
        return
    try:
        log_file.seek(0)
        text = log_file.read().decode("utf-8", errors="replace")
    except OSError:
        return
    if not text:
        return
    log("  --- 服务端输出（末尾） ---")
    print(text[-limit:], flush=True)
    log("  --- 输出结束 ---")


def stop_server(proc: subprocess.Popen):
    """先礼后兵：terminate 等 10 秒，不退再 kill"""
    if proc is None or proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()


def find_server_pid(proc: subprocess.Popen) -> int:
    """
    拿服务端 PID：自己起的直接有；复用外部服务则按进程名找。
    找不到返回 0，RSS 统计会自动跳过。
    """
    if proc is not None:
        return proc.pid
    if os.name == "nt":
        return _find_pid_windows(kServerExeNames[0])
    return _find_pid_linux("httparena_server")


def _find_pid_windows(image_name: str) -> int:
    """tasklist 按映像名找 PID，CSV 里抓 "镜像","PID" 两列"""
    try:
        out = subprocess.run(
            ["tasklist", "/FI", f"IMAGENAME eq {image_name}", "/FO", "CSV", "/NH"],
            capture_output=True,
            timeout=10,
        )
    except (OSError, subprocess.SubprocessError):
        return 0
    text = out.stdout.decode("mbcs", errors="ignore")
    for line in text.splitlines():
        m = re.match(r'"([^"]+)","(\d+)"', line.strip())
        if m and m.group(1).lower() == image_name.lower():
            return int(m.group(2))
    return 0


def _find_pid_linux(comm_name: str) -> int:
    """遍历 /proc 按 comm 匹配（comm 被内核截断到 15 字符）"""
    if not os.path.isdir("/proc"):
        return 0
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            with open(f"/proc/{entry}/comm", encoding="utf-8") as f:
                if f.read().strip() == comm_name[:15]:
                    return int(entry)
        except OSError:
            continue
    return 0


# ── RSS 采样（Windows: psapi.WorkingSetSize；Linux: /proc/<pid>/status.VmRSS）──

_win_rss_api = None


def _setup_win_rss():
    """懒加载 psapi 相关声明，避免在非 Windows 上碰 ctypes.WinDLL"""
    global _win_rss_api
    if _win_rss_api is not None:
        return _win_rss_api
    from ctypes import wintypes

    class ProcessMemoryCounters(ctypes.Structure):
        _fields_ = [
            ("cb", wintypes.DWORD),
            ("PageFaultCount", wintypes.DWORD),
            ("PeakWorkingSetSize", ctypes.c_size_t),
            ("WorkingSetSize", ctypes.c_size_t),
            ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
            ("QuotaPagedPoolUsage", ctypes.c_size_t),
            ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
            ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
            ("PagefileUsage", ctypes.c_size_t),
            ("PeakPagefileUsage", ctypes.c_size_t),
        ]

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    psapi = ctypes.WinDLL("psapi", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    psapi.GetProcessMemoryInfo.argtypes = [
        wintypes.HANDLE,
        ctypes.POINTER(ProcessMemoryCounters),
        wintypes.DWORD,
    ]
    psapi.GetProcessMemoryInfo.restype = wintypes.BOOL
    _win_rss_api = (wintypes, ProcessMemoryCounters, kernel32, psapi)
    return _win_rss_api


def _read_rss_windows(pid: int) -> int:
    """
    WorkingSetSize 是 Windows 上的常驻内存口径，和 Linux VmRSS 大体可比。
    PROCESS_QUERY_LIMITED_INFORMATION 对同用户进程足够，Vista 起可用。
    """
    process_query_limited_information = 0x1000
    process_vm_read = 0x0010
    try:
        wintypes, counters_cls, kernel32, psapi = _setup_win_rss()
    except (OSError, AttributeError):
        return -1

    handle = kernel32.OpenProcess(
        process_query_limited_information | process_vm_read, False, pid
    )
    if not handle:
        return -1
    try:
        counters = counters_cls()
        counters.cb = ctypes.sizeof(counters_cls)
        if not psapi.GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb):
            return -1
        return int(counters.WorkingSetSize)
    finally:
        kernel32.CloseHandle(handle)


def _read_rss_linux(pid: int) -> int:
    """读 /proc/<pid>/status 的 VmRSS（多线程进程是单 PID，已含全部线程）"""
    try:
        with open(f"/proc/{pid}/status", encoding="utf-8") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1]) * 1024
    except (OSError, ValueError, IndexError):
        return -1
    return -1


def read_rss_bytes(pid: int) -> int:
    """读取进程常驻内存（字节），失败返回 -1"""
    if pid <= 0:
        return -1
    if os.name == "nt":
        return _read_rss_windows(pid)
    return _read_rss_linux(pid)


def sample_rss(pid: int) -> int:
    """多次采样取均值，返回 -1 表示读不到"""
    vals = []
    for i in range(kRssSampleCount):
        v = read_rss_bytes(pid)
        if v > 0:
            vals.append(v)
        if i + 1 < kRssSampleCount:
            # 采样间留空隙，别让几次采样落在同一个内存池伸缩周期上
            time.sleep(kRssSampleInterval)
    if not vals:
        return -1
    return sum(vals) // len(vals)


# ── Windows 动态端口池检测 ─────────────────────────────────────────────────

def detect_windows_dynamic_port_pool() -> tuple:
    """
    返回 (起始端口, 端口数)。读注册表，读不到再退回 netsh，都失败返回 (0, 0)。
    注册表最稳：netsh 输出是本地化文本，还要跟编码搏斗。
    """
    if os.name != "nt":
        return 0, 0
    try:
        import winreg

        path = r"SYSTEM\CurrentControlSet\Services\Tcpip\Parameters"
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path) as key:
            start = int(winreg.QueryValueEx(key, "DynamicPortRangeStartPort")[0])
            num = int(winreg.QueryValueEx(key, "DynamicPortRangeNumberOfPorts")[0])
        if num > 0:
            return start, num
    except (OSError, ImportError, ValueError):
        pass

    try:
        out = subprocess.run(
            ["netsh", "int", "ipv4", "show", "dynamicport", "tcp"],
            capture_output=True,
            timeout=10,
        )
        nums = re.findall(rb"\b(\d{2,5})\b", out.stdout)
        if len(nums) >= 2:
            start, num = int(nums[-2]), int(nums[-1])
            if num > 0:
                return start, num
    except (OSError, subprocess.SubprocessError, ValueError):
        pass
    return 0, 0


def report_port_pool(conns: int):
    """
    建大量连接前先看一眼端口池够不够，不够就明确告诉用户要扩，而不是等建到
    1.6 万条莫名其妙全失败。Windows 的池是全局的，加源 IP 不管用。
    """
    if os.name != "nt":
        _report_unix_fd_limit(conns)
        return

    start, num = detect_windows_dynamic_port_pool()
    if num <= 0:
        log("  [WARN] 读不到 Windows 动态端口池范围，若建连卡在 1.6 万左右，"
            "请先扩端口（见脚本头注释）")
        return
    if conns <= num:
        log(f"  Windows 动态端口池: {start}-{start + num - 1}（共 {num}），够 {conns} 条")
        return

    log(f"  [WARN] --conns {conns} 超过 Windows 动态端口池 {num}（{start}-{start + num - 1}）")
    log("         Windows 动态端口池是整机全局共享的，多个源 IP 不叠加，建到上限后新连接会端口耗尽。")
    log("         先以管理员 PowerShell 扩容（重启后保留）：")
    log("           netsh int ipv4 set dynamicport tcp start=1024 num=64511")
    log("         再重跑，或先把 --conns 降到 6 万以内做冒烟。")


def _report_unix_fd_limit(conns: int):
    """Linux 上客户端和服务端同机自连接，fd 要双份，先提醒"""
    try:
        import resource

        soft, _hard = resource.getrlimit(resource.RLIMIT_NOFILE)
        need = conns * 2 + 1000
        if soft < need:
            log(f"  [WARN] ulimit -n 当前 {soft}，自连接 {conns} 条需要约 {need}。")
            log("         先 `ulimit -n 300000` 再跑，否则服务端或客户端会 EMFILE。")
        else:
            log(f"  ulimit -n {soft}，够自连接 {conns} 条")
    except (ImportError, ValueError):
        pass


# ── HTTP 探测 ──────────────────────────────────────────────────────────────

def http_get_close(host: str, port: int, path: str, timeout: float) -> tuple:
    """
    发一个 Connection: close 的 GET，读完整响应。
    @return (status_code, body_text)
    @raise OSError 连接层失败（被拒/超时等），交给调用方分类
    """
    with socket.create_connection((host, port), timeout=timeout) as s:
        request = (
            f"GET {path} HTTP/1.1\r\nHost: {host}\r\nConnection: close\r\n\r\n"
        ).encode("ascii")
        s.sendall(request)
        chunks = []
        while True:
            data = s.recv(4096)
            if not data:
                break
            chunks.append(data)
    raw = b"".join(chunks)
    head, _, body = raw.partition(b"\r\n\r\n")
    status_line = head.split(b"\r\n", 1)[0].decode("latin-1", errors="replace")
    parts = status_line.split()
    status = int(parts[1]) if len(parts) >= 2 and parts[1].isdigit() else 0
    return status, body.decode("latin-1", errors="replace")


def check_address_coverage(port: int, timeout: float) -> bool:
    """
    向 127.0.0.2 / 127.0.0.32 各发一次 /baseline11，回 "55" 才算过。
    这是「服务端绑了 0.0.0.0」的直接证据：只绑 127.0.0.1 的话这两条连不通
    （Windows 回环是超时，Linux 一般被 RST），CON-1M 就会丢掉 31/32 的连接。
    """
    ok = True
    for idx in kCoverageProbeIndexes:
        addr = f"{kLocalhostPrefix}{idx}"
        try:
            status, body = http_get_close(addr, port, kBaselineQuery, timeout)
        except (ConnectionRefusedError, TimeoutError) as e:
            log(f"  [FAIL] {addr}: 连不通（{e}）—— 服务端很可能只绑了 127.0.0.1，"
                "CON-1M 必须绑 0.0.0.0")
            ok = False
            continue
        except OSError as e:
            log(f"  [FAIL] {addr}: 连接失败 {e}")
            ok = False
            continue

        if status != 200:
            log(f"  [FAIL] {addr}: HTTP {status}（期望 200）")
            ok = False
        elif body.strip() != kBaselineExpected:
            log(f"  [FAIL] {addr}: 返回 {body.strip()!r}（期望 {kBaselineExpected!r}，"
                "路由或算术有问题）")
            ok = False
        else:
            log(f"  [PASS] {addr}: /baseline11 → {body.strip()}")
    return ok


# ── 大量建连 ───────────────────────────────────────────────────────────────

def classify_connect_error(e: OSError) -> str:
    """把建连失败归类，便于判断是端口墙、限流还是 fd 耗尽"""
    winerror = getattr(e, "winerror", None)
    # Windows socket 错误是 WSA 码，winerror 最准
    if winerror == 10048 or e.errno == 10048:
        return "ports"      # 动态端口耗尽
    if winerror == 10055 or e.errno == 10055:
        return "ports"      # 缓冲区不足，通常也跟端口/资源耗尽伴生
    if winerror == 10061 or e.errno == errno.ECONNREFUSED:
        return "refused"
    if winerror in (10053, 10054) or e.errno in (errno.ECONNRESET, errno.ECONNABORTED):
        return "reset"
    if e.errno in (errno.EMFILE, errno.ENFILE):
        return "emfile"
    if isinstance(e, TimeoutError) or e.errno == errno.ETIMEDOUT:
        return "timeout"
    return "other"


def _connect_one(target: str, port: int, src_ip: str, timeout: float) -> tuple:
    """
    建一条空闲 TCP 连接，refused（backlog 满）时退避重试。
    @return (socket, category)  成功 ("ok")；最终失败返回 (None, 失败类别)。
    src_ip 非空时绑出站源地址——Linux 下多源 IP 能叠加端口空间，Windows 不行。
    """
    last_category = "other"
    for attempt in range(kConnectRetries):
        s = None
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.settimeout(timeout)
            if src_ip:
                s.bind((src_ip, 0))
            s.connect((target, port))
            return s, "ok"
        except OSError as e:
            if s is not None:
                try:
                    s.close()
                except OSError:
                    pass
            last_category = classify_connect_error(e)
            # 只有 backlog 满（refused）或 SYN 排队被丢（timeout）值得重试；
            # 端口池耗尽、fd 耗尽重试也没用，直接放弃
            if last_category not in ("refused", "timeout") or attempt + 1 >= kConnectRetries:
                return None, last_category
            time.sleep(kConnectRetryBackoffSeconds)
    return None, last_category


def open_connections(port: int, address_count: int, conns: int,
                     timeout: float, src_ips: list) -> tuple:
    """
    分批建立 conns 条空闲 keep-alive 连接并全部保持住。
    目标地址在 127.0.0.1 ~ 127.0.0.<address_count> 间轮转，和 CON-1M 的分布一致。
    批内小并发提速，批间小睡避免 backlog 被打满。
    @return (held_sockets, stats_dict)
    """
    held = []
    stats = {"ok": 0, "ports": 0, "refused": 0, "reset": 0,
             "emfile": 0, "timeout": 0, "other": 0}
    address_count = max(1, min(address_count, 254))
    src_cycle = 0
    consecutive_empty = 0
    done = 0

    with ThreadPoolExecutor(max_workers=kBatchConcurrency) as pool:
        while done < conns:
            batch = min(kBatchSize, conns - done)
            futures = []
            for i in range(batch):
                idx = 1 + ((done + i) % address_count)
                target = f"{kLocalhostPrefix}{idx}"
                src_ip = src_ips[src_cycle % len(src_ips)] if src_ips else ""
                src_cycle += 1
                futures.append(pool.submit(_connect_one, target, port, src_ip, timeout))

            batch_ok = 0
            for fut in futures:
                s, category = fut.result()
                stats[category] += 1
                if s is not None:
                    held.append(s)
                    batch_ok += 1
            done += batch

            if batch_ok == 0:
                consecutive_empty += 1
                if consecutive_empty >= kMaxConsecutiveEmptyBatches:
                    log("  [WARN] 连续多批全部建连失败，提前中止 —— "
                        "多半是动态端口池/fd 打满，或 backlog 持续饱和")
                    break
            else:
                consecutive_empty = 0

            log(f"    建连进度 {done}/{conns}: 持有 {stats['ok']}，失败 {done - stats['ok']}")
            if done < conns:
                time.sleep(kBatchPauseSeconds)

    return held, stats


def close_all(sockets: list):
    """批量关闭，单个失败不影响其余"""
    for s in sockets:
        try:
            s.close()
        except OSError:
            pass
    sockets.clear()


def report_connection_result(conns: int, held: list, stats: dict,
                             pid: int, baseline_rss: int):
    """打印建连结果 + RSS 每连接成本，和 11.1 KiB 实测值对照"""
    actual = len(held)
    ratio = actual / conns * 100.0 if conns > 0 else 0.0
    log("")
    log(f"  目标连接数: {conns:,}")
    log(f"  实际保持:   {actual:,}  ({ratio:.1f}%)")
    failures = max(0, conns - actual)
    log(f"  失败:       {failures:,}  "
        f"(ports={stats['ports']} refused={stats['refused']} "
        f"reset={stats['reset']} emfile={stats['emfile']} "
        f"timeout={stats['timeout']} other={stats['other']})")
    if stats["ports"] > 0:
        log("  [提示] ports 失败 = 动态端口池耗尽。Windows 需管理员扩容，"
            "或降低 --conns；Linux 可用 --src-ips 加源 IP。")
    if stats["emfile"] > 0:
        log("  [提示] emfile 失败 = fd 耗尽。Linux 先 `ulimit -n 300000`。")

    if pid <= 0 or baseline_rss <= 0:
        log("  服务端 RSS: 不可用（未能定位服务端进程或读取失败）")
        return

    rss = sample_rss(pid)
    if rss <= 0:
        log("  服务端 RSS: 读取失败")
        return

    log(f"  服务端 RSS: {human_bytes(rss)}")
    if actual <= 0:
        return
    per_conn_kib = (rss - baseline_rss) / actual / kBytesPerKiB
    expected = kExpectedIdleKiBPerConnection
    deviation = (per_conn_kib - expected) / expected
    log(f"  每连接:     {per_conn_kib:.2f} KiB（期望 ~{expected} KiB，"
        f"偏差 {deviation:+.1%}）")
    if abs(deviation) > kRssDeviationWarnRatio:
        log(f"  [WARN] 每连接内存偏离期望超过 {kRssDeviationWarnRatio:.0%}。"
            "可能是采样期有其他负载、连接没建满，或服务端版本变了。")


# ── 主流程 ─────────────────────────────────────────────────────────────────

def parse_args(argv):
    parser = argparse.ArgumentParser(
        description="HttpArena 长连接档（CON-1M）本机冒烟脚本",
    )
    parser.add_argument("--conns", type=int, default=kDefaultConns,
                        help=f"要建立的空闲连接数 (默认 {kDefaultConns})")
    parser.add_argument("--port", type=int, default=kDefaultPort,
                        help=f"服务端端口 (默认 {kDefaultPort}，与 httparena_server 硬编码一致；"
                             "换端口需手动起服务端再复用)")
    parser.add_argument("--server-path", default="",
                        help="httparena_server 路径，默认自动找 build/httparena_server[.exe]")
    parser.add_argument("--skip-conn", action="store_true",
                        help="只做多地址验证，不建大量连接")
    parser.add_argument("--addresses", type=int, default=kDefaultAddressCount,
                        help=f"建连时轮转的回环地址数 (默认 {kDefaultAddressCount})")
    parser.add_argument("--src-ips", default="",
                        help="出站源 IP 列表，逗号分隔。Linux 下可突破端口墙；"
                             "Windows 端口池全局共享，此参数无效")
    parser.add_argument("--max-connections", type=int, default=0,
                        help="起服务端时设的 HICAL_MAX_CONNECTIONS，默认按 --conns 自动算"
                             "（留 10%% 余量且不低于 65535）；复用已监听服务端时无效")
    return parser.parse_args(argv)


def parse_src_ips(raw: str) -> list:
    """解析 --src-ips 并逐个试 bind，别名没配好就别等到一半才报 EADDRNOTAVAIL"""
    ips = [ip.strip() for ip in raw.split(",") if ip.strip()]
    for ip in ips:
        try:
            probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            probe.bind((ip, 0))
            probe.close()
        except OSError as e:
            log(f"[FATAL] 源 IP {ip} 无法 bind: {e}。"
                f"Linux 先 `sudo ip addr add {ip}/8 dev lo` 并确认 `ip addr show lo`")
            sys.exit(1)
    return ips


def resolve_max_connections(override: int, conns: int) -> int:
    """
    连接上限的取值优先级：--max-connections > 环境变量 HICAL_MAX_CONNECTIONS > 自动。
    自动值按 fleet 留 10% 余量、且不低于 bench 默认 65535——这样冒烟规模再大
    也不会先撞框架限流，测到的才是端口墙。
    """
    if override > 0:
        return override
    env_raw = os.environ.get(kMaxConnectionsEnv, "").strip()
    if env_raw.isdigit() and int(env_raw) > 0:
        return int(env_raw)
    return max(int(conns * kConnectionHeadroomRatio) + 1, kDefaultBenchMaxConnections)


def start_or_reuse_server(port: int, server_path: Path, max_conns: int) -> tuple:
    """
    端口已有人听着就复用（先验一下确实是 bench 端点），否则起一个带连接上限的实例。
    @return (proc, log_file, owned)  owned=True 表示是脚本起的，负责收尾 kill
    """
    if port_is_open("127.0.0.1", port):
        try:
            status, body = http_get_close(
                "127.0.0.1", port, kBaselineQuery, kConnectTimeoutSeconds)
        except OSError as e:
            log(f"[FATAL] 端口 {port} 已被占用，但不是可用服务（{e}）。"
                "换 --port，或先关掉占用进程")
            sys.exit(1)
        if status != 200 or body.strip() != kBaselineExpected:
            log(f"[FATAL] 端口 {port} 已被占用，但 /baseline11 响应异常"
                f"（HTTP {status}, body {body.strip()!r}），不是本项目的 bench 服务端")
            sys.exit(1)
        log(f"复用已在监听 {port} 的服务端（不负责关停）")
        return None, None, False

    if not server_path:
        log("[FATAL] 找不到 httparena_server，先编译：")
        log("        cmake --build build --target httparena_server")
        log("        或用 --server-path 指定可执行文件")
        sys.exit(1)

    # httparena_server 的端口是编译期硬编码的 8080（main.cpp），换端口起不来；
    # 要想换端口得先自己起一个监听该端口的实例，再让脚本复用
    if port != kDefaultPort:
        log(f"[FATAL] --port {port} 与 httparena_server 硬编码端口 {kDefaultPort} 不符。"
            "先手动起服务端，再用 --port 复用")
        sys.exit(1)

    env = os.environ.copy()
    env[kMaxConnectionsEnv] = str(max_conns)
    log(f"启动服务端: {server_path}")
    log(f"  {kMaxConnectionsEnv}={max_conns}（高于 fleet，避免测成框架限流）")

    # 输出落临时文件：出问题能看启动错误，平时不刷屏
    log_file = tempfile.NamedTemporaryFile(
        prefix="httparena_smoke_", suffix=".log", delete=False)
    try:
        proc = subprocess.Popen(
            [str(server_path)],
            stdout=log_file,
            stderr=subprocess.STDOUT,
            env=env,
            cwd=str(project_root()),
        )
    except OSError as e:
        log_file.close()
        os.unlink(log_file.name)
        log(f"[FATAL] 启动服务端失败: {e}")
        log(f"        确认 {server_path} 是可执行文件且当前用户有权运行")
        sys.exit(1)
    return proc, log_file, True


def main(argv=None) -> int:
    args = parse_args(argv)
    conns = max(0, args.conns)
    port = args.port
    src_ips = parse_src_ips(args.src_ips)

    if port <= 0 or port > 65535:
        log(f"[FATAL] 非法端口 {port}")
        return 1

    log("=" * kBannerWidth)
    log("HttpArena 长连接档本机冒烟")
    log("=" * kBannerWidth)
    log(f"  端口 {port}，目标连接 {conns:,}，地址数 {args.addresses}")
    if src_ips:
        log(f"  出站源 IP: {src_ips}")
    if os.name == "nt" and src_ips:
        log("  [注意] Windows 动态端口池全局共享，--src-ips 打不破端口墙")
    log("")

    server_path = resolve_server_path(args.server_path)

    # 端口池提示放在起服务前，用户一次能看到全部前置条件
    report_port_pool(conns)

    proc = None
    log_file = None
    owned = False
    held = []
    exit_code = 0
    try:
        proc, log_file, owned = start_or_reuse_server(
            port, server_path, resolve_max_connections(args.max_connections, conns))
        if owned and not wait_server_ready(proc, port, log_file):
            return 1

        pid = find_server_pid(proc)
        if pid <= 0:
            log("  [WARN] 未能定位服务端 PID，RSS 统计会跳过")
        else:
            log(f"  服务端 PID: {pid}")
        baseline_rss = sample_rss(pid) if pid > 0 else -1
        if baseline_rss > 0:
            log(f"  空载 RSS: {human_bytes(baseline_rss)}")
        log("")

        # ── 1) 多地址覆盖验证 ──
        log("步骤 1: 多地址覆盖（验证服务端绑了 0.0.0.0）")
        if not check_address_coverage(port, kConnectTimeoutSeconds):
            log("  [FAIL] 多地址验证未通过，服务端没有覆盖回环网段，CON-1M 会失败")
            exit_code = 1
        else:
            log("  [PASS] 回环网段都可达，监听地址正确")
        log("")

        # ── 2) 连接上限验证 ──
        if args.skip_conn:
            log("步骤 2: 已用 --skip-conn 跳过大量建连")
        elif exit_code != 0:
            log("步骤 2: 多地址验证已失败，跳过建连（先修监听地址）")
        else:
            log(f"步骤 2: 建立并保持 {conns:,} 条空闲连接")
            held, stats = open_connections(
                port, args.addresses, conns, kConnectTimeoutSeconds, src_ips)
            log(f"  等服务端稳定 {kSettleSeconds}s 后采样...")
            time.sleep(kSettleSeconds)
            report_connection_result(conns, held, stats, pid, baseline_rss)
            if len(held) < conns * 0.95:
                log("  [WARN] 实际保持数明显低于目标，看上面的失败分类定位端口池/fd/限流")
                exit_code = 1
            else:
                log("  [PASS] 连接数达标并保持住")

        log("")
        log("冒烟完成" if exit_code == 0 else "冒烟结束：存在未通过项，见上方 [FAIL]/[WARN]")
    except KeyboardInterrupt:
        log("收到 Ctrl-C，开始清理")
        exit_code = 130
    finally:
        # 无论成功失败都要清干净：先断客户端连接，再关自己起的服务端
        if held:
            log(f"清理 {len(held)} 条连接")
            close_all(held)
        if owned and proc is not None:
            log("关闭服务端进程")
            stop_server(proc)
        if log_file is not None:
            try:
                log_file.close()
                os.unlink(log_file.name)
            except OSError:
                pass

    return exit_code


if __name__ == "__main__":
    sys.exit(main())
