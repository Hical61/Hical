# hical

[![CI](https://github.com/Hical61/Hical/actions/workflows/ci.yml/badge.svg)](https://github.com/Hical61/Hical/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![C++ Standard](https://img.shields.io/badge/C%2B%2B-20%20%7C%2026-blue.svg)](https://isocpp.org/)
[![Platform](https://img.shields.io/badge/Platform-Linux%20%7C%20Windows%20%7C%20macOS-green.svg)]()
[![Boost](https://img.shields.io/badge/Boost-%E2%89%A51.82-orange.svg)](https://www.boost.org/)
[![GitHub release](https://img.shields.io/github/v/release/Hical61/Hical?include_prereleases&sort=semver)](https://github.com/Hical61/Hical/releases)
[![GitHub stars](https://img.shields.io/github/stars/Hical61/Hical?style=flat)](https://github.com/Hical61/Hical/stargazers)
[![PRs Welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.md)
[![HttpArena H/1.1](https://img.shields.io/endpoint?url=https://http-arena.com/badge/hical/h1.json)](https://http-arena.com/frameworks/hical/)
[![HttpArena WebSocket](https://img.shields.io/endpoint?url=https://http-arena.com/badge/hical/ws.json)](https://http-arena.com/frameworks/hical/)

> 📖 升级迁移指南请查阅 [CHANGELOG](./CHANGELOG.md)  
> 💬 问题或建议请开 [Discussion](https://github.com/Hical61/Hical/discussions)

**Hical** 是一个基于 Boost.Asio 的现代 C++20/26 高性能 Web 框架，采用原生 HTTP/WebSocket 网络栈（picohttpparser + 自研 WebSocket），利用 C++26 反射和 PMR 内存池实现极致性能。

> **项目状态**：Stable — 生产可用，遵循 [语义化版本](https://semver.org/lang/zh-CN/)。

[English](README.md) | 简体中文

## 为什么选择 Hical？

下面所有数字都来自 [HttpArena](https://http-arena.com/frameworks/hical/)——一个把各家框架放在同一台机器、同一个压测工具下跑的独立榜单。不用自己的硬件，也不挑场景。数据以榜单页面为准。

### 吞吐与并发 —— 全部 profile

| 分类          | Profile                |      连接 |                 吞吐 | 平均延迟 |       p99 |     CPU |     内存 |
| :------------ | :--------------------- | --------: | -------------------: | -------: | --------: | ------: | -------: |
| **连接**      | `baseline`             |     4,096 |      3,020,737 req/s |  1.35 ms |   1.77 ms | 6440.9% |  140 MiB |
|               | `pipelined`            |     4,096 | **17,800,586 req/s** |  3.68 ms |   5.83 ms | 6617.6% |  147 MiB |
|               | `limited-conn`         |     4,096 |      2,314,817 req/s |  1.75 ms |  26.00 ms | 6211.1% |   71 MiB |
| **并发**      | `async`（等 10 ms）    |    32,000 |      1,901,227 req/s | 16.83 ms |  19.30 ms | 6414.6% |  928 MiB |
|               | `connections-1m` †     | 1,000,000 |        249,999 req/s |  74.8 µs |  142.0 µs |  826.4% | 16.3 GiB |
|               | `connections-1m-tls` † | 1,000,000 |        249,967 req/s |  79.0 µs |  143.0 µs | 1978.3% | 79.9 GiB |
| **负载**      | `json-comp`            |     4,096 |        384,905 req/s | 10.44 ms | 242.90 ms | 6311.2% |  124 MiB |
|               | `json-comp`            |    16,384 |        387,058 req/s | 38.72 ms | 989.60 ms | 6168.2% |  184 MiB |
|               | `json-tls`             |     4,096 |        876,028 req/s |  4.65 ms |  53.56 ms | 6650.2% |  516 MiB |
|               | `8gbit`（流式回显）    |       512 |         49,319 req/s | 102.3 µs |  137.0 µs |  293.8% |  114 MiB |
| **数据库**    | `async-db`             |     1,024 |        113,906 req/s |  8.93 ms |  60.30 ms | 2070.1% |   97 MiB |
| **WebSocket** | `echo-ws`              |       512 |      3,488,145 msg/s |   146 µs |    306 µs | 6456.7% |   46 MiB |
|               | `echo-ws`              |     4,096 |      3,532,620 msg/s |  1.16 ms |   1.71 ms | 6220.8% |  149 MiB |
|               | `echo-ws`              |    16,384 |      3,159,522 msg/s |  5.19 ms |   6.21 ms | 6343.6% |  525 MiB |
|               | `echo-ws-pipeline`     |       512 | **39,625,849 msg/s** |   206 µs |    368 µs | 6606.3% |   49 MiB |
|               | `echo-ws-pipeline`     |     4,096 | **38,747,190 msg/s** |  1.69 ms |   2.41 ms | 6728.1% |  160 MiB |
|               | `echo-ws-pipeline`     |    16,384 | **34,169,616 msg/s** |  7.67 ms |   9.05 ms | 6354.6% |  541 MiB |
|               | `echo-ws-limited`      |       512 |      1,932,212 msg/s |   218 µs |    605 µs | 5854.5% |   77 MiB |
|               | `echo-ws-limited`      |     4,096 |      2,193,426 msg/s |   559 µs |   1.03 ms | 6161.4% |   90 MiB |

<sub>† 钉速档：供给固定在 250,000 req/s（每连接每 4 秒一个请求），249,999 和 249,967 是达成量，不是吞吐上限。</sub>

### 延迟与 CPU 效率 —— 固定速率

和上面的峰值吞吐不同，这几个 profile 把**供给速率钉死**，能扛住的机器交付的 RPS 都一样，所以排名完全取决于**每请求 CPU 成本**（从 cgroup v2 的 `cpu.stat` 精确读出，不是采样）：

| Profile              |                    钉死速率 |   达成 |   每请求 CPU |     CPU | 平均延迟 |      p99 |
| :------------------- | --------------------------: | -----: | -----------: | ------: | -------: | -------: |
| `latency-1m`         |             1,000,000 req/s |  99.8% | **22.64 µs** | 2466.7% |  94.8 µs | 176.0 µs |
| `latency-10k`        |                10,000 req/s |  99.8% | **30.05 µs** |   29.1% |  73.0 µs | 109.0 µs |
| `connections-1m`     | 250,000 req/s，100 万条连接 | 100.0% | **32.18 µs** |  826.4% |  74.8 µs | 142.0 µs |
| `connections-1m-tls` | 250,000 req/s，100 万条连接 | 99.99% | **44.54 µs** | 1978.3% |  79.0 µs | 143.0 µs |

### 几个结论

- **流水线 HTTP/1.1：1780 万 req/s。** 一次读出来的多个请求共用一次写，而不是一个请求一趟系统调用。
- **批量 WebSocket：3875 万 msg/s。** 同样的思路用在帧上。
- **一百万条长连接。** 一百万条 keep-alive，每四秒一个请求。明文：峰值 16.3 GiB（每连接约 17 KiB），窗口结束时连接一条不少，建连零失败。TLS 1.3：79.9 GiB，同样是百万条、同样的请求速率。
- **内存是差异点。** 4096 条并发连接占 **140 MiB**；同一张表里的 `connections-1m` 用 16.3 GiB 攥住一百万条，每条约 17 KiB。这就是 PMR 三层内存池、连接级 `ReadBufferPool`、以及「空闲连接不持有任何读缓冲」换来的。
- **满载时也便宜。** 扛住钉死的 100 万 req/s 时，一个请求在所有线程上合计只花 22.64 µs CPU 时间——直接从容器 cgroup 的 `cpu.stat` 读出来，不是采样。
- **HTTP/1.1 复合分 4971，36 家里排第 9。** WebSocket 2197（26 家第 15），Database 290（13 家第 13）。

### 自己复现

上面的数字来自 HttpArena 的受控环境，你自己的硬件跑出来会不一样。想在本地跑同类型的对比（含 Drogon / Cinatra / Crow / Gin / Actix）：

```bash
cd benchmark && docker compose up
```

- 实时榜单：<https://http-arena.com/frameworks/hical/>
- 压测实现：[docker/HttpArena](docker/HttpArena/)
- 方法论：[性能报告](docs/performance_report.md)

## 核心特性

- **原生网络栈** — picohttpparser 零拷贝 HTTP 解析 + 自研 WebSocket (RFC 6455)，零堆分配
- **C++26 反射** — 自动路由注册 + JSON 序列化；C++20 宏无缝回退
- **协程异步 I/O** — `asio::awaitable<T>` + `co_await`，同步快速路径零协程帧开销
- **PMR 三层内存池** — 全局同步池 / 线程本地无锁池（连接级分配）；请求路径用 ReadBufferPool + 栈数组 + FixedBuffer 实现零堆分配
- **全功能中间件** — 洋葱模型、CORS、Session、日志、OpenAPI 3.0 文档生成
- **WebSocket** — permessage-deflate 压缩、Hub 广播、子协议协商、心跳
- **数据库中间件** — 协程连接池 + 自动事务 + 慢查询检测（Boost.MySQL）
- **生产就绪** — SSL/TLS、SO_REUSEPORT 多 acceptor、静态文件 ETag/304、Docker 部署
- **HTTP/2 预览** — 通过 TLS ALPN 协商，在同一连接上处理多个请求。服务端沿用现有路由和中间件，两端按需开启。

> 完整特性列表见 [架构设计](docs/architecture.md)。

## 快速开始

想直接建个带 CMake 和 CTest 的工程，可以运行 `python scripts/hical.py new demo-api`。只有生成这一步需要 Python 3.10 或更新版本。安装 `hical` 命令的步骤见 [CLI 脚手架](docs/cli-guide.md)。

```cpp
#include "core/HttpServer.h"

using namespace hical;

int main()
{
    HttpServer server(8080);

    server.router().get("/", [](const HttpRequest&) -> HttpResponse {
        return HttpResponse::json({{"message", "Hello, Hical!"}});
    });

    server.router().get("/users/{id}",
        [](const HttpRequest& req) -> HttpResponse {
            return HttpResponse::json({{"userId", req.param("id")}});
        });

    server.start();
}
```

```bash
curl http://localhost:8080/
# {"message":"Hello, Hical!"}
```

> 完整教程见 [快速上手](docs/quickstart_cn.md)，更多示例见 [examples/](examples/)。

## 依赖

| 依赖项                           | 说明                                                             |
| -------------------------------- | ---------------------------------------------------------------- |
| C++20/26                         | C++26 可选（反射）                                               |
| Boost >= 1.82                    | Asio、System、JSON。DB 中间件需要 1.85+，HTTP 客户端需要 1.86+。 |
| OpenSSL                          | 必需                                                             |
| nghttp2 >= 1.70.0, < 2           | 开启 HTTP/2 时使用静态 C 库，并要求 OpenSSL 1.1.1 或更新版本。   |
| zlib                             | 必需（WebSocket 压缩）                                           |
| CMake >= 3.28                    | 构建系统                                                         |
| GCC 14+ / Clang 20+ / MSVC 2022+ | 编译器                                                           |

## 构建

```bash
# Linux / macOS
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure

# Windows (MSYS2 MINGW64)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build

# Windows (MSVC + vcpkg)
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

可选模块：

```bash
cmake -B build -DHICAL_WITH_DATABASE=ON ...    # 数据库中间件
cmake -B build -DHICAL_WITH_OPENAPI=OFF ...    # 禁用 OpenAPI
cmake -B build -DHICAL_ENABLE_REFLECTION=ON ...# C++26 反射
cmake -B build -DHICAL_WITH_HTTP_CLIENT=ON ... # 协程客户端，默认关闭，需要 Boost >= 1.86
cmake -B build -DHICAL_WITH_HTTP2=ON ...       # TLS HTTP/2，默认关闭，需要静态 nghttp2
```

HTTP/2 和 HTTP 客户端各有一个构建开关。服务端要在启动前调用 `enableSsl()` 和 `enableHttp2()`。客户端默认走 `hHttp1Only`，编译时打开 HTTP/2 后还可以选 `hNegotiateHttp2` 或 `hHttp2Only`。预览版通过 TLS 提供 HTTP/2，暂不支持 h2c、gRPC 和 WebSocket/SSE 升级。用法见 [HTTP/2 使用指南](docs/http2-guide.md)。

### Docker

```bash
# 生产部署
docker compose -f docker/prod/docker-compose.yml up -d
```

## 安装

### vcpkg（推荐）

```bash
vcpkg install hical61-hical
```

```cmake
find_package(hical CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE hical::hical_core)
```

### Conan

从 [GitHub Releases](https://github.com/Hical61/Hical/releases) 下载 Conan 源码包并导入本地缓存：

```bash
# 下载并解压（将 VERSION 替换为实际版本号）
curl -LO https://github.com/Hical61/Hical/releases/download/vVERSION/hical-VERSION-conan-src.tar.gz
tar xzf hical-VERSION-conan-src.tar.gz

# 导出到本地 Conan 缓存
cd hical
conan export . --version=VERSION
conan install . --build=missing
```

```cmake
find_package(hical REQUIRED)
target_link_libraries(my_app PRIVATE hical::hical_core)
```

> 国内用户如遇 GitHub 下载困难，可使用 [GitHub Releases 镜像](https://ghproxy.com/) 或从 Release 附件手动下载。
> 详见 [集成指南](docs/integration_guide.md)。

## 文档

- [快速上手](docs/quickstart_cn.md)
- [构建与测试](docs/build_and_test_guide.md)
- [示例指南](docs/examples_guide.md)
- [API 参考](docs/api_reference.md)
- [HTTP/2 使用指南](docs/http2-guide.md)
- [架构设计](docs/architecture.md)
- [集成指南](docs/integration_guide.md)
- [性能报告](docs/performance_report.md)
- [性能分析实战指南](docs/perf-analysis-guide.md)
- [变更日志](CHANGELOG.md)
- [贡献指南](CONTRIBUTING.md)

## 参与贡献

欢迎贡献代码！基本流程：

1. Fork 本仓库
2. 创建特性分支 (`git checkout -b feat/my-feature`)
3. 确保通过 `clang-format` 格式检查和测试
4. 提交 Pull Request

详见 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 联系方式

- 邮箱：hical0601@gmail.com
- GitHub Issues：[提交问题](https://github.com/Hical61/Hical/issues)

## 许可证

[MIT](LICENSE)
