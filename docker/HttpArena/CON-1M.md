# Hical 接入 HttpArena 长连接档（CON-1M / CON-1M-TLS）

> 这两个档不测吞吐，测「攥着一百万条空闲连接要花多少代价」。请求是 `GET /baseline11?a=1&b=2`，每连接每 4 秒打一次，所以工作量大头不在处理请求，而在**每条连接常驻占多少内存、等请求时占多少 CPU、延迟尾部多长**。

本文只写有证据的东西。每连接内存的两个数都标了口径和版本，**都不是 CON-1M 的成绩**，真实值要在真机上跑一遍官方脚本才拿得到。

---

## 一、官方五条硬要求 vs Hical 现状

官方文档（`site/content/docs/test-profiles/h1/connections/implementation.md`）把准入条件写得挺死。逐条对：

| # | 官方要求 | Hical 怎么满足 | 判定 |
|---|---|---|---|
| 1 | 监听所有地址。必须 `0.0.0.0` 或 `[::]`，绑 `127.0.0.1` 只接住 1/32 的连接 | `listenAddr_` 默认就是 `address_v4::any()`（即 `0.0.0.0`），见 `src/core/HttpServer.h:494`。bench 两个实例都没调 `listen()` 改地址，所以默认全接口 | ✅ 已满足 |
| 2 | 连接上限必须高于 fleet（100 万）。默认 65535 不够 | 上限改成读环境变量 `HICAL_MAX_CONNECTIONS`，见 `docker/HttpArena/src/main.cpp:954` 的 `parseMaxConnections()`，两个实例共用同一个值。压测时设到 1,100,000（留 10% 余量） | ✅ 已满足（要显式设环境变量） |
| 3 | 空闲超时 ≥ 5 秒（每连接 4 秒一次请求） | bench 里写死 `setIdleTimeout(0)`，见 `main.cpp:1034`，0 = 永不超时 | ✅ 已满足（比要求宽松） |
| 4 | 文件描述符：CON-1M 给 2,097,152，每连接只能占 1 个 fd | Hical 每连接一个 socket，不额外开 fd；代码里不调 `setrlimit` 往下压自己的上限，由容器决定。超限连接在 `HttpServer::commitAcceptedSocket()`（`src/core/HttpServer.cpp:107`）直接 close，不会多占 | ✅ 已满足（不改自己的 limit） |
| 5 | TLS 1.3：CON-1M-TLS 走 8081，load generator 只给 TLS 1.3 | 环境变量 `HICAL_TLS_MIN_13=1` 把 TLS 实例下限锁到 1.3，逻辑在 `main.cpp:984` 的 `parseTlsMin13Enabled()`，实际调用 `setMinProtocolVersion(TLS1_3_VERSION)` 在 `main.cpp:1101`，底层实现 `src/core/SslContext.cpp:163` | ⚠️ 已实现，但**本机没验证过**（见第六节） |

补一句第 2 条：`HttpServer::setMaxConnections()` 本身不封顶（`recommendedMaxConnections()` 那个「最多 100 万」只是推荐助手的上限，`setMaxConnections()` 不受它约束，见 `src/core/HttpServer.cpp:297`）。要设多少直接传，想超 100 万也行。

除了这五条，订阅后还会跑一遍完整 baseline 验证套件（算术、`Content-Type`、随机输入反作弊、TCP 分片检查），这部分 baseline 档早就过了。

---

## 二、评分怎么算的

官方公式（`implementation.md` 的 Scoring 段）：

```
rateFactor = min(1, achieved_rps / full_rate)
quality    = 0.25 × cpuScore + 0.25 × memScore + 0.25 × p50Score + 0.25 × p99Score
score      = 100 × rateFactor × quality
```

几个要点，决定策略的：

- **内存占四分之一**，而且读的是**容器峰值内存**——整个 fleet（一百万条）全算进去，不是单连接 RSS。除以 fleet 才约等于一条连接的成本。所以每连接多占 1 KiB，百万连接就是多占约 1 GB 峰值。
- **cpuScore / memScore 是 `best / yours` 的线性比值**。榜首是 1.0，你比榜首差一倍就是 0.5。
- **p50 / p99 是三个数量级的对数刻度**（`1 - log10(yours/best)/3`）：比别人慢 10 倍只扣该项三分之一，慢 100 倍扣三分之二。延迟这一项对差距不敏感，主要拉开分差的是内存和 CPU。
- **rate 到 offered 的 95% 就满分**。CON-1M / CON-1M-TLS 的 offered 是 250,000 req/s，所以 237,500 req/s 以上 rateFactor 就是 1。没建满的 fleet 会同时在这里和 Held 列掉分——没建起来的连接不发请求。

结论就一句：**CPU 和延迟在场的人都接近，内存是唯一能拉开数量级的维度**。

---

## 三、每连接内存：两个数，别混着引用

这是最容易写错的地方，先把口径钉死。

| 数值 | 口径 | 版本 | 来源 |
|---|---:|---|---|
| **7.58 KB** | Linux VM，**空闲**连接，10 万～50 万回归，R²=1.0000 | **v2.6.5** | `.claude/docs/conn-limit-test-guide.md` 的 B.5 |
| **11.1 KiB** | Windows，**空闲**连接，1 千～1 万实测 | **v2.7.3** | 本机 `GetProcessMemoryInfo` 实测 |

**三件必须说清楚的事：**

1. **7.58 KB 是 v2.6.5 的数，不是当前版本。** 当前是 2.7.3，中间加了 HTTP/2、协程 HTTP 客户端、WebSocket 合批、流水线响应合批等，每连接状态可能变多了。这个差距本轮没有重新量，由 PR 前在真机上一并确认。
2. **两个数都是空闲连接的值。** CON-1M 是每连接每 4 秒一个请求，而且官方读的是**峰值内存**，真实值会更高——不是这两个数往上套。
3. **这两个数都不能当 CON-1M 的成绩引用。** 一个是旧版本（v2.6.5）在 Linux 上测的，一个是当前版本在 Windows 上测的，口径都不是「CON-1M 真机峰值内存」。真实值要在真机（Linux 容器）上跑一遍官方脚本才拿得到。

> 顺带说下 11.1 KiB 怎么来的：空闲明文连接里读缓冲是 0（空闲连接用 256 B 栈缓冲投机读，需要时才借 8 KiB），大头在协程帧。TLS 连接会明显更高——Boost.Asio 的 `ssl::stream` 一构造就 eager 分配两块 17 KiB 的 TLS 记录缓冲（`boost/asio/ssl/detail/stream_core.hpp:35` 的 `max_tls_record_size = 17 * 1024`，改不了），所以 TLS 每连接估算是明文 + 34 KiB。估算日志里那个 `estimated` 只按明文 11.1 KiB 算，是**下限**，不是 TLS 的承诺，代码注释也这么写的（`main.cpp:939` 附近）。

---

## 四、两个环境变量

两个都是 bench 服务器启动时读一次，改完重启才生效，不用重新编译。

### `HICAL_MAX_CONNECTIONS`

- **作用**：设两个实例（8080 明文 / 8081 TLS）的最大并发连接数。原来的 65535 写死在代码里，CON-1M 要挂 100 万，根本不够。压测时按档位拉到 1,100,000 左右。
- **默认值**：65535（`main.cpp:937` 的 `kDefaultBenchMaxConnections`）。
- **非法值行为**：没设或空串直接沿用 65535，**不吭声**；写了内容但解析不了（非数字、`0`、负数、溢出、带尾巴比如 `"1000000x"`）才回退 65535 **并打一条 WARN**——`parseMaxConnections()` 用 `std::from_chars` 解析无符号整数，这些情况全部失败，`parsed == 0` 也当非法。不会抛异常，bench 服务器起不来比连接数不对更糟。
- **估算日志**：启动时打一行
  ```
  [bench] maxConnections=<N> estimated=<X> GiB
  ```
  `X` 按 11.1 KiB/连接粗算（`main.cpp:1067`）。看到这行就能反推：如果 `N` 不是你想要的值，说明环境变量没生效或写错了，回去看 WARN。注意这行是**明文下限**，TLS 实例实占会更高。

### `HICAL_TLS_MIN_13`

- **作用**：布尔开关，把 TLS 8081 实例的最低协议版本锁到 TLS 1.3。CON-1M-TLS 的测试要求服务端必须支持 TLS 1.3——客户端只提供 1.3，服务端把 1.3 关了就会全挂；**但服务端允许 1.0~1.3 时协商出来的仍然是 1.3，握手不会失败**。真正会被卡住的是 TLS 校验里的加固项（要求拒绝 TLS1.0/RC4 这类老协议和套件），那条是官方 TLS 校验套件的一部分。
- **只认 `"1"`**：`parseTlsMin13Enabled()`（`main.cpp:984`）里，只有字符串正好是 `"1"` 才开。没设、空串按不开处理，不吭声；给了别的非空值（`"true"`、`"yes"` 之类）也按不开，但打一条 WARN 说明只认 `"1"`——免得写了不生效还查不出原因。
- **没证书时的行为**：TLS 实例只在 `/certs/server.crt` 和 `/certs/server.key` 都存在时才建（`main.cpp:1090`）。证书没挂上、但 `HICAL_TLS_MIN_13=1` 时，打一条 WARN 说「TLS 实例未启用，锁定不会生效」（`main.cpp:1118` 附近）——因为压根没有 TLS 实例可锁。开锁成功与否也看日志：
  ```
  [bench] TLS 8081 minProtoVersion=1.3
  ```
  这行打印的是**实际生效**的下限（`main.cpp:1108`）。不锁的时候这里打出来是 `1.0` 而不是 `0`——Boost 的 `tls_server` 构造器自己就把下限设成了 `TLS1_VERSION`（`boost/asio/ssl/impl/context.ipp` 里那句 `SSL_CTX_set_min_proto_version(handle_, TLS1_VERSION)`）。bench 从不调 `enableHttp2()`，所以 start() 里的 H2 冻结分支进不去，不会凭空把下限抬到 1.2。

---

## 五、怎么跑

### 本机冒烟（Windows / 小规模）

用 `docker/HttpArena/smoke_conn.py`，它干三件事：起一个带 `HICAL_MAX_CONNECTIONS` 的 `httparena_server`、验证 `0.0.0.0` 覆盖（探 `127.0.0.2` 和 `127.0.0.32`）、按 `--conns` 建一批空闲 keep-alive 连接并采 RSS。

```bash
# 先跑通小规模
python docker/HttpArena/smoke_conn.py --conns 2000

# 只验多地址覆盖，不建大量连接
python docker/HttpArena/smoke_conn.py --skip-conn

# 默认 5 万（Windows 扩完端口池后约 6.4 万可用）
python docker/HttpArena/smoke_conn.py
```

前提：先编出 `build/httparena_server(.exe)`（`cmake --build build --target httparena_server`），或用 `--server-path` 指定。

**Windows 端口池的坑**：动态端口池是整机全局共享的，默认 49152-65535 只 16384 个，绑多个源 IP 也不叠加，所以单机最多约 1.6 万连接。要先扩（管理员 PowerShell，重启后保留）：

```powershell
netsh int ipv4 set dynamicport tcp start=1024 num=64511
```

扩完约 6.4 万，够默认档。脚本会自己检测端口池够不够，不够直接提示。这个脚本**只能验「多地址覆盖 + 连接上限能调 + 小规模每连接内存」**，顶到 5 万就是 Windows 自连接的天花板了，离百万差两个数量级。

### Linux 真机（百万级）

百万连接要跑的是**官方脚本**，不是上面那个冒烟脚本。两个档用的生成器不一样：

- **CON-1M**：`scripts/zrk_fanout.py`，起 32 个 zrk 进程，每个占 127.0.0.1 到 127.0.0.32 中的一个地址、31,250 条连接。zrk 只吃单个 URL，所以要 fanout。
- **CON-1M-TLS**：`scripts/conn_hold.py`，一个 gcannon 进程攥住整百万条，走 8081 的 TLS 1.3。

这两个都在官方 HttpArena 仓库（`MDA2AV/HttpArena`）的 `scripts/` 下，要配官方 runner 跑。官方还要求跑之前先过 `system_tune_held_connections`（抬 `fs.nr_open`、`vm.max_map_count`、conntrack 表），以及按 `MemAvailable` 预检——主机扛不住会直接拒绝启动，不会给你一堆 connect 错误。

**本地 16 GB VM 做不到百万自连接。** 原因是单机自连接时客户端 socket 和服务端 socket 在同一个内核里，一台机要同时维护 200 万个 socket 端点：服务端 RSS + 内核双边缓冲（百万级约 15 GB）+ 客户端进程开销，**起步就是 23～25 GB**，还不算建连 CPU 争抢和数据失真。16 GB 顶多做 50 万（约 11～12 GB）。要拿 CON-1M 的真实成绩，得 ≥ 32 GB 的机器走官方多机/runner 方案，或者上层次 C 的多机客户端。

---

## 六、一个坦白说明：TLS 在本机没验证过

本机是 Windows，TLS 证书路径是写死的 POSIX 路径：

```cpp
// docker/HttpArena/src/main.cpp:928
constexpr std::string_view kTlsCertPath = "/certs/server.crt";
constexpr std::string_view kTlsKeyPath = "/certs/server.key";
```

Windows 上不存在 `/certs`，所以**本机的 TLS 8081 实例根本不会启动**，8080 明文实例照跑。这意味着：

- **`HICAL_TLS_MIN_13` 的锁定效果没在本机验证过**——因为拿不到 TLS 上下文去锁。
- **TLS 1.3 握手、每连接 TLS 内存都没有本机数据。**

要确认 TLS 1.3 真正生效、握手真的成功，必须在挂了 `/certs` 卷的容器里跑一遍（官方 runner 只在 TLS profile 下才挂这个卷）。启动日志看到 `[bench] TLS 8081 minProtoVersion=1.3` 且没有「锁定失败」的 WARN，才算锁上了；握手是否成功，要以 load generator 那侧的 TLS 1.3 探针（`127.0.0.2:8081` / `127.0.0.32:8081` 各回 `55`）为准。

---

## 七、订阅情况

`docker/HttpArena/meta.json` 和 HttpArena 仓库侧的 `frameworks/hical/meta.json` 都在 `tests` 里加了：

```json
"connections-1m",
"connections-1m-tls"
```

`connections-5m` 不进——那个要单独申请 allowlist（`scripts/connections-5m-allowlist.json`），而且 5M × 每连接内存 在真机上资源要求更高，本轮不碰。
