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

> 📖 Upgrade/migration guide → [CHANGELOG](./CHANGELOG.md)  
> 💬 Questions or ideas → [Discussion](https://github.com/Hical61/Hical/discussions)

**Hical** is a modern C++20/26 high-performance web framework built on Boost.Asio with a native HTTP/WebSocket stack (picohttpparser + self-developed WebSocket), leveraging C++26 reflection and PMR memory pooling for maximum throughput.

> **Status**: Stable — production-ready, follows [Semantic Versioning](https://semver.org/).

English | [Simplified Chinese](README_CN.md)

## Why Hical?

Every number below is from [HttpArena](https://http-arena.com/frameworks/hical/) — an independent benchmark that runs each framework on the same machine, against the same load generator. No vendor hardware, no hand-picked scenarios. The figures come straight from the leaderboard.

### Throughput & concurrency — all profiles

| Category        | Profile                |     Conns |           Throughput | Avg latency |       p99 |     CPU |   Memory |
| :-------------- | :--------------------- | --------: | -------------------: | ----------: | --------: | ------: | -------: |
| **Connection**  | `baseline`             |     4,096 |      3,020,737 req/s |     1.35 ms |   1.77 ms | 6440.9% |  140 MiB |
|                 | `pipelined`            |     4,096 | **17,800,586 req/s** |     3.68 ms |   5.83 ms | 6617.6% |  147 MiB |
|                 | `limited-conn`         |     4,096 |      2,314,817 req/s |     1.75 ms |  26.00 ms | 6211.1% |   71 MiB |
| **Concurrency** | `async` (10 ms wait)   |    32,000 |      1,901,227 req/s |    16.83 ms |  19.30 ms | 6414.6% |  928 MiB |
|                 | `connections-1m` †     | 1,000,000 |        249,999 req/s |     74.8 µs |  142.0 µs |  826.4% | 16.3 GiB |
|                 | `connections-1m-tls` † | 1,000,000 |        249,967 req/s |     79.0 µs |  143.0 µs | 1978.3% | 79.9 GiB |
| **Workload**    | `json-comp`            |     4,096 |        384,905 req/s |    10.44 ms | 242.90 ms | 6311.2% |  124 MiB |
|                 | `json-comp`            |    16,384 |        387,058 req/s |    38.72 ms | 989.60 ms | 6168.2% |  184 MiB |
|                 | `json-tls`             |     4,096 |        876,028 req/s |     4.65 ms |  53.56 ms | 6650.2% |  516 MiB |
|                 | `8gbit` (stream echo)  |       512 |         49,319 req/s |    102.3 µs |  137.0 µs |  293.8% |  114 MiB |
| **Database**    | `async-db`             |     1,024 |        113,906 req/s |     8.93 ms |  60.30 ms | 2070.1% |   97 MiB |
| **WebSocket**   | `echo-ws`              |       512 |      3,488,145 msg/s |      146 µs |    306 µs | 6456.7% |   46 MiB |
|                 | `echo-ws`              |     4,096 |      3,532,620 msg/s |     1.16 ms |   1.71 ms | 6220.8% |  149 MiB |
|                 | `echo-ws`              |    16,384 |      3,159,522 msg/s |     5.19 ms |   6.21 ms | 6343.6% |  525 MiB |
|                 | `echo-ws-pipeline`     |       512 | **39,625,849 msg/s** |      206 µs |    368 µs | 6606.3% |   49 MiB |
|                 | `echo-ws-pipeline`     |     4,096 | **38,747,190 msg/s** |     1.69 ms |   2.41 ms | 6728.1% |  160 MiB |
|                 | `echo-ws-pipeline`     |    16,384 | **34,169,616 msg/s** |     7.67 ms |   9.05 ms | 6354.6% |  541 MiB |
|                 | `echo-ws-limited`      |       512 |      1,932,212 msg/s |      218 µs |    605 µs | 5854.5% |   77 MiB |
|                 | `echo-ws-limited`      |     4,096 |      2,193,426 msg/s |      559 µs |   1.03 ms | 6161.4% |   90 MiB |

<sub>† Paced profiles: offered rate is pinned at 250,000 req/s (one request per connection every 4 seconds). 249,999 and 249,967 are what got delivered, not a throughput ceiling.</sub>

### Latency & CPU efficiency — fixed-rate paced load

Unlike the peak-throughput profiles, these pin the offered rate, so every server that holds it delivers the same RPS and the ranking comes down to **CPU cost per request**, measured from cgroup v2 `cpu.stat`:

| Profile              |                        Pinned rate |   Held |    CPU / req |     CPU | Mean latency |      p99 |
| :------------------- | ---------------------------------: | -----: | -----------: | ------: | -----------: | -------: |
| `latency-1m`         |                    1,000,000 req/s |  99.8% | **22.64 µs** | 2466.7% |      94.8 µs | 176.0 µs |
| `latency-10k`        |                       10,000 req/s |  99.8% | **30.05 µs** |   29.1% |      73.0 µs | 109.0 µs |
| `connections-1m`     | 250,000 req/s over 1,000,000 conns | 100.0% | **32.18 µs** |  826.4% |      74.8 µs | 142.0 µs |
| `connections-1m-tls` | 250,000 req/s over 1,000,000 conns | 99.99% | **44.54 µs** | 1978.3% |      79.0 µs | 143.0 µs |

### Key takeaways

- **Pipelined HTTP/1.1: 17.80 M req/s.** Every request in one read batch shares a single write, instead of one syscall each.
- **Batched WebSocket: 38.75 M msg/s.** The same idea applied to frames.
- **A million held connections.** One million keep-alive sockets, one request every four seconds. Plaintext: 16.3 GiB peak (≈17 KiB per connection), every connection still open at the end of the window, zero connect errors. Over TLS 1.3: 79.9 GiB, same fleet size and request rate.
- **Memory is the differentiator.** 4,096 concurrent connections cost **140 MiB**. The same table's `connections-1m` entry holds a million sockets in 16.3 GiB, about 17 KiB each — that is what the three-tier PMR pool, the connection-level `ReadBufferPool`, and the rule that an idle connection holds no read buffer at all buy you.
- **Cheap at saturation.** Holding a pinned 1 M req/s, one request costs 22.64 µs of CPU time summed across every thread — read straight out of the container's cgroup `cpu.stat`, not sampled.
- **HTTP/1.1 composite: 4971, 9th of 36.** WebSocket 2197 (15th of 26), Database 290 (13th of 13).

### Reproduce it

The numbers above come from HttpArena's controlled environment — your own hardware will produce different ones. To run the same kind of comparison locally, including Drogon / Cinatra / Crow / Gin / Actix:

```bash
cd benchmark && docker compose up
```

- Live board: <https://http-arena.com/frameworks/hical/>
- Benchmark implementation: [docker/HttpArena](docker/HttpArena/)
- Methodology: [Performance Report](docs/performance_report.md)

## Core Features

- **Native network stack** — picohttpparser zero-copy HTTP parsing + self-developed WebSocket (RFC 6455), zero heap allocation
- **C++26 Reflection** — Automatic route registration + JSON serialization; seamless C++20 macro fallback
- **Coroutine async I/O** — `asio::awaitable<T>` + `co_await`, sync fast path with zero coroutine frame overhead
- **PMR three-tier pool** — Global synchronized / thread-local lock-free pool for connection-level allocations; request path uses ReadBufferPool + stack arrays + FixedBuffer for actual zero heap allocation
- **Full-featured middleware** — Onion model, CORS, Session, Logging, OpenAPI 3.0 doc generation
- **WebSocket** — permessage-deflate compression, Hub broadcast, subprotocol negotiation, heartbeat
- **Database middleware** — Coroutine connection pool + auto-transaction + slow query detection (Boost.MySQL)
- **Production-ready** — SSL/TLS, SO_REUSEPORT multi-acceptor, static file ETag/304, Docker deployment
- **HTTP/2 preview** — Multiplex requests over TLS with ALPN. The server uses the same routes and middleware as HTTP/1. Enable HTTP/2 on each side you use.

> Full feature list in [Architecture](docs/architecture.md).

## Quick Start

To start with a CMake project and a CTest test, run `python scripts/hical.py new demo-api`. Only the generator needs Python 3.10 or later. See the [CLI guide](docs/cli-guide.md) to install the `hical` command.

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

> Full tutorial at [docs/quickstart.md](docs/quickstart.md), more examples in [examples/](examples/).

## Requirements

| Dependency                       | Notes                                                                           |
| -------------------------------- | ------------------------------------------------------------------------------- |
| C++20/26                         | C++26 optional (reflection)                                                     |
| Boost >= 1.82                    | Asio, System, JSON. The DB module needs 1.85+, and the HTTP client needs 1.86+. |
| OpenSSL                          | Required                                                                        |
| nghttp2 >= 1.70.0, < 2           | For HTTP/2, use the static C library and OpenSSL 1.1.1 or later.                |
| zlib                             | Required (WebSocket compression)                                                |
| CMake >= 3.28                    | Build system                                                                    |
| GCC 14+ / Clang 20+ / MSVC 2022+ | Compiler                                                                        |

## Build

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

Optional modules:

```bash
cmake -B build -DHICAL_WITH_DATABASE=ON ...    # Database middleware
cmake -B build -DHICAL_WITH_OPENAPI=OFF ...    # Disable OpenAPI
cmake -B build -DHICAL_ENABLE_REFLECTION=ON ...# C++26 Reflection
cmake -B build -DHICAL_WITH_HTTP_CLIENT=ON ... # Coroutine client, OFF by default, requires Boost >= 1.86
cmake -B build -DHICAL_WITH_HTTP2=ON ...      # TLS HTTP/2, OFF by default, requires static nghttp2
```

The HTTP/2 and HTTP client build switches are separate. On the server, call `enableSsl()` and `enableHttp2()` before startup. The client uses `hHttp1Only` by default. With HTTP/2 built in, choose `hNegotiateHttp2` or `hHttp2Only`. The preview runs over TLS and leaves out h2c, gRPC, and WebSocket/SSE upgrades. See the [HTTP/2 guide](docs/http2-guide.md) for examples.

### Docker

```bash
# Production deployment
docker compose -f docker/prod/docker-compose.yml up -d
```

## Installation

### vcpkg (Recommended)

```bash
vcpkg install hical61-hical
```

```cmake
find_package(hical CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE hical::hical_core)
```

### Conan

Download the Conan source package from [GitHub Releases](https://github.com/Hical61/Hical/releases) and export to local cache:

```bash
# Download & extract (replace VERSION with actual version)
curl -LO https://github.com/Hical61/Hical/releases/download/vVERSION/hical-VERSION-conan-src.tar.gz
tar xzf hical-VERSION-conan-src.tar.gz

# Export to local Conan cache
cd hical
conan export . --version=VERSION
conan install . --build=missing
```

```cmake
find_package(hical REQUIRED)
target_link_libraries(my_app PRIVATE hical::hical_core)
```

> See [Integration Guide](docs/integration_guide.md) for details.

## Documentation

- [Quick Start](docs/quickstart.md)
- [Build & Test](docs/build_and_test_guide.md)
- [Examples Guide](docs/examples_guide.md)
- [API Reference](docs/api_reference.md)
- [HTTP/2 Guide](docs/http2-guide.md)
- [Architecture](docs/architecture.md)
- [Integration Guide](docs/integration_guide.md)
- [Performance Report](docs/performance_report.md)
- [Performance Analysis Guide](docs/perf-analysis-guide.md)
- [Changelog](CHANGELOG.md)
- [Contributing](CONTRIBUTING.md)

## Contributing

Contributions are welcome! Basic workflow:

1. Fork this repository
2. Create a feature branch (`git checkout -b feat/my-feature`)
3. Ensure `clang-format` checks and tests pass
4. Submit a Pull Request

See [CONTRIBUTING.md](CONTRIBUTING.md) for details.

## Contact

- Email: hical0601@gmail.com
- GitHub Issues: [Report a problem](https://github.com/Hical61/Hical/issues)

## License

[MIT](LICENSE)
