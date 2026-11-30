# Hical API 参考文档

> 完整的 hical 框架公共 API 说明（与源码 [src/core/](../src/core/)、[src/db/](../src/db/)、[src/asio/](../src/asio/) 同步）

---

## 全局约定

> 阅读各模块 API 前，请先了解这些贯穿全框架的契约。

### 线程模型
- `HttpServer` 启动后会派生 `ioThreads` 个独立 `io_context`（Linux/macOS 走 SO_REUSEPORT 多 acceptor，Windows 走单 acceptor + least-connections 分发）。每个连接固定绑定到其所属的 `io_context` 线程，**所有 I/O 与回调均在该线程内串行执行**，连接级状态无需加锁。
- 跨连接共享的数据结构（`SessionManager`、`WsHub`、`LogChannelRegistry`、`DbConnectionPool`、`OpenApiRegistry`）由框架内部以 `shared_mutex` / 原子操作保护，用户调用安全。
- 用户自定义的"广播/批处理"逻辑若跨连接读写自有数据，需自行加锁。

### 协程生命周期
- 路由处理器返回 `Awaitable<HttpResponse>`（即 `boost::asio::awaitable<T>`）。
- **`co_await` 不得跨越 `this` 销毁**。若处理器/中间件捕获了堆对象，必须用 `shared_from_this()` 或 `std::shared_ptr` 捕获，禁止裸 `this` 捕获。
- `WebSocketSession` 在 `onMessage`/`onConnect` 回调外的访问需通过 `WsHub::sendTo()` 等线程安全 API。

### PMR 内存池作用域
- 请求级 `monotonic_buffer_resource`（`MemoryPool::createRequestPool()`）**严禁逃逸请求生命周期** —— 任何指向该池的指针/引用必须在响应发送后失效。
- 线程本地池 `threadLocalAllocator()` 跨请求复用但不跨线程，禁止把分配的对象传给其他线程。
- 全局同步池 `globalAllocator()` 可任意跨线程，但有同步开销。

### 错误模型
不同 API 采用不同错误传递方式，按"调用者直接动作"分三类：

| 方式                       | 适用 API                                                                                                                                     | 示例                            |
| -------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------- |
| 抛 C++ 异常                | `meta::fromJson<T>` / `req.readJson<T>()` / `DbConnection::query` / `DbConnectionPool::acquire`（超时）                                      | JSON 解析失败、SQL 错误、池超时 |
| 返回 `std::optional<T>`    | `req.queryParam` / `req.formParam` / `MultipartParser::parse`（256 part 限制） / `Session::get<T>` / `WebSocketSession::receive`（连接关闭） | 缺失字段/数据                   |
| 返回 `NetworkError` 结构体 | `Error.h` 内 `toNetworkError(ec)` 等转换函数                                                                                                 | Asio 错误码统一映射             |

未由路由处理器捕获的异常会冒泡到 `HttpServer::setErrorHandler()` 指定的全局 handler（默认返回 500）。

### 版本与稳定性
- 本文档随 `CMakeLists.txt` 的 `project(VERSION)` 同步，当前版本见 [Version.h](../src/core/Version.h.in)（构建后生成）。
- 带 `[[deprecated]]` 的方法（如 `DbConnection::query(sql)` 无参数重载）将在后续大版本移除。
- `src/asio/` 视为实现细节，跨小版本可能变动；用户应通过 `Concepts.h` 的 `NetworkBackend` 概念替换后端，而非直接依赖 `AsioBackend`。

---

## 目录

**核心 API（用户直接使用）**
- [HttpServer](#httpserver) — HTTP 服务器
- [Router](#router) — 路由管理
- [RouteGroup](#routegroup) — 路由分组
- [HttpRequest](#httprequest) — HTTP 请求
- [HttpResponse](#httpresponse) — HTTP 响应
- [JsonWriter](#jsonwriter) — 零 DOM 增量 JSON 构造
- [HeaderMap](#headermap) — HTTP 头部容器
- [HttpTypes](#httptypes) — HTTP 类型定义
- [Middleware](#middleware) — 中间件
- [MetaJson](#metajson) — JSON 反射序列化
- [MetaRoutes](#metaroutes) — 反射路由注册
- [CompileTimeJson](#compiletimejson) — 编译期直序列化
- [CompileTimeChain](#compiletimechain) — 编译期中间件链
- [PerfectHashRouter](#perfecthashrouter) — 编译期完美哈希路由表
- [Cookie](#cookie) — Cookie 解析与设置
- [Session](#session) — Session 会话管理
- [CORS 中间件](#cors-中间件) — 跨域资源共享
- [StaticFiles](#staticfiles) — 静态文件服务
- [Multipart](#multipart) — 文件上传解析
- [JWT Auth](#jwt-auth) — JWT 认证中间件
- [ConfigLoader](#configloader) — JSON 配置加载器
- [WebSocketSession](#websocketsession) — WebSocket 会话
- [WsHub](#wshub) — WebSocket 广播管理器
- [WsOptions](#wsoptions) — WebSocket 路由选项

**基础设施 API（进阶用户）**
- [Coroutine](#coroutine) — 协程工具
- [TimerService](#timerservice) — 集中式定时器
- [MemoryPool](#memorypool) — pmr 内存池
- [SslContext](#sslcontext) — SSL/TLS 配置
- [Error](#error) — 错误处理
- [InetAddress](#inetaddress) — IP/端口封装

**底层抽象（仅摘要）**
- [PmrBuffer](#pmrbuffer) — pmr 缓冲区
- [EventLoop](#eventloop) — 事件循环接口
- [TcpConnection](#tcpconnection) — TCP 连接接口
- [Timer](#timer) — 定时器接口
- [WriteNode](#writenode) — 写缓冲节点
- [WsFrame / WsHandshake / WsDeflate](#websocket-协议层) — WebSocket 协议层
- [Concepts](#concepts) — 后端约束
- [Asio 适配层](#asio-适配层) — Boost.Asio 适配

**日志系统 API**
- [Log](#log) — 日志核心（Logger 单例 + 宏 API）
- [LogRecord](#logrecord) — 结构化日志条目
- [LogFormatter](#logformatter) — 日志格式化器
- [LogSink](#logsink) — 日志输出后端
- [LogFile](#logfile) — 日志文件轮转
- [AsyncFileSink](#asyncfilesink) — 异步文件 Sink
- [FixedBuffer](#fixedbuffer) — 栈上固定缓冲区
- [LogChannel](#logchannel) — 命名日志通道
- [LogMiddleware](#logmiddleware) — 日志中间件
- [LogAdmin](#logadmin) — 动态日志级别管理

**数据库中间件 API（可选，需 `HICAL_WITH_DATABASE=ON`）**
- [DbConfig](#dbconfig) — 数据库连接配置
- [DbResult](#dbresult) — 查询结果
- [DbConnection](#dbconnection) — 数据库连接接口
- [DbConnectionPool](#dbconnectionpool) — 协程化连接池
- [DbMiddleware](#dbmiddleware) — HTTP 数据库中间件
- [DbQueryLog](#dbquerylog) — 查询日志中间件
- [MysqlConnection](#mysqlconnection) — MySQL 后端
- [PgsqlConnection](#pgsqlconnection) — PostgreSQL 后端（libpq）
- [StmtCache](#stmtcache) — PreparedStatement LRU 缓存

**OpenAPI 元数据 API（可选，需 `HICAL_WITH_OPENAPI=ON`，默认启用）**
- [OpenApiSchema](#openapischema) — JSON Schema 生成
- [OpenApiRegistry](#openapiregistry) — 路由元数据注册表
- [OpenApiDocument](#openapidocument) — 文档组装
- [OpenApiEndpoint](#openapiendpoint) — 端点暴露

**HTTP 协议与资源 API**

- [HttpProtocol 与 Http2Options](#httpprotocol-与-http2options) — 协议策略与有限资源配置

**HTTP 客户端 API（可选，需 `HICAL_WITH_HTTP_CLIENT=ON`，默认关闭）**
- [HttpClient](#httpclient) — 单连接协程 HTTP 客户端
- [HttpClientPool](#httpclientpool) — 按 endpoint 复用的连接池
- [HttpClientResult](#httpclientresult) — 请求结果
- [HttpClientOptions](#httpclientoptions) — 客户端配置

**附录**
- [类型别名速查](#类型别名速查)
- [回调类型速查](#回调类型速查)

---

## 核心 API

### HttpServer

HTTP 服务器，整合路由、中间件和网络层，提供一键启动的高层封装。

**头文件：** `<hical/core/HttpServer.h>`

#### 构造函数

| 方法                                              | 参数                                   | 说明                                                      |
| ------------------------------------------------- | -------------------------------------- | --------------------------------------------------------- |
| `HttpServer()`                                    | 无                                     | 默认构造：等价 `HttpServer(0, 1)`，`start()` 后绑随机端口 |
| `HttpServer(uint16_t port, size_t ioThreads = 1)` | port: 监听端口<br>ioThreads: IO 线程数 | 创建 HTTP 服务器                                          |

#### 公共方法

| 方法                                                  | 参数                                                 | 返回值          | 说明                                                     |
| ----------------------------------------------------- | ---------------------------------------------------- | --------------- | -------------------------------------------------------- |
| `router()`                                            | 无                                                   | `Router&`       | 获取路由器引用，用于注册路由                             |
| `use(MiddlewareHandler)`                              | middleware: 中间件处理器                             | `void`          | 添加中间件到管道                                         |
| `use(SyncAfterHandler)`                               | after: 同步后置处理器                                | `void`          | 添加同步后置中间件                                       |
| `use(name, SyncAfterHandler)`                         | name: 名称<br>after: 同步后置处理器                  | `void`          | 添加命名同步后置中间件                                   |
| `useBody(MiddlewareHandler)`                          | middleware: 中间件处理器                             | `void`          | 添加需读请求 body 的中间件                               |
| `useBody(name, MiddlewareHandler)`                    | name: 名称<br>middleware: 中间件处理器               | `void`          | 添加命名需读请求 body 的中间件                           |
| `useBody(before, after)`                              | before/after: 同步前后处理器                         | `void`          | 添加需读请求 body 的同步中间件                           |
| `useBody(name, before, after)`                        | name/before/after                                    | `void`          | 添加命名需读请求 body 的同步中间件                       |
| `enableSsl(certFile, keyFile)`                        | certFile: 证书文件路径<br>keyFile: 私钥文件路径      | `void`          | 启用 SSL/TLS                                             |
| `sslContext()`                                        | 无                                                   | `std::shared_ptr<SslContext>` | 取 `enableSsl()` 建好的 SSL 上下文；未启用时为空，用来调 `setMinProtocolVersion()` 这类启动前参数 |
| `enableHttp2(options)`                               | options: `Http2Options`，默认值可省略                | `void`          | 启用 TLS H2 候选实现；仅 H2 构建提供，启动前调用          |
| `listen(endpoint)`                                    | ep: 监听地址（`tcp::endpoint`）                      | `void`          | 设置监听地址（仅监听该 IP）                              |
| `listen(ip, port)`                                    | ip: IP 字符串<br>port: 端口号                        | `void`          | 设置监听 IP + 端口                                       |
| `listenAny(port)`                                     | port: 端口号（0 = 系统分配）                         | `void`          | 设置监听端口（绑回 0.0.0.0）                             |
| `addPeriodicTask(name, interval, callback)`           | name: 名称<br>interval: 周期<br>callback: 协程体     | `void`          | 注册由服务器托管生命周期的周期任务（`start()` 前调用）   |
| `start()`                                             | 无                                                   | `void`          | 启动服务器（阻塞）                                       |
| `stop()`                                              | 无                                                   | `void`          | 停止服务器                                               |
| `gracefulStop()`                                      | 无                                                   | `void`          | 停止接纳并排空，立即返回；对象须存活到 `start()` 返回     |
| `setShutdownTimeout(seconds)`                         | seconds: 有限非负秒数，默认 30，0 为立即关闭         | `void`          | 设置排空期限；到期关闭传输，业务协程继续自然收尾         |
| `isRunning()`                                         | 无                                                   | `bool`          | 服务器是否正在运行                                       |
| `port()`                                              | 无                                                   | `uint16_t`      | 获取监听端口                                             |
| `endpoint()`                                          | 无                                                   | `tcp::endpoint` | 获取监听地址与端口                                       |
| `setErrorHandler(handler)`                            | handler: `ErrorHandler`                              | `void`          | 设置全局错误处理器                                       |
| `setGcInterval(seconds)`                              | seconds: GC 间隔（秒）                               | `void`          | 设置内存池 GC 间隔                                       |
| `recommendedMaxConnections(availableMemoryMB)`        | availableMemoryMB: 可用内存（MB）                    | `size_t`        | 按明文口径估算推荐的最大连接数（每连接约 16KB）          |
| `recommendedMaxConnections(availableMemoryMB, isTls)` | availableMemoryMB: 可用内存（MB）<br>isTls: 是否 TLS | `size_t`        | 按明文/TLS 口径估算推荐的最大连接数（TLS 每连接约 50KB） |
| `activeConnectionCount()`                             | 无                                                   | `size_t`        | 当前活跃连接数（H2 构建才有）。跨线程可查，含未启动会话和握手中的连接 |
| `controlledConnectionCount()`                         | 无                                                   | `size_t`        | H2 控制表里登记的连接数（H2 构建才有）。H2 未启用时恒为 0 |

> `use(SyncAfterHandler)` 只吃后置逻辑，没有前置——helmet、gzip 这类只改响应的中间件直接 `server.use(makeHelmetMiddleware())` 就行，不用包协程 lambda。多个 after 之间按注册逆序执行：后注册的在洋葱里更靠内，先退出。
>
> `listen(endpoint)` / `listen(ip, port)` 用来监听指定地址（比如 `127.0.0.1` 或某块网卡），`listenAny(port)` 则绑回通配地址 `0.0.0.0`，也就是默认行为。在开始监听后调用它们会抛 `std::logic_error`；`listen(ip, port)` 的 `ip` 是非法 IP 字面量时抛 `boost::system::system_error`。`endpoint()` 在 `start()` 之后返回带实际端口的监听地址（构造时端口传 0 时用它查系统分配的端口）。
>
> `recommendedMaxConnections()` 只是个估算助手，返回的值不会自动生效，得自己传给 `setMaxConnections()`。带 `isTls` 的重载是给「打算跑 TLS」的场景用的：TLS 连接光 SSL 层就固定多占约 34KB（`ssl::stream` 一构造出来就分配的两个 17KB 记录缓冲，收没收发数据都占着），所以每连接口径从 16KB 提到 50KB。拿明文口径（16KB）给 TLS 配内存会低估约 2.6 倍。
>
> `useBody(...)` 系列跟对应的 `use(...)` 语义一样，只是额外声明这层要读请求 body。链构建时会在第一个声明者之前插一道 body 门，命中它先把 body 读进来，声明者以及它后面的中间件跑的时候 `req.body()` 才有内容——验签这类必须先拿原始 body 的中间件用它。只在真需要读 body 的中间件上用：声明以后，声明者后面那批中间件就没法在「不读 body」的前提下短路了（不过 404/405/超深路径这类无效请求在更早的路由匹配阶段就被拒了，压根不读 body）。注意 chunked 请求门里读到的是解码后的实体载荷，不是线路原始字节，按 wire 字节算的签名该验不过还是验不过。
>
> H2 保持相同的应用可见顺序：初始头与尾头独立，`trailers()` 在 body 完成后才可读。读泵已接收的 DATA 受预算约束，不会提前暴露给门前中间件。`enableHttp2()` 与 `enableSsl()` 顺序不限，但启动时必须具备 TLS；非法 H2 配置抛 `std::invalid_argument`。ALPN 可回退 H1，H2 不支持 h2c、WS/SSE 升级或 gRPC。此实现仍待最终验收，见 [HTTP/2 使用指南](http2-guide.md)。
>
> `addPeriodicTask(...)` 注册的周期任务由服务器托管生命周期：`start()` 时自动起协程、`stop()` 时自动取消定时器并让协程退出，调用方不用自己管停止逻辑。周期是「上一轮 `callback` 跑完再等 `interval`」，不是固定频率，某轮超时不会堆积；`callback` 抛异常会被接住记日志、继续下一轮。`interval` 非正或 `callback` 为空抛 `std::invalid_argument`，`start()` 之后调用抛 `std::logic_error`——必须在 `start()` 之前注册。

#### 类型定义

```cpp
using ErrorHandler = std::function<HttpResponse(const std::exception& e, const HttpRequest& req)>;
```

#### 示例

```cpp
#include <hical/core/HttpServer.h>

using namespace hical;

int main()
{
    // 创建服务器，4 个 IO 线程
    HttpServer server(8080, 4);

    // 只监听本机回环（可选；不调用则监听 0.0.0.0）
    server.listen("127.0.0.1", 8080);

    // 注册路由
    server.router().get("/", [](const HttpRequest&) -> HttpResponse {
        return HttpResponse::ok("Hello, hical!");
    });
    
    // 添加日志中间件
    server.use([](HttpRequest& req, MiddlewareNext next)
                   -> Awaitable<HttpResponse> {
        std::cout << req.path() << std::endl;
        co_return co_await next(req);
    });
    
    // 启用 SSL（可选）
    server.enableSsl("server.crt", "server.key");
    
    // 启动服务器
    server.start();
    return 0;
}
```

---

### Router

路由管理器，负责路由注册和请求分发。静态路由使用编译期完美哈希（`MetaRoutes` 注册的路由）或透明哈希表 O(1) 查找（`RouteKeyView` + `is_transparent` 实现零分配 `string_view` 查找）作为回退，参数路由按 HTTP 方法分桶存储。

**头文件：** `<hical/core/Router.h>`

#### 公共方法

| 方法                                                    | 参数                                                                                                                                              | 返回值                    | 说明                                                                            |
| ------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------- | ------------------------------------------------------------------------------- |
| `route(method, path, handler)`                          | method: HTTP 方法<br>path: 路由路径<br>handler: 协程处理器                                                                                        | `void`                    | 注册协程路由                                                                    |
| `route(method, path, handler)`                          | method: HTTP 方法<br>path: 路由路径<br>handler: 同步处理器                                                                                        | `void`                    | 注册同步路由（自动包装为协程）                                                  |
| `get(path, handler)`                                    | path: 路由路径<br>handler: 处理器                                                                                                                 | `void`                    | 注册 GET 路由                                                                   |
| `post(path, handler)`                                   | path: 路由路径<br>handler: 处理器                                                                                                                 | `void`                    | 注册 POST 路由                                                                  |
| `put(path, handler)`                                    | path: 路由路径<br>handler: 处理器                                                                                                                 | `void`                    | 注册 PUT 路由                                                                   |
| `del(path, handler)`                                    | path: 路由路径<br>handler: 处理器                                                                                                                 | `void`                    | 注册 DELETE 路由                                                                |
| `ws(path, onMessage, onConnect)`                        | path: 路由路径<br>onMessage: 消息回调<br>onConnect: 连接回调（可选）                                                                              | `void`                    | 注册 WebSocket 路由                                                             |
| `ws(path, options, onMessage, onConnect, onDisconnect)` | path: 路由路径<br>options: `WsOptions`<br>onMessage/onConnect/onDisconnect: 回调                                                                  | `void`                    | 注册带选项的 WebSocket 路由                                                     |
| `compileTimeRoute<Entries...>(method, path, handler)`   | method: HTTP 方法<br>path: 路由路径<br>handler: 协程或同步处理器<br>Entries...: `CompileTimeMwEntry` 模板参数<br>（如 `CompileTimeSyncMw<myMw>`） | `void`                    | 注册带编译期预构建中间件链的路由；dispatch 时跳过运行时 `buildOptimizedChain()` |
| `dispatch(req)`                                         | req: HTTP 请求                                                                                                                                    | `Awaitable<HttpResponse>` | 分发请求到匹配的路由                                                            |
| `resolveRoute(req)`                                     | req: HTTP 请求                                                                                                                                    | `ResolveResult`           | 路由匹配（读 body 前调用，缓存结果复用，返回 handler/params/405 信息）          |
| `dispatchResolved(req, result)`                         | req: HTTP 请求<br>result: 缓存的路由查找结果                                                                                                      | `Awaitable<HttpResponse>` | 按缓存 `ResolveResult` 分发（避免二次路由查找）                                 |
| `dispatchSyncResolved(req, result)`                     | req: HTTP 请求<br>result: 缓存的路由查找结果                                                                                                      | `optional<HttpResponse>`  | 同步快速路径：复用缓存结果直接调用 sync handler，无协程帧                       |
| `routeCount()`                                          | 无                                                                                                                                                | `size_t`                  | 获取已注册路由数量                                                              |
| `group(prefix)`                                         | prefix: 路由前缀                                                                                                                                  | `RouteGroup`              | 创建路由组（前缀分组）                                                          |
| `setPerfectHashLookup(lookup)`                          | lookup: `RuntimePerfectHashLookup` 函数                                                                                                           | `void`                    | 注入完美哈希加速查找（`MetaRoutes` 自动调用）                                   |

#### 路径参数

路径中使用 `{参数名}` 定义参数，如 `/users/{id}`。匹配时参数会被提取到 `HttpRequest` 中。

#### 方法不匹配（405）与 Allow 头

同一个路径注册了别的方法时回 405 而不是 404，响应带 `Allow` 头列出该路径支持的方法。三类路由（静态 / 参数 / 通配）都参与这个判定——`get("/*path", ...)` 这种通配注册对 POST 同样回 405 + `Allow: GET`（2.7.1 之前通配路由不参与判定，一律回 404）。`Allow` 里的方法按位掩码去重，同一个方法在静态和通配两处都注册了也只列一次。

判定顺序是「先算出哪些 method 有可能匹配，为空直接 404，不空才逐组扫」：按路径首段建了三张掩码表（首段字面量映射 / 首段可为任意值的动态掩码 / 星号落在段内时的首段前缀表），所以没注册过的路径不会白扫一遍参数路由和通配路由。

#### 示例

```cpp
#include <hical/core/HttpServer.h>

using namespace hical;

Router router;

// 静态路由
router.get("/api/status", [](const HttpRequest&) -> HttpResponse {
    return HttpResponse::json({{"status", "ok"}});
});

// 参数路由
router.get("/users/{id}", [](const HttpRequest& req) -> HttpResponse {
    auto userId = req.param("id");
    return HttpResponse::json({{"userId", userId}});
});

// 协程路由
router.post("/async", [](const HttpRequest& req) -> Awaitable<HttpResponse> {
    co_await hical::sleep(0.1);
    co_return HttpResponse::ok("Done");
});

// WebSocket 路由
router.ws("/ws/chat",
    [](const std::string& msg, WebSocketSession& ws) -> Awaitable<void> {
        co_await ws.send("Echo: " + msg);
    }
);

// WebSocket 路由（带 Origin 白名单）
WsOptions wsOpts;
wsOpts.allowedOrigins = {"https://example.com"};
router.ws("/ws/chat", wsOpts,
    [](const std::string& msg, WebSocketSession& ws) -> Awaitable<void> {
        co_await ws.send("Echo: " + msg);
    }
);
```

---

### RouteGroup

路由组，为一组路由设置公共前缀和组级中间件。支持多层嵌套。

**头文件：** `<hical/core/RouteGroup.h>`

#### 公共方法

| 方法                           | 参数                     | 返回值       | 说明                                                                                                    |
| ------------------------------ | ------------------------ | ------------ | ------------------------------------------------------------------------------------------------------- |
| `use(middleware)`              | middleware: 中间件处理器 | `void`       | 添加组级中间件（仅对组内路由生效）                                                                      |
| `use(after)`                   | after: 同步后置处理器    | `void`       | 添加组级同步后置中间件                                                                                  |
| `useBody(middleware)`          | middleware: 中间件处理器 | `void`       | 添加需读请求 body 的组级中间件（组级门在 dispatch 阶段才跑，body 此时已读过，声明语义成立但省不到 I/O） |
| `useBody(before, after)`       | before/after: 同步前后   | `void`       | 添加需读请求 body 的组级同步中间件（同上）                                                              |
| `group(subPrefix)`             | subPrefix: 子前缀        | `RouteGroup` | 创建嵌套子组（继承父组中间件和前缀）                                                                    |
| `route(method, path, handler)` | method/path/handler      | `void`       | 注册路由（协程/同步）                                                                                   |
| `get(path, handler)`           | path/handler             | `void`       | 注册 GET 路由                                                                                           |
| `post(path, handler)`          | path/handler             | `void`       | 注册 POST 路由                                                                                          |
| `put(path, handler)`           | path/handler             | `void`       | 注册 PUT 路由                                                                                           |
| `del(path, handler)`           | path/handler             | `void`       | 注册 DELETE 路由                                                                                        |

> `use(after)` 是组级同步后置中间件，只在组内 handler 返回响应后执行。多个 after 之间按注册逆序执行。

#### 示例

```cpp
#include <hical/core/RouteGroup.h>

auto api = server.router().group("/api/v1");
api.use(authMiddleware);      // 仅对 /api/v1/* 生效

api.get("/users", listUsers);           // → GET /api/v1/users
api.post("/users", createUser);         // → POST /api/v1/users
api.get("/users/{id}", getUser);        // → GET /api/v1/users/{id}

// 嵌套子组
auto admin = api.group("/admin");
admin.use(adminAuthMiddleware);
admin.get("/stats", getStats);          // → GET /api/v1/admin/stats
```

---

### HttpRequest

HTTP 请求封装，对原生 HTTP 解析结果的 hical 风格封装。

**头文件：** `<hical/core/HttpRequest.h>`

#### 公共方法

| 方法             | 参数             | 返回值                      | 说明                                        |
| ---------------- | ---------------- | --------------------------- | ------------------------------------------- |
| `method()`       | 无               | `HttpMethod`                | 获取 HTTP 方法                              |
| `protocol()`     | 无               | `HttpProtocol`              | 实际 H1/H2 协议，与 H1 minor version 分开    |
| `path()`         | 无               | `std::string_view`          | 获取请求路径（不含查询参数）                |
| `target()`       | 无               | `std::string_view`          | 获取完整 URI（含查询参数）                  |
| `query()`        | 无               | `std::string_view`          | 获取查询字符串（? 后面的部分）              |
| `header(name)`   | name: 头部字段名 | `std::string_view`          | 获取指定头部字段值                          |
| `trailer(name)`  | name: 尾字段名   | `std::string_view`          | 查独立尾字段，不回退初始头                  |
| `trailers()`     | 无               | `const HeaderMap&`          | 尾字段集合；body 完成前为空                 |
| `body()`         | 无               | `const std::string&`        | 获取消息体                                  |
| `jsonBody()`     | 无               | `const boost::json::value&` | 将消息体解析为 JSON（多次调用返回缓存引用） |
| `readJson<T>()`  | 无               | `T`                         | 将消息体反序列化为 T（需 `HICAL_JSON`）     |
| `contentType()`  | 无               | `std::string_view`          | 获取 Content-Type 头                        |
| `peerAddr()`     | 无               | `const InetAddress&`        | 获取客户端对端地址（未注入时为无效地址）    |
| `param(name)`    | name: 参数名     | `const std::string&`        | 获取路径参数                                |
| `hasParam(name)` | name: 参数名     | `bool`                      | 是否有指定路径参数                          |
| `native()`       | 无               | `NativeRequest&`            | 获取底层原生请求引用                        |

#### 查询参数 API

| 方法                  | 参数         | 返回值                                                     | 说明                                |
| --------------------- | ------------ | ---------------------------------------------------------- | ----------------------------------- |
| `queryParam(name)`    | name: 参数名 | `std::optional<std::string>`                               | 获取指定查询参数值（惰性解析+缓存） |
| `queryParams()`       | 无           | `const std::unordered_multimap<std::string, std::string>&` | 获取所有查询参数                    |
| `hasQueryParam(name)` | name: 参数名 | `bool`                                                     | 是否有指定查询参数                  |

#### 表单参数 API

| 方法                 | 参数         | 返回值                                                     | 说明                                                    |
| -------------------- | ------------ | ---------------------------------------------------------- | ------------------------------------------------------- |
| `formParam(name)`    | name: 参数名 | `std::optional<std::string>`                               | 获取指定表单参数值（application/x-www-form-urlencoded） |
| `formParams()`       | 无           | `const std::unordered_multimap<std::string, std::string>&` | 获取所有表单参数                                        |
| `hasFormParam(name)` | name: 参数名 | `bool`                                                     | 是否有指定表单参数                                      |

#### Cookie API

| 方法              | 参数            | 返回值                                               | 说明                              |
| ----------------- | --------------- | ---------------------------------------------------- | --------------------------------- |
| `cookie(name)`    | name: Cookie 名 | `const std::string&`                                 | 获取指定 Cookie 值（懒解析+缓存） |
| `cookies()`       | 无              | `const std::unordered_map<std::string,std::string>&` | 获取所有 Cookie（同名取第一个值） |
| `hasCookie(name)` | name: Cookie 名 | `bool`                                               | 是否存在指定 Cookie               |

#### 请求级属性 API（中间件间传递数据）

| 方法                   | 参数                                | 返回值                    | 说明                                                         |
| ---------------------- | ----------------------------------- | ------------------------- | ------------------------------------------------------------ |
| `setAttribute(key, v)` | key: `string_view`<br>v: 任意类型值 | `void`                    | 设置请求级属性（中间件间数据传递，如 trace_id、db 连接等）   |
| `getAttribute<T>(key)` | key: `string_view`                  | `std::optional<T>`        | 获取类型安全的请求属性（类型不匹配返回 `nullopt`，不走异常） |
| `getAttribute(key)`    | key: `string_view`                  | `std::optional<std::any>` | 获取原始 `std::any` 请求属性                                 |

**框架预留的属性键：**

| 键                    | 类型                                          | 设置者                   |
| --------------------- | --------------------------------------------- | ------------------------ |
| `"hical.session"`     | `std::shared_ptr<Session>`                    | `makeSessionMiddleware`  |
| `"hical.trace_id"`    | `std::string`                                 | `makeLogMiddleware`      |
| `"hical.db.conn"`     | `std::shared_ptr<DbConnection>`               | `makeDbMiddleware`       |
| `"hical.db.pool"`     | `std::shared_ptr<DbConnectionPool>`           | `makeDbMiddleware`       |
| `"hical.db.queryLog"` | `std::shared_ptr<std::vector<QueryLogEntry>>` | `makeQueryLogMiddleware` |
| `"jwt.payload"`       | `boost::json::object`                         | `makeJwtAuthMiddleware`  |

#### 构建请求的方法

| 方法                     | 参数                                               | 返回值 | 说明                                          |
| ------------------------ | -------------------------------------------------- | ------ | --------------------------------------------- |
| `setMethod(method)`      | method: HTTP 方法                                  | `void` | 设置 HTTP 方法                                |
| `setTarget(target)`      | target: 目标 URI                                   | `void` | 设置请求路径                                  |
| `setHeader(name, value)` | name: 字段名<br>value: 字段值 (`std::string_view`) | `void` | 设置头部字段（拒绝含 CR/LF 的值）             |
| `setBody(body)`          | body: 消息体                                       | `void` | 设置消息体（不动 Content-Type 头）            |
| `setParam(name, value)`  | name: 参数名<br>value: 参数值                      | `void` | 设置路径参数（由 Router 内部调用）            |
| `setPeerAddr(addr)`      | addr: `const InetAddress&`                         | `void` | 设置对端地址（由连接层注入，测试/构建请求用） |

#### 示例

```cpp
void handler(const HttpRequest& req)
{
    auto method = req.method();
    auto path = req.path();
    auto auth = req.header("Authorization");
    
    // 解析 JSON 请求体为结构体
    auto user = req.readJson<UserDTO>();
    
    // 读取路径参数
    if (req.hasParam("id")) {
        auto userId = req.param("id");
    }
    
    // 查询参数
    auto page = req.queryParam("page");  // std::optional<std::string>
}
```

---

### HttpResponse

HTTP 响应封装，对原生 HTTP 响应的 hical 风格封装。

**头文件：** `<hical/core/HttpResponse.h>`

#### 公共方法

| 方法                           | 参数                                                       | 返回值               | 说明                                                                           |
| ------------------------------ | ---------------------------------------------------------- | -------------------- | ------------------------------------------------------------------------------ |
| `statusCode()`                 | 无                                                         | `HttpStatusCode`     | 获取状态码                                                                     |
| `setStatus(code)`              | code: 状态码                                               | `void`               | 设置状态码                                                                     |
| `header(name)`                 | name: 字段名                                               | `std::string_view`   | 获取指定头部字段值                                                             |
| `setHeader(name, value)`       | name: 字段名<br>value: 字段值 (`std::string_view`)         | `void`               | 设置头部字段                                                                   |
| `setTrailer(name, value)`      | name/value: 尾字段名和值                                    | `void`               | 设置 H2 尾字段，忽略 CR/LF；H1 分块尾字段仍用 `ChunkedBody::end()`              |
| `trailer(name)`               | name: 尾字段名                                             | `std::string_view`   | 查独立尾字段，不回退初始头                                                     |
| `trailers()`                  | 无                                                         | `const HeaderMap&`   | 获取独立尾字段集合                                                             |
| `body()`                       | 无                                                         | `const std::string&` | 获取消息体                                                                     |
| `setBody(body, contentType)`   | body: 消息体<br>contentType: Content-Type                  | `void`               | 设置消息体并指定 Content-Type                                                  |
| `setFileBody(path, offset, length, contentType)` | path: 文件路径<br>offset/length: 起始偏移及字节数<br>contentType: 类型 | `void` | 延迟到传输层按指定范围异步发送文件 |
| `setJsonBody(json)`            | json: JSON 值                                              | `void`               | 设置 JSON 消息体                                                               |
| `jsonWriter()`                 | 无                                                         | `JsonWriter`         | 拿一个直接往本响应 body 追加 JSON 的 writer（见 [JsonWriter](#jsonwriter) 节） |
| `setCookie(name, value, opts)` | name: Cookie 名<br>value: Cookie 值<br>opts: CookieOptions | `void`               | 追加 Set-Cookie 响应头                                                         |
| `native()`                     | 无                                                         | `NativeResponse&`    | 获取底层原生响应引用                                                           |

H2 的普通字符串、三种 JSON 入口、gzip 和 `FileBody` 都经 H2 DATA 输出，不发送 H1 状态行或 chunked 边界。文件只在窗口、预取和连接预算允许时读取；HEAD、204、304 及零长度响应不读取文件内容。gzip 仍完整缓冲压缩结果，不能当作网络流式生产接口。RST 后停止生产，但已发起文件 I/O 的缓冲和句柄保留到完成返回。详见 [HTTP/2 使用指南](http2-guide.md)。

#### 工厂方法

| 方法                            | 参数                                                   | 返回值         | 说明                                                                        |
| ------------------------------- | ------------------------------------------------------ | -------------- | --------------------------------------------------------------------------- |
| `ok(body)`                      | body: 消息体（默认空）                                 | `HttpResponse` | 创建 200 OK 响应                                                            |
| `json(json)`                    | json: JSON 值                                          | `HttpResponse` | 创建 JSON 200 OK 响应                                                       |
| `jsonFrom<T>(dto)`              | dto: DTO 结构体常量引用（需 `HICAL_JSON` 标注）        | `HttpResponse` | 编译期直序列化 DTO 为 JSON 200 OK 响应（零 `boost::json::object` 分配）     |
| `notFound()`                    | 无                                                     | `HttpResponse` | 创建 404 Not Found 响应                                                     |
| `badRequest(message)`           | message: 错误信息（默认 "Bad Request"）                | `HttpResponse` | 创建 400 Bad Request 响应                                                   |
| `serverError()`                 | 无                                                     | `HttpResponse` | 创建 500 Internal Server Error 响应                                         |
| `redirect(location, code)`      | location: 重定向 URL<br>code: 状态码（默认 302 Found） | `HttpResponse` | 创建重定向响应（Location 头经 CRLF 防护）                                   |
| `rangeNotSatisfiable(fileSize)` | fileSize: 资源总大小                                   | `HttpResponse` | 创建 416 Range Not Satisfiable 响应（含 `Content-Range: bytes */fileSize`） |

#### 示例

```cpp
HttpResponse handler(const HttpRequest& req)
{
    // 使用工厂方法
    return HttpResponse::json({{"status", "ok"}});
    return HttpResponse::notFound();
    
    // 手动构建
    HttpResponse res;
    res.setStatus(HttpStatusCode::hCreated);
    res.setHeader("X-Custom", "value");
    res.setBody("Created", "text/plain");
    return res;
    
    // 设置 Cookie
    CookieOptions opts;
    opts.maxAge = 3600;
    HttpResponse res2 = HttpResponse::ok("ok");
    res2.setCookie("token", "abc123", opts);
    return res2;
}
```

---

### JsonWriter

零 DOM 的增量 JSON 构造器，边遍历边把 wire 字节追加到一个外部 `std::string` 上。对标手写 `append` 的零分配做法，但只依赖标准库：不建 `boost::json::object` 树，也就省掉「建树 + `serialize()` 遍历」两遍开销，中间不产生任何临时节点。标量直接走 `std::to_chars`，字符串复用现成的转义函数，全程零中间对象。

它补的是另外两个 JSON 入口够不着的空档：`HttpResponse::json()` 收手里已经有的 `boost::json::value`；`jsonFrom<T>()` 收形状编译期就定死的 DTO；剩下「分页列表里现查现拼」「树形结构深度运行时才知道」这类只能一层层建对象的场景，就交给 `JsonWriter`。比建 DOM 快，比 `jsonFrom` 慢一点，代价是嵌套配对得自己管。

**头文件：** `<hical/core/JsonWriter.h>`

#### 构造与成员

| 成员              | 参数                         | 返回值        | 说明                                                     |
| ----------------- | ---------------------------- | ------------- | -------------------------------------------------------- |
| `JsonWriter(out)` | out: 输出 `std::string&`     | —             | 绑定输出目标，只追加不拥有，调用方保证它活得比 writer 久 |
| `beginObject()`   | 无                           | `JsonWriter&` | 开始一个对象                                             |
| `endObject()`     | 无                           | `JsonWriter&` | 结束当前对象                                             |
| `beginArray()`    | 无                           | `JsonWriter&` | 开始一个数组                                             |
| `endArray()`      | 无                           | `JsonWriter&` | 结束当前数组                                             |
| `key(name)`       | name: 成员名 (`string_view`) | `JsonWriter&` | 写对象成员名，后面必须紧跟一个 `value()`                 |
| `value(nullptr)`  | 无                           | `JsonWriter&` | 写 `null`                                                |
| `value(str)`      | str: 字符串 (`string_view`)  | `JsonWriter&` | 写字符串，内部转义并加引号                               |
| `value(num)`      | num: 整数 / `bool` / 浮点    | `JsonWriter&` | 写标量，整数走 `to_chars`，浮点走最短表示                |
| `isComplete()`    | 无                           | `bool`        | 容器都闭合、没有悬着的 key，写响应前兜底检查             |

`JsonWriter` 不可拷贝也不可移动（内部存着指向输出 `std::string` 的裸指针，能移动反而是个坑），也不能从临时对象上取。嵌套状态记在一个固定大小的 `std::array` 里（上限 32 层），不碰堆也不碰 PMR，所以 writer 本身随便放栈上。

#### 使用契约（踩了会出事）

- **对象里必须先 `key()` 再 `value()`，数组里直接 `value()`**。空对象自然产出 `{}`，空数组产出 `[]`，不用特殊判断。
- **顶层只能写一个值**。写完第一个再写第二个，这次写会被直接丢掉、Debug 下 `assert` 挂掉（Release 下当没调），不然拼出来就成了 `12{}` 这种非法 JSON，挡在 `beforeValue()` 那一步。
- **误用兜底**：`end` 不配对、对象里漏了 `value()`，Debug 下 `assert` 挂掉，Release 下当没调或者补个 `null`，至少不会踩内存、不会把已写出的内容搅乱。
- **单线程使用**，别把同一个 writer 拿到多个线程上写。

#### 配合 HttpResponse::jsonWriter()

`HttpResponse::jsonWriter()` 把 writer 直接接到本响应 `native().body` 那个 `std::string` 上，是 HTTP 响应最顺手的用法。它调用时顺手清空 body、把 `Content-Type` 设成 `application/json`（跟 `json()` / `jsonFrom()` 逐字节一致，不带 charset），并把 payload 标脏——writer 是绕过 `setBody` 直接改写 body 的，不标脏的话 dispatch 阶段那次 `preparePayload()` 会拿着旧的 `Content-Length` 提前返回，长度跟 body 对不上。

几条必须守的契约：

- **别从临时响应上取 writer**。writer 里存的是响应 body 那个 `std::string` 的地址，`auto w = makeResp().jsonWriter();` 这条表达式一结束临时对象就没了，`w` 指着已经释放的内存。`jsonWriter()` 上挂了 `&` 限定，这种写法编译期就报错。
- **拿到 writer 之后别把 response move 走再接着写**。body 跟着搬去了新对象，写进旧壳里的字节到不了你手上那个 response。
- **一个响应只开一个 writer**。再调一次会重新清空 body 从头写——writer 不知道 body 里还留着上一次的半截内容。
- 不走 handler 返回路径、自己手动 serialize 的代码，记得写完先 `preparePayload()` 再发。

#### 示例

```cpp
#include <hical/core/HttpResponse.h>
#include <hical/core/JsonWriter.h>

HttpResponse listUsers(const HttpRequest& req)
{
    HttpResponse res = HttpResponse::ok();   // 先有响应对象，再从它身上取 writer
    auto w = res.jsonWriter();

    w.beginObject();
    w.key("total").value(users.size());
    w.key("items").beginArray();
    for (const auto& u : users)
    {
        w.beginObject();
        w.key("id").value(u.id);
        w.key("name").value(u.name);
        w.key("active").value(u.active);
        w.endObject();
    }
    w.endArray();
    w.endObject();

    assert(w.isComplete());   // 容器配对、没有悬着的 key
    return res;
}
```

---

### HeaderMap

HTTP 头部容器，大小写不敏感查找。内部使用 `vector<pair<string,string>>` 存储，典型 <20 个头部下线性扫描在 L1 缓存内完成，性能优于 hash map。

**头文件：** `<hical/core/HeaderMap.h>`

#### 类型定义

```cpp
using Entry = std::pair<std::string, std::string>;
using Container = std::vector<Entry>;
using iterator = Container::iterator;
using const_iterator = Container::const_iterator;
```

#### 公共方法

| 方法                  | 参数                            | 返回值                          | 说明                                         |
| --------------------- | ------------------------------- | ------------------------------- | -------------------------------------------- |
| `find(name)`          | name: 头部名称                  | `std::string_view`              | 查找首个匹配值（大小写不敏感），未找到返回空 |
| `findAll(name)`       | name: 头部名称                  | `std::vector<std::string_view>` | 查找所有匹配值                               |
| `set(name, value)`    | name: 头部名称<br>value: 头部值 | `void`                          | 覆写首个匹配，不存在则追加                   |
| `insert(name, value)` | name: 头部名称<br>value: 头部值 | `void`                          | 始终追加（用于 Set-Cookie 等多值字段）       |
| `erase(name)`         | name: 头部名称                  | `void`                          | 删除所有匹配的头部                           |
| `contains(name)`      | name: 头部名称                  | `bool`                          | 是否包含指定头部                             |
| `count(name)`         | name: 头部名称                  | `size_t`                        | 统计指定名称的头部数量                       |
| `size()`              | 无                              | `size_t`                        | 头部总数                                     |
| `empty()`             | 无                              | `bool`                          | 是否为空                                     |
| `reserve(n)`          | n: 预留容量                     | `void`                          | 预分配空间                                   |
| `clear()`             | 无                              | `void`                          | 清空所有头部                                 |
| `begin()` / `end()`   | 无                              | `iterator` / `const_iterator`   | 迭代器                                       |

#### 静态方法

| 方法            | 参数             | 返回值 | 说明                   |
| --------------- | ---------------- | ------ | ---------------------- |
| `iequals(a, b)` | 两个 string_view | `bool` | 大小写不敏感字符串比较 |

---

### HttpTypes

HTTP 类型定义，包含方法枚举、状态码枚举和转换函数。

**头文件：** `<hical/core/HttpTypes.h>`

#### HttpMethod 枚举

| 枚举值     | 说明         |
| ---------- | ------------ |
| `hGet`     | GET 方法     |
| `hPost`    | POST 方法    |
| `hPut`     | PUT 方法     |
| `hDelete`  | DELETE 方法  |
| `hPatch`   | PATCH 方法   |
| `hHead`    | HEAD 方法    |
| `hOptions` | OPTIONS 方法 |
| `hUnknown` | 未知方法     |

#### HttpStatusCode 枚举

| 枚举值                          | 数值 | 说明                   |
| ------------------------------- | ---- | ---------------------- |
| `hOk`                           | 200  | 成功                   |
| `hCreated`                      | 201  | 已创建                 |
| `hAccepted`                     | 202  | 已接受                 |
| `hNoContent`                    | 204  | 无内容                 |
| `hPartialContent`               | 206  | 部分内容（Range）      |
| `hMovedPermanently`             | 301  | 永久重定向             |
| `hFound`                        | 302  | 临时重定向             |
| `hNotModified`                  | 304  | 未修改                 |
| `hTemporaryRedirect`            | 307  | 临时重定向（保持方法） |
| `hPermanentRedirect`            | 308  | 永久重定向（保持方法） |
| `hBadRequest`                   | 400  | 错误请求               |
| `hUnauthorized`                 | 401  | 未授权                 |
| `hForbidden`                    | 403  | 禁止访问               |
| `hNotFound`                     | 404  | 未找到                 |
| `hMethodNotAllowed`             | 405  | 方法不允许             |
| `hConflict`                     | 409  | 冲突                   |
| `hPayloadTooLarge`              | 413  | 请求体过大             |
| `hRequestedRangeNotSatisfiable` | 416  | Range 无法满足         |
| `hTooManyRequests`              | 429  | 请求过多               |
| `hInternalServerError`          | 500  | 服务器内部错误         |
| `hNotImplemented`               | 501  | 未实现                 |
| `hBadGateway`                   | 502  | 网关错误               |
| `hServiceUnavailable`           | 503  | 服务不可用             |

#### 转换函数

| 函数                           | 参数              | 返回值        | 说明                      |
| ------------------------------ | ----------------- | ------------- | ------------------------- |
| `httpMethodToString(method)`   | method: HTTP 方法 | `const char*` | 转换为字符串（如 "GET"）  |
| `stringToHttpMethod(str)`      | str: 方法名字符串 | `HttpMethod`  | 从字符串转换              |
| `httpStatusCodeToString(code)` | code: 状态码      | `const char*` | 获取状态码描述（如 "OK"） |

---

### Middleware

中间件系统，采用洋葱模型，按注册顺序执行。

**头文件：** `<hical/core/Middleware.h>`

#### 类型定义

```cpp
// 异步中间件
using MiddlewareNext    = std::function<Awaitable<HttpResponse>(HttpRequest&)>;
using MiddlewareHandler = std::function<Awaitable<HttpResponse>(HttpRequest&, MiddlewareNext)>;

// 同步中间件（零协程帧开销）
using SyncMiddlewareResult = std::optional<HttpResponse>;
using SyncBeforeHandler    = std::function<SyncMiddlewareResult(HttpRequest&)>;
using SyncAfterHandler     = std::function<void(HttpRequest&, HttpResponse&)>;
```

#### MiddlewareEntry 结构体

同步与异步中间件的统一容器，由 `buildOptimizedChain()` 合并连续同步条目。

| 字段           | 类型                | 说明                                                                      |
| -------------- | ------------------- | ------------------------------------------------------------------------- |
| `type`         | `Type` (Async/Sync) | 中间件类型                                                                |
| `name`         | `std::string`       | 中间件名称（调试用）                                                      |
| `asyncHandler` | `MiddlewareHandler` | 异步处理器（仅 Async 有值）                                               |
| `before`       | `SyncBeforeHandler` | 同步前置处理器（仅 Sync）                                                 |
| `after`        | `SyncAfterHandler`  | 同步后置处理器（仅 Sync）                                                 |
| `needsBody`    | `bool`              | 声明本层要读请求 body（默认 `false`，链构建时在第一个声明者前插 body 门） |

#### MiddlewarePipeline 类

| 方法                                  | 参数                                               | 返回值                    | 说明                                               |
| ------------------------------------- | -------------------------------------------------- | ------------------------- | -------------------------------------------------- |
| `use(middleware)`                     | middleware: 异步中间件                             | `void`                    | 添加异步中间件（`build()` 后禁止调用）             |
| `use(name, middleware)`               | name: 名称<br>middleware: 异步中间件               | `void`                    | 添加命名异步中间件                                 |
| `use(before)`                         | before: 同步前置处理器                             | `void`                    | 添加同步前置中间件                                 |
| `use(before, after)`                  | before/after: 同步前后处理器                       | `void`                    | 添加同步前后处理器对                               |
| `use(name, before, after)`            | name/before/after                                  | `void`                    | 添加命名同步前后处理器对                           |
| `use(after)`                          | after: 同步后置处理器                              | `void`                    | 添加同步后置中间件（零协程帧）                     |
| `use(name, after)`                    | name: 名称<br>after: 同步后置处理器                | `void`                    | 添加命名同步后置中间件                             |
| `useBody(middleware)`                 | middleware: 异步中间件                             | `void`                    | 添加需读请求 body 的异步中间件（`build()` 后禁止） |
| `useBody(name, middleware)`           | name: 名称<br>middleware: 异步中间件               | `void`                    | 添加命名需读请求 body 的异步中间件                 |
| `useBody(before, after)`              | before/after: 同步前后处理器                       | `void`                    | 添加需读请求 body 的同步前后处理器对               |
| `useBody(name, before, after)`        | name/before/after                                  | `void`                    | 添加命名需读请求 body 的同步前后处理器对           |
| `build(finalHandler)`                 | finalHandler: 最终处理器                           | `void`                    | 预构建调用链（仅调用一次）                         |
| `buildFor(finalHandler)`              | finalHandler: 最终处理器                           | `MiddlewareNext`          | 预构建并返回可缓存的调用链                         |
| `execute(req)`                        | req: HTTP 请求                                     | `Awaitable<HttpResponse>` | 执行预构建缓存链（需先 `build()`）                 |
| `execute(req, finalHandler)`          | req: HTTP 请求<br>finalHandler: 最终处理器         | `Awaitable<HttpResponse>` | 动态构建并执行                                     |
| `size()`                              | 无                                                 | `size_t`                  | 获取中间件数量                                     |
| `buildChainFrom(handlers, final)`     | handlers: 中间件列表<br>final: 最终处理器          | `MiddlewareNext`          | 静态方法：从异步 handler 列表构建链                |
| `buildOptimizedChain(entries, final)` | entries: MiddlewareEntry 列表<br>final: 最终处理器 | `MiddlewareNext`          | 静态方法：合并连续同步中间件为单协程帧             |

> 后置中间件（`SyncAfterHandler`）在 handler 返回响应后执行；多个 after 之间按注册逆序执行（洋葱模型：后注册的更靠内，先退出）。`makeHelmetMiddleware()`、`makeGzipCompressionMiddleware()` 返回的就是 `SyncAfterHandler`，直接 `server.use(...)` 即可，既不用套协程 lambda，也不用写 `server.use(nullptr, ...)` 这种占位前置。
>
> 两点容易踩：一是**它仍属 Sync 条目**，只要管线里有它（helmet、gzip 都算），`HICAL_ENABLE_MIDDLEWARE_PROFILING` 下整条管线就会放弃 profiling（`getTimingStats()` 返回空，启动日志里有一条 WARN 说明原因）。二是**重载决议**——`MiddlewareHandler` 和 `SyncAfterHandler` 都是两参 `std::function`，而 `std::function<void(...)>` 接受任何返回类型，所以 `server.use([](auto&&...) -> Awaitable<HttpResponse> { ... })` 这种变参泛型 lambda 会变歧义；参数写具体类型就没这问题。
>
> `useBody(...)` 是对应 `use(...)` 的「需要 body」版本，把条目的 `needsBody` 置真。`build()` 时在第一个 `needsBody` 条目前插一道 `hAsync` 的 body 门，命中先把请求体读进来，声明者及其后面的中间件才拿得到 `req.body()`；门不捕获 per-request 状态，靠请求内部槽上的 `bodyObj` + `readBody` 调读 body，所以能缓存进链里。同样要注意：`build()` 之后调用这些重载会抛 `std::logic_error`。

#### 示例

```cpp
#include <hical/core/Middleware.h>

using namespace hical;

// 日志中间件
auto logger = [](HttpRequest& req, MiddlewareNext next)
                  -> Awaitable<HttpResponse> {
    std::cout << req.path() << std::endl;
    auto res = co_await next(req);  // 调用下一层
    co_return res;
};

// 认证中间件（拦截未授权请求）
auto auth = [](HttpRequest& req, MiddlewareNext next)
                -> Awaitable<HttpResponse> {
    if (req.header("Authorization").empty()) {
        co_return HttpResponse::badRequest("需要认证");
    }
    co_return co_await next(req);
};

server.use(logger);
server.use(auth);
```

---

### MetaJson

C++26 反射 / C++20 宏双轨的 JSON 自动序列化/反序列化系统。

**头文件：** `<hical/core/MetaJson.h>`

#### 函数（`namespace hical::meta`）

| 函数                | 参数                        | 返回值                | 说明                                       |
| ------------------- | --------------------------- | --------------------- | ------------------------------------------ |
| `toJson(obj)`       | obj: 带 `HICAL_JSON` 的对象 | `boost::json::object` | 序列化结构体为 JSON                        |
| `fromJson<T>(json)` | json: `boost::json::value`  | `T`                   | 反序列化 JSON 为结构体（类型不匹配抛异常） |
| `readJson<T>(req)`  | req: `HttpRequest&`         | `T`                   | 从请求体反序列化（JSON 无效时抛异常）      |

> `HttpRequest::readJson<T>()` 是 `meta::readJson<T>(req)` 的便捷成员函数包装。
>
> C++26 反射路线下，命名风格转换（蛇形↔驼峰）改用注解 `[[=hical::anno::json_snake_to_lowerCamel]]` / `[[=hical::anno::json_camel_to_snake]]` 表达，不再提供独立函数。

#### 宏（C++20 回退模式）

| 宏                              | 用途                                     |
| ------------------------------- | ---------------------------------------- |
| `HICAL_JSON(Type, field1, ...)` | 声明参与 JSON 序列化的字段（支持装饰器） |
| `ALIAS(field, "json_key")`      | 自定义 JSON key                          |
| `REQUIRED(field)`               | 反序列化时必须存在，否则抛异常           |
| `REQUIRED_ALIAS(field, "key")`  | 必需 + 自定义 key 的组合                 |
| `HICAL_IGNORE(field)`           | 序列化/反序列化均跳过                    |
| `MIN(field, val)`               | 数值最小值校验（反序列化时）             |
| `MAX(field, val)`               | 数值最大值校验（反序列化时）             |
| `NOT_EMPTY(field)`              | 字符串非空校验                           |
| `PATTERN(field, "re")`          | 正则匹配校验                             |
| `LENGTH(field, min, max)`       | 字符串长度范围校验                       |

同一个成员可以分开写几个装饰器。比如同时写 `ALIAS(name, "room_name")`、`REQUIRED(name)` 和 `NOT_EMPTY(name)`，那 `room_name` 就是必填项，传空字符串也不行。输出里只写一次，位置按成员第一次声明算。多个 `MIN`、`MAX` 或 `LENGTH` 取交集，多条 `PATTERN` 要全部匹配。

约束用错字段类型是编译期错误：`MIN` / `MAX` 只认算术类型，`NOT_EMPTY` / `PATTERN` / `LENGTH` 只认 `std::string`，`static_assert` 直接拦下来。这条只管宏展开出来的描述器，手写 `makeField` 拼描述器的代码不受限制。

如果同一个成员写了两个不同的别名，或把 `HICAL_IGNORE` 和其他声明写在一起，第一次读取字段信息时就会抛 `std::logic_error`。不同的可见成员用同一个 JSON 键、适用的数值边界不是有限值、约束区间为空，也会报这个错。`PATTERN` 里的正则写错，同样在第一次拿字段信息时就报 `std::logic_error`，不用等到读数据。正则只编译一次，之后校验直接复用。

`int64_t` / `uint64_t` 这类 64 位整型的数值边界有精度限制：边界必须落在 ±2^53（`9007199254740992`）以内，而且得是整数。描述器内部用 `double` 存边界，超出这个范围就精确表示不了，定义期会抛 `std::logic_error`。浮点字段（`float` / `double`）不受这条限制，`MIN(ratio, 0.5)` 照常用。

读整数时先查目标类型的范围。超出范围、把负数读进无符号类型，或传 `1.0`，都会失败。没传的非必填字段保留默认值，多传的未知键会忽略。如果明确传了 `null`，就按字段类型检查，字符串和整数都不接受它。`bool` 字段只认 `true` / `false`，传 `1` 也是类型错误。

`LENGTH` 算字节数，`PATTERN` 匹配整个字符串。取值检查在读入时执行；正则本身的编译在定义期完成，写错会立刻报定义错误。

#### C++26 反射属性（`HICAL_HAS_REFLECTION == 1` 时）

```cpp
struct User
{
    [[=hical::anno::json_required]]           int id;
    [[=hical::anno::json_rename("userName")]] std::string name;
    [[=hical::anno::json_ignore]]             std::string internal;
    [[=hical::anno::json_min(1),
      = hical::anno::json_max(100)]]          std::int32_t capacity;
    [[=hical::anno::json_not_empty]]          std::string title;
};
```

`json_min` 和 `json_max` 的边界必须是 int32 能表示的整数，`json_not_empty` 只能用在 `std::string` 上，写错类型编译期就报错。这三条规则同时作用于 JSON 读写和 `inputSchema<T>()`。注意旧的 `jsonSchema<T>()` 只描述类型和必填，不反映这三条。

#### 示例

```cpp
#include <hical/core/MetaJson.h>

using namespace hical;

struct UserDTO
{
    HICAL_JSON(UserDTO, REQUIRED(id), name, ALIAS(emailAddr, "email"))
    int id;
    std::string name;
    std::string emailAddr;
};

// 序列化
UserDTO user{42, "Alice", "alice@example.com"};
auto json = meta::toJson(user);
// {"id":42,"name":"Alice","email":"alice@example.com"}

// 反序列化
auto parsed = meta::fromJson<UserDTO>(jsonValue);

// 从 HTTP 请求体
server.router().post("/users", [](const HttpRequest& req) -> HttpResponse {
    auto dto = req.readJson<UserDTO>();  // 自动解析
    return HttpResponse::json(meta::toJson(dto));
});
```

---

### MetaRoutes

C++26 反射 / C++20 宏双轨的自动路由注册系统。

**头文件：** `<hical/core/MetaRoutes.h>`

#### 函数（`namespace hical::meta`）

| 函数                               | 参数                                         | 说明                                     |
| ---------------------------------- | -------------------------------------------- | ---------------------------------------- |
| `registerRoutes(router, pHandler)` | router: Router&<br>pHandler: shared_ptr 版本 | 注册所有标注的路由（生命周期安全）       |
| `registerRoutes(router, handler)`  | router: Router&<br>handler: 引用版本         | 注册所有标注的路由（调用者管理生命周期） |

#### 宏（C++20 回退模式）

```cpp
// 在 struct 内标注单个路由处理器
HICAL_HANDLER(Method, "/path", funcName)
// Method: Get / Post / Put / Delete / Patch

// 收集所有路由，生成路由表
HICAL_ROUTES(Type, func1, func2, ...)
```

#### C++26 反射属性

```cpp
struct Handler
{
    [[=hical::anno::route.get("/users/{id}")]]
    Awaitable<HttpResponse> getUser(const HttpRequest& req) { ... }
};
```

#### RouteInfo 结构体

> 定义位于 `<hical/core/Reflection.h>`，由 `MetaRoutes.h` 重新导出。

| 字段          | 类型               | 说明                 |
| ------------- | ------------------ | -------------------- |
| `method`      | `HttpMethod`       | HTTP 方法            |
| `path`        | `std::string_view` | 路由路径             |
| `handlerName` | `std::string_view` | 成员函数名（调试用） |

#### 类型萃取

| 萃取               | 说明                        |
| ------------------ | --------------------------- |
| `HasRouteTable<T>` | T 是否使用了 `HICAL_ROUTES` |
| `HasJsonFields<T>` | T 是否使用了 `HICAL_JSON`   |

#### 示例

```cpp
#include <hical/core/MetaRoutes.h>
#include <hical/core/MetaJson.h>

using namespace hical;

struct UserHandler
{
    HICAL_HANDLER(Get, "/api/users/{id}", getUser)
    Awaitable<HttpResponse> getUser(const HttpRequest& req)
    {
        co_return HttpResponse::json({{"id", req.param("id")}});
    }

    HICAL_HANDLER(Post, "/api/users", createUser)
    Awaitable<HttpResponse> createUser(const HttpRequest& req)
    {
        auto dto = req.readJson<CreateUserDTO>();
        co_return HttpResponse::json(meta::toJson(dto));
    }

    HICAL_ROUTES(UserHandler, getUser, createUser)
};

int main()
{
    HttpServer server(8080);
    auto handler = std::make_shared<UserHandler>();
    meta::registerRoutes(server.router(), handler);
    server.start();
}
```

---

### CompileTimeJson

编译期 DTO 直序列化，绕开 `boost::json::object` 直接在 `FixedBuffer<512>` 栈缓冲上拼接 wire bytes，零堆分配。

**头文件：** `<hical/core/CompileTimeJson.h>`

**命名空间：** `hical::meta`

#### 函数

| 函数                                 | 参数                    | 返回值        | 说明                                                               |
| ------------------------------------ | ----------------------- | ------------- | ------------------------------------------------------------------ |
| `compileTimeToJson<T>(dto)`          | dto: DTO 结构体常量引用 | `std::string` | 编译期展开字段序列化为 JSON 字符串，完全绕开 `boost::json::object` |
| `compileTimeToJsonSnakeCase<T>(dto)` | dto: DTO 结构体常量引用 | `std::string` | 同上，但 key 转 snake_case                                         |

**便捷 API（`HttpResponse`）**：`HttpResponse::jsonFrom<T>(dto)` 一行完成序列化 + 设置 `Content-Type: application/json`。

**适用 DTO**：需要 `HICAL_JSON` 标注（`HICAL_IGNORE` 字段会跳过，`ALIAS` 字段会替换 key）。输出与 `toJson()` 语义等价，区别在于跳过 `boost::json` 中间层。

**注意**：适用于小到中等 DTO（<512B wire 零堆分配，超出会自动溢出到堆），大数据量或复杂嵌套结构编译时间会膨胀。

#### 示例

```cpp
#include <hical/core/CompileTimeJson.h>

struct UserDTO
{
    HICAL_JSON(UserDTO, name, age, email)
    std::string name;
    int age = 0;
    std::string email;
};

UserDTO user{"张三", 25, "zhangsan@example.com"};

// 编译期直序列化
std::string json = hical::meta::compileTimeToJson(user);
// 产出: {"name":"张三","age":25,"email":"zhangsan@example.com"}

// 响应便捷 API
return HttpResponse::jsonFrom(user);
```

---

### CompileTimeChain

编译期中间件调用链预构建。`CompileTimeChain<Mws...>` 模板接收中间件类型列表，在编译期展开成洋葱模型调用链，连续 Sync 条目合并到单个协程帧。语义与 `buildOptimizedChain()` 对齐。

**头文件：** `<hical/core/CompileTimeChain.h>`

**命名空间：** `hical`

#### 编译期标签类型

| 标签                         | 说明                                                                                  |
| ---------------------------- | ------------------------------------------------------------------------------------- |
| `CompileTimeAsyncMw<F>`      | 异步中间件标签：接受 `(HttpRequest&, MiddlewareNext) -> Awaitable<HttpResponse>` 函数 |
| `CompileTimeSyncMw<F>`       | 同步前置中间件标签：`SyncBeforeHandler`，零协程帧                                     |
| `CompileTimeSyncFullMw<B,A>` | 完整同步中间件标签：`SyncBeforeHandler` + `SyncAfterHandler`                          |

#### 函数

| 函数                                              | 参数                           | 返回值           | 说明                                     |
| ------------------------------------------------- | ------------------------------ | ---------------- | ---------------------------------------- |
| `buildCompileTimeChain<Entries...>(finalHandler)` | finalHandler: `MiddlewareNext` | `MiddlewareNext` | 编译期展开类型列表生成完整的中间件调用链 |

**与 Router 集成**：通过 `Router::compileTimeRoute<Entries...>()` 注册路由时自动注入预构建链，dispatch 时优先走编译期链，不存在才回退到运行时 `buildOptimizedChain()`。

#### 示例

```cpp
#include <hical/core/CompileTimeChain.h>

// 定义同步中间件
inline HttpResponse addCorsHeaders(const HttpRequest& req)
{
    HttpResponse resp;
    resp.setHeader("Access-Control-Allow-Origin", "*");
    return resp;
}

// 定义异步中间件
inline Awaitable<HttpResponse> authMiddleware(HttpRequest& req, MiddlewareNext next)
{
    if (req.header("Authorization") != "Bearer secret")
        co_return HttpResponse::badRequest("Unauthorized");
    co_return co_await next(req);
}

// 编译期路由注册（中间件类型列表编译期展开）
router.compileTimeRoute<
    CompileTimeSyncMw<addCorsHeaders>,
    CompileTimeAsyncMw<authMiddleware>
>(HttpMethod::hGet, "/api/data", handler);
```

---

### PerfectHashRouter

编译期完美哈希路由表。`MetaRoutes` 注册路由时自动构建 multiply-shift 完美哈希表（在编译期暴力搜索无冲突种子），然后注入 `Router`。运行时命中时走 djb2 + 乘法 + 位移 + 一次字符串比较，零除法零取模；miss 时透明回退到 `unordered_map`。

**头文件：** `<hical/core/PerfectHashRouter.h>`

**命名空间：** `hical`

#### 核心概念

- **编译期暴力搜索**：对给定路径集合，遍历 `seed` 候选值直到 `djb2(path) * seed >> (64-k)` 无冲突
- **用户透明**：由 `MetaRoutes::registerRoutes()` 自动调用 `setPerfectHashLookup()`，无需手动配置
- **回退安全**：动态注册的路由（非 `MetaRoutes`）直接走 `unordered_map`，完美哈希只覆盖编译期注册的静态路由

#### 类型

| 类型                       | 说明                                                                                      |
| -------------------------- | ----------------------------------------------------------------------------------------- |
| `RuntimePerfectHashLookup` | `std::function<optional<RouteHandler>(HttpMethod, string_view)>` 签名，运行时哈希查找回调 |

#### 示例

无需手动调用。使用 `HICAL_HANDLER` + `HICAL_ROUTES` + `registerRoutes()` 自动集成：

```cpp
struct MyHandler
{
    HICAL_HANDLER(Get, "/api/status", getStatus)
    HICAL_HANDLER(Get, "/api/users", getUsers)
    HICAL_ROUTES(MyHandler, getStatus, getUsers)

    HttpResponse getStatus(const HttpRequest&) { return HttpResponse::ok("ok"); }
    HttpResponse getUsers(const HttpRequest&) { return HttpResponse::json(...); }
};

// registerRoutes() 自动构建 PerfectHashRouter 并注入 Router
meta::registerRoutes(server.router(), std::make_shared<MyHandler>());
```

---

### Cookie

Cookie 解析（请求侧）与设置（响应侧）支持，符合 RFC 6265。

**头文件：** `<hical/core/Cookie.h>`（CookieOptions），`<hical/core/HttpRequest.h>`，`<hical/core/HttpResponse.h>`

#### CookieOptions 结构体

| 字段       | 类型          | 默认值  | 说明                                   |
| ---------- | ------------- | ------- | -------------------------------------- |
| `path`     | `std::string` | `"/"`   | Cookie 作用路径                        |
| `domain`   | `std::string` | `""`    | Cookie 作用域（空=当前域）             |
| `maxAge`   | `int`         | `-1`    | 有效期（秒），-1 表示会话 Cookie       |
| `httpOnly` | `bool`        | `true`  | 防 XSS：禁止 JS 访问                   |
| `secure`   | `bool`        | `true`  | 仅 HTTPS 传输（开发环境需显式关闭）    |
| `sameSite` | `std::string` | `"Lax"` | SameSite 策略（`Lax`/`Strict`/`None`） |

#### 示例

```cpp
// 读取 Cookie
auto token = req.cookie("token");
if (req.hasCookie("session_id")) { ... }

// 设置 Cookie
CookieOptions opts;
opts.maxAge   = 3600;
opts.httpOnly = true;

HttpResponse res = HttpResponse::ok("ok");
res.setCookie("token", "user_jwt_here", opts);
```

---

### Session

内存 Session 会话管理，通过中间件自动与 Cookie 联动。

**头文件：** `<hical/core/Session.h>`

#### SessionOptions 结构体

| 字段          | 类型          | 默认值            | 说明                        |
| ------------- | ------------- | ----------------- | --------------------------- |
| `cookieName`  | `std::string` | `"HICAL_SESSION"` | Session Cookie 名称         |
| `maxAge`      | `int`         | `3600`            | Session 有效期（秒）        |
| `httpOnly`    | `bool`        | `true`            | Cookie HttpOnly             |
| `secure`      | `bool`        | `true`            | Cookie Secure（仅 HTTPS）   |
| `sameSite`    | `std::string` | `"Lax"`           | Cookie SameSite 策略        |
| `path`        | `std::string` | `"/"`             | Cookie 作用路径             |
| `gcInterval`  | `int`         | `300`             | 懒 GC 触发间隔（秒）        |
| `maxSessions` | `size_t`      | `100000`          | 最大 Session 数量（防 DoS） |

#### SessionManager 类（线程安全）

| 方法                   | 参数                         | 返回值                  | 说明                               |
| ---------------------- | ---------------------------- | ----------------------- | ---------------------------------- |
| `SessionManager(opts)` | opts: SessionOptions（可选） | —                       | 构造（默认选项）                   |
| `find(id)`             | id: Session ID               | `shared_ptr<Session>`   | 查找，不存在返回 nullptr           |
| `create()`             | 无                           | `shared_ptr<Session>`   | 创建新 Session（128-bit 随机 ID）  |
| `destroy(id)`          | id: Session ID               | `void`                  | 销毁指定 Session                   |
| `regenerate(oldId)`    | oldId: 旧 Session ID         | `shared_ptr<Session>`   | 重新生成 ID（防 Session 固定攻击） |
| `gc(force)`            | force: 是否强制（默认 true） | `void`                  | 回收过期 Session                   |
| `count()`              | 无                           | `size_t`                | 当前 Session 总数                  |
| `options()`            | 无                           | `const SessionOptions&` | 获取配置                           |

常量：`static constexpr const char* hSessionKey = "hical.session"` — 请求属性 key。

#### Session 类（线程安全）

| 方法             | 参数                     | 返回值                     | 说明                       |
| ---------------- | ------------------------ | -------------------------- | -------------------------- |
| `id()`           | 无                       | `const std::string&`       | 获取 Session ID            |
| `set(key, v)`    | key: 键<br>v: 任意类型值 | `void`                     | 设置属性                   |
| `get<T>(key)`    | key: 键                  | `std::optional<T>`         | 获取属性（类型安全）       |
| `has(key)`       | key: 键                  | `bool`                     | 检查属性是否存在           |
| `remove(key)`    | key: 键                  | `void`                     | 删除指定属性               |
| `clear()`        | 无                       | `void`                     | 清空所有属性               |
| `migrateFrom(o)` | o: 另一个 Session 引用   | `void`                     | 原子迁移数据（地址序双锁） |
| `markDirty()`    | 无                       | `void`                     | 标记脏位                   |
| `isDirty()`      | 无                       | `bool`                     | 是否有未持久化变更         |
| `touch()`        | 无                       | `void`                     | 更新 lastAccess 时间       |
| `lastAccess()`   | 无                       | `steady_clock::time_point` | 最后访问时间               |

#### makeSessionMiddleware 函数

```cpp
MiddlewareHandler makeSessionMiddleware(std::shared_ptr<SessionManager> manager);
```

#### 示例

```cpp
#include <hical/core/Session.h>

auto sessionMgr = std::make_shared<hical::SessionManager>();
server.use(hical::makeSessionMiddleware(sessionMgr));

server.router().post("/login", [](const HttpRequest& req) -> HttpResponse {
    auto session = req.getAttribute<std::shared_ptr<hical::Session>>(
        hical::SessionManager::hSessionKey);
    (*session)->set("user", std::string("alice"));
    return HttpResponse::ok("ok");
});
```

---

### CORS 中间件

跨域资源共享（CORS）中间件，符合 W3C CORS 规范。

**头文件：** `<hical/core/Cors.h>`

#### CorsOptions 结构体

| 字段               | 类型                       | 默认值                                            | 说明                           |
| ------------------ | -------------------------- | ------------------------------------------------- | ------------------------------ |
| `allowedOrigins`   | `std::vector<std::string>` | `{"*"}`                                           | 允许的源列表（`"*"` 为通配符） |
| `allowedMethods`   | `std::vector<std::string>` | `{"GET","POST","PUT","DELETE","PATCH","OPTIONS"}` | 允许的 HTTP 方法               |
| `allowedHeaders`   | `std::vector<std::string>` | `{"Content-Type","Authorization"}`                | 允许的请求头                   |
| `exposeHeaders`    | `std::vector<std::string>` | `{}`                                              | 暴露给浏览器的响应头           |
| `allowCredentials` | `bool`                     | `false`                                           | 是否允许凭证                   |
| `maxAge`           | `int`                      | `86400`                                           | 预检缓存时间（秒）             |

#### makeCorsMiddleware 函数

```cpp
MiddlewareHandler makeCorsMiddleware(CorsOptions opts = {});
```

#### 示例

```cpp
#include <hical/core/Cors.h>

// 允许所有源
server.use(makeCorsMiddleware());

// 精确匹配
CorsOptions opts;
opts.allowedOrigins   = {"https://example.com"};
opts.allowCredentials = true;
server.use(makeCorsMiddleware(opts));
```

---

### StaticFiles

静态文件服务工厂函数，将 URL 前缀映射到本地目录。

**头文件：** `<hical/core/StaticFiles.h>`

#### serveStatic 函数

```cpp
std::function<Awaitable<HttpResponse>(const HttpRequest&)> serveStatic(
    const std::string& rootDir,
    const std::string& urlPrefix,
    std::uintmax_t maxFileSize = 64ULL * 1024 * 1024);
```

**功能特性：** 异步文件 I/O、TlPathCache（每线程 64 条目/60s TTL）、MIME 自动推断（27 种扩展名）、ETag/304、路径遍历防护（403）、大文件保护（413）、HTTP 206 Range 请求（单范围 `Range` / `If-Range` ETag 条件请求，200 响应自动添加 `Accept-Ranges: bytes`）。

#### 示例

```cpp
#include <hical/core/StaticFiles.h>

server.router().get("/static/{path}", hical::serveStatic("./public", "/static/"));
```

---

### Multipart

`multipart/form-data` 上传解析器（RFC 7578）。

**头文件：** `<hical/core/Multipart.h>`

#### MultipartPart 结构体

| 字段          | 类型          | 说明                         |
| ------------- | ------------- | ---------------------------- |
| `name`        | `std::string` | 字段名                       |
| `filename`    | `std::string` | 原始文件名（文件字段才有值） |
| `contentType` | `std::string` | Part 的 Content-Type         |
| `data`        | `std::string` | Part 数据内容（二进制安全）  |
| `isFile()`    | `bool`        | 是否为文件字段               |

#### MultipartParser 静态方法

| 方法                         | 参数                                   | 返回值                                      | 说明                                   |
| ---------------------------- | -------------------------------------- | ------------------------------------------- | -------------------------------------- |
| `parse(req)`                 | req: HTTP 请求                         | `std::optional<std::vector<MultipartPart>>` | 解析全部 Part（超 256 个返回 nullopt） |
| `getFile(parts, fieldName)`  | parts: 预解析结果<br>fieldName: 字段名 | `std::optional<MultipartPart>`              | 从预解析结果搜索文件 Part（推荐）      |
| `getField(parts, fieldName)` | parts: 预解析结果<br>fieldName: 字段名 | `std::optional<std::string>`                | 从预解析结果搜索文本字段（推荐）       |

#### 示例

```cpp
#include <hical/core/Multipart.h>

server.router().post("/upload", [](const HttpRequest& req) -> HttpResponse {
    auto parts = MultipartParser::parse(req);
    if (!parts) return HttpResponse::badRequest("无效数据");

    auto file = MultipartParser::getFile(*parts, "avatar");
    if (!file) return HttpResponse::badRequest("缺少 avatar");

    // file->filename / file->contentType / file->data
    return HttpResponse::ok("上传成功: " + file->filename);
});
```

---

### JWT Auth

JWT 认证中间件，基于 OpenSSL EVP 自实现 HMAC-SHA256（HS256）签发和验证，零第三方依赖。

**头文件：** `<hical/core/JwtAuth.h>`

#### JwtAuthOptions 结构体

| 字段          | 类型                       | 默认值 | 说明                                       |
| ------------- | -------------------------- | ------ | ------------------------------------------ |
| `secret`      | `std::string`              | `""`   | HMAC-SHA256 共享密钥                       |
| `issuer`      | `std::string`              | `""`   | Token 签发者（iss claim），为空不写入      |
| `audience`    | `std::string`              | `""`   | Token 受众（aud claim），为空不写入        |
| `tokenExpiry` | `std::chrono::seconds`     | `24h`  | Token 有效时长（仅 payload 无 exp 时生效） |
| `skipPaths`   | `std::vector<std::string>` | `{}`   | 白名单路径，跳过认证直接放行               |

#### 自由函数

| 函数                       | 参数                                                       | 返回值                | 说明                                                                        |
| -------------------------- | ---------------------------------------------------------- | --------------------- | --------------------------------------------------------------------------- |
| `jwtSign(payload, opts)`   | payload: `boost::json::object&`<br>opts: `JwtAuthOptions&` | `std::string`         | 签发 JWT Token（自动补 iat/exp/iss/aud）                                    |
| `jwtSign(payload, secret)` | payload: `boost::json::object&`<br>secret: `string_view`   | `std::string`         | 便捷重载，仅需 secret，exp 默认 24h                                         |
| `jwtVerify(token, secret)` | token: `string_view`<br>secret: `string_view`              | `boost::json::object` | 验证 Token，返回 payload（签名不匹配/过期/格式错误抛 `std::runtime_error`） |

#### 中间件工厂

```cpp
SyncBeforeHandler makeJwtAuthMiddleware(JwtAuthOptions opts);
```

返回 `SyncBeforeHandler`（零协程帧开销），行为：
1. 白名单路径（`skipPaths`）直接放行
2. 提取 `Authorization: Bearer <token>` 头（scheme 大小写不敏感，符合 RFC 7235）
3. 验证通过 → `req.setAttribute("jwt.payload", payload)` + 放行
4. 验证失败 → 返回 401

#### 示例

```cpp
#include <hical/core/JwtAuth.h>
#include <hical/core/HttpServer.h>

using namespace hical;

int main()
{
    HttpServer server(8080);

    // 1. 注册 JWT 中间件
    JwtAuthOptions jwtOpts;
    jwtOpts.secret = "my-secret-key";
    jwtOpts.issuer = "hical-api";
    jwtOpts.tokenExpiry = std::chrono::hours(4);
    jwtOpts.skipPaths = {"/public/health", "/api/login"};
    server.use(makeJwtAuthMiddleware(jwtOpts));

    // 2. 登录接口：签发 Token
    server.router().post("/api/login",
        [&jwtOpts](const HttpRequest& req) -> HttpResponse {
            auto body = req.jsonBody();
            boost::json::object payload;
            payload["sub"] = body.as_object()["username"];
            payload["role"] = "user";

            auto token = jwtSign(payload, jwtOpts);
            return HttpResponse::json({{"token", token}});
        });

    // 3. 受保护接口：从请求属性读取 payload
    server.router().get("/api/me",
        [](const HttpRequest& req) -> HttpResponse {
            auto jwt = req.getAttribute<boost::json::object>("jwt.payload");
            if (!jwt) return HttpResponse::badRequest();

            return HttpResponse::json({
                {"user", (*jwt)["sub"].as_string()},
                {"role", (*jwt)["role"].as_string()},
            });
        });

    server.start();
}
```

---

### ConfigLoader

JSON 配置加载器，支持层级 key 访问（点分隔）、环境变量覆盖（`HICAL_` 前缀 + 大写 + 下划线）和环境变量缓存。

**头文件：** `<hical/core/ConfigLoader.h>`

#### 构造函数

```cpp
ConfigLoader loader;
```

#### 方法

| 方法                      | 参数                         | 返回值                  | 说明                              |
| ------------------------- | ---------------------------- | ----------------------- | --------------------------------- |
| `loadFile(path)`          | path: `const std::string&`   | `bool`                  | 从文件加载 JSON 配置              |
| `loadString(json)`        | json: `std::string_view`     | `bool`                  | 从字符串加载 JSON 配置            |
| `get<T>(key, defaultVal)` | key + defaultVal: `const T&` | `T`                     | 获取配置值（优先 env，次 JSON）   |
| `setEnvPrefix(prefix)`    | prefix: `const std::string&` | —                       | 设置环境变量前缀，默认 `"HICAL_"` |
| `resolveEnv(key)`         | key: `const std::string&`    | `std::optional<string>` | 解析环境变量（带缓存，线程安全）  |

#### 支持的类型

`get<T>()` 模板支持以下类型：
- `int64_t` — 整数
- `std::string` — 字符串
- `bool` — 布尔值
- `double` — 浮点数
- `std::vector<std::string>` — 字符串数组

环境变量覆盖仅对标量类型（`int64_t`/`std::string`/`bool`/`double`）生效。

#### 环境变量转换规则

- 前缀：默认 `HICAL_`（可通过 `setEnvPrefix()` 修改）
- key 中的 `.` 转为 `_`，字母转大写
- 例：`"db.host"` → `HICAL_DB_HOST`

#### 示例

```cpp
#include <hical/core/ConfigLoader.h>

ConfigLoader loader;
loader.loadFile("config.json");

auto host = loader.get<std::string>("db.host", "127.0.0.1");
auto port = loader.get<int64_t>("db.port", 3306);
auto debug = loader.get<bool>("debug", false);

// 数组类型
auto allowlist = loader.get<std::vector<std::string>>("security.allowlist");

// 环境变量覆盖（优先级高于 JSON 文件）
// export HICAL_DB_HOST=10.0.0.1
// → loader.get<std::string>("db.host") 返回 "10.0.0.1"
```

---

### WebSocketSession

WebSocket 会话封装（RFC 6455），支持文本/二进制消息、心跳保活、子协议协商和 per-connection 上下文。

**头文件：** `<hical/core/WebSocket.h>`（枚举定义在 `<hical/core/WsFrame.h>`）

#### WsOpcode 枚举（`enum class : uint8_t`）

| 枚举值          | 值    | 说明     |
| --------------- | ----- | -------- |
| `hContinuation` | `0x0` | 延续帧   |
| `hText`         | `0x1` | 文本帧   |
| `hBinary`       | `0x2` | 二进制帧 |
| `hClose`        | `0x8` | 关闭帧   |
| `hPing`         | `0x9` | Ping 帧  |
| `hPong`         | `0xA` | Pong 帧  |

#### WsCloseCode 枚举（`enum class : uint16_t`）

| 枚举值                | 值     | 说明             |
| --------------------- | ------ | ---------------- |
| `hNormal`             | `1000` | 正常关闭         |
| `hGoingAway`          | `1001` | 端点关闭         |
| `hProtocolError`      | `1002` | 协议错误         |
| `hUnsupportedData`    | `1003` | 不支持的数据类型 |
| `hNoStatusReceived`   | `1005` | 无状态码（保留） |
| `hAbnormalClosure`    | `1006` | 异常关闭（保留） |
| `hInvalidPayload`     | `1007` | 无效载荷数据     |
| `hPolicyViolation`    | `1008` | 策略违规         |
| `hMessageTooBig`      | `1009` | 消息过大         |
| `hMandatoryExtension` | `1010` | 必需扩展未协商   |
| `hInternalError`      | `1011` | 服务端内部错误   |

#### 公共方法

| 方法                       | 参数                                    | 返回值                             | 说明                                |
| -------------------------- | --------------------------------------- | ---------------------------------- | ----------------------------------- |
| `send(msg)`                | msg: 文本消息                           | `Awaitable<void>`                  | 发送文本帧                          |
| `sendBinary(data)`         | data: `string_view`                     | `Awaitable<void>`                  | 发送二进制帧                        |
| `receive()`                | 无                                      | `Awaitable<optional<std::string>>` | 接收文本消息（关闭返回 nullopt）    |
| `receiveMessage()`         | 无                                      | `Awaitable<optional<WsMessage>>`   | 接收 typed 消息（区分 Text/Binary） |
| `sendPing(payload)`        | payload: Ping 载荷（≤125B）             | `Awaitable<void>`                  | 发送 Ping 帧                        |
| `closeAsync()`             | 无                                      | `Awaitable<void>`                  | 优雅关闭（Normal Closure）          |
| `closeAsync(code, reason)` | code: `WsCloseCode`<br>reason: 关闭原因 | `Awaitable<void>`                  | 优雅关闭（自定义关闭码）            |

handler（`onMessage` / `onTypedMessage`）跑在合批窗口里，所以 `co_await send()` 的语义是「已入队」而不是「已经写到线上」——对端不收数据时背压会滞后一批才传回；要确保落地就自己 `co_await flushBatch()`。`closeAsync()` 的关闭帧排在批末发，保证客户端先收完批内数据再收关闭。
| `close()`                  | 无                                      | `void`                             | 同步关闭（不发 close 帧）           |
| `isOpen()`                 | 无                                      | `bool`                             | 连接是否打开                        |
| `socket()`                 | 无                                      | `tcp::socket&`                     | 获取底层 socket 引用                |
| `compressionConfig()`      | 无                                      | `const WsCompressionConfig&`       | 获取压缩配置                        |
| `subprotocol()`            | 无                                      | `std::string_view`                 | 协商后的子协议                      |
| `setContext(ptr)`          | ptr: `shared_ptr<void>`                 | `void`                             | 设置 per-connection 上下文          |
| `getContext<T>()`          | 无                                      | `shared_ptr<T>`                    | 获取类型化上下文                    |
| `hasContext()`             | 无                                      | `bool`                             | 是否已设置上下文                    |
| `clearContext()`           | 无                                      | `void`                             | 清除上下文                          |
| `lastPongTime()`           | 无                                      | `steady_clock::time_point`         | 最后收到 Pong 的时间                |

#### WsMessage 结构体

```cpp
struct WsMessage
{
    WsOpcode type = WsOpcode::hText;  // hText 或 hBinary
    std::string data;
};
```

#### 回调类型

```cpp
using WsMessageCallback      = std::function<Awaitable<void>(const std::string&, WebSocketSession&)>;
using WsTypedMessageCallback = std::function<Awaitable<void>(const WsMessage&, WebSocketSession&)>;
using WsConnectCallback      = std::function<Awaitable<void>(WebSocketSession&)>;
using WsDisconnectCallback   = std::function<Awaitable<void>(WebSocketSession&)>;
```

#### 示例

```cpp
#include <hical/core/WebSocket.h>

// 带心跳 + 压缩 + 子协议
WsOptions wsOpts;
wsOpts.pingInterval = std::chrono::seconds(30);
wsOpts.enableCompression = true;
wsOpts.subprotocols = {"chat.v1"};

server.router().ws("/ws/chat", wsOpts,
    [](const std::string& msg, WebSocketSession& ws) -> Awaitable<void> {
        co_await ws.send("Echo: " + msg);
    },
    [](WebSocketSession& ws) -> Awaitable<void> {
        co_await ws.send("Welcome! Protocol: " + ws.subprotocol());
    }
);
```

---

### WsHub

WebSocket 连接管理器 / 广播中心，线程安全。

**头文件：** `<hical/core/WsHub.h>`

#### 公共方法

| 方法                                   | 参数                                    | 返回值           | 说明                  |
| -------------------------------------- | --------------------------------------- | ---------------- | --------------------- |
| `add(session)`                         | session: `shared_ptr<WebSocketSession>` | `WsConnectionId` | 注册连接，返回唯一 ID |
| `remove(id)`                           | id: 连接 ID                             | `void`           | 移除连接              |
| `join(id, room)`                       | id: 连接 ID<br>room: 房间名             | `void`           | 加入房间              |
| `leave(id, room)`                      | id: 连接 ID<br>room: 房间名             | `void`           | 离开房间              |
| `broadcast(room, message, exclude)`    | room/message/exclude                    | `void`           | 文本广播到房间        |
| `broadcastBinary(room, data, exclude)` | room/data/exclude                       | `void`           | 二进制广播到房间      |
| `broadcastAll(message, exclude)`       | message/exclude                         | `void`           | 广播到所有连接        |
| `sendTo(id, message)`                  | id/message                              | `void`           | 单播到指定连接        |
| `roomSize(room)`                       | room: 房间名                            | `size_t`         | 房间内连接数          |
| `connectionCount()`                    | 无                                      | `size_t`         | 总连接数              |

> Hub 存储 `weak_ptr`，不延长连接生命周期。**必须在 `onDisconnect` 回调中调用 `remove(id)`**。

---

### WsOptions

WebSocket 路由选项，配置安全策略、压缩、心跳和子协议。

**头文件：** `<hical/core/Router.h>`

| 字段                      | 类型                    | 默认值 | 说明                       |
| ------------------------- | ----------------------- | ------ | -------------------------- |
| `allowedOrigins`          | `unordered_set<string>` | 空     | Origin 白名单（空=不校验） |
| `enableCompression`       | `bool`                  | false  | 启用 permessage-deflate    |
| `serverMaxWindowBits`     | `int`                   | 15     | 服务端 zlib 窗口位数       |
| `clientMaxWindowBits`     | `int`                   | 15     | 客户端 zlib 窗口位数       |
| `serverNoContextTakeover` | `bool`                  | false  | 每消息独立压缩             |
| `pingInterval`            | `std::chrono::seconds`  | 0      | 心跳间隔（0=禁用）         |
| `maxMissedPongs`          | `uint32_t`              | 3      | 最大连续未收到 Pong 次数   |
| `subprotocols`            | `vector<string>`        | 空     | 支持的子协议列表           |

---

## 基础设施 API

### Coroutine

协程工具，提供协程类型别名和便捷函数。

**头文件：** `<hical/core/Coroutine.h>`

#### 类型别名

```cpp
template <typename T = void>
using Awaitable = boost::asio::awaitable<T>;
```

#### 函数

| 函数                                 | 参数                                 | 返回值            | 说明                   |
| ------------------------------------ | ------------------------------------ | ----------------- | ---------------------- |
| `sleep(seconds)`                     | seconds: 等待秒数                    | `Awaitable<void>` | 协程内等待             |
| `sleep(duration)`                    | duration: chrono 时长                | `Awaitable<void>` | 协程内等待             |
| `coSpawn(ioCtx, coroutine)`          | ioCtx: io_context<br>coroutine: 协程 | `void`            | 启动协程               |
| `coSpawn(ioCtx, coroutine, handler)` | ioCtx/coroutine/handler              | `void`            | 启动协程并设置完成回调 |

#### 示例

```cpp
#include <hical/core/Coroutine.h>

Awaitable<void> asyncTask()
{
    co_await hical::sleep(1.0);
    co_await hical::sleep(std::chrono::milliseconds(500));
}
```

---

### TimerService

每条 io_context 一个的集中式定时器。以前每次 `hical::sleep()` 都就地造一个 `boost::asio::steady_timer`，3 万个协程同时睡 10ms 就是 3 万个 timer，每个都得走一遍注册和销毁的簿记。`TimerService` 拿一个 `steady_timer` 配一个按 deadline 的小顶堆，兜住该线程所有挂着的定时器：堆顶变了才重新 `expires_at`，连着挂 N 个只有刷新最小值的那几次真动 timer，所以挂多少个定时器都只占一个等待操作。

`HttpServer` 给每条 loop 各建一个（base loop 和每个 worker loop 都算），在目标线程上 `bindToCurrentThread()` 绑进 thread_local，`hical::sleep()` 通过 `currentThreadTimerService()` 自动取到它。没绑服务的地方（客户端、单测里自己 new 的 io_context）照旧退回各自的 `steady_timer`，行为不变。

**头文件：** `<hical/core/TimerService.h>`

#### 类型

```cpp
using Clock    = std::chrono::steady_clock;
using TimerId  = std::uint64_t;
using Callback = std::function<void()>;

inline static constexpr TimerId kInvalidId = 0;   // 服务停了之后 schedule 返回它
```

#### 方法

| 方法                             | 参数                        | 返回值    | 说明                                                                            |
| -------------------------------- | --------------------------- | --------- | ------------------------------------------------------------------------------- |
| `TimerService(executor)`         | executor: `any_io_executor` | —         | 构造。**不会**自动绑线程，绑定走 `bindToCurrentThread()`                        |
| `schedule(deadline, callback)`   | deadline: 绝对时间点        | `TimerId` | 挂定时器，服务已停止返回 `kInvalidId`                                           |
| `scheduleAfter(delay, callback)` | delay: 相对延迟（负数当 0） | `TimerId` | 相对现在挂一个，`sleep` 这类用法更顺手                                          |
| `cancel(id)`                     | id: 定时器 id               | `bool`    | 取消，幂等；返回 false 有三种情况：之前取消过、这个 id 根本没派出去过、服务已停 |
| `shutdown()`                     | 无                          | `void`    | 扔掉所有没触发的回调，可重复调（析构里自动调）                                  |
| `pendingCount()`                 | 无                          | `size_t`  | 还没触发、也没被取消的数量（每次现数堆，O(堆大小)）                             |
| `bindToCurrentThread()`          | 无                          | `void`    | 绑到当前线程的 thread_local，须在目标 io_context 线程上调                       |
| `unbindFromCurrentThread()`      | 无                          | `void`    | 从当前线程解绑（只解自己绑的那个）                                              |

另有自由函数 `TimerService* currentThreadTimerService()`，拿当前线程绑的服务，没绑就是 `nullptr`。

#### 线程模型与坑

- **单线程无锁**。`schedule` / `cancel` 和回调执行都必须在同一条线程（跑那个 io_context 的线程）上。跨线程建的时候（比如 `HttpServer` 在主线程给每个 worker loop 建一个），构造完要先 post 到目标线程再 `bindToCurrentThread()`，不然主线程上的 `sleep` 会拿到别的 loop 的服务，协程就被 resume 到错的线程去了。
- **回调里引用的外部对象由调用方保证生命周期**，服务只存 `std::function`。
- **`shutdown()` 会丢掉没触发的回调，一个都不执行**。扔掉的回调没人去唤醒挂在上面的等待方——拿 `sleep()` 来说，协程会一直挂在那儿不返回、帧也不释放。所以别在还有在途 `co_await sleep()` 的时候关服务。`HttpServer::stop()` 就是绕开这条不调它：睡着的协程得靠定时器自然醒来才能把 `run()` 收尾，提前关掉整条循环就卡住了。服务必须先于 io_context 销毁，跟 `IdleScanner` 一个规矩。
- **`cancel` 只是打个标记**，节点赖在堆里等它到期再清，回调保证不会再执行。取消一个已经触发过的 id 也会返回 true，但除了留个没人清的幽灵标记什么都不做（标记攒到比堆还大 256 个会按堆重建一次）。
- deadline 相同的按 id 排，先挂的先执行。
- 一点如实说明：新 `sleep()` **没接 per-op cancellation**，对挂着的 `co_await sleep()` 做取消，请求会被丢掉、人还是得睡满才醒。

#### 示例

```cpp
#include <hical/core/TimerService.h>
#include <boost/asio/io_context.hpp>

boost::asio::io_context io;

// 在跑目标 io_context 的那条线程上建服务并绑定
hical::TimerService timers(io.get_executor());
timers.bindToCurrentThread();   // 必须在 io 线程上调，别在主线程替别的 loop 绑

// 相对时间挂一个，1 秒后跑回调
auto id = timers.scheduleAfter(std::chrono::seconds(1), [] {
    HICAL_LOG_INFO("timers: 1 秒到了");
});

// 提前取消（幂等；已经触发过的再取消返回 true 但什么都不做）
timers.cancel(id);

// 绑好服务之后，协程里普通的 sleep 就自动走这套集中定时器了
// co_await hical::sleep(std::chrono::milliseconds(100));

io.run();
```

---

### MemoryPool

全局 pmr 内存池管理器，提供三层内存分配策略。

**头文件：** `<hical/core/MemoryPool.h>`

#### PoolConfig 结构体

| 字段                           | 类型     | 默认值 | 说明                   |
| ------------------------------ | -------- | ------ | ---------------------- |
| `globalMaxBlocksPerChunk`      | `size_t` | 128    | 全局同步池每块最大块数 |
| `globalLargestPoolBlock`       | `size_t` | 1MB    | 全局同步池最大块大小   |
| `threadLocalMaxBlocksPerChunk` | `size_t` | 64     | 线程本地池每块最大块数 |
| `threadLocalLargestPoolBlock`  | `size_t` | 512KB  | 线程本地池最大块大小   |
| `requestPoolInitialSize`       | `size_t` | 4096   | 请求级池初始大小       |

#### MemoryPool 类

| 方法                             | 参数                | 返回值                                       | 说明                   |
| -------------------------------- | ------------------- | -------------------------------------------- | ---------------------- |
| `instance()`                     | 无                  | `MemoryPool&`                                | 获取全局单例           |
| `configure(config)`              | config: 池配置      | `void`                                       | 配置（须在首次使用前） |
| `globalAllocator()`              | 无                  | `pmr::polymorphic_allocator<byte>`           | 全局同步池分配器       |
| `threadLocalAllocator()`         | 无                  | `pmr::polymorphic_allocator<byte>`           | 线程本地池分配器       |
| `createRequestPool(initialSize)` | initialSize（可选） | `unique_ptr<pmr::monotonic_buffer_resource>` | 创建请求级单调池       |
| `getStats()`                     | 无                  | `Stats`                                      | 获取统计信息           |

#### 示例

```cpp
#include <hical/core/MemoryPool.h>

// 使用线程本地池
auto alloc = MemoryPool::instance().threadLocalAllocator();
std::pmr::vector<int> vec(alloc);

// 请求级单调池
auto pool = MemoryPool::instance().createRequestPool();
// pool 析构时整体释放
```

#### mimalloc 可选 upstream

通过 CMake 选项 `HICAL_WITH_MIMALLOC=ON` 启用，使用 mimalloc 替代默认 `new_delete_resource` 作为 PMR 最底层分配器（`MimallocResource`），在高并发场景下减少分配器锁竞争。

> **注意：** `createRequestPool()` 的 upstream 为 `threadLocalPool`，扩容路径零锁竞争。

---

### SslContext

SSL/TLS 上下文配置封装。

**头文件：** `<hical/core/SslContext.h>`

#### 公共方法

| 方法                        | 参数                   | 返回值          | 说明                     |
| --------------------------- | ---------------------- | --------------- | ------------------------ |
| `loadCertificate(certFile)` | certFile: 证书文件路径 | `void`          | 加载服务端证书（PEM）    |
| `loadPrivateKey(keyFile)`   | keyFile: 私钥文件路径  | `void`          | 加载服务端私钥（PEM）    |
| `loadCaCertificate(caFile)` | caFile: CA 证书路径    | `void`          | 加载 CA 证书             |
| `setVerifyPeer(verify)`     | verify: 是否验证对端   | `void`          | 设置对端验证             |
| `setMinProtocolVersion(v)`  | v: OpenSSL 版本常量    | `bool`          | 设置 TLS 最低协议版本    |
| `native()`                  | 无                     | `ssl::context&` | 获取底层 Asio SSL 上下文 |

`setMinProtocolVersion(int version)` 把底层 `SSL_CTX` 的最低协议版本钉死，用于只接受 TLS 1.3 之类的场景：

- 参数用 OpenSSL 的版本常量（`TLS1_VERSION` / `TLS1_2_VERSION` / `TLS1_3_VERSION` 等），只接受 `TLS1_VERSION`～`TLS1_3_VERSION` 这一段。0（OpenSSL 用来清空设置）、负数和超出范围的值一律拒绝。
- 返回 `bool`，**不抛异常**：版本非法、OpenSSL 拒绝（例如已设的上限比它更低）或者配置已冻结时返回 `false`。
- 不调用时完全不动 `SSL_CTX`，沿用 `boost::asio::ssl::context` 构造时的默认下限。
- 开了 HTTP/2 的构建里，必须在 `freezeServerHttpProtocolConfig()` 之前调用，冻结后再调返回 `false`。没开 H2 的构建里没有冻结这一说，任何时候都能调。
- 和 H2 的关系：H2 冻结时会把下限抬到 TLS 1.2，只会往上抬、不会压低。所以设了 1.3 的保持不变，设了 1.0 的会被抬到 1.2（这是原有的 H2 行为）。

---

### Error

错误处理模块，将 Boost.Asio 错误码统一映射为框架内部错误码。

**头文件：** `<hical/core/Error.h>`

#### ErrorCode 枚举（21 种）

`hNoError` / `hEof` / `hConnectionReset` / `hConnectionRefused` / `hTimedOut` / `hAddressInUse` / `hNetworkUnreachable` / `hOperationAborted` / `hBrokenPipe` / `hTooManyOpenFiles` / `hSslHandshakeError` / `hSslInvalidCertificate` / `hUnknown` 等。

#### NetworkError 结构体

| 字段      | 类型          | 说明     |
| --------- | ------------- | -------- |
| `code`    | `ErrorCode`   | 错误码   |
| `message` | `std::string` | 错误描述 |

| 方法              | 返回值 | 说明           |
| ----------------- | ------ | -------------- |
| `operator bool()` | `bool` | 是否有错误     |
| `ok()`            | `bool` | 是否无错误     |
| `isEof()`         | `bool` | 是否为 EOF     |
| `isCancelled()`   | `bool` | 是否为操作取消 |

#### 转换函数

| 函数                 | 参数             | 返回值         | 说明             |
| -------------------- | ---------------- | -------------- | ---------------- |
| `fromBoostError(ec)` | ec: Boost 错误码 | `ErrorCode`    | 转换为框架错误码 |
| `toNetworkError(ec)` | ec: Boost 错误码 | `NetworkError` | 转换为错误结构体 |

---

### InetAddress

IP 地址 + 端口封装（支持 IPv4/IPv6）。

**头文件：** `<hical/core/InetAddress.h>`

#### 公共方法

| 方法                     | 参数                                  | 返回值                   | 说明                  |
| ------------------------ | ------------------------------------- | ------------------------ | --------------------- |
| `InetAddress()`          | 无                                    | —                        | 默认构造（0.0.0.0:0） |
| `InetAddress(ip, port)`  | ip: IP 字符串<br>port: 端口号         | —                        | 指定 IP + 端口        |
| `InetAddress(addr)`      | addr: `sockaddr_in` 或 `sockaddr_in6` | —                        | 从原生地址构造        |
| `toIp()`                 | 无                                    | `std::string`            | IP 字符串             |
| `toIpPort()`             | 无                                    | `std::string`            | IP:Port 字符串        |
| `port()`                 | 无                                    | `uint16_t`               | 端口号                |
| `isIpV6()`               | 无                                    | `bool`                   | 是否 IPv6             |
| `getSockAddr()`          | 无                                    | `const struct sockaddr*` | 原生地址指针          |
| `setSockAddrInet4(addr)` | addr: `sockaddr_in`                   | `void`                   | 设置 IPv4 地址        |
| `setSockAddrInet6(addr)` | addr: `sockaddr_in6`                  | `void`                   | 设置 IPv6 地址        |

---

## 底层抽象

### PmrBuffer

基于 pmr 的统一缓冲区，预留一段前导区域（`hPrependSize` 字节，给 `makeSpace` 前移数据兜底）并支持自动扩容。

**头文件：** `<hical/core/PmrBuffer.h>`

**关键方法：** `peek()` / `readableBytes()` / `writableBytes()` / `retrieve(len)` / `append(data, len)` / `findCRLF()` / `swap(rhs)`。

---

### EventLoop

事件循环抽象接口。

**头文件：** `<hical/core/EventLoop.h>`

**关键方法：** `run()` / `stop()` / `dispatch(cb)` / `post(cb)` / `runAfter(delay, cb)` / `runEvery(interval, cb)` / `cancelTimer(id)` / `isInLoopThread()`。

---

### TcpConnection

TCP 连接抽象接口（基类）。被 `AsioConnection`/`GenericConnection<SocketType>` 实现。

**头文件：** `<hical/core/TcpConnection.h>`

#### 类型别名

```cpp
using Ptr                   = std::shared_ptr<TcpConnection>;
using MessageCallback       = std::function<void(const Ptr&, PmrBuffer*, /*time*/)>;
using ConnectionCallback    = std::function<void(const Ptr&)>;
using CloseCallback         = std::function<void(const Ptr&)>;
using WriteCompleteCallback = std::function<void(const Ptr&)>;
using HighWaterMarkCallback = std::function<void(const Ptr&, size_t)>;
```

#### 关键方法

| 方法                                                                             | 说明                                                                    |
| -------------------------------------------------------------------------------- | ----------------------------------------------------------------------- |
| `send(...)` 多种重载                                                             | 发送 `const char*` / `std::string` / `PmrBuffer` / `shared_ptr<string>` |
| `sendFile(path, offset=0, length=-1)`                                            | 异步发送文件                                                            |
| `shutdown()` / `close()`                                                         | 关闭连接                                                                |
| `setTcpNoDelay(bool)`                                                            | 启用/禁用 Nagle 算法                                                    |
| `startRead()` / `stopRead()`                                                     | 启停读循环                                                              |
| `connectEstablished()` / `connectDestroyed()`                                    | 框架内部生命周期回调                                                    |
| `connected()` / `disconnected()`                                                 | 状态查询                                                                |
| `localAddr()` / `peerAddr()`                                                     | 获取本端/对端 `InetAddress`                                             |
| `getLoop()`                                                                      | 获取所属 `EventLoop*`                                                   |
| `bytesSent()` / `bytesReceived()`                                                | 字节数统计                                                              |
| `lastActiveTime()`                                                               | 最后活跃时间（用于空闲检测）                                            |
| `onMessage` / `onConnection` / `onClose` / `onWriteComplete` / `onHighWaterMark` | 回调注册                                                                |
| `setContext(ptr)` / `getContext<T>()` / `hasContext()` / `clearContext()`        | per-connection 上下文                                                   |

---

### Timer

定时器抽象接口。

**头文件：** `<hical/core/Timer.h>`

| 方法            | 返回值       | 说明           |
| --------------- | ------------ | -------------- |
| `cancel()`      | `void`       | 取消定时器     |
| `isActive()`    | `bool`       | 是否活跃       |
| `getLoop()`     | `EventLoop*` | 所属事件循环   |
| `isRepeating()` | `bool`       | 是否周期触发   |
| `interval()`    | `double`     | 触发间隔（秒） |

---

### WriteNode

多态写缓冲节点，支持内存/文件混合发送队列。

**头文件：** `<hical/core/WriteNode.h>`

| 类                   | 关键方法                                                                        | 说明                       |
| -------------------- | ------------------------------------------------------------------------------- | -------------------------- |
| `WriteNode`（基类）  | `size() const` / `isFile() const` / `asBuffer() const`                          | 写节点抽象                 |
| `MemoryWriteNode`    | `MemoryWriteNode(shared_ptr<string>)` / `(string&&)`<br>`buffer()` / `data()`   | 内存节点                   |
| `PmrBufferWriteNode` | `PmrBufferWriteNode(PmrBuffer&&)` / `buffer()`                                  | PMR 缓冲节点               |
| `FileWriteNode`      | `FileWriteNode(path, offset=0, length=-1)` / `path()` / `offset()` / `length()` | 文件节点（zero-copy 候选） |

---

### WebSocket 协议层

`WsFrame.h` / `WsHandshake.h` / `WsDeflate.h` —— `WebSocketSession` 的底层实现，普通用户无需直接调用。

#### WsFrame.h

| 类型 / 函数                                                                                     | 说明                                                                                  |
| ----------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------- |
| `WsOpcode` 枚举                                                                                 | 见 [WebSocketSession](#websocketsession)                                              |
| `WsCloseCode` 枚举                                                                              | 见 [WebSocketSession](#websocketsession)                                              |
| `struct WsFrameHeader { fin, rsv1/2/3, masked, opcode, payloadLength, maskKey[4], headerSize }` | 帧头部解析结果                                                                        |
| `optional<WsFrameHeader> parseWsFrameHeader(const uint8_t*, size_t)`                            | 解析帧头                                                                              |
| `void unmaskPayload(uint8_t*, size_t, const uint8_t[4])`                                        | 解掩码                                                                                |
| `string buildWsFrame(opcode, payload, fin=true, rsv1=false)`                                    | 构造服务端帧（无掩码）。sendFrame() 已改用 frameBuf_ 内联构造，此函数留给其他调用点用 |
| `string buildMaskedWsFrame(opcode, payload, mask[4], fin, rsv1)`                                | 构造客户端帧（带掩码）                                                                |
| `string buildClosePayload(WsCloseCode, reason={})`                                              | 构造 close 帧载荷                                                                     |

#### WsHandshake.h

| 类型 / 函数                                                                                                                            | 说明                        |
| -------------------------------------------------------------------------------------------------------------------------------------- | --------------------------- |
| `struct WsDeflateNegotiation { accepted, serverMaxWindowBits, clientMaxWindowBits, serverNoContextTakeover, clientNoContextTakeover }` | 协商结果                    |
| `string computeWsAcceptKey(string_view clientKey)`                                                                                     | 计算 `Sec-WebSocket-Accept` |
| `string_view validateWsUpgrade(const NativeRequest&)`                                                                                  | 校验升级请求合法性          |
| `WsDeflateNegotiation negotiateDeflate(extHeader, WsCompressionConfig)`                                                                | 协商 permessage-deflate     |
| `string negotiateSubprotocol(clientOffer, serverSupported)`                                                                            | 协商子协议                  |
| `void buildWsAcceptResponse(FixedBuffer<512>&, acceptKey, deflateNeg=nullptr, subprotocol={})`                                         | 写握手响应到栈缓冲          |
| `string base64Encode(const uint8_t*, size_t)`                                                                                          | Base64 工具                 |

#### WsDeflate.h

`WsDeflateContext` —— permessage-deflate 压缩上下文（pimpl 封装 zlib，含 zip bomb 防护）：

```cpp
struct Config {
    int  serverMaxWindowBits     = 15;
    int  clientMaxWindowBits     = 15;
    bool serverNoContextTakeover = false;
    bool clientNoContextTakeover = false;
    int  compLevel               = 6;
    int  memLevel                = 4;
};
explicit WsDeflateContext(const Config&);
std::string compress(string_view input);
std::string decompress(string_view input, size_t maxOutputSize = 0);  // 0 = 不限制
```

---

### Concepts

C++20 Concept 约束，定义网络后端必须满足的接口。

**头文件：** `<hical/core/Concepts.h>`

| Concept                | 说明             |
| ---------------------- | ---------------- |
| `EventLoopLike<T>`     | 事件循环接口约束 |
| `TcpConnectionLike<T>` | TCP 连接接口约束 |
| `TimerLike<T>`         | 定时器接口约束   |
| `NetworkBackend<T>`    | 网络后端统一约束 |

默认后端：`AsioBackend`（`AsioEventLoop` + `TcpConnection` + `AsioTimer`）。其中 `ConnectionType` 指的是 `core/TcpConnection.h` 里的抽象接口 `TcpConnection`；Asio 层的落地实现是 `GenericConnection<tcp::socket>`，别名 `PlainConnection`。

---

### Asio 适配层

Boost.Asio 具体实现层。

**头文件：** `<hical/asio/>`

| 文件                  | 说明                                         |
| --------------------- | -------------------------------------------- |
| `AsioEventLoop.h`     | EventLoop 的 Asio 实现                       |
| `AsioTimer.h`         | 定时器的 Asio 实现                           |
| `GenericConnection.h` | 模板化连接（TCP/SSL），sendFile 异步文件发送 |
| `SslConnection.h`     | SSL 连接类型别名                             |
| `TcpServer.h`         | TCP 服务器，空闲超时 + IdleFd fd 耗尽防护    |
| `EventLoopPool.h`     | 事件循环线程池                               |

通常用户不需要直接使用适配层，`HttpServer` 已封装了全部网络操作。

---

## 日志系统 API

> 命名空间为 `hical`，头文件在 `<hical/core/>`。

### Log

日志系统，提供 6 级日志、多种 API 风格和零开销设计。

**头文件：** `<hical/core/Log.h>`

#### LogLevel 枚举

| 枚举值   | 说明                        |
| -------- | --------------------------- |
| `hTrace` | 跟踪（NDEBUG 下编译期消除） |
| `hDebug` | 调试                        |
| `hInfo`  | 信息                        |
| `hWarn`  | 警告                        |
| `hError` | 错误                        |
| `hFatal` | 致命（触发 abort）          |

#### Logger 类（单例）

| 方法                   | 参数                        | 返回值     | 说明             |
| ---------------------- | --------------------------- | ---------- | ---------------- |
| `instance()`           | 无                          | `Logger&`  | 获取全局单例     |
| `setLevel(level)`      | level: LogLevel             | `void`     | 设置最低日志级别 |
| `level()`              | 无                          | `LogLevel` | 获取当前级别     |
| `setFlushLevel(level)` | level: LogLevel             | `void`     | 设置自动刷盘级别 |
| `addSink(sink)`        | sink: `shared_ptr<LogSink>` | `void`     | 添加输出后端     |
| `clearSinks()`         | 无                          | `void`     | 清空所有输出后端 |

#### 宏 API

完整宏家族（每个级别均提供 5 种变体）：

| 级别 / 变体                | 格式化（fmt）              | 条件（_IF）                        | 流式（_STREAM）          | 结构化字段（_F）                    |
| -------------------------- | -------------------------- | ---------------------------------- | ------------------------ | ----------------------------------- |
| Trace（仅 Debug 构建保留） | `HICAL_LOG_TRACE(fmt,...)` | `HICAL_LOG_TRACE_IF(cond,fmt,...)` | `HICAL_LOG_TRACE_STREAM` | `HICAL_LOG_TRACE_F(fields,fmt,...)` |
| Debug                      | `HICAL_LOG_DEBUG(fmt,...)` | `HICAL_LOG_DEBUG_IF(cond,fmt,...)` | `HICAL_LOG_DEBUG_STREAM` | `HICAL_LOG_DEBUG_F(fields,fmt,...)` |
| Info                       | `HICAL_LOG_INFO(fmt,...)`  | `HICAL_LOG_INFO_IF(cond,fmt,...)`  | `HICAL_LOG_INFO_STREAM`  | `HICAL_LOG_INFO_F(fields,fmt,...)`  |
| Warn                       | `HICAL_LOG_WARN(fmt,...)`  | `HICAL_LOG_WARN_IF(cond,fmt,...)`  | `HICAL_LOG_WARN_STREAM`  | `HICAL_LOG_WARN_F(fields,fmt,...)`  |
| Error                      | `HICAL_LOG_ERROR(fmt,...)` | `HICAL_LOG_ERROR_IF(cond,fmt,...)` | `HICAL_LOG_ERROR_STREAM` | `HICAL_LOG_ERROR_F(fields,fmt,...)` |
| Fatal（触发 abort）        | `HICAL_LOG_FATAL(fmt,...)` | `HICAL_LOG_FATAL_IF(cond,fmt,...)` | `HICAL_LOG_FATAL_STREAM` | `HICAL_LOG_FATAL_F(fields,fmt,...)` |

通道路由宏：

| 宏                                                 | 说明                                                                 |
| -------------------------------------------------- | -------------------------------------------------------------------- |
| `HICAL_LOG_TO(channel, Level, fmt, ...)`           | 向指定命名通道写日志（Level 取 `Trace/Debug/Info/Warn/Error/Fatal`） |
| `HICAL_LOG_TO_F(channel, Level, fields, fmt, ...)` | 通道路由 + 结构化字段                                                |

#### 示例

```cpp
#include <hical/core/Log.h>

HICAL_LOG_INFO("port={}", 8080);
HICAL_LOG_WARN_IF(latency > 100, "slow: {}ms", latency);
HICAL_LOG_INFO_F("login", {{"userId", 42}, {"ip", "1.2.3.4"}});
```

---

### LogRecord

结构化日志条目。

**头文件：** `<hical/core/LogRecord.h>`

| 字段        | 类型                       | 说明             |
| ----------- | -------------------------- | ---------------- |
| `level`     | `LogLevel`                 | 日志级别         |
| `timestamp` | `system_clock::time_point` | 时间戳           |
| `threadId`  | `uint64_t`                 | 线程 ID          |
| `file`      | `std::string_view`         | 源文件名         |
| `line`      | `int`                      | 行号             |
| `message`   | `std::string`              | 日志消息         |
| `fields`    | `boost::json::object`      | 结构化字段       |
| `traceId`   | `std::string`              | trace-id（可选） |

---

### LogFormatter

日志格式化器接口。

**头文件：** `<hical/core/LogFormatter.h>`

| 实现类          | 说明                          |
| --------------- | ----------------------------- |
| `TextFormatter` | 人类可读文本格式              |
| `JsonFormatter` | JSON Lines 格式（UTC 时间戳） |

接口：`format(const LogRecord&) -> std::string`。

---

### LogSink

可插拔日志输出后端接口。

**头文件：** `<hical/core/LogSink.h>`

| 实现类        | 说明                      |
| ------------- | ------------------------- |
| `StderrSink`  | 输出到 stderr             |
| `FileSink`    | 同步写文件 + LogFile 轮转 |
| `OStreamSink` | 线程安全 ostream 包装     |

接口：`write(const LogRecord&)` / `flush()`。

---

### LogFile

日志文件轮转引擎。

**头文件：** `<hical/core/LogFile.h>`

| 参数          | 默认值 | 说明       |
| ------------- | ------ | ---------- |
| `baseName`    | —      | 基础文件名 |
| `maxFileSize` | 100MB  | 单文件阈值 |
| `maxFiles`    | 10     | 保留归档数 |

归档命名：`app.YYMMDD-HHMMSS.NNNNNN.log`。

---

### AsyncFileSink

异步双缓冲文件 Sink。

**头文件：** `<hical/core/AsyncFileSink.h>`

- 后台 `std::jthread` + `stop_token` 优雅关闭
- 4MB 前后缓冲区交换，背压保护（缓冲满时丢弃并计数）

```cpp
#include <hical/core/AsyncFileSink.h>

AsyncFileSink::Options opts;
opts.file.basePath = "logs/app.log";
opts.file.maxFileSize = 100 * 1024 * 1024;
opts.file.maxFiles = 10;
Logger::instance().addSink(std::make_shared<AsyncFileSink>(opts));
```

---

### FixedBuffer

栈上固定大小缓冲区（默认 4KB），用于日志格式化。

**头文件：** `<hical/core/FixedBuffer.h>`

方法：`append(data, len)` / `appendInt(v)` / `appendFloat(v)` / `str()` / `clear()`。溢出时自动 fallback 到堆。

---

### LogChannel

命名日志通道，支持独立级别、格式化器和 Sink。

**头文件：** `<hical/core/LogChannel.h>`

```cpp
auto ch = LogChannelRegistry::instance().get("access");
ch->setFormatter(std::make_shared<JsonFormatter>());
ch->addSink(std::make_shared<FileSink>("logs/access"));

HICAL_LOG_TO("access", Info, "GET /api/users 200");
```

---

### LogMiddleware

洋葱模型日志中间件，自动生成 trace-id 并记录结构化访问日志。

**头文件：** `<hical/core/LogMiddleware.h>`

```cpp
MiddlewareHandler makeLogMiddleware(const std::string& channelName = "access");
```

```cpp
server.use(makeLogMiddleware());
```

---

### LogAdmin

动态日志级别管理端点。

**头文件：** `<hical/core/LogAdmin.h>`

```cpp
void registerLogAdmin(Router& router, const std::string& prefix = "/admin");
// GET  {prefix}/log-level — 查询
// PUT  {prefix}/log-level — 调整（{"level":"info"} 或 {"channel":"access","level":"debug"}）
```

---

## 数据库中间件 API

> 需要 `HICAL_WITH_DATABASE=ON`。命名空间 `hical::db`，头文件在 `<hical/db/>`。

---

### DbConfig

**头文件：** `<hical/db/DbConfig.h>`

| 字段                  | 类型                   | 默认值      | 说明                                                   |
| --------------------- | ---------------------- | ----------- | ------------------------------------------------------ |
| `host`                | `std::string`          | `127.0.0.1` | 主机地址                                               |
| `port`                | `uint16_t`             | `3306`      | 端口                                                   |
| `user`                | `std::string`          | `""`        | 用户名                                                 |
| `password`            | `std::string`          | `""`        | 密码                                                   |
| `database`            | `std::string`          | `""`        | 数据库名                                               |
| `charset`             | `std::string`          | `"utf8mb4"` | 字符集                                                 |
| `minConnections`      | `size_t`               | `2`         | 最小连接数                                             |
| `maxConnections`      | `size_t`               | `16`        | 最大连接数                                             |
| `idleTimeout`         | `std::chrono::seconds` | `300s`      | 空闲回收超时                                           |
| `acquireTimeout`      | `std::chrono::seconds` | `5s`        | 获取连接超时                                           |
| `queryTimeout`        | `std::chrono::seconds` | `30s`       | 字段保留，当前无后端消费，设置不生效                   |
| `autoReconnect`       | `bool`                 | `true`      | 字段保留，当前无后端消费；重连行为恒开启，没法用它关闭 |
| `idleCheckInterval`   | `std::chrono::seconds` | `60s`       | 空闲连接回收检查间隔                                   |
| `healthCheckInterval` | `std::chrono::seconds` | `30s`       | 后台健康检查间隔（0=禁用）                             |
| `pingGracePeriod`     | `std::chrono::seconds` | `15s`       | acquire() 跳过 ping 的宽限期                           |
| `stmtCacheSize`       | `size_t`               | `64`        | PreparedStatement 缓存上限                             |

---

### DbResult

**头文件：** `<hical/db/DbResult.h>`

| 字段           | 类型                       | 说明         |
| -------------- | -------------------------- | ------------ |
| `columns`      | `std::vector<std::string>` | 列名         |
| `affectedRows` | `uint64_t`                 | DML 影响行数 |
| `insertId`     | `uint64_t`                 | INSERT 主键  |

方法：`empty()` / `size()` / `nfields()` / `operator[]` / `columnIndex(name)`。

> **v2.7 变更**：行数据不再通过 `rows` 字段暴露，改为扁平存储 + `RowProxy` 代理。
> `result[i][j]` 的下标写法保持不变（返回 `const std::string&`），但 `result.rows` 字段已移除，
> `for (row : result.rows)` 需改为 `for (i : result.size()) result[i]`。
> 构造结果集可用静态工厂 `DbResult::fromRows(columns, rows)` / `DbResult::fromDml(affectedRows, insertId)`。

---

### DbConnection

数据库连接抽象基类。

**头文件：** `<hical/db/DbConnection.h>`

| 方法                   | 返回值                     | 说明                             |
| ---------------------- | -------------------------- | -------------------------------- |
| `query(sql, params)`   | `Awaitable<DbResult>`      | 参数化查询（防 SQL 注入）        |
| `query(sql)`           | `Awaitable<DbResult>`      | **[[deprecated]]** 非参数化查询  |
| `execute(sql, params)` | `Awaitable<DbResult>`      | 参数化执行                       |
| `execute(sql)`         | `Awaitable<DbResult>`      | **[[deprecated]]** 非参数化执行  |
| `beginTransaction()`   | `Awaitable<void>`          | 开启事务                         |
| `commit()`             | `Awaitable<void>`          | 提交事务                         |
| `rollback()`           | `Awaitable<void>`          | 回滚事务                         |
| `inTransaction()`      | `bool`                     | 是否处于事务中                   |
| `ping()`               | `Awaitable<bool>`          | 检查连通性                       |
| `isAlive()`            | `bool`                     | 连接是否存活                     |
| `backend()`            | `std::string_view`         | 后端名称（如 `"mysql"`）         |
| `lastActiveTime()`     | `steady_clock::time_point` | 最后活跃时间（用于空闲回收）     |
| `lastPingTime()`       | `steady_clock::time_point` | 最后 ping 时间（用于宽限期优化） |
| `touch()`              | `void`                     | 手动更新 lastActiveTime          |

---

### DbConnectionPool

协程化连接池。

**头文件：** `<hical/db/DbConnectionPool.h>`

| 方法            | 返回值                                     | 说明                   |
| --------------- | ------------------------------------------ | ---------------------- |
| `init()`        | `Awaitable<void>`                          | 预热连接池             |
| `acquire()`     | `Awaitable<std::shared_ptr<DbConnection>>` | 获取连接（超时抛异常） |
| `release(conn)` | `void`                                     | 归还连接               |
| `shutdown()`    | `Awaitable<void>`                          | 关闭连接池             |

统计：`activeCount()` / `idleCount()` / `waitingCount()` / `totalCount()`。

---

### DbMiddleware

**头文件：** `<hical/db/DbMiddleware.h>`

```cpp
MiddlewareHandler makeDbMiddleware(
    std::shared_ptr<DbConnectionPool> pool,
    DbMiddlewareOptions opts = {});

std::shared_ptr<DbConnection> getDbConnection(const HttpRequest& req);
std::shared_ptr<DbConnectionPool> getDbPool(const HttpRequest& req);
```

| DbMiddlewareOptions 字段 | 默认值  | 说明             |
| ------------------------ | ------- | ---------------- |
| `autoTransaction`        | `false` | 自动事务         |
| `injectPool`             | `true`  | 注入连接池到请求 |

---

### DbQueryLog

查询日志中间件（需在 `makeDbMiddleware` 之后注册）。通过装饰器模式（`LoggingDbConnection` 包装真实连接）记录查询日志。

**头文件：** `<hical/db/DbQueryLog.h>`

#### QueryLogEntry 结构体

| 字段              | 类型                        | 默认值  | 说明           |
| ----------------- | --------------------------- | ------- | -------------- |
| `sql`             | `std::string`               | —       | SQL 语句       |
| `duration`        | `std::chrono::microseconds` | `0`     | 执行耗时       |
| `rowCount`        | `size_t`                    | `0`     | 结果行数       |
| `affectedRows`    | `uint64_t`                  | `0`     | DML 影响行数   |
| `isParameterized` | `bool`                      | `false` | 是否参数化查询 |

#### QueryLogOptions 结构体

| 字段                 | 类型                                                               | 说明                 |
| -------------------- | ------------------------------------------------------------------ | -------------------- |
| `onRequestComplete`  | `function<void(const HttpRequest&, const vector<QueryLogEntry>&)>` | 请求完成回调         |
| `slowQueryThreshold` | `std::chrono::microseconds`                                        | 慢查询阈值（0=禁用） |
| `onSlowQuery`        | `function<void(const QueryLogEntry&)>`                             | 慢查询回调           |

常量：`static constexpr const char* hQueryLogKey = "hical.db.queryLog"` — 请求属性 key。

```cpp
MiddlewareHandler makeQueryLogMiddleware(QueryLogOptions opts = {});
```

---

### MysqlConnection

MySQL 后端（Boost.MySQL）。

**头文件：** `<hical/db/MysqlConnection.h>`

| 方法                    | 返回值                                        | 说明       |
| ----------------------- | --------------------------------------------- | ---------- |
| `create(ioCtx, config)` | `Awaitable<std::shared_ptr<MysqlConnection>>` | 异步建连   |
| `makeFactory()`         | `DbConnectionFactory`                         | 池工厂函数 |

---

### PgsqlConnection

PostgreSQL 后端（基于 libpq 原生 C API）。

**头文件：** `<hical/db/PgsqlConnection.h>`

**构建要求：** `HICAL_WITH_PGSQL=ON`（会一并开启 `HICAL_WITH_DATABASE`），需系统安装 libpq（`libpq-dev` / MSYS2 `mingw-w64-x86_64-postgresql`）。

| 方法                    | 返回值                                        | 说明                                         |
| ----------------------- | --------------------------------------------- | -------------------------------------------- |
| `create(ioCtx, config)` | `Awaitable<std::shared_ptr<PgsqlConnection>>` | 非阻塞建连（`PQconnectStart` + poll 状态机） |
| `makeFactory()`         | `DbConnectionFactory`                         | 池工厂函数                                   |
| `backend()`             | `std::string_view`                            | 返回 `"pgsql"`                               |

**与 MySQL 后端的三处语义差异（切换到 PG 时必读）：**

1. **占位符不同**：PG 用 `$1`、`$2`…，MySQL 用 `?`。`query(sql, params)` 接口未规定占位符风格，切换后端时 SQL 文本不能直接复用。
   ```cpp
   // PostgreSQL
   co_await conn->query("SELECT * FROM users WHERE id = $1", {userId});
   // MySQL
   co_await conn->query("SELECT * FROM users WHERE id = ?",  {userId});
   ```
2. **insertId 语义不同**：PG 无 `last_insert_id()`，自增主键必须显式 `INSERT ... RETURNING id` 才写进 `DbResult::insertId`；普通 `SELECT` 首列整数不会被误填（实现检测 SQL 是否含 `RETURNING`）。
3. **charset 无关**：PG 连接层无字符集协商，`DbConfig::charset` 字段对 PG 无意义，留默认即可。

**接入连接池**（与 MySQL 完全相同，只换工厂函数）：

```cpp
auto pool = std::make_shared<DbConnectionPool>(
    ioCtx, config, hical::db::PgsqlConnection::makeFactory());
co_await pool->init();
```

参数化查询（`$1` 占位）与事务（`BEGIN`/`COMMIT`/`ROLLBACK`）用法和 `DbConnection` 抽象接口一致，`backend()` 返回 `"pgsql"` 供代码区分后端。

---

### StmtCache

PreparedStatement LRU 缓存。

**头文件：** `<hical/db/StmtCache.h>`

方法：`find(sql)` / `insert(key, stmt)` / `erase(sql)` / `clear()` / `size()` / `maxSize()`。

---

### 数据库综合示例

```cpp
#include <hical/core/HttpServer.h>
#include <hical/db/DbConfig.h>
#include <hical/db/DbConnectionPool.h>
#include <hical/db/DbMiddleware.h>
#include <hical/db/DbQueryLog.h>
#include <hical/db/MysqlConnection.h>

using namespace hical;
using namespace hical::db;

int main()
{
    HttpServer server(8080, 4);

    // 1. 配置数据库
    DbConfig dbConfig;
    dbConfig.host = "127.0.0.1";
    dbConfig.user = "root";
    dbConfig.password = "secret";
    dbConfig.database = "myapp";
    dbConfig.minConnections = 4;
    dbConfig.maxConnections = 32;

    // 2. 创建连接池（使用 server 内部的 io_context）
    auto pool = std::make_shared<DbConnectionPool>(
        server.ioContext(), dbConfig, MysqlConnection::makeFactory());

    // 3. 注册中间件（顺序：DB 在前，QueryLog 在后）
    server.use(makeDbMiddleware(pool, {.autoTransaction = true}));
    server.use(makeQueryLogMiddleware({
        .slowQueryThreshold = std::chrono::milliseconds(100),
        .onSlowQuery = [](const QueryLogEntry& entry) {
            HICAL_LOG_WARN("[SLOW] {} ({}us)", entry.sql, entry.duration.count());
        }
    }));

    // 4. 在路由中使用
    server.router().get("/users/{id}",
        [](const HttpRequest& req) -> Awaitable<HttpResponse> {
            auto conn = getDbConnection(req);
            auto result = co_await conn->query(
                "SELECT id, name FROM users WHERE id = ?",
                {req.param("id")});
            if (result.empty()) {
                co_return HttpResponse::notFound();
            }
            co_return HttpResponse::json({
                {"id", result[0][0]},
                {"name", result[0][1]}
            });
        });

    server.start();
}
```

---

## OpenAPI 元数据 API

> 需要 `HICAL_WITH_OPENAPI=ON`（默认启用）。命名空间 `hical`，头文件在 `<hical/core/>`。

---

### OpenApiSchema

用 DTO 生成 OpenAPI 3.0 Schema。下面这些函数都在 `hical::meta::openapi` 里。

**头文件：** `<hical/core/OpenApiSchema.h>`

| 函数                         | 返回值                | 说明                           |
| ---------------------------- | --------------------- | ------------------------------ |
| `jsonSchema<T>()`            | `boost::json::object` | 生成 Schema Object             |
| `collectSchemas<T>(schemas)` | `void`                | 递归收集 T 及嵌套类型的 schema |
| `inputSchema<T>()`           | `boost::json::object` | 描述请求用的 JSON 键、必填项和输入规则 |
| `outputSchema<T>()`          | `boost::json::object` | 描述响应会写出的字段及类型范围 |

| 宏                                | 说明                     |
| --------------------------------- | ------------------------ |
| `HICAL_SCHEMA_NAME(Type, "name")` | 注册类型的 `$ref` 引用名 |

**类型映射：** `bool`→boolean, `int`→integer/int32, `int64_t`→integer/int64, `float`→number/float, `double`→number/double, `string`→string, `vector<T>`→array, 带 `HICAL_JSON` 的结构体→object/$ref。

上面的类型表是给 `jsonSchema<T>()` 用的。`inputSchema<T>()` 和 `outputSchema<T>()` 目前支持 `std::string`、`std::int32_t`、`bool`、普通非递归 DTO，以及用默认分配器的 `std::vector<DTO>`。它们直接展开嵌套 Schema。请求一侧认必填、忽略、别名、字符串非空和 int32 上下界。响应把实际会写出的字段都列为必填，int32 按完整类型范围来写，`bool` 两个方向都出 `{"type":"boolean"}`。碰到不支持的类型或定制，生成时会抛 `std::logic_error`。

服务端会在转换前检查整数范围，还会拒绝 `1.0` 这种浮点写法。OpenAPI 的 `integer` 写不出这条区别。请求和响应 Schema 怎么分开登记，可以看[房间示例](../examples/api_contract/README.md)。

---

### OpenApiRegistry

线程安全的路由 API 元数据注册表。

**头文件：** `<hical/core/OpenApiRegistry.h>`

方法：`add(info)` / `getAll()` / `clear()` / `count()`。

**宏：**

| 宏                                 | 说明                     |
| ---------------------------------- | ------------------------ |
| `HICAL_API(builder_exprs...)`      | 综合标注宏               |
| `HICAL_ROUTES_WITH_API(Type, ...)` | 同时注册路由和收集元数据 |

**builder 命名空间：** `summary(text)` / `description(text)` / `tag(name)` / `requestBody<T>()` / `response<T>(code)` / `response(code, desc)`。

---

### OpenApiDocument

惰性组装 OpenAPI 3.0 完整文档。

**头文件：** `<hical/core/OpenApiDocument.h>`

| 方法                   | 说明                                     |
| ---------------------- | ---------------------------------------- |
| `addSchema(name, obj)` | 添加 schema                              |
| `addSchemas(map)`      | 批量添加                                 |
| `generateString()`     | 惰性生成并缓存完整文档，返回 JSON 字符串 |
| `invalidate()`         | 使缓存失效                               |

---

### OpenApiEndpoint

一行代码暴露文档端点。

**头文件：** `<hical/core/OpenApiEndpoint.h>`

```cpp
void serveOpenApi(
    Router& router,
    std::shared_ptr<OpenApiDocument> doc,
    std::string jsonPath = "/openapi.json",
    std::string docsPath = "/docs");
```

---

## HTTP 协议与资源 API

### HttpProtocol 与 Http2Options

**头文件：** `<hical/core/HttpProtocol.h>`、`<hical/core/Http2Options.h>`。配置类型本身不会启用 H2；默认构建 `HICAL_WITH_HTTP2=OFF`，显式启用后还需配置 TLS。当前实现仍待最终验收，安装依赖和完整示例见 [HTTP/2 使用指南](http2-guide.md)。

| 类型 | 枚举值或方法 | 语义 |
| --- | --- | --- |
| `HttpProtocol` | `hHttp1` / `hHttp2` | 实际传输协议 |
| `HttpProtocolMode` | `hHttp1Only` | 默认仅 H1 |
| `HttpProtocolMode` | `hNegotiateHttp2` | TLS ALPN 提议 h2/H1，对端未选 h2 时可回退 H1 |
| `HttpProtocolMode` | `hHttp2Only` | 必须 ALPN 选中 h2，否则协议协商失败 |
| `HttpRequestDisposition` | `hNotSent` / `hNotProcessed` / `hPossiblyProcessed` | 尚未发送 / 协议证明未处理 / 可能已处理；不等于可安全重试 |
| `Http2Options` | `validationError()` / `validate()` | 返回首个错误文本 / 非法时抛 `std::invalid_argument` |

H2 关闭时后两种客户端策略明确返回协议不可用。H2 需要 TLS；没有 ALPN 的 H1 回退只适用于自动协商模式，不会因证书错误回退明文。

| `Http2Options` 字段 | 默认值 | 口径 |
| --- | --- | --- |
| `maxConcurrentStreams` | 64 | 每连接协议流；客户端还取对端 SETTINGS 的较小值 |
| `maxApplicationTasks` / `maxServerApplicationTasks` | 64 / 4096 | 每连接 / 服务级未收尾应用任务，含 reset 后仍运行的 handler |
| `maxHeaderBytes` / `maxHeaderFields` | 8 KiB / 64 | 初始头块和尾头块分别计费，单字段按 name + value + 32 字节，含伪头 |
| `maxBodyBytes` / `maxConnectionReceiveBytes` | 1 MiB / 8 MiB | 服务端单流请求体 / 连接接收预算，还与原服务端限制取较小值 |
| `maxConnectionSendBytes` | 8 MiB | 所有待发响应及文件预取共用 |
| `maxOutputBatchBytes` / `maxFilePrefetchBytes` | 各 64 KiB | 输出批 / 单流文件预取，均不超过连接待发预算 |
| `maxResponseBytes` / `maxClientConnectionReceiveBytes` | 16 MiB / 32 MiB | 客户端单流 / 整连接响应聚合上限 |
| `maxConnectionsPerOrigin` / `maxQueuedRequestsPerOrigin` | 2 / 256 | 客户端高层池的连接 / 待调度请求上限 |
| `initialStreamWindow` / `initialConnectionWindow` | 各 65535 | 流窗口可为零，连接窗口不可低于协议初值 |
| `maxFrameBytes` / `headerTableBytes` | 16384 / 4096 | 入站帧 / HPACK 动态表上限，动态表可为零 |
| `negotiationTimeout` / `headerTimeout` | 各 10s | 协商 / 头部阶段期限 |
| `bodyTimeout` / `writeTimeout` / `queueTimeout` | 各 30s | 请求体 / 响应输出 / 排队期限，PING 不延长请求体期限 |

容量和阶段期限要求为正，只有上述明确允许的窗口/动态表可为零；字段数不能超过 64，单流容量与预取不得超过对应连接预算。这些预算约束框架持有的任务和缓冲，不是进程 RSS 的总上限。

---

## HTTP 客户端 API

> 需要 `HICAL_WITH_HTTP_CLIENT=ON`（默认关闭）。命名空间 `hical`，头文件在 `<hical/asio/>`。这是纯客户端能力，跟上面的服务端 API 没有耦合。

---

### HttpClientResult

一次 HTTP 请求的结果。网络层的失败（连不上、超时、TLS 握手挂掉）走 `error` 字段返回，**不抛异常**——对端不可达对客户端来说是常规情况。HTTP 层的错误（404/500）不算网络错误：那种情况 `error` 为空，得看 `status`。两条轴分开判断，别混。

**头文件：** `<hical/asio/HttpClient.h>`

| 字段         | 类型           | 说明                                                 |
| ------------ | -------------- | ---------------------------------------------------- |
| `error`      | `NetworkError` | 网络层错误码；无网络错误时为空                       |
| `status`     | `int`          | HTTP 状态码，0 表示压根没收到响应                    |
| `statusText` | `std::string`  | H1 状态行原因短语；H2 为空                           |
| `body`       | `std::string`  | 响应体（已按 Content-Length / chunked 解码后的内容） |
| `headers`    | `HeaderMap`    | 响应头                                               |
| `protocol`   | `HttpProtocol` | 实际协商协议；未协商时默认 H1                        |
| `trailers`   | `HeaderMap`    | END_STREAM 前收到的独立尾字段                        |
| `requestDisposition` | `HttpRequestDisposition` | 传输层处理证据；`status == 0` 不证明请求未处理 |

| 方法               | 返回值 | 说明                                                 |
| ------------------ | ------ | ---------------------------------------------------- |
| `ok()`             | `bool` | 无网络错误且拿到 2xx 响应                            |
| `isNetworkError()` | `bool` | 是否栽在网络层（连接失败 / 超时 / TLS 等传输层错误） |
| `operator bool()`  | `bool` | 等价 `ok()`，方便 `if (result)` 这样写               |

### HttpClientOptions

客户端配置。connect / request 两档超时都给了非零默认值——不设超时的链路最怕对端接了连接却永远不回；想关掉某档超时把对应字段设成 0 或负数即可。

| 字段             | 类型                                  | 默认值 | 说明                                                      |
| ---------------- | ------------------------------------- | ------ | --------------------------------------------------------- |
| `tlsContext`     | `std::shared_ptr<SslContext>`         | 空     | 非空即启用 HTTPS（用 `ssl::context::tls_client` 构造）    |
| `sniHost`        | `std::string`                         | `""`   | SNI 路由名称，留空用目标 host；不改变身份校验目标          |
| `verifyPeer`     | `bool`                                | `true` | 同时校验证书链和目标 host 的 DNS 名或 IP SAN               |
| `connectTimeout` | `std::chrono::steady_clock::duration` | `10s`  | resolve + TCP 连接（含 TLS 握手）的总时限；非正值不设超时 |
| `requestTimeout` | `std::chrono::steady_clock::duration` | `30s`  | 普通入口提交起覆盖建连等待、排队、发送和完整响应；非正值关闭此时限 |
| `protocolMode`   | `HttpProtocolMode`                    | `hHttp1Only` | H1 / 自动协商 / 强 H2，见上节                         |
| `http2`          | `Http2Options`                        | 有限默认值 | H2 流、响应聚合和队列预算；H1 不创建对应资源           |

常量：`static constexpr auto kDefaultConnectTimeout`（10s）、`static constexpr auto kDefaultRequestTimeout`（30s）。

### HttpClient

一个实例对应一条到 host:port 的连接，默认 H1 keep-alive；显式启用且协商成功后支持 H2 多路复用。实例本身不跨线程共享，所有异步操作由构造时的 io_context 驱动。普通 `request/get/post` 在返回 awaitable 前同步持有参数和内部状态，记录本次绝对期限；保存后再启动不会重置计时。H1 完整往返串行，多个首请求共享建连；H2 按有限流容量并发。

facade 析构会取消旧请求并投递清理，已保存的 awaitable 仍能安全启动并返回取消结果；**io_context 必须覆盖所有请求、读写泵和投递的清理**。通过 Asio cancellation slot 取消一个 H2 请求只取消该流或队列项，`close()` 则取消整条连接的当前代次。调用方式见 [协程生命周期说明](coroutine-guide.md#http2-的请求与取消生命周期)。

**头文件：** `<hical/asio/HttpClient.h>`

#### 构造函数

| 方法                                     | 参数                                                                                                          | 说明                                |
| ---------------------------------------- | ------------------------------------------------------------------------------------------------------------- | ----------------------------------- |
| `HttpClient(ioCtx, host, port, options)` | ioCtx: `io_context&`<br>host: 目标主机（域名或 IP）<br>port: 目标端口<br>options: `HttpClientOptions`（可选） | `options.tlsContext` 非空则走 HTTPS |

独占一条连接，拷贝 / 移动都禁用。

#### 公共方法

| 方法                                     | 参数                                                                                                                   | 返回值                        | 说明                                         |
| ---------------------------------------- | ---------------------------------------------------------------------------------------------------------------------- | ----------------------------- | -------------------------------------------- |
| `request(method, target, body, headers)` | method: HTTP 方法<br>target: 请求目标（如 `"/api/notice"`）<br>body: 请求体（默认空）<br>headers: 附加请求头（默认空） | `Awaitable<HttpClientResult>` | 发起一次请求；网络错误在 `result.error` 里   |
| `get(target, headers)`                   | target: 请求目标<br>headers: 附加请求头                                                                                | `Awaitable<HttpClientResult>` | 便捷 GET                                     |
| `post(target, body, contentType)`        | target: 请求目标<br>body: 请求体<br>contentType: Content-Type（默认 `"application/json"`）                             | `Awaitable<HttpClientResult>` | 便捷 POST                                    |
| `isAlive()`                              | 无                                                                                                                     | `bool`                        | 连接当前是否可用（已建立且没关）             |
| `close()`                                | 无                                                                                                                     | `void`                        | 取消当前代次并投递关闭；后续新请求可以重新建连 |
| `key()`                                  | 无                                                                                                                     | `std::string_view`            | 分桶键 `"host:port"`，连接池据此归并同类目标 |

> H1 的 `Host` / `Content-Length` / `Connection` 由客户端补齐，响应按 Content-Length、chunked 或 EOF 收尾。H2 使用伪头和 DATA/END_STREAM，不发送 H1 状态行或 chunked 边界；响应完整聚合后返回，受 H2 单流和连接预算限制，支持 1xx 后继续等待最终响应。TLS 默认同时校验链与目标身份；覆盖 SNI 不会绕过身份校验。

#### 示例

```cpp
#include <hical/asio/HttpClient.h>
#include <hical/core/SslContext.h>

using namespace hical;
namespace asio = boost::asio;

asio::io_context io;

// 明文：一个实例对应一条到 127.0.0.1:8080 的连接
HttpClient client(io, "127.0.0.1", 8080);
auto res = co_await client.post("/notify", R"({"msg":"hi"})");
if (res.isNetworkError()) {
    // 连不上 / 超时 / TLS 出错，看 res.error
} else if (res.ok()) {
    // 2xx
} else {
    // 404 / 500 之类，看 res.status
}

// HTTPS：tlsContext 非空即启用
auto tls = std::make_shared<SslContext>(asio::ssl::context::tls_client);
HttpClientOptions opts;
opts.tlsContext = tls;
opts.sniHost = "api.example.com";
HttpClient https(io, "api.example.com", 443, opts);
auto r = co_await https.get("/v1/status");
```

---

### HttpClientPool

每个 io_context 一份的连接池，普通请求、租借、归还和统计查询在所属 loop 上调用，不跨线程共享。身份包含地址、TLS context、有效 SNI、验证模式、协议策略与生效的 H2 配置，不跨 authority 合并。高层 `request/get/post` 在协商/H2 模式下按流容量共享活动连接、有界排队；协商退回 H1 后独占往返。旧 `acquire/release` 始终独占租借，与高层共享调度分开。

**头文件：** `<hical/asio/HttpClientPool.h>`

#### HttpClientPoolOptions 结构体

| 字段               | 类型                                  | 默认值 | 说明                                                |
| ------------------ | ------------------------------------- | ------ | --------------------------------------------------- |
| `idleTimeout`      | `std::chrono::steady_clock::duration` | `30s`  | 单条空闲连接超过这个时长没人用就关掉                |
| `cleanupInterval`  | `std::chrono::steady_clock::duration` | `10s`  | 清理扫描周期（一个 timer 管整池）                   |
| `maxIdlePerBucket` | `std::size_t`                         | `8`    | 每个 host:port 桶最多留几条空闲连接，超了挤掉最老的 |

常量：`kDefaultIdleTimeout`（30s）、`kDefaultCleanupInterval`（10s）。

#### 构造函数

| 方法                             | 参数                                                             | 说明                                                               |
| -------------------------------- | ---------------------------------------------------------------- | ------------------------------------------------------------------ |
| `HttpClientPool(ioCtx, options)` | ioCtx: `io_context&`<br>options: `HttpClientPoolOptions`（可选） | `cleanupInterval` / `idleTimeout` 非正会抛 `std::invalid_argument` |

拷贝 / 移动均禁用。

#### 公共方法

| 方法                                                          | 参数                                                                                                                         | 返回值                        | 说明                                                   |
| ------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------- | ----------------------------- | ------------------------------------------------------ |
| `acquire(host, port, options)`                                | host/port: 目标<br>options: `HttpClientOptions`                                                                              | `std::shared_ptr<HttpClient>` | 独占租借，不接入高层共享调度；停机后为空               |
| `release(client)`                                             | client: 之前 acquire 出来的连接                                                                                              | `void`                        | 还回池子；坏掉的（出错 / 超时被置 closed）直接销毁     |
| `request(host, port, method, target, body, headers, options)` | host/port/method/target<br>body: 请求体（默认空）<br>headers: 附加请求头（默认空）<br>options: `HttpClientOptions`（默认空） | `Awaitable<HttpClientResult>` | 发一次请求，内部自动 acquire / release                 |
| `get(host, port, target, headers, options)`                   | host/port/target<br>headers: 附加请求头（默认空）<br>options: 客户端配置（默认空）                                           | `Awaitable<HttpClientResult>` | 便捷 GET，内部自动 acquire / release                   |
| `post(host, port, target, body, contentType, options)`        | host/port/target/body<br>contentType: Content-Type（默认 `"application/json"`）<br>options: 客户端配置（默认空）             | `Awaitable<HttpClientResult>` | 便捷 POST，内部自动 acquire / release                  |
| `shutdown()`                                                  | 无                                                                                                                           | `void`                        | 关掉所有空闲连接并取消清理 timer；幂等，可从任意线程调 |
| `idleCount()`                                                 | 无                                                                                                                           | `std::size_t`                 | 当前桶里空闲连接总数（主要给测试用）                   |
| `stats()`                                                     | 无                                                                                                                           | `HttpClientPool::Stats`        | 所属 loop 上的高层协商/H2 调度快照                    |

> 普通入口同步持有参数与内部状态，并记录本次请求的绝对期限；延迟启动 awaitable 不会重新计时。高层 H2 调度受 `maxConnectionsPerOrigin` / `maxQueuedRequestsPerOrigin` 限制，对端 SETTINGS 配额为零或降低时等待容量，不超发。`release()` 前须结束该租借连接的全部请求，保存或运行中请求不能作为空闲容量归还；外来连接和其他池的连接也不能进入本池。
>
> 高层请求最多自动重试一次，仅限 GET、HEAD、PUT、DELETE、OPTIONS；POST/PATCH 默认不自动重放，即使协议明确证明未处理。协商/H2 路径要求 `hNotSent` 且为明确瞬态传输错误，或 `hNotProcessed` 且具有真实 REFUSED_STREAM/GOAWAY 证据；`hPossiblyProcessed` 不重放。H1 仅在首次为复用连接、`status == 0` 且为瞬态白名单错误时重试。取消、超时、证书、配置和资源错误均不重试；沿用原总期限及首次实际排队的队列期限。没有新增公开重试配置字段，完整白名单与迁移说明见 [连接池与重试边界](http2-guide.md#连接池与重试边界)。
>
> 析构 / `shutdown()` 把取消 timer、取消池高层请求和关空闲连接的动作交回所属 loop；允许外线程发起清理，loop 仍要继续处理完成事件。旧 `acquire()` 的外部租借由持有者管理，关池不会主动关闭其业务交换。

`Stats` 包含 `managedConnections`、`connectingConnections`、`activeRequests`、`queuedRequests`、`peakQueuedRequests`。它统计高层协商/H2 调度，包括协商回退 H1 的连接；不包含旧租借表或 H1-only 桶。峰值是池生命周期内同时排队数，不随排空清零；没有编译 H2 或未使用该调度入口时为零，不支持跨线程查询。

#### 示例

```cpp
#include <hical/asio/HttpClientPool.h>

using namespace hical;
namespace asio = boost::asio;

asio::io_context io;
HttpClientPool pool(io);

// 内部自动 acquire / release（同一 host:port 会自动复用连接）
auto res = co_await pool.get("127.0.0.1", 8080, "/health");
auto r2  = co_await pool.post("127.0.0.1", 8080, "/api/notice", R"({"a":1})");

// 想自己管连接生命周期也能拆开
auto client = pool.acquire("127.0.0.1", 8080);
if (client) {
    auto r3 = co_await client->get("/next");
}
pool.release(std::move(client));

// 让 io_context 继续运行至清理完成
pool.shutdown();
```

> 当前不支持自动重定向、cookie jar、流式结果或连接池负载均衡。H2 候选支持 1xx 后继续等待最终响应，H1 暂不支持。HTTP/2 的依赖、限制及完整示例见 [HTTP/2 使用指南](http2-guide.md)。

---

## 附录

### 类型别名速查

| 别名                     | 定义                                                              | 头文件               |
| ------------------------ | ----------------------------------------------------------------- | -------------------- |
| `Awaitable<T>`           | `boost::asio::awaitable<T>`                                       | `Coroutine.h`        |
| `RouteHandler`           | `function<Awaitable<HttpResponse>(const HttpRequest&)>`           | `Router.h`           |
| `SyncRouteHandler`       | `function<HttpResponse(const HttpRequest&)>`                      | `Router.h`           |
| `MiddlewareNext`         | `function<Awaitable<HttpResponse>(HttpRequest&)>`                 | `Middleware.h`       |
| `MiddlewareHandler`      | `function<Awaitable<HttpResponse>(HttpRequest&, MiddlewareNext)>` | `Middleware.h`       |
| `SyncMiddlewareResult`   | `std::optional<HttpResponse>`                                     | `Middleware.h`       |
| `SyncBeforeHandler`      | `function<SyncMiddlewareResult(HttpRequest&)>`                    | `Middleware.h`       |
| `SyncAfterHandler`       | `function<void(HttpRequest&, HttpResponse&)>`                     | `Middleware.h`       |
| `WsMessageCallback`      | `function<Awaitable<void>(const string&, WebSocketSession&)>`     | `Router.h`           |
| `WsTypedMessageCallback` | `function<Awaitable<void>(const WsMessage&, WebSocketSession&)>`  | `Router.h`           |
| `WsConnectCallback`      | `function<Awaitable<void>(WebSocketSession&)>`                    | `Router.h`           |
| `WsDisconnectCallback`   | `function<void(WebSocketSession&)>`                               | `Router.h`           |
| `WsConnectionId`         | `uint64_t`                                                        | `WsHub.h`            |
| `ErrorHandler`           | `function<HttpResponse(const exception&, const HttpRequest&)>`    | `HttpServer.h`       |
| `DbConnectionFactory`    | `function<Awaitable<shared_ptr<DbConnection>>(io_context&, ...)>` | `DbConnectionPool.h` |

### 回调类型速查

| 场景             | 类型签名                                                            | 别名 / 头文件                                         |
| ---------------- | ------------------------------------------------------------------- | ----------------------------------------------------- |
| 同步路由         | `HttpResponse(const HttpRequest&)`                                  | `SyncRouteHandler` / `Router.h`                       |
| 协程路由         | `Awaitable<HttpResponse>(const HttpRequest&)`                       | `RouteHandler` / `Router.h`                           |
| 异步中间件       | `Awaitable<HttpResponse>(HttpRequest&, MiddlewareNext)`             | `MiddlewareHandler` / `Middleware.h`                  |
| 同步前置中间件   | `std::optional<HttpResponse>(HttpRequest&)`                         | `SyncBeforeHandler` / `Middleware.h`                  |
| 同步后置中间件   | `void(HttpRequest&, HttpResponse&)`                                 | `SyncAfterHandler` / `Middleware.h`                   |
| 全局错误处理     | `HttpResponse(const std::exception&, const HttpRequest&)`           | `ErrorHandler` / `HttpServer.h`                       |
| WS 消息（文本）  | `Awaitable<void>(const std::string&, WebSocketSession&)`            | `WsMessageCallback` / `Router.h`                      |
| WS 消息（typed） | `Awaitable<void>(const WsMessage&, WebSocketSession&)`              | `WsTypedMessageCallback` / `Router.h`                 |
| WS 连接          | `Awaitable<void>(WebSocketSession&)`                                | `WsConnectCallback` / `Router.h`                      |
| WS 断开          | `Awaitable<void>(WebSocketSession&)`                                | `WsDisconnectCallback` / `Router.h`                   |
| DB 连接工厂      | `Awaitable<shared_ptr<DbConnection>>(io_context&, const DbConfig&)` | `DbConnectionFactory` / `DbConnectionPool.h`          |
| 慢查询回调       | `void(const QueryLogEntry&)`                                        | `QueryLogOptions::SlowQueryCallback` / `DbQueryLog.h` |
| 请求查询日志     | `void(const HttpRequest&, const vector<QueryLogEntry>&)`            | `QueryLogOptions::LogCallback` / `DbQueryLog.h`       |
| 定时器           | `void()`                                                            | `EventLoop::TimerCallback`                            |

---

> 更多信息请参阅：[快速上手](quickstart_cn.md) | [使用示例](examples_guide.md) | [架构设计](architecture.md) | [集成指南](integration_guide.md)
