# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).


## [Unreleased]

### Added

- **`SslContext::setMinProtocolVersion()`**：把 `SSL_CTX` 的最低 TLS 协议版本钉死，用来只接受 TLS 1.3 这类较新的客户端。参数收 OpenSSL 的 `TLS1_VERSION`～`TLS1_3_VERSION` 常量，返回 `bool` 不抛异常：版本非法（含 0、负数、越界）、OpenSSL 拒绝、或者开了 H2 且已 `freezeServerHttpProtocolConfig()` 时返回 `false`。不调用时不动现有行为。和 H2 冻结的关系是只抬不压——H2 会把下限抬到 1.2，显式设的 1.3 保持不变，设的 1.0 被抬成 1.2，维持原来的 H2 语义。
- **`HttpServer::sslContext()`**：把 `enableSsl()` 建好的 `SslContext` 暴露出来，拿它调 `setMinProtocolVersion()` 之类的启动前参数，不用给 `enableSsl()` 加参数。未启用 TLS 时返回空指针，启用后与服务器内部持有的是同一个实例。

## [2.7.3] - 2026-11-19

### Added

- **分开生成请求和响应的 Schema。** 开了 OpenAPI，就能用 `inputSchema<T>()` 和 `outputSchema<T>()`。C++20 宏和 C++26 注解都认别名、必填、忽略、字符串非空和 int32 上下界。原生反射为此加了 `json_min`、`json_max` 和 `json_not_empty`，其中 `json_min`/`json_max` 只能用在 `std::int32_t` 字段上，写错类型编译期就报错。嵌套 DTO 和列表直接写进 Schema。比如创建房间时，房间容量必须在 1～100 之间，响应还是按 int32 的完整范围来写。旧的 `jsonSchema<T>()` 照常用。打开原生反射时，CMake 会先试编译一段反射代码，CI 也会比较两套构建的结果，并从安装包编译小工程。
- **房间接口示例。** 用已安装的 Hical 包就能编译。创建、查询、列表三个同步接口都在同一处登记路由和 OpenAPI 文档。示例自带联调脚本，需要手动执行（依赖 Node、JRE 和 Schemathesis，不在 CI 里跑）：脚本会用生成的 TypeScript 客户端发请求，也会用 Schemathesis 检查响应的状态码和 JSON 结构。把列表改成单个房间时，原来的客户端会报编译错误。适配器随示例提供。
- **用 `hical new` 建工程**：可以直接运行 `python scripts/hical.py new demo-api`，也可以打开默认关闭的 `HICAL_INSTALL_CLI`，在 POSIX 上装 `hical`，在 Windows 上装 `hical.exe`。整个安装前缀可以搬走，生成目录也可以带中文和空格。生成的 C++20 工程链接已安装的 `hical::hical_core`，自带 CTest 路由测试，Release 下也会检查状态码和正文。只有生成这一步用到 Python。目标路径已存在时直接报错，中途写入失败时按清单清理这次创建的文件和空目录。

- **HTTP/2 双端候选实现**：新增默认关闭的 `HICAL_WITH_HTTP2`，基于静态 nghttp2 `>=1.70.0,<2` 和 TLS ALPN，复用现有路由、请求、响应及中间件。服务端支持有界多流、独立尾字段、文件输出与排空；可选客户端支持 H1、自动协商、强制 H2。当前仍在完成互操作、压力及跨平台验收，使用方式与范围见 [HTTP/2 使用指南](docs/http2-guide.md)。
  - 服务端用 `enableHttp2(Http2Options)` 打开，`enableSsl()` 前后调都行，启动时没有 TLS 直接抛 `invalid_argument`。预算全收在 `Http2Options` 里（流并发、每流 body、连接收发预算、帧大小、HPACK 表、五个阶段时限），`validate()` 不合法就抛。客户端靠 `HttpClientOptions::protocolMode` 在 `hHttp1Only` / `hNegotiateHttp2` / `hHttp2Only` 之间选。
  - `HttpRequest::protocol()`、`trailers()` 和 `HttpResponse::setTrailer()` 在没开 H2 的构建里也能编。H1 下 `protocol()` 恒为 `hHttp1`，尾字段仍由 `ChunkedBody::end()` 管，别把这几个名字当成 H1 的新能力。
  - 包管理入口：vcpkg 加 `http2` feature，Conan 加 `with_http2` 选项，都默认关。开了以后安装包带上 `FindNghttp2.cmake`，`hicalConfig.cmake` 靠它找 `Nghttp2 1.70...<2`，同时把 OpenSSL 最低要求提到 1.1.1（不开 H2 时仍不卡版本）。Windows 静态链需要的 `NGHTTP2_STATICLIB`、MSVC 没有 `ssize_t` 时要用的 `NGHTTP2_NO_SSIZE_T` 随 `hical::hical_core` 传出去，消费者别另写一套冲突宏。
  - 示例见 `examples/http2_server.cpp` 和 `examples/http2_client.cpp`。

### Changed

- **客户端 TLS 身份校验**：`verifyPeer=true` 同时检查证书链与目标 host；DNS 名校验 DNS SAN，IP 校验 IP SAN。`sniHost` 只负责 SNI 路由，不改变身份校验目标。以前仅验证证书链时能建立的目标名不匹配连接，现在会明确失败。
- **客户端调用与收尾契约**：普通请求入口在返回 awaitable 前持有参数和内部状态，请求绝对期限从提交开始覆盖建连等待、排队和收发。facade 析构取消旧请求；事件循环仍需存活并运行到清理完成。启用生产客户端需 Boost 1.86+，仅服务端的最低版本仍为 1.82。
- **连接池重试收紧，影响 H1 兼容性**：v2.7.2 的 H1 池可能在陈旧连接失败后自动重放 POST；现在 POST/PATCH 默认均不重放，包括 H2 已明确证明未处理的情况。自动重试至多一次，仅限 GET、HEAD、PUT、DELETE、OPTIONS：H1 要求首次复用陈旧连接且命中瞬态错误白名单，H2 要求未发送的瞬态错误或真实 REFUSED_STREAM/GOAWAY 未处理证据。取消、超时、证书、配置与资源错误不重试，原总期限和首次实际排队的队列期限不会重置。没有新增公开重试配置字段，细则见 [连接池与重试边界](docs/http2-guide.md#连接池与重试边界)。
- **安装目标传递线程 ABI 定义**：MinGW 的 Asio 线程实现等必要编译定义随 `hical::hical_core` 公开传递，避免库、测试和安装消费者混用不同线程布局。消费者应链接导出目标，不另设冲突宏。
- **MSVC 消费者不再被 `max` 宏打断**：`hical_core` 在 MSVC 上以 PUBLIC 导出 `NOMINMAX`。以前这个定义只在编 Hical 自己时生效，装出去的包没有，消费者一 include 到写了 `std::numeric_limits<T>::max()` 的公共头就报 C2589。现在链接 `hical::hical_core` 就自动带上。前提是走导出目标；自己手搓 `target_compile_definitions` 绕开目标的，仍会踩原来的坑。公共头里那些 `min`/`max` 也顺手改成了 `(X::max)()` 的写法，括号躲得开函数式宏，先 include 了 `<windows.h>` 的代码也不受影响。

### Fixed

- **修了原生 JSON 读写的几个边界。** 最外层 View 改完对象后，再检查非空和范围。成员用了自定义解码，也要遵守自己声明的规则。View 能给列表换顺序或加元素，所以用列表输入里实际用到的规则检查每个最终元素。碰到同一字段路径混用了普通解码和自定义映射、没法分清归属，就直接报错。列表元素有 Boost.JSON 自定义解码器时，可以没有默认构造函数。`const` 列表也能照常序列化，忽略的字段在编译时就跳过。宏写法生成 Schema 时，如果成员指针在当前 DTO 上用不了，会直接报错。
- **同一字段可以分开写别名、必填和校验规则。** 比如给 `name` 写了 `ALIAS(name, "room_name")`，另写一条 `REQUIRED(name)`，普通 JSON、直接序列化和 OpenAPI 都只认 `room_name`。同一成员有两个不同别名、忽略和其他声明混用、两个可见成员撞了 JSON 键，或者约束区间有问题，第一次拿字段信息时就会报错。读整数时先查范围，越界、负数转无符号、`1.0` 这类浮点写法都会拒绝。用户列表示例的文档现在也写清楚了，返回的是带 `users` 和 `total` 的对象。
- **Markdown 转 PPTX**：修复 `scripts/md2pptx.py` 丢失章节前导语、正文重叠、表格行高不足、续页编号重复和有序列表编号丢失的问题；按文本实际宽度换行分页，SVG 按目标分辨率缩放，避免火焰图缩在图片左上角。
- **gzip 压缩与传输编码**：HTTP/2 发送原始 gzip 字节，HTTP/1 保留分块编码；重新准备响应时不再同时设置 Content-Length。补齐 qvalue、Vary 和已编码响应的处理，异步压缩结果回到原执行器后再写入响应。
- **H2 连接池重连期限**：等待流槽位的请求遇到旧连接断开后，按自身 `connectTimeout` 等待共享重连，超时请求不再迟到发送；原请求总期限和队列期限保持不变。
- **Linux H2 CI 依赖解包**：保留归档普通文件的执行权限并剥离特殊权限，避免 Boost 内部构建脚本因不可执行而失败；旧规则生成的源码缓存会明确要求使用新的依赖目录。
- **原生反射轨的整型读写收紧了。** 以前 `fromJsonTemplate` 只给 `int32` 和 `string` 走带范围检查的严格解码，`int8`、`int16`、`int64`、`uint*`、`bool` 这些都丢给 Boost 的 `value_to`。`value_to<int64_t>` 对 `1.0` 是照收不误的，`value_to<int32_t>` 也一样，所以同一个 DTO 里换个字段宽度，浮点写法就从「拒绝」变成「静默截断」。现在凡是整型（`bool` 也算）统一走 `valueFromJson`，宽度、符号、范围一并检查，`bool` 只认 `true`/`false`，传 `1` 照样报错。`nativeCanDeferJsonRules` 里的特殊判断也跟着改了，不然规则会走错暂缓路径。
- **共同契约支持 `bool` 字段了。** `inputSchema<T>()` 和 `outputSchema<T>()` 以前碰到 `bool` 成员会抛「不支持此字段类型」，现在两个方向都输出 `{"type":"boolean"}`。分支位置放在 string 后面、整型判断前面，跟 `typeToSchema` 的顺序对齐，免得以后有人顺手改成 `is_integral_v` 把 `bool` 吃掉。
- **约束装饰器用错字段类型改成编译期报错。** `MIN`/`MAX` 写给字符串、`NOT_EMPTY`/`PATTERN`/`LENGTH` 写给整数，以前是静默不生效，跑起来才发现规则没起作用。现在宏展开时先用 `decltype` 推出成员类型，再 `static_assert` 拦一道，编译器直接报「MIN/MAX 只能用于算术类型字段」。运行时语义一点没动，`validateField` 那边该跳过的还是跳过；手写 `makeField` 构造描述器的代码（测试里有好几处）不受这条限制，原来静默的行为保留。
- **64 位整型的数值边界加了精度护栏。** 描述器里的边界是 `double`，`MIN(id, 9007199254740994.0)` 这种超了 2^53 的写法看着没问题，实际比较时精度早就丢了，约束跟声明者的意图对不上。现在 `int64_t`/`uint64_t`/`long long`（64 位 Linux 上的 `long` 也算）声明边界时会检查：超出 ±2^53 或者不是整数，定义期抛 `std::logic_error`。浮点字段不受影响，`MIN(ratio, 0.5)` 这种小数边界该用还用。有一点得说清楚：`9007199254740993.0` 这个字面量在 double 里本来就舍入成 2^53 了，源码层面已经分不出来，能拦住的最小越界值是 2^53+2。这条只覆盖 C++20 宏的 `MIN`/`MAX`；C++26 注解的 `json_min`/`json_max` 只收 int32 字段，碰不到这个问题。
- **开了 PGSQL 的包，消费者一 include 就报 target 找不到。** `hicalConfig.cmake.in` 漏了 `find_dependency(PostgreSQL)`，而 `hicalTargets.cmake` 里带着 `PostgreSQL::PostgreSQL`。`find_package(hical CONFIG)` 这步是成功的，等 include 到 targets 才炸，报错位置离真正原因很远。现在启用了 `HICAL_WITH_PGSQL` 的构建会先在配置文件里找一遍 libpq。
- **正则校验：写错的定义期就报，编译过的存起来复用。** 以前 `PATTERN(text, "[")` 要等到真正读数据、`std::regex` 构造抛异常被吞掉，才表现为「匹配失败」，排查起来像业务数据有问题。现在 `validateFieldDefinition` 在第一次拿字段信息时试编译一遍，写错了直接抛 `logic_error` 带上原始 pattern。顺手把编译结果存进描述器的 `compiledPattern`/`compiledAdditionalPatterns`，后续每次读入都复用，不再一个请求编一次正则。缓存填在 `hicalJsonFields()` 的 static 初始化里，那时候还没别的线程看见这个对象，发布之后只读，不需要加锁。代价是 `FieldOptions` 里多了非字面类型成员，`makeField` 的三个重载只能去掉 `constexpr`——全仓没有在常量表达式里用它的地方，编译验证过。

## [2.7.2] - 2026-10-22

### Added
- **零 DOM 的 `JsonWriter` 和 `HttpResponse::jsonWriter()`**：`json()` 得先把数据建成 `boost::json::value` 再 `serialize()`，`jsonFrom<T>()` 只吃形状编译期就定死的 DTO，「分页列表里现查现拼」「树形结构深度不定」这类运行时才知道长什么样的响应两边都套不上，走过去只能一层层建 `json::object`/`json::array`，建树和序列化各扫一遍，中间还留一堆临时节点。`JsonWriter` 换了个路子：容器嵌套状态记在一个 `std::array<Frame, 32>` 里（嵌套上限 32 层），不建树、不碰堆也不碰 PMR，`beginObject()`/`key()`/`value()` 直接把 wire 字节往外部 `std::string` 上追加，标量走 `std::to_chars`、字符串走现成的转义函数，全程零中间对象。`HttpResponse::jsonWriter()` 把它接到 `native().body` 上。三个入口的分工：`json()` 收手里已有的 `boost::json::value`，`jsonFrom<T>()` 收形状编译期就确定的 DTO（这条最快，纯字符串拼接链），`jsonWriter()` 收运行时才成形的——比建 DOM 快，比 `jsonFrom` 慢一点，代价是嵌套配对得自己管。几个实现上的取舍：返回值靠 C++17 保证的复制消除直接构造在调用方的对象里，所以 `JsonWriter` 干脆不提供移动构造（它内部存着指向 body 的裸指针，能移动反而是个坑）；`jsonWriter()` 调用时顺手清空 body、设 `Content-Type: application/json`（跟 `json()`/`jsonFrom()` 逐字节一致，不带 charset），并把 payload 标脏——writer 是绕过 `setBody` 直接改写 body 的，不标脏的话 dispatch 阶段那次 `preparePayload()` 会拿着旧的 `Content-Length` 提前返回，长度跟 body 对不上。使用契约单独提醒：writer 里的指针指向本响应 body 那个 `std::string`，所以别从临时响应上取（`auto w = makeResp().jsonWriter();` 这条表达式一结束临时对象就没了，w 指着已释放的内存），也别拿到 writer 之后把 response move 走再接着写，内容会写进被搬空的旧壳；一个响应只开一个 writer。顶层也只认一个值——写完第一个再写第二个，这次写会被直接丢掉、Debug 下 `assert` 挂掉（Release 下当没调），不然后面那块内容接上去就成了 `12{}` 这种非法 JSON，挡住的地方在 `beforeValue()`。误用兜底沿用 writer 那一套：Debug 下 `assert` 挂掉，Release 下当没调或者补个 null，至少不会踩内存。配套测试 `test_json_writer` 补了响应集成用例
- **集中式定时器 `TimerService`（`TimerService.h/cpp`）**：`hical::sleep()` 以前是就地造一个 `boost::asio::steady_timer`，3 万个协程同时睡 10ms 就是 3 万个 timer，每个都得走一遍注册和销毁的簿记。`IdleScanner` 早就用「per-io_context 单定时器 + 集中扫描」把这笔账省掉了，但那只管连接空闲超时，业务协程里的 `co_await sleep()` 还是一次一个。现在每条 io_context 线程建一个 `TimerService`，拿一个 `steady_timer` 配一个按 deadline 的小顶堆兜住该线程所有挂着的 sleep：堆顶变了才重新 `expires_at`，连着挂 N 个定时器时只有刷新最小值的那几次真动 timer，所以挂多少个定时器都只占一个等待操作。`HttpServer` 给每个 worker loop 各建一个，在目标线程上 `bindToCurrentThread()` 绑进 thread_local，`sleep()` 通过 `currentThreadTimerService()` 取服务（`async_initiate` 自定义启动，不额外多一个协程帧，move-only 的 awaitable 完成句柄裹一层 `shared_ptr` 才能塞进 `std::function`）；没绑服务的地方（客户端、单测里自己 new 的 io_context）照旧退回自己的 `steady_timer`，服务刚 shutdown 过的也走回退而不是直接返回——这里要是省掉挂起，accept 循环里的 `while` 就变成空转了。deadline 相同的按 id 排，先挂的先执行。取消只插一个标记，节点赖在堆里等它到期再顺手清掉（堆顶一定是到期最早的，取消堆顶不会让别的项提前，所以不用重挂 timer）；取消一个已经触发过的 id 也会留个没人清的幽灵标记，攒到比堆还大 256 个就按堆重建一次。`shutdown()`（析构里自动调）把没触发的回调连堆一起扔掉，之后 `schedule` 一律返回 `kInvalidId`，线程模型跟 io_context 一样单线程无锁。有两件事得如实说：一，本机 Windows/IOCP 上量到每次 `sleep` 从 ~2.7µs 降到 ~1.6µs，省的是注册/销毁那套簿记，**不是**「几万个内核定时器变成一个」——Windows 的 Asio timer 本来就在一个队列上排，那个说法只在 Linux 成立（一个 timerfd、一次 epoll_ctl，内核里一棵红黑树）。二，新的 `sleep` 没接 per-op cancellation：`SleepInitiation` 只把 handler 递进去，`cancellation_slot` 没往 `TimerService` 传，对挂着的 `co_await sleep()` 做取消，取消请求会被丢掉、人还是得睡满才醒。全仓 `cancellation_slot` 目前零命中，当下没人踩，以后要做「取消挂着的 handler」得先把这条补上。还有个自己踩的坑留一笔：`pendingCount()` 一开始是维护的计数器，`schedule` 加一、触发和取消各减一，可取消这条路判断不出那个 id 的节点还在不在堆里（取消一个已经触发过的 id，标记照样插得进去、照样按约定返回 true），于是白扣一次，之后再有个真定时器触发又扣一次，直接下溢成 `SIZE_MAX`（实测 18446744073709551615）。现在改成现数一遍堆（堆里一个取消标记都没有时直接返回堆大小），这个接口只有测试和诊断在用，拿一次 O(堆大小) 换掉一份会漂的账是划算的
- **中间件可以声明自己需要请求 body**：2.7.1 为了做慢 body 防护，把路由匹配和中间件都前置到了读 body 之前，无效请求不再白读 body，但 body 读取也被钉死成整条洋葱链的最内一环——验签类中间件（支付回调、Webhook、开放平台回调、SDK 服务端通知）恰恰要先拿到原始 body 才能验签，这下够不着了。现在补上 `useBody()` 系列重载（`HttpServer`、`MiddlewarePipeline`、`RouteGroup` 三处，异步和同步前后都有）：声明的条目会被排到 body 之后，链构建时在第一个声明者之前插一道 body 门，命中先把 body 读进来，不声明的条目维持原样、链结构逐字节不变。有个取舍得说清楚：门插在第一个声明者之前，所以声明者前面那批不声明的中间件跑的还是 body 之前，「无效请求不读 body」这层防护对它们照样成立；真正让出去的是「声明者及其后面那批中间件能在不读 body 时短路」——它们现在跑的时候 body 已经进来了。不过 404/405/超深路径这类无效请求压根走不到中间件链，在更早的阶段（前置 `resolveRoute`）就被拒了，所以那条「不读 body」的承诺没被动到，牺牲的只是「中间件自己拦掉一个请求、顺手省一次 body 读取」这种便宜。另一个代价是 body 门是 `hAsync`，会把它前后连续 Sync 中间件的合并截断，只有声明了 `needsBody` 的管线才付。最后说下它不解决什么：chunked 请求门里读到的是 `phr_decode_chunked` 解码后的实体载荷，不是线路原始字节，验签方要是按 wire 字节算的签名，chunked 传输仍然会验失败——这是解析层的语义，本次没碰
- **周期性任务 `addPeriodicTask()`**：`coSpawn` 是公开的，想自己起个轮询/清理协程不难，麻烦在生命周期——`HttpServer::stop()` 走 `releaseWork()` 温柔退出，刻意不调 `io_context::stop()`（那玩意会留一堆没 dispatch 的 completion 在 IOCP queue 里，然后 `~io_context` 暴力 destroy 协程帧，GCC MinGW 上直接炸），这套退出要求所有协程自然跑完 `run()` 才返回，外部协程只要手里还捏着个没 cancel 的 timer，关服就卡在那儿等。现在补了 `addPeriodicTask(name, interval, callback)`，`start()` 自动把每个任务起一个循环协程跑在 `baseLoop_` 上，`stop()` 自动取消定时器并让协程退出，调用方不用再管停止逻辑；周期语义是「上一轮 callback 跑完，再等一个 interval 才触发下一轮」，不是固定频率，某轮 callback 偶尔跑超了下一轮从这次结束重新计时、任务不会堆积；callback 抛异常会被接住记一条 ERROR 日志、继续下一轮，不会把整个任务带走。一个值得一提的实现细节：`stop()` 里的 `timer->cancel()` 是 post 到 `baseLoop_` 上执行的，不是直接跨线程 cancel——timer 操作不是线程安全的，而且协程大多数时候挂在 `async_wait` 上，跨线程 cancel 会和「协程重新 arm 定时器」的时序赛跑，万一 cancel 落在两次 `async_wait` 之间的极小空档就没人唤醒协程，`run()` 得干等满一个 interval 才退；放进 io_context 线程跟协程串行执行才躲得掉
- **协程 HTTP 客户端（`HICAL_WITH_HTTP_CLIENT`，默认 OFF）**：Hical 一直只有服务端，GameHub 这类要主动往别的服务推消息、或者反过来调别人接口的场景压根没抓手（roadmap P5 第 28 项）。现在补了一套协程 HTTP/1.1 客户端：`HttpClient` 管单条连接，`HttpClientPool` 按 endpoint 分桶复用，GET / POST 齐全，连接默认 keep-alive 复用，超时分「建连」和「单次请求」两档（默认 10s / 30s），HTTPS 复用现成的 `SslContext`——带 SNI，证书校验默认开着，证书链验不过、协议版本对不上、一般握手失败这几类分开报错码。解析响应**没引 Beast**，走的是 picohttpparser 的 `phr_parse_response` + `phr_decode_chunked`：跟服务端同源（服务端用 `phr_parse_request`），客户端和服务端共用同一套解析器，对畸形报文的行为天然一致，而且零新增第三方依赖。超时这个实现细节值得单说——用的是 `boost::asio::cancel_after`，但**每段 I/O 是按「离整段绝对截止点还剩多久」算的，不是每段各给一个「从此刻起 N 秒」**：否则对端接了连接后慢慢挤字节，每段都能在超时前踩回来，请求能被无限期拖着不返回；现在整段共用一个 deadline，慢速滴发的对端拖不出去。模块开关 `HICAL_WITH_HTTP_CLIENT` **默认 OFF**：这是个服务端框架，用不到客户端的用户不该为它多付编译时间。最后把现在没有的东西也讲清楚，别让人误判：不支持 HTTP/2，不跟重定向，没有 cookie jar，不做 range 下载和流式响应，连接池按 `host:port`（明文 / TLS 分开）分桶但**不做负载均衡**；1xx 中间响应也不处理，直接当没有 body 跳过，不会继续等最终响应
- **热路径优化可以复跑了**：新加 `bench_hot_paths`（参数路由命中/失败/405、静态路由对照、嵌套 JSON、首次表单解析）和 `bench_read_buffer`（借还 + 可写区复用），配 `scripts/compare_benchmarks.py` 交替跑旧/新两个二进制，每轮原始样本和 JSON 都留着，取中位数出结论。脚本先比两份二进制的 sha256，一样就直接拒跑，省得 include 路径写错、两边跑的是同一份代码还照着「没差别」往下推。但哈希不同只能说明这俩文件不一样，说明不了比的就是预期实现——所以每项改动还留了旧库上的行为证据：同一份用例挂到旧库，连接只落在一个 worker、空日志 flush 一直等到测试超时、DB 那个 mock 的扫描次数直接超界。两头对上才算数。耗时断言不往 CI 里塞，机器一抖就红，这东西本来就是给人看的。压测服务器的 gzip 级别和阈值也顺手改成从环境变量读，调参不用为 A/B 重新编一遍。

### Changed
- **HTTP/1.1 流水线响应攒成一条写**：一次 read 里拿到 N 个 pipelined 请求时，以前是处理一个写一个，N 次 `write_some`；HttpArena 的 pipelined 榜单上这边 4,851,267、Aegon 27,608,511，差的就是这笔「一个响应一趟 syscall」的账。现在 `handleSession` 的循环外多一个跨请求复用的 `std::string responseBatch`，正常 keep-alive 响应先按顺序拼进去，攒到该走的时候一次性写出去（先 `tryOptimisticWrite`，没写完再 `writeRemaining`，跟单响应同一套快路径）。难点全在「什么时候必须落地」：主出口是路径 A 阻塞读之前；此外头部没读全的那次读之前、100-continue 之前、等 body（Content-Length / chunked）之前、每条提前返回的错误响应（400/431/501/404/405）之前、以及把 socket 交给 WS/SSE 之前，都必须先把批发出去——漏一个就是响应留在服务端、客户端干等。批内顺序天然有序，因为处理本来就是串行的；文件响应和 chunked 响应自己往 socket 上写，所以它们之前先 flush、再单发，不跟批搅在一起。缓冲容量按几何倍数涨、不是一上来就占几 KB——只回一条响应就走的连接只占「一条响应」那么大；攒到 64KB 中途落一次盘，免得客户端狂灌时内存涨。单请求路径逐字节没变：批空、缓冲区里也没有下一个请求的字节时直接走原来的散射写，不多一次拷贝、不多一次分配、不多一次往返。硬证据是新加的 `responseWriteCount()`（默认不计数，要先调 `enableResponseWriteCount()` 打开——它要在每条响应上累加，而计数器是所有 worker 共用的一条 cache line，生产环境没理由为诊断付这笔钱）：`test_http_framing` 里一批 16 个 pipelined 请求改造前实测 16 次写，改造后 2 次；串行三条请求仍是严格 3 次
- **WebSocket 一次读里的多帧合成一次写**：以前 `receiveInternal` 解出一条完整消息就 `co_return`，调用方回写、回来再读下一条，一批 16 帧就是 16 个「读→回调→写」的完整往返。对着 Aegon 的榜单数据量过这个账：同样的 16 帧，它 1 次 recv + 1 次 send 拿到 6362 万 msg/s，我们 16 读 16 写只有 424 万，差 15 倍。现在读侧加了 `receiveBatch()` 把 `readBuf_` 里能解出来的完整帧一次跑完（半帧才停手，停手前先看缓冲里还有没有能交的，只有真只剩半帧才去 `ensureBytes` 读 socket），写侧在会话层开一个合批窗口：`beginBatch()` 到 `endBatch()` 之间 `send()` 系列只往连接级出站缓冲里追加，一批回调跑完才落地一次 `async_write`。`encodeFrame()` 从 `sendFrame` 里抽成纯追加编码，合批时直接写进出站缓冲、不经过 `frameBuf_`，顺带省一次拷贝；单帧路径（一批只有一条消息）还是一次写，没有多一次 flush 往返。几个必须交代清楚的坑：**合批窗口只包住回调执行期，挂起等数据那段不合批**——第一版把窗口套住了整个 `receiveBatch`，结果心跳 Ping 协程和 WsHub 广播塞进缓冲的帧没人刷，`HeartbeatPingSent` 直接挂死（客户端干等 ping、服务端干等消息），改成现在这样之后，解帧阶段产生的 pong 用一个独立的 `queueFrame()` 攒，并且在 `ensureBytes()` 开头（= 马上要阻塞读之前）先刷一次，保证「一批 ping 一次写」和「不扣别人的帧」两头都成立；**出站缓冲有 64KB 上限**，超了就中途落一次盘，否则客户端狂灌时内存会涨；**close 回帧延后到批末**，因为客户端得先收到批内响应的数据再收到关闭，抢跑会乱序。最后一个必须写进文档的行为变化：合批窗口里的 `co_await send()` 语义是「已入队」而不是「已经写到线上」，对端不收数据时背压信号会滞后一批才传回业务协程，要确保落地得自己 `co_await flushBatch()`。改造前后有硬证据：`test_ws_pipeline` 里那条 Prove-It 用例，改造前实测一批 16 帧打了 **17 次写**（16 次回显 + 1 次 close 回帧），改造后降到 2 次以内
- **压测的 `/json` 改成零 DOM writer**：`docker/HttpArena/src/main.cpp` 的 `/json/{count}?m=X` 原来走 `buildItems()` 建 `boost::json::object` 树再 `json::serialize` 遍历一遍，现在改成边算边往响应体里拼（`HttpResponse::jsonWriter()`）。这个路由的形状是运行时定的（`count` 来自路径、`m` 来自 query），用不了要编译期定形的 `jsonFrom<T>()`。改的是压测实现不是框架，输出与改前逐字节相同（`/json/100?m=2` 两边 md5 一致、16723 字节），所以 HttpArena 的校验器不会因为这次改动判失败。顺带量出一个数：单看序列化这一段，`count=50` 从 59.2µs 降到 14.2µs（4.2 倍），和「json-comp 只有 Aegon 27%~43%」那个归因对得上——DOM 建树确实是这条路径的大头
- **CMake 最低版本提高到 3.28**：同步源码构建、包消费测试、Hical 基准程序及安装文档的最低要求；显式关闭未使用的 C++ Modules 自动扫描，避免新版 policy 引入额外扫描工具依赖。
- **主 CI 使用 CMake 4.x**：Linux/MSVC 和中间件 profiling 固定使用 4.4.3，MSYS2 校验其原生包为 4.x；新增 GCC + CMake 3.28.4 矩阵项，执行完整构建、测试及 TLS 证书检查，验证最低版本兼容性。

### Fixed
- **关服改成「谁的东西谁关」**：`stop()` 以前是站在 base 线程上，把每个 acceptor 关掉、再把每个 `IdleScanner` 的链表也 `closeAll()` 一遍——可扫描器是各 worker 线程在跑，`scan()` 正遍历着同一条链表，主线程这边删、worker 那边注销，`IdleScanner` 本身是按单线程无锁设计的，这么跨线程动它就是裸奔。现在 acceptor 的 `close` 投到各自 executor，worker 的扫描器也 post 回自己线程去 `closeAll + stop + shutdown`，base 只管自己那条。另外补了个洞：`stop()` 之后才轮到执行的会话，以前会照常注册进已经关掉的扫描器，然后再挂一个读或等 TLS 握手，谁也叫不醒它——现在 `handleSession` 进门先看 `running_`，停了就 `co_return`，socket 由守卫关掉。
- **最少连接数分发这回真的在分了**：`EventLoopPool::getNextLoop()` 一直按各 loop 的 `connectionCount()` 挑最闲的那个，可 HTTP 这条路径从来没调过 `incrementConnections()`，计数器永远是 0——`getNextLoop()` 回回挑 `loops_[0]`。所以 Windows 这种单 acceptor 平台上 `ioThreads` 开 3 个 4 个都白开，连接全堆在第一个线程上。现在 accept 成功就先占住目标 loop 的计数，占位守卫 `ConnectionReservation` 跟着协程帧一起走，会话正常结束、TLS 包装抛异常、投递不上、WS/SSE 升级后退出，这几条路都只归还一次。占位放在 accept 处还有个额外好处：下一轮 `getNextLoop()` 立刻能看见这次分发，不会因为会话还没被调度、计数还没涨就重复挑同一个。测试是挂 12 条 keep-alive 长连接看实际跑在几个线程上，连接上限和优雅关服的旧行为没动。
- **DB 连接池的空闲回收不再自己转自己**：`ping()` 会 `touch()` 刷新 `lastActiveTime()`，所以关掉健康检查、或者健康检查间隔比空闲超时还长的时候，那几个保底连接的时间戳就一直躺着不动。旧代码只看 `idle_.empty()`，只要池里还剩一个就按「最老那个 + `idleTimeout`」算下次唤醒时间——可保底连接被 `minConnections` 挡着不许回收，算出来的时刻早就过去了，`expires_at` 立刻到期、醒过来、移除循环第一轮就被 `remaining <= minConnections` 拦住、再算出同一个过去的时刻，IO 线程就这么空转到天荒地老。现在池里没有「多余」的连接（`idle_.size() <= minConnections`）就老实按 `idleCheckInterval` 睡一觉，有多余连接时照旧按最早到期时间回收。
- **异步日志的 `flush()` 会等到自己那批落地**：以前 `flush()` 塞个 promise 就 `wait()`，可后台线程的等待条件是 `!curBuf_.empty()`——一行日志都没写的时候它根本不会醒，空日志上刷一次就死等到底。现在等待条件加上了 `!flushRequests_.empty()`，没日志也能醒。顺手把兑现时机也挪对了：以前写完盘回到锁里，把当时 `flushRequests_` 里的 promise 全 `set_value()`，赶在写上一批的过程中新入队的 flush 会被提前确认掉。现在数据和 promise 在同一把锁里一起 swap 成一个批次，这批写完、`logFile_.flush()` 之后才兑现这一批的 promise，下一批的日志安心等下一轮。这里的「刷新」还是原来 `LogFile::flush()` 那个意思，不承诺落到磁盘。
- **乐观同步写命中短写时会把已经发出去的字节重发一遍**：`tryOptimisticWrite` 原来是「`write_some` 没一次写完就回退 `async_write` 整段」，这个约定是错的——非阻塞 socket 上 `send()` 短写（返回 `0 < n < len` 且无错误码）是 POSIX 允许的合法行为，而 `async_write` 是从 buffer 起点重发的，已经出去的 K 字节会被对端按序再收一遍，HTTP 流就坏了。≤512B 的小响应一直带着这个隐患（命中概率低），这轮给 >512B 的大 body 加 2-iov 快路径时会把它放大到几 KB~几 MB 的响应上，顺手一起修了：`tryOptimisticWrite` 带出已写字节数，新增 `writeRemaining()` 从偏移接着发，9 个单 buffer 调用点统一成同一语义。同一轮还有两处小优化：pipelined 残留数据不再先 `memmove` 到缓冲区开头再存进 `pipelineSpill`，直接从原位置 assign（每个 pipelined 请求少一次拷贝，三条分支逐条验证过等价）；WebSocket 的写锁在没人排队时不再空调 `cancel_one()`（省的是 timer 队列那把互斥锁，不是系统调用）
- **HTTP 请求边界校验**：在路由、中间件、`100 Continue` 和 body 读取前严格校验 `Content-Length`，拒绝空值、非法字符、溢出、逗号列表及冲突的重复值，相同的重复长度仍可接受。拒绝 `Transfer-Encoding` 与 `Content-Length` 并存、重复 TE 字段、HTTP/1.0 TE、过时折行和非法 chunked 编码链；未实现的前置 transfer coding 返回 501。所有拒绝响应均关闭连接，防止残留数据被解释为下一条请求。
- **关服遍历连接集合时被 close() 同步删元素**：`TcpServer::stop()` 挨个遍历 `shard.connections` 调 `conn->close()`，而 `close()` 在连接所在 loop 线程内会同步走到 `handleClose` → `onClose` 回调 → `removeConnection` → `shard.connections.erase(conn)`，正被遍历的元素当场被删，迭代器失效，下一轮读它就是 use-after-free。Valgrind job 在 `TcpServerTest.WithIoPool` 上抓到了这条（`Invalid read of size 8`），本线程直调和 post 到目标 loop 两个分支都有。现在都改成先拷一份连接快照再关——元素是 `shared_ptr`，拷贝顺带把引用计数兜住。补了两条活连接下关服的回归用例。

### Performance
- **参数路由等匹配成功了才造参数字符串**：`matchParamPath` 以前边匹配边 `emplace_back`，128 条的参数路由表配一次 404，前半段对上的候选各造一次 `std::string` 再全扔掉；405 检测和 `exists()` 更冤，纯粹问一句「有没有」，参数字符串造出来当场丢。现在匹配阶段只把名字和值的切片记进一个定长数组（段数上限本来就是 32，数组 `ParamCapture[32]` 封顶），整条路径对完了再一次性 `reserve` + 造字符串。只判断的调用连这个数组都不写。解码后的生命周期、重复参数取最后一个、路由优先级、长度上限这些语义全没动，改的只是「先判后造」。
- **嵌套 DTO 不再一层层套临时字符串**：`compileTimeToJson` 以前碰到嵌套结构就递归调自己，每层生成一个 `std::string` 再 `append` 到外层——两层就是两个中间串、两次拷贝，嵌套越深越亏。现在把「往缓冲区里写一个对象」抽成 `objectToJsonBuffer`，嵌套对象和 `vector<DTO>` 直接往同一个 `FixedBuffer<512>` 里接着写，中间串没了。别误会成整个 API 零分配：返回的 `std::string` 还是自己持有一份结果，512B 以内省的是「不额外走堆」和「不套中间串」，不是「一个字节都不分配」。
- **表单第一次解析不再抄一份 body**：`parseFormParams()` 里原来是 `auto b = body()`，`body()` 返回 `const std::string&`，`auto` 一脱手就是一整份拷贝——传个大表单，首次 `formParams()` 得先原样复制一遍 body 才算。改成 `const auto&` 直接引用请求自己那份，`parseUrlEncoded` 收的本来就是 `string_view`，重复字段、百分号解码、共享缓存这些行为一点没变。
- **读缓冲不再每次借还都清空重零填充**：`ReadBufferPool` 以前借的时候 `clear()`、还的时候也 `clear()`，HTTP 那边紧接着 `resize` 回 8KB——`std::string` 一扩容就把这 8KB 逐字节写成 0，然后马上被 `memcpy` 覆盖掉，每请求白烧一遍。现在加了 `acquireForRead(size)`：池里不再 `clear()`，改成按需 `resize`，尺寸没变时 `resize` 什么都不写，直接拿现成的可写区。代价是缓冲区里会留着上一个请求（还可能是别的连接）的字节，所以 HTTP 这边严格只按 `bufUsed` 解析，一个字节都不多看。原 `acquire()`「返回空字符串」的契约原样保留，老调用方不受影响。
- **WebSocket 单帧路径的协程帧和内存足迹清理**：合批上线之后 echo-ws-pipeline 涨了 758%，但同一家族的单帧 echo 掉了 4~7%（512 → −4.3%、4096 → −4.7%、16384 → −6.8%），当时的归因指向 `receiveBatch` 的判断链和 `beginBatch`/`endBatch` 的标志位。逐行核对改造前后的单帧执行路径，这个归因站不住：判断链每帧只多几次比较加一次 `push_back`（载荷 ≤15B 时多一次 SSO 拷贝），合计 5~10ns，约 0.3%~0.5%，差一个数量级。真正多出来的是**协程帧层数**——单帧场景从 7 帧涨到 11 帧，多的是 `dispatchMessage`（协程 λ）、`queueFrameLocked`、`flushBatch`、`writeBatchLocked` 四层。关键在于协程帧在函数被调用那一刻就分配了，`if (writeBatch_.empty()) co_return` 这种守卫写在函数体里救不了它，省下的只是循环不是帧。另外「连接越多掉越多」是另一码事：`handleWebSocket` 里那个 `batch.reserve(16)` 是每连接的局部变量，连接一连上就堆分配 16×40=640B，16384 连接是 +10MB 常驻，而单帧 echo 一批只有一条。这轮做掉三件：删掉 `dispatchMessage` 协程 λ，`onTypedMessage`/`onMessage` 的分支判断直接写进 `for (const auto& msg : batch)` 循环体（每消息 −1 帧）；去掉 `reserve(16)` 让 vector 自然 1→2→4 增长（每连接少 640B，pipeline 场景多两次 realloc 可忽略）；公共 `receiveInternal()` 的 `endBatch()` 前面加 `hasPendingBatchWork()` 守卫，没攒下 pong、也没有待补的 close 回帧就不调（这条对 echo-ws 本身没用，echo 场景缓冲恒非空，收益在自管 WS 循环的接收侧——那条路根本没进过批窗口，拿不到任何合批收益，原来每消息白付一次协程帧，是纯损失）。**「单帧快通道」没做**：它只能省掉 `queueFrameLocked`/`flushBatch`/`writeBatchLocked` 三帧里的一帧半（`dispatchMessage` 和 `endBatch` 还在），代价是两套写路径——close 回帧保序得另写一遍，同一 handler 在 pipeline 和单帧场景表现不同，测试矩阵翻倍，而且写行为会变成「取决于对端 TCP 怎么分帧」，长期维护负担和收益不成比例。改成把批路径的帧数压回改造前水平，单一写路径，零语义分叉。**还有一处看着能省、实际不能省**：`handleWebSocket` 循环末尾那次 `endBatch()` 和 `receiveInternal()` 里那处长得很像，但千万别照着加同一个守卫——`endBatch()` 第一行就是 `batching_ = false`，跳过它 `batching_` 会一直卡在 true，下一轮 `receiveBatch` 挂起等数据的那几毫秒里，心跳 Ping 和 WsHub 广播会被塞进出站缓冲而不是直发，`HeartbeatPingSent` 那类用例直接挂死。代码里留了注释，别当成废话删掉。**收益这事得如实说**：动手前先做了 A/B 复测（两份二进制先比 sha256 确认不同，4096 和 512 两档各 6 对交替跑），结论是 4096 档偏新版快、512 档偏旧版快，两档方向相反，回退不成立——这是噪声的签名。但两档的分辨力都不够（配对差值离散度是差值中位数的 13~15 倍），严格说只能得出「这个环境测不出这个量级的差异」，不能得出「差异不存在」。所以这几项改动的性质从「收回性能回退」降级为「清理无用的协程帧和内存足迹」，收益无法用本机数据验证，改与不改按「改动本身是否让结构更好」来判断：做掉的三项各有独立的正确性理由，不依赖性能数据。`sendFrame` 合批分支内联和 `endBatch` 内联落盘这两项动热路径又没有数据支撑，暂缓；`writeCount_` 改 opt-in、批窗口内 append 免锁这两项，收益与风险不成比例，本轮不做。改完得复跑 A/B，否则「改了、没测、以为有收益」比不改更糟。

## [2.7.1] - 2026-10-12

### Added
- **SSL/TLS 连接接通**：`HttpServer::enableSsl(certFile, keyFile)` 2.7.0 就有，但一直是个空壳——只把 `sslCtx_` 建起来，`acceptLoop` 压根没读它，accept 到的 socket 从不包成 `ssl::stream`，所以「启用 SSL」之后跑的其实还是明文。现在 `acceptLoop` 看 `sslCtx_` 非空就包一层 `ssl::stream<tcp::socket>` 再交给会话，`handleSession` 改成模板，按 `IsSslStream` trait 用 `if constexpr` 在编译期把明文和加密分开。明文那条照旧走乐观同步写；SSL 连接握手失败直接断掉，响应一律走 `async_write`，不去碰底层 fd，免得把 OpenSSL 的状态机搞坏。加密连接下 WS/SSE 升级编译期就不实例化（用不了）。`IdleScanner` 的 `Entry` 统一存 `next_layer()` 拿到的底层 `tcp::socket*`，关掉它足以让挂起的 `async_handshake` 报错退出，所以握手这段时间也归空闲超时管。SO_REUSEPORT 多 acceptor 那条路径同样处理
- **SSL 测试证书改成脚本生成**：`scripts/gen_test_certs.py` 现场签一套，不再往仓库里塞固定证书。CI 里六个跑 ctest 的 job 都会跑 SSL 用例；置位 `HICAL_REQUIRE_SSL_CERTS` 时证书缺失直接 FAIL，免得用例悄悄跳过，CI 却还是绿的
- **C++26 反射注解框架**：新增 `MetaAnno.h`（注解三阶段处理器框架 + 内置 JSON 注解 `json_ignore`/`json_rename`/`json_reset`/`json_required`/蛇形驼峰互转）、`MetaSchema.h`（JSON Schema 类型特化，覆盖基本类型/optional/array/枚举/union/variant）、`CollectMember.h`（继承链成员收集，两层过滤名字二义与菱形非虚继承子对象二义）、`CTConv.h`（编译期命名风格转换）。注解的分派从「标准属性字符串匹配」改为「注解值（`[[=...]]`）+ `requires` 重载检测」，用户可为自定义类型增量提供重载，类型不匹配的成员自动跳过。配套示例 `examples/reflection_server_26.cpp`，配套测试 `test_ct_conv`/`test_meta_anno`/`test_meta_schema`/`test_collect_member`（后三者需编译器支持 C++26 反射，否则 GTEST_SKIP）
- **C++26 反射特性检测阈值更新**：`Reflection.h` 的检测宏从 `202306L` 提到 `202506L`，并补 `#include <version>`（`__cpp_lib_reflection` 定义在 `<version>` 中）
- **HttpServer 补 `use(SyncBeforeHandler)` 系列重载**：`makeJwtAuthMiddleware`、`makeRateLimiterMiddleware` 这类返回 `SyncBeforeHandler` 的中间件以前只能塞进 `MiddlewarePipeline`，直接 `server.use(makeJwtAuthMiddleware(...))` 编译不过。现在 `HttpServer::use` 补齐了 `use(SyncBeforeHandler)`、`use(SyncBeforeHandler, SyncAfterHandler)`、`use(name, SyncBeforeHandler, SyncAfterHandler)` 三个重载
- **`use(SyncAfterHandler)` 重载补齐**：`makeHelmetMiddleware()`、`makeGzipCompressionMiddleware()` 返回的是 `SyncAfterHandler`（只有后置、没有前置），而 `HttpServer::use`、`RouteGroup::use`、`MiddlewarePipeline::use` 以前都没有只吃 after 的重载，照文档写 `server.use(makeHelmetMiddleware())` 就是编译不过，只能绕成 `server.use(nullptr, makeHelmetMiddleware())` 或者包一层协程 lambda。现在三个入口都补了裸 `SyncAfterHandler` 重载，`MiddlewarePipeline` 和 `HttpServer` 还各多一个命名版 `use(name, after)`（`RouteGroup` 那三个重载本来就没有命名版，保持一致没加）。注意多个 after 之间按注册逆序执行——洋葱模型里后注册的更靠内，先退出
- **`HttpServer::listen()` 指定监听地址**：以前监听地址写死在 `start()` 里（`tcp::endpoint(tcp::v4(), port)`），只能全地址监听，想只监听本机回环或某块网卡做不到。现在监听地址存成员，并补了 `listen(const asio::ip::tcp::endpoint&)`、`listen(const std::string& ip, uint16_t port)`、`listenAny(uint16_t port)`（绑回通配 `0.0.0.0`，可覆盖之前设过的地址）三个入口（`ip` 非法抛 `boost::system::system_error`），另加 `endpoint()` 读回监听地址。三者都须在 `start()` 之前调用，之后调用抛 `std::logic_error`，与 `router()`/`use()` 一致。原有构造函数、`port()`、SO_REUSEPORT 多 acceptor 路径行为不变
- **`HttpServer` 默认构造函数**：新增 `HttpServer()`，等价于 `HttpServer(0, 1)`——端口 0 由系统分配（`start()` 之后绑的是随机端口，不是固定值）、单线程，配合 `listen()` 就能「先建对象、再配监听地址」，不必在构造时先定下端口。原有的 `HttpServer(uint16_t port, size_t ioThreads = 1)` 未改动，因此 `HttpServer(80)` 这类既有写法行为不变。配套测试 `test_http_server` 补默认构造用例（端到端跑通）
- **HttpArena bench 服务器改双实例（明文 + TLS）**：8080 跑明文、8081 跑 TLS，抽了个公共路由注册函数让两个端口挂同一套端点，顺手补了 `POST /echo` 回显 body。`meta.json` 新增 `8gbit`、`json-tls` 两个测试。TLS 端口是「有证书才启用」——`/certs` 由官方 runner 挂载，没有就退回纯明文。TLS 实例的 worker 线程数跟明文一样走 `detectCpuCount()` 取 cgroup 核数：一开始写死 2 个线程，8gbit 的 cpuset 明明给了 64 核却只用上 2 核，AES-GCM 加解密跟不上 5 万 req/s，rate 掉到 0.82，现在默认吃满 cpuset，仍可用 `HICAL_TLS_THREADS` 手动覆盖
- **压测集加上 libuvcpp（第七家）**：`benchmark/libuvcpp/` 走它自带的 webapp 路由 + 4 条事件循环，Linux 上靠 SO_REUSEPORT 让内核分流。中间件那五个场景全删了——只有 Hical 和 Drogon 有等价的运行时协程中间件，其余四家是 `std::function` 模仿的，摆一起比不出东西。顺带修了 cpp-httplib 侧默认关着的 `TCP_NODELAY`：它的响应分两次 write，被 Nagle 和延迟 ACK 钉在 ~40ms，之前测出来的 82 QPS 测的是 Nagle 不是框架，打开后 66443（808 倍）。压测输出目录统一到 `output/` 并自动创建
- **`recommendedMaxConnections()` 支持按 TLS 估算**：新增 `recommendedMaxConnections(size_t availableMemoryMB, bool isTls)` 重载。`ssl::stream` 一构造出来就 eager 分配两个 17KB 的 TLS 记录缓冲（Boost 的 `stream_core`，跟收发数据与否无关），空闲 TLS 连接比明文多占约 34KB。原来的推荐值按每连接 16KB 估（明文口径），拿它给 TLS 配内存会低估约 2.6 倍。原签名的行为不变

### Fixed
- **CTConv 缺 `<charconv>`/`<system_error>` 导致默认构建失败**：`CTConv.cpp` 被无条件编进 `hical_core`，但其头文件没有包含 `std::to_chars`/`std::errc` 所在的标准头，在 GCC 15 上直接编译报错（写这份代码的编译器因间接包含而未暴露）
- **反射路径的构建接线补齐**：`HICAL_ENABLE_REFLECTION=ON` 之前只打开了 `HICAL_HAS_REFLECTION` 宏，没给编译器加 `-freflection`，等于开关拨了但反射实际不启用；而这个选项还对所有语言生效，C 源文件也被带上 `-freflection` 直接报错，现在限定只对 C++。另外修了 `MetaAnno.h`/`CollectMember.h` 里 `M` 作用域与 `splice` 被换行拆开、GCC16 下必现的两处编译错误，以及测试里 `HICAL_HAS_REFLECTION` 写在守卫之前未定义、导致整组用例永远跳过
- **405 检测漏了通配路由（外部可观测的契约变化）**：`Router::resolveRoute()` 的 405 检测以前只查静态路由和参数路由，通配路由不参与，所以 `get("/*path", ...)` 这类注册对 POST/HEAD 一律回 404，正确的行为是 405 + `Allow` 头。现在通配路由和另外两类一起收集允许方法。顺带修了 `Allow` 头重复列方法的问题——静态路由和通配路由都注册了 GET 时会吐出 `GET, GET`，改成用方法位掩码去重后一次性拼串。`examples/static_server` 用的就是 `/*path` 模式，变化最直接
- **profiling 模式下 Sync 中间件被整条丢弃**：开 `HICAL_ENABLE_MIDDLEWARE_PROFILING=ON` 时 `MiddlewarePipeline::build()` 按 `vector<MiddlewareHandler>` 搭统计链，而 `hSync` 条目根本没有 handler 可挂，于是被整条从链里丢掉——`makeJwtAuthMiddleware`、`makeRateLimiterMiddleware` 这类 `SyncBeforeHandler` 直接不执行，认证和限流静默 fail-open。这不是「不计时」，是「不跑」。现在检测到 Sync 条目就回退到不丢条目的普通链并记一条 WARN 说明本管线 profiling 关闭，`middlewareStats()` 对这类管线返回空 vector
- **SSL 握手期间的连接不受空闲超时约束**：`handleSession` 里 `IdleScanner` 的注册排在 `async_handshake` 之后，握手这段窗口里连接既不在扫描链上、也没有独立超时，所以客户端做完 TCP 三次握手后一直不发 ClientHello 就能把连接和 fd 长期占住，只受 `maxConnections_` 封顶（默认 10000）。现在注册提到握手之前，停滞的握手会被普通空闲超时按 `idleTimeout_` 回收。`IdleScanner` 本来就打算覆盖握手——`IdleScanner.h` 里写着「关掉底层 socket 足以让挂起的 `async_handshake` 报错退出」——只是注册顺序放晚了
- **定时器/协程测试硬等固定时长导致 CI flaky**：`AsioTimerTest`、`CoroutineTest` 里有 5 个用例在 CI 上老挂，根因就是「硬等固定时长再断言」——runner 一忙，定时器触发加协程恢复这一串还没跑完，断言已经执行了，必挂。改成轮询到条件成立（最多 5 秒）。`CancelRepeating` 顺带修了个 race：快照和 `cancel()` 之间又插进来一次触发
- **MSVC C4324 对齐警告刷屏**：`MemoryPool.h` 的 `alignas(64) AlignedCounter` 和 `GenericConnection.h` 的 `alignas(64)` 成员会让 MSVC 报「structure was padded due to alignment specifier」，旧日志里一共刷了 104 次（MemoryPool.h 80 次 + GenericConnection.h 24 次）。这是刻意的 false sharing 优化，警告纯属噪音，就在头文件里就地按掉，没做成 CMake 的 PUBLIC 开关，免得传播给下游

### Changed
- **反射注解命名空间收敛到 `hical::anno`**：`json_ignore`/`json_rename`/`json_reset`/`json_snake_to_lowerCamel` 等注解常量从顶层 `hical::` 移入 `hical::anno`，与路由注解 `hical::anno::route` 归到一处。**迁移**：`[[=hical::json_ignore]]` → `[[=hical::anno::json_ignore]]`
- **`toJsonSnakeCase()` 移除（破坏性）**：改用类级注解 `[[=hical::anno::json_snake_to_lowerCamel]]`，风格转换由注解驱动
- **反射路径 `fromJson` 缺字段语义对齐 C++20 路线（破坏性）**：缺字段默认跳过，只有标了 `[[=hical::anno::json_required]]` 的成员才报错。此前的实现用 `boost::json` 的 `at()`，对**任何**缺失字段都抛异常，PATCH 语义的部分字段 payload、老客户端少发字段、DTO 里的 `std::optional` 成员全部中招
- **`jsonSchema` 的 `required` 判定（破坏性）**：默认所有成员进 `required`，`std::optional` 成员（生成 `nullable: true`）豁免，显式标 `json_required` 的强制进入
- **路由注解语法（破坏性）**：`[[hical::route("/x", "GET")]]` 变为 `[[=hical::anno::route.get("/x")]]`。旧写法是标准属性，新实现只认注解值，写旧语法不会报错但路由不注册（表现为 404），迁移时注意
- **慢 body 防护：无效请求在读 body 前直接拒绝**：以前请求 headers 解析完会先整段读 body、再走路由匹配，所以带大 body 的无效 uri、方法不匹配（405）、超深路径都得先把 body 吃进内存才报错。现在把路由匹配前置到读 body 之前，这几类请求在读 body 前就能直接回 404/405/400，body 一字不读，省掉把无效请求的大 body 白读进内存的开销
- **中间件前置到读 body 之前**：认证、限流这类拦截型中间件以前是在 body 读完之后才跑的，无效请求光是为了塞满中间件需要的 body 就得先把全部数据读进来。现在中间件在 body 之前执行，中间件只看到 header（`req.body()` 此时为空），被拦截的请求 body 一字不读；字段级 body 校验下沉到 handler 自己负责
- **header 超限判断改用「解析长度」**：TCP 是流式的，headers 读完后缓冲区里可能还粘连着 body 残留，之前拿缓冲区总长当 header 大小去跟上限比，粘连 body 一多就把正常请求误判成 431。现在改用 picohttpparser 返回的 header 实际字节数来判断，只有 header 真的超限才回 431
- **acceptLoop 两条 acceptor 路径合并**：普通 `async_accept` 那条和 SO_REUSEPORT 那条里，「设 `no_delay` → 按 `sslCtx_` 决定包不包 `ssl::stream` → `coSpawn` → 标记移交成功」是复制粘贴的两份，合并成一份，行为没变
- **`RequestHeaders` / `NativeRequest` 变成 move-only（破坏性）**：`RequestHeaders` 加了用户定义的移动语义，隐式拷贝构造 / 赋值随之被删除，`NativeRequest` 里含它，所以也一并变成 move-only。如果你的代码里有 `auto n = req.native();` 这类值拷贝，要改成 `auto& n`。仓内没有这种用法，编译验证过。这样改是故意的——这种零拷贝视图类型拷一次就是 2KB，能在编译期拦下比运行期悄悄拷更合适

### Performance
- **404/405 路径判定不再线性扫描全部路由**：`Router::resolveRoute()` 落到 405 收集段时得遍历「其他 method 的所有路由」才能判断该报 404 还是 405，参数路由和通配路由两段各自线性扫一遍，路径压根没注册过也照扫不误（静态路由那段早就有 `staticPathMethods_` 反向索引，是 O(1)）。现在按路径首段建了三张掩码表——首段字面量映射、首段可为任意值的动态掩码，外加星号落在段内时的首段前缀表——先算出「哪些 method 有可能匹配」，为空直接 404，不空才扫，而且首段对不上的 method 整组跳过。命中路径在更早的地方就返回了，源码逐字节未动
- **请求分发骨架去掉一次堆分配和一个协程帧**：`RequestDispatchContext` 的 `tailHandler` 从 `std::function` 换成「函数指针 + `void*`」。原来那个闭包按引用捕获三个东西（`readRequestBody` / `resolveResult` / `this`）共 24 字节，超过 libstdc++ 的 `std::function` 内联缓冲上限（16 字节），所以每个带中间件的请求都要走一次 `operator new` / `delete`（MSVC 的内联缓冲是 48 字节，不受影响）。同一次改动里 `runInternalDispatch` 从协程降级成普通函数，`HttpServer` 里包它的 finalHandler lambda 也跟着去掉了协程化。三处加起来，每个带中间件的请求省一次堆分配、最多两个协程帧
- **`MiddlewarePipeline::execute(req)` 去掉转发协程帧**：这个函数唯一的活是把请求转发给 `cachedChain_`，却因为写成了协程，让每个带中间件的请求白搭一个协程帧。去掉 `co_return co_await`、直接 `return` awaitable 就行，语义不变
- **Connection 头预扫 upgrade，`isUpgrade()` 不再重复扫描**：慢 body 防护让 `isUpgrade()` 的调用点从 1 处变成 2 处，而它的实现是从头线性扫一遍 header 找 `Connection`（实测每个请求约 24ns）。其实 `Connection` 头在解析阶段 B 就扫过了（keep-alive 判定用的就是那次预扫结果），现在顺手把 upgrade 也判掉存进 `NativeRequest::upgradePreScanned`，`isUpgrade()` 优先读这个标志。字段用 `std::optional<bool>` 是为了区分「没预扫过」（比如手工构造的 `NativeRequest`，回退到原来的线性扫描）和「预扫过但没有 upgrade」，保证既有行为不变
- **`RequestHeaders` 每个请求少碰 4KB 内存**：它的 `entries_` 是 `std::array<Entry, 64>`（2048 字节），原来一个请求路径上被完整碰了三遍——`NativeRequest nativeReq;` 默认构造清零一次、`HttpRequest result;` 再清零一次、`fromParsed` 里 move 赋值又整块拷一次，加起来约 30ns，而且跟实际有几个 header 完全无关。现在：用匿名 union 包住 `entries_`，默认构造不再碰它；`RequestHeaders` 加了自定义 move，只搬有效的 `size_` 个元素，不再整块 2KB 地拷；`HttpRequest` 加了私有构造函数直接吃 `NativeRequest&&`，`fromParsed` 直接 move 构造 `req_`，不再「先默认构造再赋值」。实测 `fromParsed` 从 59.5ns 降到 40.9ns，纯构造 `RequestHeaders` 从 12.3~15.1ns 降到 1.5~1.6ns

## [2.7.0] - 2026-09-21

### Added
- **HttpRequest 获取对端地址**：`HttpRequest::peerAddr()` 返回客户端对端 `InetAddress`（`toIp()`/`toIpPort()`/`port()` 自取），`InetAddress` 新增 `isValid()` 判断地址有效性。连接层 `handleSession` 在连接建立时取一次 `remote_endpoint()` 注入到本连接所有请求，handler、中间件、WS/SSE 握手链路都能拿到真实对端地址（[#16](https://github.com/Hical61/Hical/issues/16)）
- **PostgreSQL 后端（libpq）**：新增 `PgsqlConnection` + `PgStmtCache` + `PgSocketAdapter`，用 libpq 的 `PQexecPrepared` 做服务端预编译参数化查询，接入 `DbConnectionPool` 走同一套协程连接池/事务/慢查询日志体系。`backend()` 返回 `"pgsql"`，构建用 `-DHICAL_WITH_DATABASE=ON -DHICAL_WITH_PGSQL=ON`。与 MySQL 三处语义差异需注意：占位符用 `$1/$2`（不是 `?`）、自增主键必须 `INSERT ... RETURNING id` 才拿得到 `insertId`（PG 无 `last_insert_id()`）、`DbConfig::charset` 字段对 PG 无意义。配套示例 `examples/pgsql_example.cpp`（[#5](https://github.com/Hical61/Hical/issues/5)）
- **HttpArena bench 服务器接入 PostgreSQL**：`docker/HttpArena/src/main.cpp` 补上 `/async-db` 异步查询，走 `DbConnectionPool` 连接池，`DATABASE_URL` 五元组解析、懒连接，PG 未就绪时返回空结果不 crash。查询对齐 HttpArena 官方 async-db 协议：查 `items` 表按 `price` 区间过滤，响应补全 `id/name/category/price/quantity/active/tags` 字段，`count` 返回条数，`min/max` 不 clamp。`CMakeLists.txt` 新增 `HICAL_BUILD_HTTPARENA` 联动开启 DB/PGSQL 编译，`Dockerfile` 补装 libpq
- **HttpArena bench 服务器 /delay 异步端点**：新增 `GET /delay/{ms}`，协程 `sleep` 等待不阻塞事件循环，对齐官方 async 测试（验证 32K 并发挂起的异步调度模型）
- **HttpArena bench 服务器 WebSocket 多帧 drain 测试**：`tests/test_ws_pipeline.cpp` 一次 write 16 帧、逐条回读校验，覆盖「单 read 多帧 drain」正确性

### Fixed
- **RateLimiter 默认限流 key 失效**：默认 key 提取之前读 `"hical.remote_addr"` 请求属性，但连接层从未注入该属性，导致所有请求共享一个桶（限流形同虚设）。改为优先取 `peerAddr()`、无效时回退 `X-Forwarded-For`、再兜底 `"global"`

### Changed
- **移除 `kRemoteAddrKey` 常量**：`"hical.remote_addr"` 属性键随上一条修复退场。此前它只被 RateLimiter 默认 key 提取读取，从未有连接层写入，属于半成品接线；现在对端地址走 `peerAddr()` 一等接口，不再用魔法字符串属性传递
- **DbResult 行数据扁平化（破坏性变更）**：`rows` 字段移除，行数据改为扁平存储 + `RowProxy` 代理。`result[i][j]` 下标写法保持不变（返回 `const std::string&`），但直接访问 `result.rows`（如 `for (row : result.rows)`）的代码要改成 `for (i : result.size()) result[i]`，用 `DbResult{.rows=...}` 聚合初始化的也要改成 `DbResult::fromRows(...)`。新增 `nfields()`、`fromRows()`、`fromDml()` 便捷接口
- **HttpArena meta.json 补声明与框架定位**：`docker/HttpArena/meta.json` 的 `type` 从 `engine` 改为 `emerging`（自研框架定位，进入框架联赛），补 `completeness` 四维声明（routing/middleware/request/response 全 true）；`tests` 新增 `echo-ws-pipeline`、`echo-ws-limited`、`async`、`async-db`、`latency-500k-8cpu` 五个 profile

### Performance
- **PG 后端 socket 桥接复用**：`PgSocketAdapter` 从每个 query 函数里的临时对象提升为连接级成员，连接建立时 `emplace` 一次、后续查询复用，消除每次 SQL 都重建平台等待资源（Windows 的 WSACreateEvent + object_handle、POSIX 的 stream_descriptor）的开销
- **DbResult 扁平化减少堆分配**：行数据从 `vector<vector<string>>` 改为扁平 `vector<string>` 存储，消除每行一个 vector 的堆分配，大结果集下少 N 次 malloc
- **手写数字解析换 from_chars**：affectedRows 和 insertId 的逐字符解析换成 `std::from_chars`，顺带修了原 `count*10` 累加的溢出隐患

## [2.6.8] - 2026-08-09

### Added
- **CompileTimeJson 编译期直序列化**：`CompileTimeJson` 模板把 DTO 结构体的 JSON 序列化在编译期展开成 flat 字符串拼接链，完全绕开 `boost::json::object` 的运行时分配——不建 object、不调 `serialize()`、零堆分配。`HttpResponse::jsonFrom<T>()` 便捷 API 一行搞定编译期序列化响应，对简单 DTO 比 `toJson` + `boost::json::serialize` 快一个数量级。配套测试 `test_compile_time_json`（含 `vector<bool>` 代理类不兼容修复）
- **PerfectHashRouter 编译期完美哈希路由表**：静态路由把 `unordered_map` 查找替换为编译期算好的完美哈希，运行时只需 djb2 哈希 + 乘法 + 位移 + 一次字符串比较，没有除法取模也没分支预测翻车。实现用 multiply-shift 方案编译期暴力搜无冲突种子，`MetaRoutes` 注册路由时自动构建并注入 `Router`，命中跳 `unordered_map`、miss 回退原查表逻辑。配套测试覆盖全命中/miss/方法不匹配/边界条件，静态路由查找延迟对比 benchmark （`test_perfect_hash_router`）
- **CompileTimeChain 编译期中间件链预构建**：`CompileTimeChain` 模板在编译期把中间件类型列表展开成调用链，连续 Sync 条目合并到一个协程帧，语义跟 `buildOptimizedChain` 对齐。`compileTimeRoute` 注册的路由 dispatch 时优先走预构建链，跳过动态构建。`Router` 的 `RouteEntry` 和 `ParamRouteEntry` 都加了 `compileTimeChain` 字段，dispatch/dispatchSync 先看有没有编译期链，没有才回退到动态路径
- **NUMA 拓扑感知调度**（`HICAL_WITH_NUMA`）：`NumaTopology` 启动时检测 NUMA 拓扑（节点数、CPU 分布、节点间距），`EventLoopPool` 用这个信息把 worker 线程均匀分布到各节点并就近绑核，`MemoryPool` 优先从本地节点分配内存（`numa_set_preferred`）。单路或 WSL 这种不支持 NUMA 的环境自动退化 UMA 模式，行为跟之前一样
- **HttpArena bench 服务器接入 Gzip 压缩**：bench 服务器接入 Gzip 压缩中间件，新增 `json-comp` 测试类型

### Fixed
- **C++26 反射特性检测宏修正**（[#13](https://github.com/Hical61/Hical/issues/13)）：`__cpp_reflection` 是旧版 Reflection TS 的宏名，P2996 最终版拆成了 `__cpp_impl_reflection` 和 `__cpp_lib_reflection`。P2996R13 合并了 P3547R1，`nonstatic_data_members_of` 和 `nonstatic_member_functions_of` 都加了第二个 `access_context` 参数。GCC16 开了 `-freflection` 也能检测到了
- **TlContentCache 淘汰路径 use-after-free**：`index.erase(it->second->key)` 把当前 hash node 干掉后下一行又读 `it->second`，CI ASan 报 heap-use-after-free。修复是把 list 迭代器先取出来，再用 `it` 删 index，最后删 list 条目
- **HttpArena bench 修复**：补了缺失的 `RouteGroup.h` 头文件；Gzip 中间件从全局移到 `/json` 路由组，避免拖慢 static 文件服务；`SyncAfterHandler` 包装为协程以匹配 `server.use()` 签名
- **tests/CMakeLists.txt CI 修复**：合并提交时文件换行丢失被粘成一行，CMake 解析报 `Parse error`，三个平台全挂，从远端还原并补回 `test_perfect_hash_router` 注册行
- **PerfectHash 性能测试阈值放宽**：`PerfectHashPerfTest` 性能阈值从严格 ratio 改为仅检查 `nsPerOp < 1e6`，移除 `FirstAndLastHit` ratio 断言——CI 共享 CPU 噪声太大（已连踩 1.32 和 1.56），继续放宽阈值没意义。MSVC 没 HALO（协程帧全堆分配），sync/async 耗时上限额外放宽

### Performance
- **toJson 预分配 reserve(N) 消除 rehash**：`toJson` 在构造 `boost::json::object` 时调用 `reserve(fieldsCount)` 预分配桶，消除字段数超过默认容量时的 rehash 开销
- **Static 文件内容内存缓存**：新增 thread_local 无锁 LRU 缓存（`detail::TlContentCache`），缓存小文件（≤512KB）的 body 内容和预计算 ETag。热路径命中时零文件 I/O syscall（省掉 open/read/close），只做 memcpy + 一次 async_write。TTL 10 秒 + mtime 变更检测保证缓存一致性
- **TlContentCache 缓存前置**：内容缓存检查从 fstat 之后移到 fstat 之前——文本文件 + 非 Range 请求直接查缓存，命中时连 `file_size`/`last_write_time` 两个 syscall 也省了。TTL 过期后用 mtime 检测续期或淘汰，保证缓存一致性。缓存命中时 304 也从缓存块内直接发出，不经过外层 etag 计算
- **PathCache 无锁化**：从全局 `shared_mutex` + LRU 改为每线程独立 `thread_local` LRU（单线程 64 条目，64 核总容量 ~4096），彻底消除跨核缓存行弹跳，解决 static/4096 −38%、static/6800 −48% 的高并发退化。缓存 key 加 root 前缀（`\x01` 分隔）隔离不同 `serveStatic` handler
- **StaticFiles isTextMime 分流**：文本文件走 `setBody`（2 次协程挂起 + 单次 scatter-gather），二进制走 `setFileBody` 流式发送，避免 `random_access_file` 构造函数的同步 `open()` 在高并发下阻塞 io_context
- **Gzip isCompressible() 跳过已压缩格式**：碰到 `image/webp`、`font/woff2`、`video/mp4` 这些本来就是压缩过的二进制内容直接跳过，不用白跑 deflate
- **NUMA 感知内存分配**：`MemoryPool` 通过 `numa_set_preferred` 让 PMR 分配优先走本地内存节点，`EventLoopPool` 线程分布到各 NUMA 节点内轮询绑 CPU，多路服务器上避免跨节点访问延迟

## [2.6.7] - 2026-07-15

### Added
- **ConfigLoader 配置加载器**：`ConfigLoader` 类，从 JSON 文件或字符串加载配置，拿配置用 `get<T>("db.host", "localhost")` 这种点分隔的层级 key 就行。环境变量优先于文件配置——`HICAL_` 前缀、点转下划线、全大写（比如 `db.host` 对应 `HICAL_DB_HOST`），查过一次的环境变量放 `map` 缓存里不用反复 `getenv`。支持 `int64_t`、`std::string`、`bool`、`double`，还有 `vector<string>` 数组。配套测试 `test_config_loader`（17 个）
- **JWT Auth 中间件**：HMAC-SHA256 签发和验证，不引第三方 JWT 库，直接拿 OpenSSL EVP 算 HMAC，Base64URL 自己手写的。`jwtSign()` 俩重载：传 `JwtAuthOptions` 的完整版、只传 secret 的便捷版。`jwtVerify()` 也俩：基础验证（签名+过期）、扩展验证（连带 iss/aud/nbf 一起查）。`makeJwtAuthMiddleware()` 返回 `SyncBeforeHandler`（零协程帧），认证通过后把 payload 塞进 `req.setAttribute("jwt.payload", ...)`，不通过就回 401 不泄漏内部细节。白名单路径 `skipPaths` 配了就跳过检查。配套测试 `test_jwt_auth`（15 个）
- **MetaJson DTO 校验装饰器**：加了 5 个装饰器——`MIN(field, val)` / `MAX(field, val)` 卡数值范围，`NOT_EMPTY(field)` 拦空字符串，`PATTERN(field, "re")` 正则匹配，`LENGTH(field, min, max)` 限字符串长度。`fromJson` 的时候自动跑校验，不通过就 `throw runtime_error`，错误信息里带了字段名、规则名、限制值，看一眼就知道哪个字段没过去。编译期有类型检查：`MIN`/`MAX` 只能标数值字段，`NOT_EMPTY`/`PATTERN`/`LENGTH` 只能标字符串字段，标错了编译就报。`test_reflection` 从 39 个测例涨到 61 个

### Fixed
- **JWT 安全加固**：签名比对换成了 `CRYPTO_memcmp` 常数时间比较，侧信道风险堵上了。secret 太短（不够 32 字节）中间件构造期直接 `throw invalid_argument`，不让你拿弱密钥上线。Bearer 头解析按 RFC 7235 规整了一遍，scheme 大小写不敏感。补上了 `iss`/`aud`/`nbf` 这些标准 claim 的校验

### Performance
- **乐观同步写**：响应小的时候先拿 `write_some` 试一把同步写，写完直接 `co_return`，不挂协程、不进 reactor 完成队列。只在 `would_block` / partial write / 硬错误时回退 `async_write`。hello-world 这种小响应单 buffer 几乎必中，高并发下省掉大量完成队列排队。同时在 `handleSession` 入口显式 `socket.non_blocking(true)`——防止 Asio 把 fd 改回阻塞模式后 `write_some` 在 EAGAIN 时掉进 `poll()` 卡死 io 线程。配套测试 `test_optimistic_write`（7 个） (#11)
- **readBuf 提前归还**：响应写完、pipeline 残留暂存之后立即 `readBufHandle.release()`，别等到协程末尾析构。万连接下能砍掉几十 MB 在途缓冲——10K 连接 × 8KB = 80MB 峰值降到 ~40MB（只剩正在读请求的那些还持有着） (#11)
- **消除转发协程帧**：`buildChainFrom` / `buildOptimizedChain` 里包装异步中间件的 lambda 原来用了 `co_return co_await mw(r, next)`，lambda 自己就占一个协程帧。改成 `return mw(r, next)`（类型推导一致，语义等价），lambda 退化成普通函数。mw10 场景从 20 帧/请求（10 用户帧 + 10 包装帧）降到 10 帧 (#11)
- **preparePayload 幂等化**：`HttpResponse::preparePayload()` 先瞅一眼 `Content-Length` 设过了没有，设过了直接跳过，不用重复搞 HeaderMap 操作
- **HttpRequest attributes 透明哈希**：`attributes_` 从 `map<string,any>` 换成了 `map<string,any,less<>>`（C++14 透明比较），中间件拿 `string_view` 做 `getAttribute()` 零分配查找，不用每次构造临时 `std::string`
- **WebSocket 帧缓冲复用**：`WebSocketSession::sendFrame()` 里帧构造直接写到成员 `frameBuf_` 里复用缓冲区，省了 `buildWsFrame()` 每次返回 `std::string` 的堆分配。echo 场景帧大小稳定的时候完全零分配

  感谢 @hyird 在 Issue #11 中提出的乐观同步写方向，以及 `non_blocking(true)` 安全红线、转发协程帧消除、scatter-gather 约束纠正三处关键 review——这波优化改了几十行代码，万连接吞吐 +58%、内存 −30%、中间件链 +7.6%。

## [2.6.6] - 2026-06-25

### Added
- **Chunked Transfer-Encoding**（RFC 7230 section 4.1）：`ChunkedBody` 类（收集模式 + 编码工具函数），`HttpResponse::chunked()` 工厂方法创建 chunked 响应，`HttpSessionImpl` 中的 chunked 发送路径。配套测试 `test_chunked_sse`
- **Server-Sent Events (SSE)**（RFC 8895）：`SseSession` 类提供协程化 `sendEvent()` / `sendData()` / `sendComment()` / `close()` 接口，基于 chunked transfer-encoding 流式推送。`Router::sse()` 注册 SSE 连接回调，内置 30 秒心跳保活、30 分钟 idle 超时。配套集成测试
- **Gzip 压缩中间件**：`makeGzipCompressionMiddleware()` 返回 `SyncAfterHandler`，自动协商 `Accept-Encoding: gzip`。小 body（< 64KB）整体压缩更新 Content-Length，大 body（>= 64KB）走 chunked 流式压缩。可配置压缩级别（1-9）和最小压缩阈值（默认 1KB）。配套测试 `test_compression`
- **Rate Limiter 中间件**（Token Bucket 算法）：按 IP/自定义 key 独立限流，`makeRateLimiterMiddleware()` 返回 `SyncBeforeHandler`（零协程帧开销），支持 burst 瞬时爆发、429 + Retry-After / X-RateLimit-* 响应头、maxEntries 防 DoS 内存耗尽、惰性 GC 定期清理过期桶。配套测试 `test_rate_limiter`
- **通配路由 `*path`**：支持 `/api/*path` 模式，`*path` 捕获剩余路径段为参数。优先级：静态 > 参数 > 通配。dispatch/dispatchSync/routeCount/exists/405 检测全覆盖。配套测试 `test_wildcard_route`
- **`HttpResponse::ok()` contentType 重载**：新增 `ok(body, contentType)` 双参重载，允许指定 Content-Type；`ok(body)` 单参版本默认带上 `charset=utf-8`（close #10）
- **WebSocket typed 回调**：`Router::ws()` 新增 `WsTypedMessageCallback` 重载，区分 Text/Binary 帧类型，带 `WsOptions` 的重载版本同样支持
- **HttpArena benchmark 服务器**：`docker/HttpArena/` 目录下完整 benchmark 服务器，支持 baseline / pipelined / json / upload / static / echo-ws 七个测试类型，可选 `HICAL_BUILD_HTTPARENA` CMake 编译选项
- **`TestHttpClient.h` 测试工具**：282 行 HTTP 客户端测试辅助类，配套 `tests/test_http_client.cpp`
- **Helmet 安全头中间件**：`makeHelmetMiddleware()` 返回 `SyncAfterHandler`，自动注入 7 个安全响应头（X-Content-Type-Options/X-Frame-Options/HSTS/X-XSS-Protection/CSP/Referrer-Policy/Permissions-Policy），每个选项可单独关闭，支持自定义扩展头。配套测试 `test_helmet`
- **健康检查端点**：`registerHealthEndpoints()` 注册 K8s 存活探针 `GET /admin/health` 和就绪探针 `GET /admin/ready`，支持自定义 `readyCheck` 回调。配套测试 `test_health`

### Changed
- **Router 路由统计**：`routeCount()` 方法计入通配路由和 SSE 路由
- **HttpResponse::preparePayload()**：优先处理 chunked body 路径（不设 Content-Length）
- **HttpSessionImpl 发送路径**：`writeResponse()` / `writeResponseWithPrefix()` 新增 chunked body 发送分支
- **setHeader 参数改为 string_view**：消除字符串字面量传参时隐式构造 `std::string` 导致的 per-request 堆分配
- **IdleScanner**：新增 `customTimeoutMs` 成员，支持 SSE 会话使用独立超时（30 分钟）

### Fixed
- **WebSocket 握手 GUID 错误**：RFC 6455 magic GUID 最后一段误写为 `5AB5DC65C174`，应为 `C5AB0DC85B11`，导致所有标准 WS 客户端握手失败
- **`ok()` 中文内容乱码**（close #10）：`ok(body)` 默认 Content-Type 缺少 `charset=utf-8`，中文内容直接返回时浏览器无法正确解码。修法：`ok()` 单参重载默认设为 `text/plain; charset=utf-8`
- **MinGW 进程退出崩溃**：`StringPool` 和 `MpscNodePool` 的 `thread_local` 析构缺少 MinGW guard（上次只修了 `ReadBufferPool`），msys2-gcc 进程退出时偶发堆损坏
- **SseSocketGuard 悬空引用**：第一次实现的 `SseSocketGuard` 中 socket 引用在析构前失效，修复为引用 `SseSession` 内部的 socket 成员
- **HttpArena LTO 链接失败**：Dockerfile 中 `-flto` 导致 `ar` 不支持 LTO 链接失败，移除 flto 标志
- **boost::json 编译错误**：`boost::json::array::push_back()` 不接受裸 `std::string`，需要显式构造 `boost::json::value`，全部改为 `emplace_back()`

### Performance
- **AsioEventLoop concurrency_hint 参数化**：把 epoll_reactor 的并发提示参数暴露出来可配了，默认设成 1 跟 Hical 一线程一 io_context 的模型正好匹配，能让 epoll 走单线程优化路径少调几次 epoll_ctl。零行为影响，后面想试不同 hint 值的性能差异也方便
- **HttpSessionImpl 空闲等待改栈缓冲 speculative read**：keep-alive 循环顶部用 256B 栈缓冲 `async_read_some` 替代 `async_wait(wait_read)`，利用 Asio 投机路径消除 ~20,000 次/10s 多余 `epoll_ctl(MOD)` 调用。strace 验证 epoll_ctl 从 32,563 降到 9,173（降幅 71.8%），时间占比从 26.51% 降到 5.57%。空闲连接只多占 256B coroutine frame（百万连接 +256MB），不持堆缓冲区

### Test
- **dispatchSync benchmark**：`test_router_perf` 补了 sync、async、两者对比三个 benchmark，实测 sync 路径比走 co_await dispatch 快了一个数量级
- **HTTP Server 吞吐量基线**：`test_http_server_perf` 补了全链路吞吐量基线，单连接和并发场景都有覆盖

## [2.6.5] - 2026-06-12

### Added
- **Expect: 100-continue 支持**（[#8](https://github.com/Hical61/Hical/issues/8)）：Router 新增 `exists()` 路由预检方法，HttpSessionImpl 解析 `Expect` 头；路由不存在返回 404，body 大小超限返回 413，均通过时发送 `100 Continue` 让客户端传输 body。配套集成测试

### Changed
- **`setBody` API 变更**（[#9](https://github.com/Hical61/Hical/issues/9)）：`setBody(body)` 单参版本不再自动覆写 `Content-Type`，得用双参 `setBody(body, contentType)` 手动传。框架内部所有内置错误响应（`notFound`/`badRequest`/`serverError`/`rangeNotSatisfiable`）和调用点都改成显式传参了
- **`OpenApiDocument::generateString()` 线程安全**：改成按值返回，之前 `invalidate()` 跨线程调的时候跟 `generateString()` 并发读会有 data race
- **`/docs` 页面缓存**：加了 `Cache-Control: public, max-age=3600`
- **`recommendedMaxConnections` 上限放开**：从 65535 提到 100 万

### Performance
- **空闲长连接内存砍半**：搞了个 `ReadBufferPool`（thread_local 无锁池，`BufferHandle` RAII 接管借还），空闲时不占 readBuf，来了请求借一块、写完了还回去。空闲连接从 17.44 KB 降到 ~8 KB。顺带把 `GenericConnection::inputBuffer_` 改成 `optional<PmrBuffer>` 懒分配，readLoop 第一次进来才创建，每个空闲连接再省 ~2 KB。按百万长连接算总共省了大概 9.5 GB
- **`HeaderMap::toLower()` 编译期 256 查表**：`constexpr array` 替代挨个 `tolower()`，头部大小写归一化热路径加速
- **`Router::urlDecode()` 编译期 hex 查表**：256 条 `constexpr` 查表替代运行时分支判断，URL 解码加速
- **`HttpSessionImpl` Connection 头预扫描**：解析 header 时顺手把 `Connection` 值抓出来，省了后面单独 O(n) 扫一遍

### Fixed
- **burst 建连时连接数限制失效**：原来逻辑是先 load 判断再 fetch_add，但 `handleSession` 走 `coSpawn` 异步投递，高速建连时计数跟不上，限流失效。改成 accept 处先 fetch_add 占位，超限就 fetch_sub 退回来 close socket，`AcceptGuard` RAII 保底不回漏；`maxConnections_` 改成 `atomic` 让多 acceptor 并发没问题
- **WS 升级路径堆损坏**：一串三个生命周期 bug——PoolSlots 线程退出时裸指针没释放（LeakSanitizer 能抓到）、IOCP 两阶段析构后 readBuf 还到已销毁的 tlsPool、socket move 后 idleEntry 还挂在 IdleScanner 链表上。修法：move socket 前把 readBuf 和 Guard 都先 release 掉，handleWebSocket 签名改成接 string 参数，从根上断了对 readBuf 的引用
- **MinGW thread_local 析构时序炸堆**：CI 上 msys2-gcc 测试跑完了退进程时爆 0xC0000374 或 SEGFAULT。原因是 PoolSlots 的析构在 DLL TLS 回调里跑，那时候 CRT 堆已经没了。修法：`#ifndef __MINGW32__` 跳过 MinGW 下的 TLS 清理，进程退出 OS 自己收
- **AsyncFileSink 析构 data race**：bgThread_ 成员声明在 flushRequests_ 前面，C++ 反向析构时 flushRequests_ 先被销毁，后台线程还在写它，TSan（Clang-20）抓到。把 bgThread_ 移到 flushRequests_ 后面，保证先 join 线程再销毁队列

## [2.6.4] - 2026-05-30

### Added
- **`IdleScanner` 集中式空闲连接扫描**（`IdleScanner.h/cpp`）：per-io_context 单定时器 + 侵入式双链表替代 per-connection `steady_timer` 协程。`Entry` 嵌入协程栈（零堆分配），`atomic<int64_t> lastActiveMs` 无锁时间戳，`Guard` RAII 管理注册/注销生命周期。扫描间隔 `max(1s, timeout/4)`，`shutdown()` 幂等取消 timer 切断与 `timer_service` 的依赖
- **`StringPool` 线程本地字符串对象池**（`StringPool.h`）：5 级大小类（256/512/1K/2K/4K，各 32 槽），`acquire(size)` 返回池化 `shared_ptr<string>`，自定义 deleter 归还池中。`send()` 热路径池化避免 per-send malloc/free

### Performance
- **IdleScanner 替代 per-connection timer**：每连接独立 `steady_timer` 协程改为每 io_context 一个 `IdleScanner` 集中扫描，消除每连接的 timer 协程帧分配和 `epoll_ctl` 调用
- **EventLoopPool 最少连接分发**：`nextLoop()` 从 round-robin 改为挑选 `connectionCount_` 最小的 loop，负载均衡更优
- **GenericConnection writeLoop drain 上限**：`kMaxDrainBatch = 256` 限制单轮 drain 节点数，防止突发队列饥饿 io_context 其他任务
- **DbConnectionPool acquire 快速淘汰**：`acquire()` 在持锁期间 `isAlive()` 预检，死连接收集后在锁外析构，避免无效 ping
- **idleCheckLoop 精确唤醒**：`min_element` 找到最早过期的空闲连接，timer 精确到期唤醒，`idleCheckInterval` 作为最大等待兜底，减少无效扫描
- **响应前缀模板化**：连接级 `responsePrefix[128]` 预构建 `Server`/`Connection`/`Date` 通用头部 wire bytes（~90B），keep-alive 请求 `memcpy` 替代 3 次 `HeaderMap::insert` + 序列化循环

### Fixed
- **IdleScanner UAF**：`idleScanners_` 声明顺序调整到 `baseLoop_`/`ioPool_` 之前（scanner 比 io_context 后析构），`timer_` 改 `optional<steady_timer>` + `shutdown()` 在 `~HttpServer()` 中提前 cancel+reset timer，双向切断 scanner ↔ io_context 环形依赖
- **Windows IOCP 关服 SegFault**：根因为 `io_context::stop()` 后 IOCP queue 中 abort completions 未 dispatch，`~io_context()` 强杀协程帧导致崩溃。最终方案：移除 `io_context::stop()` 调用，改为 cancel 所有 pending op + `releaseWork()` 释放 work_guard，协程自然退出后 `run()` 返回，queue 为空无两阶段销毁问题。同时修复 `stop()` 跨线程直接操作 timer/socket 的 UB（改为 `post` 到对应线程）、WS 升级后连接未注册到 scanner、`gcLoop` timer 提升为成员变量 `gcTimer_` 确保可 cancel、`IdleScanner` 新增 `closeAll()` 关闭残留 socket

## [2.6.3] - 2026-05-25

### Added
- **HTTP 206 Range 请求**：`StaticFiles` 支持单范围 `Range` / `If-Range` ETag 条件请求，`parseByteRange()` 解析器，`HttpResponse` 新增 `FileBody`（path/offset/length）延迟异步分块发送，200 响应自动添加 `Accept-Ranges: bytes`
- **`MimallocResource`**：可选 mimalloc 作为 PMR 最底层 upstream 分配器（`HICAL_WITH_MIMALLOC` CMake 选项，Conan/vcpkg 同步）

### Changed
- **统一命名风格**：`m_` 前缀全部迁移为尾下划线，`static constexpr` 常量改用 `k` 前缀，枚举值补 `h` 前缀

### Performance
- **GenericConnection MPSC 无锁写队列**：写队列从 `mutex` + `deque` 升级为 Vyukov Intrusive MPSC Queue（wait-free O(1) push，摊销 O(1) pop），移除 `isInLoopThread` 分支和 `lock_guard`，`writeLoop` 批量 drain + `seq_cst` 反饥饿 re-check
- **TcpServer 连接表 per-loop 分片**：全局 `mutex` + `unordered_set` 改为 per-loop `LoopShard`，idle 扫描/增删全程无锁
- **requestPool 无锁扩容**：`createRequestPool()` upstream 从 `globalPool` 改为 `threadLocalPool`，扩容零锁竞争
- **Worker 线程 CPU 亲和性绑核**（Linux）：`EventLoopPool::start()` 使用 `pthread_setaffinity_np` 将 worker 线程绑定到对应 CPU 核心，减少线程迁移导致的 TLB flush 和跨核 IPI
- **coSpawn recycling_allocator**：所有 `coSpawn()` 重载改用 `boost::asio::bind_allocator(recycling_allocator<void>(), ...)` 包装 completion handler，`thread_local` 缓存避免高并发下重复 malloc/free
- **Idle timeout 条件初始化**：`HttpSessionImpl` 会话协程中 `socketAlive` / `lastActiveMs` 仅在 `idleTimeout_ > 0` 时分配，benchmark 场景设 `setIdleTimeout(0)` 后每连接省 3 次 `make_shared` + 1 个 timer 协程
- **SocketGuard 条件 shutdown**：析构时仅在 `cleanExit`（正常 keep-alive 结束）才执行 `shutdown()`，避免对已断开连接的无效系统调用
- **HTTP 响应前缀模板化**：连接级预构建 `Server` / `Connection` / `Date` 三个通用头部的 wire bytes（~90B），keep-alive 请求直接 `memcpy` 替代 3 次 `HeaderMap::insert` + 逐字段序列化循环；`Date` 值每秒最多一次 29B 覆写。新增 `NativeResponse::serializeHeadTo(buf, prefix, prefixLen)` 带前缀重载
- **TcpCorkGuard 文件响应合并小包**：`writeFileResponse` 路径新增 RAII `TcpCorkGuard`（Linux `TCP_CORK` / macOS `TCP_NOPUSH` / Windows no-op），将头部（~200B）与首个 64KB 文件 chunk 合并为一个 TCP 段发送，消除 TCP_NODELAY 下的小包问题
- **Docker 压测环境升级**：启用 mimalloc 分配器（`HICAL_WITH_MIMALLOC=ON`）、RPS/RFS 网络亲和配置（`bench-entrypoint.sh`）、容器内存提升至 1GB + fd 上限 65536

## [2.6.2] - 2026-05-18

### Added
- **WsHub 广播管理器**（`WsHub.h/cpp`）：连接注册/移除、房间分组、广播（`shared_mutex` + `weak_ptr`，跨线程 `coSpawn` 安全写入）
- **WebSocket Binary 消息**：`sendBinary()` / `receiveMessage()` 支持 Text/Binary 类型区分
- **WebSocket 写串行化**：`acquireWrite()` / `releaseWrite()` 防止 Ping 与消息并发 `async_write`
- **WebSocket 自定义关闭码**：`closeAsync(code, reason)` + 连接上下文 `setContext()` / `getContext<T>()`
- **WebSocket 心跳**：`WsOptions` 增加心跳间隔配置，集成 Ping 协程
- **WebSocket 子协议协商**：`negotiateSubprotocol()` 服务端优先匹配 + `Sec-WebSocket-Protocol` 响应头
- **WebSocket 参数路由**：`findWsRoute()` 返回 `WsRouteMatch` 支持 `{param}` 路径参数

### Changed
- **WebSocket 代码消重 + 零分配优化**：`receive()` / `receiveMessage()` 合并为 `receiveInternal()`，消除 ~150 行重复；`WsHub` broadcast 合并为 `broadcastImpl`，接口统一改 `string_view`；透明哈希应用于 `allowedOrigins` / `rooms`；握手 key 拼接改栈上 `char[64]`；`sendTo()` 单目标用 `string move` 替代 `shared_ptr` 控制块分配
- **vcpkg ports 完善**：picohttpparser 声明为正式依赖（对应 vcpkg#51743），新增 `ports/picohttpparser/` overlay port，移除 bundled 构建

### Performance
- **GenericConnection WriteEntry 去虚函数化**：内联 `shared_ptr<string>` 消除三层间接（shared_ptr→control block→WriteNode→虚函数），字段按访问频率重排 + `alignas(64)` 隔离 `lastActiveTimeMs_`
- **MemoryPool TrackedResource**：四个 atomic 计数器各自 `alignas(64)` 消除 false sharing，新增 `HICAL_ENABLE_MEMORY_TRACKING` 条件编译（关闭时零开销）
- **Middleware MiddlewareTimingStats**：热计数器 `alignas(64)` + 冷数据移至末尾

### Fixed
- **AsioEventLoop::stop() 数据竞争**：`quit_.exchange(true)` 一次性门卫，确保 `workGuard_.reset()` / `stop()` 只执行一次
- **TSan 检出的 3 处数据竞争**：`threadId_` 改 `std::atomic`；`AsioTimer::cancel()` post 到 executor 线程执行；`TcpServer::stop()` acceptor 关闭 post 到 `baseLoop_` 线程
- **`HICAL_ENABLE_MEMORY_TRACKING` CMake 选项缺失**：补充 `option(默认 ON)` + PUBLIC compile definition，修复 4 个依赖 stats 的测试断言失败
- **`WsDeflate.cpp` 缺少 `#include <cstdint>`**（PR #7）

## [2.6.1] - 2026-05-13

### Added
- **HTTP Date 头缓存**：`thread_local` 每秒更新一次，响应自动插入 RFC 7231 `Date` 头

### Changed
- **`hical_core` 强制静态库**：移除 `WINDOWS_EXPORT_ALL_SYMBOLS`，`add_library` 显式 STATIC
- **picohttpparser 条件集成**：新增 `HICAL_USE_SYSTEM_PICOHTTPPARSER` 开关，include 从 PUBLIC 改为 PRIVATE
- **tests/CMakeLists.txt 重构**：提取 `hical_add_test()` 函数消除重复样板
- **bench_main.cpp 精简为 TFB 专用**：仅 `/json` + `/plaintext`
- **Conan/vcpkg 构建完善**：Conan 新增 `with_openapi` 选项和宏透传，vcpkg port 新增 picohttpparser 系统依赖

## [2.6.0] - 2026-05-12

### Breaking Changes
- **移除 Boost.Beast 依赖**：HTTP 解析/序列化和 WebSocket 全部替换为自研实现，`native()` 返回自研 `NativeRequest` / `NativeResponse`（原 Beast 类型）
- **新增 zlib 依赖**：WebSocket permessage-deflate 压缩需要 zlib

### Added
- **原生 HTTP 栈**：集成 picohttpparser 替代 Beast HTTP parser（CPU 占比 10% → 0.08%），零拷贝 `NativeRequest`（`string_view` 引用连接级 `readBuf`，栈上 `RequestHeaders` 零堆分配），自研 `NativeResponse` 序列化（`FixedBuffer<512>` 栈缓冲 + scatter-gather I/O）
- **自研 WebSocket 栈**（RFC 6455 完整实现）：手写帧解析/构造（`WsFrame.h`）、握手协议（`WsHandshake.h`）、permessage-deflate 压缩（`WsDeflate.h/cpp`，pimpl 封装 zlib），`WebSocketSession` 完全重写为 raw socket 实现，支持消息分片重组 + 控制帧穿插
- **`HeaderMap` 头部容器**：`vector<pair>` 实现，大小写不敏感查找，延迟 reserve（默认构造零堆分配）
- **SO_REUSEPORT 多 acceptor**：每个 worker loop 独立 acceptor，accept 与 I/O 同线程零跨线程调度（Windows 自动回退单 acceptor）
- **连接级 atomic 时间戳超时**：替代 per-request timer，keep-alive 连接 `epoll_ctl` 调用降至 0
- **Chunked Transfer-Encoding 支持**（RFC 7230）
- **错误码统一映射**（`Error.h/cpp`）：36 个 `ErrorCode` + `NetworkError` 结构，隔离上层对 Asio 错误码的直接依赖
- **`coSpawn()` 扩展**：任意 executor 重载 + `logOnException` 替代 `detached`（未捕获异常输出到 stderr）
- **Docker 压测基础设施**：bench-server / bench-wrk Dockerfile + docker-compose 编排

### Changed
- **QPS 从 27K 提升至 159K**（+489%），与 Cinatra/Drogon 持平
- **`HttpServer` 多 acceptor 架构**：`acceptLoop` 参数化支持并发运行，`gracefulStop()` 改为串行化关闭所有 acceptor
- **热路径微优化**：header 按长度+首字符快速过滤、响应头 `insert()` O(1) 替代 `set()` O(N)、`attributes_` 延迟构造、`FixedBuffer` 从 4096 降至 512、200 OK 状态行预计算
- **RouteGroup 同步中间件链优化**：纯同步场景零协程帧开销（10 层同步中间件仅比无中间件低 2.1%）

### Fixed
- **readBuf 残留数据丢弃**：TCP 粘包场景下 keep-alive 请求解析错误，`bufUsed` 移到循环外修复

### Security
- **WebSocket 协议校验强化**：客户端掩码强制检查、RSV 位限制、控制帧大小限制（≤125B）、zip bomb 防护
- **HTTP 头部/Body 大小限制**：头部超限返回 431，Body 超限返回 413

## [2.5.2] - 2026-05-10

### Changed
- **Router 同步快速路径**：
  - 新增 `Router::dispatchSync()` 方法，同步注册的 handler 直接调用返回结果，跳过协程帧分配（~40-130ns/req）
  - 新增 `RouteEntry` 结构体（`asyncHandler` + 可选 `syncHandler`）替代裸 `RouteHandler` 存储
  - 新增 `Router::resolveRoute()` 内部方法，统一 URL 解码、路径深度校验、静态/参数路由查找、405 检测，`dispatch()` 和 `dispatchSync()` 共用，消除 ~40 行重复代码和 404/405 场景的 double-lookup
  - `dispatch()` 也优先检查 `syncHandler`，有值时 `co_return syncHandler(req)` 跳过 `co_await asyncHandler(req)`
  - 同步 handler 注册只存 `syncHandler`，不再创建 asyncHandler wrapper，消除 `std::function` 拷贝
  - `HttpSessionImpl.cpp` 无中间件路径先尝试 `dispatchSync()`，有值直接返回（零协程帧），`nullopt` 时 fallback 到 `co_await dispatch()`
- **GenericConnection 编译防火墙**：
  - 模板方法实现从 `GenericConnection.h`（~780 行）提取到 `GenericConnection.hci`，头文件仅保留声明 + `extern template` 声明
  - 显式实例化集中在 `GenericConnection.cpp`（`tcp::socket` + `ssl::stream<tcp::socket>`）
  - `.hci` 文件有 `#ifndef HICAL_BUILDING_GENERIC_CONNECTION` 防误包含守卫
- **HttpServer 编译防火墙**：
  - `handleSession()` + `handleWebSocket()` 从 `HttpServer.cpp` 移至 `HttpSessionImpl.cpp`，隔离 Beast HTTP parser/serializer 和 WebSocket 重模板代码
  - 修改 HttpServer 配置逻辑不再触发 Beast 模板重编译
- **MetaJson 错误抛出优化**：
  - `throw std::runtime_error(...)` 从模板代码提取为 `MetaJsonError.h/cpp` 中的 `[[noreturn]]` 非模板函数（`throwTypeMismatch` / `throwMissingField` / `throwParseError`）
  - 减少每个用户类型 `HICAL_JSON` 实例化的代码体积，改善 icache 利用率

### Fixed
- `SyncAfterHandler` 安全约束：禁止修改 body（仅允许 `setHeader`/`setCookie`），因 `Content-Length` 已由 `prepare_payload()` 固定，修改 body 会导致 HTTP Content-Length 不一致

## [2.5.1] - 2026-05-08

### Added
- **SyncMiddleware 快速路径**（零协程帧中间件）：
  - 新增 `SyncBeforeHandler` / `SyncAfterHandler` / `SyncMiddlewareResult` 类型（`Middleware.h`）
  - 新增 `MiddlewareEntry` 统一存储结构（Async/Sync 标签联合）
  - `MiddlewarePipeline` 新增 3 个同步 `use()` 重载，`RouteGroup` 新增 2 个
  - `buildOptimizedChain()` 算法：连续 Sync 条目合并为单个协程帧，N 层同步中间件仅 1 次协程帧堆分配
- `MemoryPool::threadLocalPool()` 公共方法，暴露 thread-local 无锁池资源指针

### Changed
- **HttpServer 多 io_context 架构**：
  - `ioContext_` 替换为 `AsioEventLoop baseLoop_` + `EventLoopPool ioPool_`（1 Thread : 1 io_context）
  - `acceptLoop()` 去除 `make_strand`，round-robin 分发到 worker loop（单线程天然串行）
  - accept 后立即设置 `TCP_NODELAY` 减少 Nagle 延迟
  - `stop()` / `gracefulStop()` 改为停止所有 loop（baseLoop + ioPool）
- `handleSession()` 请求级 PMR 池改为栈上 `monotonic_buffer_resource` + thread-local 无锁池作 upstream，消除 `make_unique` 堆分配和同步锁竞争
- `MiddlewarePipeline::build()` / `buildFor()` 非 profiling 路径改用 `buildOptimizedChain(entries_)`
- `MiddlewarePipeline::size()` 改为返回 `entries_.size()`（支持纯 Sync 中间件计数）
- 新增 `HttpServer::recommendedMaxConnections(availableMemoryMB)` 静态方法：按 25KB/连接 估算并预留 30% 内存，上限 65535，供使用者根据机器内存自行设置 `maxConnections`（默认值仍为 10000）
- `PoolConfig::requestPoolInitialSize` 默认值从 8192 降至 4096
- `handleSession()` 主路径去除冗余 `prepare_payload()` 调用（已由 `setBody()` / `setJsonBody()` 内部完成）
- **RouteGroup 中间件预构建优化**：`RouteGroup` 同步分支接入 `buildOptimizedChain()`，组级 Sync 中间件同样享受零协程帧合并

## [2.5.0] - 2026-05-05

### Added
- **日志系统**（6 级日志，零开销设计）：
  - `Log.h/cpp` — `Logger` 单例 + 6 级 `LogLevel`（Trace/Debug/Info/Warn/Error/Fatal），`std::format` 风格 API（`HICAL_LOG_INFO("port={}", 8080)`）、流式 API（`HICAL_LOG_INFO_STREAM << val`）、条件宏（`HICAL_LOG_INFO_IF`）、结构化字段 API（`HICAL_LOG_INFO_F`），NDEBUG 下 TRACE 编译期消除，`thread_local` 时间戳/线程 ID 缓存，可配置 flush 级别，Fatal 自动 abort
  - `LogRecord.h` — 结构化日志条目（level/timestamp/threadId/file/line/message + `boost::json::object` fields + traceId）
  - `LogFormatter.h/cpp` — 格式化器接口 + `TextFormatter`（`thread_local` 时间戳缓存）+ `JsonFormatter`（JSON Lines，UTC 时间戳）
  - `LogSink.h/cpp` — 可插拔输出后端接口 + `StderrSink`（fprintf）+ `FileSink`（同步 fwrite + LogFile 轮转）+ `OStreamSink`（线程安全 ostream 包装）
  - `LogFile.h/cpp` — 日志文件轮转引擎（按大小轮转默认 100MB、最大文件数限制、时间戳序列命名、严格文件名匹配清理）
  - `AsyncFileSink.h/cpp` — 异步双缓冲文件 Sink（`std::jthread` + `stop_token` 后台线程、4MB 前后缓冲交换、背压保护丢弃 + 计数、1 秒超时刷盘、优雅关闭含最终缓冲排空）
  - `FixedBuffer.h` — 栈上固定缓冲区模板（默认 4KB），`std::to_chars` 整数/浮点格式化，溢出自动 fallback 到堆
  - `LogChannel.h/cpp` — 命名日志通道（独立 level/formatter/sinks），`LogChannelRegistry`（`shared_mutex` 读多写少），`HICAL_LOG_TO` 通道路由宏
  - `LogMiddleware.h/cpp` — 洋葱模型日志中间件（OpenSSL RAND_bytes 128 位 trace-id 自动生成，结构化访问日志到命名通道）
  - `LogAdmin.h/cpp` — 动态日志级别管理端点（`GET /admin/log-level` 查询 + `PUT /admin/log-level` 运行时调整）
  - 9 个测试文件（97 个用例）：test_log / test_log_ndebug / test_fixed_buffer / test_log_file / test_async_file_sink / test_log_formatter / test_log_channel / test_log_middleware / test_log_admin
- **OpenAPI 3.0 自动生成模块**（`HICAL_WITH_OPENAPI=ON`，默认开启，零新依赖）：
  - `OpenApiSchema.h` — 从 `HICAL_JSON` 宏自动生成 JSON Schema（基本类型/vector/嵌套结构体/$ref），`HICAL_SCHEMA_NAME` 注册类型名，`collectSchemas<T>()` 递归收集
  - `OpenApiRegistry.h/cpp` — 路由元数据注册表（`HICAL_API()` 综合标注宏 + `builder::*` 辅助函数、`HICAL_ROUTES_WITH_API()` 增强版路由收集、`registerRoutesWithOpenApi()` 同时注册路由和元数据）
  - `OpenApiDocument.h/cpp` — 文档组装（惰性生成 + 缓存、自动路径参数提取、同路径不同 method 合并为同一 Path Item）
  - `OpenApiEndpoint.h` — `serveOpenApi()` 一键注册 `/openapi.json` + `/docs`（Swagger UI CDN），`boost::json::serialize()` 安全转义防 JS 注入
  - 1 个测试文件（35 个用例）：test_openapi
  - 1 个示例：examples/openapi_server.cpp

## [2.4.0] - 2026-05-01

### Added
- **CORS 中间件**：
  - `Cors.h` — `makeCorsMiddleware(CorsOptions{...})`，支持 Origin 通配符/精确匹配、Preflight OPTIONS 自动响应、`Vary: Origin` 缓存提示、凭证模式下禁止通配符安全校验、可配置 maxAge
- **路由组（Route Group）**：
  - `RouteGroup.h/cpp` — `router.group("/api/v1")` 前缀分组，支持组级中间件继承、多层嵌套、镜像 Router API（get/post/put/del/route）
- **HTTP 核心增强**：
  - `HttpRequest` 新增查询参数解析 API（`queryParam()`/`queryParams()`）和表单参数解析 API（`formParam()`/`formParams()`）
  - `HttpResponse` 新增 `redirect()` 便捷方法
  - `HttpServer` 新增全局错误处理器 `setErrorHandler()`，优雅关闭 `shutdown()` 支持
  - 7 个测试文件：test_query_params / test_form_params / test_redirect / test_cors / test_route_group / test_error_handler / test_graceful_shutdown

## [2.3.0] - 2026-04-30

### Added
- **数据库中间件**（`HICAL_WITH_DATABASE=ON`，默认 OFF）：
  - `DbConfig` — 数据库连接配置（池大小、超时、健康检查、PreparedStatement 缓存容量）
  - `DbResult` — 统一查询结果集（string-based 列/行、affectedRows、insertId、columnIndex）
  - `DbConnection` — 数据库连接纯虚接口（参数化 query/execute、事务控制、健康检查，deprecated 非参数化重载）
  - `DbConnectionPool` — 协程化连接池（steady_timer 协程信号量、LIFO 复用、后台 healthCheck/idleCheck、pingGracePeriod 优化、事务残留自动回滚）
  - `DbMiddleware` — HTTP 中间件集成（makeDbMiddleware 连接注入 + autoTransaction 自动提交/回滚、getDbConnection/getDbPool 辅助函数）
  - `DbQueryLog` — 查询日志中间件（装饰器模式 LoggingDbConnection、慢查询检测、onRequestComplete 回调）
  - `MysqlConnection` — MySQL 后端（Boost.MySQL any_connection、完整类型转换、PreparedStatement 失效重试、validateCharset 白名单防注入）
  - `StmtCache` — 每连接 LRU PreparedStatement 缓存（透明哈希 string_view 查找、淘汰 statement 返回调用方异步 close）
  - 5 个测试文件（42 个用例）：test_db_pool / test_db_middleware / test_db_query_log / test_stmt_cache / test_mysql_integration

## [2.2.0] - 2026-04-28

### Breaking Changes
- **Boost 最低版本**：1.78 → 1.85（DB 中间件依赖 `Boost.MySQL` 1.84+ 的 `any_connection` + `Boost.Charconv` 1.85+）；框架核心仍为 >= 1.82

### Added
- **内存池 GC**：`MemoryPool::gc(maxIdleSeconds)` 遍历线程本地池，空闲超时的池由拥有线程延迟执行 `release()`（避免跨线程操作 `unsynchronized_pool_resource` 的 UB）；`HttpServer::setGcInterval()` + `gcLoop()` 协程定时触发；`Stats` 扩展 `threadPoolCount` / `gcCycles` / `gcReclaimedPools` 字段
- **中间件 Profiling**：编译选项 `HICAL_ENABLE_MIDDLEWARE_PROFILING`，开启后记录每层中间件调用次数、总耗时、平均/最大/最小耗时（原子 CAS 更新，lock-free）；`HttpServer::middlewareStats()` 获取快照
- **命名中间件**：`MiddlewarePipeline::use(name, handler)` / `HttpServer::use(name, handler)`，Profiling 报告中显示中间件名称
- **WebSocket permessage-deflate 压缩**：`WsOptions` 新增 `enableCompression` / `serverMaxWindowBits` / `clientMaxWindowBits` / `serverNoContextTakeover` 配置；`WsCompressionConfig` 结构体传入 `WebSocketSession`
- **PmrBufferWriteNode**：零拷贝持有 `PmrBuffer`（move 语义），消除 `PmrBuffer → string` 数据拷贝；`WriteNode` 基类新增 `asBuffer()` 虚方法
- **协程异常日志**：`coSpawn()` 默认使用 `logOnException` 回调替代 `detached`，未捕获异常输出到 stderr
- **Cookie 属性 CRLF 防护**：`setCookie()` 的 `path` / `domain` / `sameSite` 属性新增 CR/LF 注入检查
- **URL 解码 NULL 字节防御**：`Router::urlDecode()` 跳过 `%00`，防止 C API 路径截断攻击
- **DB 中间件基础设施**（本次未发布代码，仅构建系统支持）：`HICAL_WITH_DATABASE` CMake 开关（默认 OFF）、vcpkg/Conan `database` feature、`hicalConfig.cmake.in` 自动传递 `charconv` 依赖

### Changed
- **Session 读写锁细化**：`Session::mutex_` 从 `std::mutex` 升级为 `std::shared_mutex`，`get()` / `has()` / `isDirty()` 使用 `shared_lock`；`get<T>()` 用 `typeid` 比较替代 `try-catch bad_any_cast`
- **WebSocket 读缓冲区复用**：`WebSocketSession::readBuffer_` 跨 `receive()` 调用复用，避免每次堆分配
- **WebSocket 超时 timer 生命周期修正**：timer 声明移到 try 块外，catch 块取消 timer；新增 `wsAlive` 原子标志 + RAII 守卫，防止 timer 回调访问已析构 session
- **GenericConnection 批量发送**：统一通过 `asBuffer()` 多态调用，消除 `static_cast<MemoryWriteNode&>` 向下转型
- **Router 参数路由**：`ParamList` 提到匹配循环外复用；`findWsRoute()` 参数 `string` → `string_view`
- **StaticFiles PathCache**：引入 LRU 淘汰策略（`std::list` + `unordered_map`）
- **Cookie 编码优化**：`setCookie()` 从 `ostringstream` 改为直接字符串拼接 + 查表法百分号编码
- **MetaRoutes 宏重构**：`HICAL_ROUTES` 从硬编码 `E_1` ~ `E_16` 改为 `__VA_OPT__` 递归展开（支持最多 243 个路由），代码量大幅缩减

### Security
- Cookie `Set-Cookie` 属性字段（path/domain/sameSite）CRLF 注入防护
- URL 解码 `%00` NULL 字节截断防护
- WebSocket timer 生命周期修正（消除 use-after-free 竞态）

## [2.1.0] - 2026-04-24

### Breaking Changes
- **HttpRequest 返回类型收紧**：`header()` 返回 `string_view`（原 `string`）、`cookie()` / `param()` 返回 `const string&`（原 `string`）、`contentType()` 返回 `string_view`、`jsonBody()` 返回 `const json::value&`（原值拷贝）——大多数调用点源码兼容，仅存储到 `auto` 的场景可能需确认
- **serveStatic 异步化**：返回类型从 `function<HttpResponse(...)>` 改为 `function<Awaitable<HttpResponse>(...)>`，调用方需在协程中 `co_await`
- **Boost 最低版本**：1.70 → 1.78（`random_access_file` 依赖）
- **Linux 新增依赖**：`liburing-dev`（Boost.Asio `random_access_file` 在 Linux 上依赖 io_uring）

### Added
- **文件异步发送**：`TcpConnection::sendFile(path, offset, length)` + `WriteNode` 多态写队列（`MemoryWriteNode` / `FileWriteNode`），支持 `random_access_file` 异步读取 + 64KB 分块发送
- **macOS 平台回退**：`GenericConnection::sendFileNode()` 和 `serveStatic()` 在无 `BOOST_ASIO_HAS_FILE` 平台自动回退到 `std::ifstream` 同步读取
- **WebSocket Origin 白名单**：`Router::ws()` 新增 `WsOptions` 重载，支持 `allowedOrigins` 集合，不在白名单内的 Origin 返回 403（CSWSH 防护）
- **WebSocket 中间件链**：WS 升级请求经过预构建的中间件链，中间件可返回非 200 阻止升级（认证/限流）
- **WebSocket 空闲超时**：复用 `idleTimeout_` 设置，超时无消息的 WS 连接自动断开
- **空闲连接超时清理**：`TcpServer::setIdleTimeout(seconds)` + `idleCheckLoop()` 协程定期扫描，断开超时连接
- **fd 耗尽防护**：`IdleFd` 类（POSIX 预留 `/dev/null` fd），EMFILE 时临时释放→accept→close→重新预留，避免 accept 循环忙转
- **Session 重建**：`SessionManager::regenerate(oldId)` 生成新 ID 并迁移数据，旧 ID 失效（Session 固定攻击防护）
- **Session 数据迁移**：`Session::migrateFrom(other)` 原子迁移数据，地址序双锁防死锁
- **MetaJson 装饰器**：C++20 宏路径新增 `ALIAS(field, "key")`、`REQUIRED(field)`、`REQUIRED_ALIAS(field, "key")`、`HICAL_IGNORE(field)`，`__VA_OPT__` 递归展开无字段数上限
- **MetaJson C++26 属性**：`[[hical::json_name("alias")]]`、`[[hical::json_required]]`、`[[hical::json_ignore]]` + `jsonSchema<T>()` / `toJsonSnakeCase<T>()`
- **MetaJson unsigned 支持**：`valueToJson()` / `valueFromJson()` 正确处理 `uint64_t`，防止大无符号数据丢失
- **中间件预构建 API**：`MiddlewarePipeline::buildFor(finalHandler)` 返回可缓存的 `MiddlewareNext`
- **Multipart 双 API**：新增 `getFile(parts, fieldName)` / `getField(parts, fieldName)` 重载，搜索预解析结果避免重复解析
- **HTTP Header 注入防护**：`HttpRequest::setHeader()` 和 `HttpResponse::setHeader()` 拒绝含 CR/LF 的头部名/值
- **SSL 懒包含**：`SslConnection.h` 独立类型别名头文件，非 SSL 场景不拉 OpenSSL 头文件
- **Session 测试补充**：`RegenerateSession`、`RegenerateNonExistent`、`MigrateFromSession`、`RegenerateConcurrent` 4 个测试

### Changed
- **Session 读写锁**：`SessionManager::mutex_` 从 `std::mutex` 升级为 `std::shared_mutex`，`find()` 使用 `shared_lock` 提升读并发
- **Session 懒 GC**：`find()` 不再立即删除过期条目（避免 shared→unique 锁升级竞态），过期条目由 `gc()` 定期清理；`create()` 达上限时先强制 GC 再拒绝
- **路由参数分组**：参数路由从全局 `vector` 改为 `unordered_map<HttpMethod, vector>`，dispatch 仅扫描匹配方法的子集
- **路径 DoS 防护**：单遍扫描同时计算 URL 解码需求和段深度，>256 段早期拒绝（`hMaxPathSegments`）
- **连接存储优化**：`TcpServer` 连接集合从 `set` 改为 `unordered_set`（O(1) 插入/删除）
- **连接活跃时间**：`GenericConnection` 新增 `lastActiveTimeMs_` 原子字段，读写循环更新
- **HttpRequest path params**：存储从 `unordered_map` 改为 `vector<pair>`，小参数集更少分配
- **jsonBody() 缓存**：多次调用只解析一次，后续返回缓存引用
- **PmrBuffer 自适应**：`retrieveAll()` 超过 2× 初始容量时自动缩容；`ensureWritableBytes()` 改为 2× 指数增长
- **StaticFiles 路径缓存**：`PathCache`（4096 条目 / 60s TTL）避免每请求 `canonical()` 系统调用
- **Multipart toLowerInPlace**：头部键原地小写，消除临时 string 拷贝
- **GenericConnection 写队列**：从 `deque<shared_ptr<string>>` 改为 `deque<shared_ptr<WriteNode>>`，统一内存/文件节点

### Security
- WebSocket Origin 白名单（CSWSH 防护）
- HTTP Header CR/LF 注入防护（Response Splitting 防护）
- Session `regenerate()` 防 Session 固定攻击
- 路径段深度限制防 DoS

## [2.0.0] - 2026-04-19

### Fixed
- **[P0] Middleware 悬空引用**：`build()` 和 `execute()` 中 lambda 按引用捕获 `middlewares_[i]` 改为按值捕获，防止协程帧中 use-after-free
- **[P0] HttpServer timer 竞态**：超时 `steady_timer` 移到循环外复用，引入 `shared_ptr<atomic<bool>>` 存活标志 + RAII 守卫，消除 timer 回调访问已销毁 socket 的竞态
- **[P0] GenericConnection 数据竞争**：`reading_` 从 `bool` 改为 `std::atomic<bool>`，修复 `stopRead()` 跨线程写入与 `readLoop()` 读取之间的数据竞争
- **[P0] TcpServer acceptLoop use-after-this**：协程 lambda 捕获 `alive_` 标志，循环条件和 `co_await` 恢复后均检查存活性，防止析构后访问 `this`
- **[P1] Multipart DoS 检查位置**：Part 数量上限检查从 `push_back` 之后移到之前，避免先分配后丢弃

### Changed
- **Middleware 重构**：提取公共 `buildChain()` 方法消除 `build()`/`execute()` 逻辑重复；新增无参 `execute(HttpRequest&)` 重载走缓存路径，双参 `execute(req, finalHandler)` 始终动态构建
- **Session ID 生成**：从 `std::mt19937_64`（伪随机）改为 `OpenSSL RAND_bytes`（密码学安全），hex 编码改为查表法消除 `ostringstream` 开销
- **Cookie 安全默认值**：`CookieOptions` 默认 `httpOnly=true`、`secure=true`、`sameSite="Lax"`；`SessionOptions::secure` 同步改为 `true`
- **Session 嵌套锁消除**：`Session::lastAccess_` 从 `chrono::time_point`（mutex 保护）改为 `atomic<int64_t>` 纳秒时间戳，`touch()` / `lastAccess()` 无锁操作
- **send(PmrBuffer&&) 语义修复**：改为调用 `buffer.readAll()` 走 `send(std::string&&)` 的 move 通道，不再退化为拷贝
- **Router urlDecode 快速路径**：先扫描路径是否含 `%`/`+`，无编码字符时跳过 `urlDecode` 分配；`RouteKey` 引入透明哈希（`RouteKeyView` + `is_transparent`），`staticRoutes_.find()` 直接用 `string_view` 查找，消除每请求的 `std::string` 堆分配
- **HttpServer 中间件调用**：已 `build()` 场景改用无参 `execute(req)`，每请求省去一次 `std::function` 堆分配

### Added
- `SessionOptions::maxSessions`（默认 100000）：Session 存储上限，`create()` 达到上限时返回 `nullptr`，中间件返回 503

## [1.0.1] - 2026-04-12

### Fixed
- `INSTALL_INTERFACE` include 路径修正为 `include/hical/core` 和 `include/hical/asio`，修复 `find_package` 后头文件找不到的问题
- Windows 下 `ws2_32`/`mswsock` 统一移至 `hical_core` 目标 `PRIVATE` 链接，消费者无需手动添加

### Changed
- 移除根 `CMakeLists.txt` 中全局 `include_directories`，改为完全依赖 `target_include_directories` 传递

### Added
- 新增 `HICAL_BUILD_TESTS` / `HICAL_BUILD_EXAMPLES` CMake 选项（默认 ON），作为库分发时可关闭以加快构建
- `GTest` 改为按需查找，仅 `HICAL_BUILD_TESTS=ON` 时才 `find_package`
- 新增 `hical::hical_core` ALIAS 目标，方便消费者使用命名空间形式链接
- 新增 `ports/hical61-hical/` vcpkg overlay port（`portfile.cmake`、`vcpkg.json`、`usage`）
- 新增 `docs/integration_guide.md`：vcpkg overlay、FetchContent、cmake install 三种集成方式说明

## [1.0.0] - 2026-04-12

首次公开发布。

### Added

**网络层 & 异步核心**
- Boost.Asio/Beast 异步网络层，协程 I/O（`co_await` + `boost::asio::use_awaitable`）
- `EventLoopPool` 多线程池（1 线程 : 1 io_context，轮询分发）
- SSL/TLS 支持（模板化 `GenericConnection<ssl::stream<tcp::socket>>`，编译期分支）

**HTTP 框架**
- 静态路由（hash map O(1)）+ 参数路由（`{id}` 模式）+ WebSocket 路由
- 洋葱模型中间件管线（`MiddlewarePipeline`）
- `HttpServer` 一键启动门面

**内存 & 性能**
- 三层 PMR 内存策略：全局同步池 / 线程本地池 / 请求级单调缓冲
- `PmrBuffer` 统一缓冲区（prepend 区域 + 自动扩容）

**类型系统**
- C++20 Concepts 编译期约束（`EventLoopLike`、`TcpConnectionLike`、`TimerLike`、`NetworkBackend`）

**C++26 反射层（双轨设计）**
- `Reflection.h` — 特性检测 `HICAL_HAS_REFLECTION`，`RouteInfo`，类型萃取
- `MetaJson.h` — 自动 JSON 序列化/反序列化（`toJson` / `fromJson` / `req.readJson<T>()`）
- `MetaRoutes.h` — 自动路由注册（`HICAL_HANDLER` / `HICAL_ROUTES` 宏 + `registerRoutes()`）

**Cookie / Session / 静态文件 / 文件上传**
- Cookie：RFC 6265 兼容解析（懒解析 + 缓存，first-wins 语义），`HttpResponse::setCookie` 含 CRLF 注入防护
- 静态文件服务：`serveStatic` 工厂函数，27 种 MIME 类型、ETag/304 缓存、路径遍历防护、64 MB 大小限制
- Multipart 文件上传：RFC 7578 `multipart/form-data` 解析，Part 数量上限 256（DoS 防护）
- Session 会话管理：内存 `SessionManager`，懒 GC，128 位随机 ID，线程安全 `Session`，`makeSessionMiddleware` 中间件工厂
- `HttpRequest` 请求级属性存储（`setAttribute` / `getAttribute<T>`）
- `HttpTypes.h` 新增 `hPayloadTooLarge = 413` 状态码

**工程**
- GitHub Actions CI（GCC 14 / Clang 20 / MSYS2 MINGW64 / MSVC + vcpkg 四平台矩阵）
- 232 个测试用例（GTest + CTest 集成），clang-format / clang-tidy 检查
- MSVC + vcpkg 支持（`vcpkg.json` 清单）
- 社区基础设施：`CONTRIBUTING.md`、`CODE_OF_CONDUCT.md`、`SECURITY.md`、PR/Issue 模板

### Security

- Cookie `Set-Cookie` 头 CRLF 注入防护
- 静态文件路径遍历防护
- Multipart Part 数量上限（DoS 防护）
- Session ID 使用密码学安全的随机数生成

[Unreleased]: https://github.com/Hical61/Hical/compare/v2.7.3...HEAD
[2.7.3]: https://github.com/Hical61/Hical/compare/v2.7.2...v2.7.3
[2.7.2]: https://github.com/Hical61/Hical/compare/v2.7.1...v2.7.2
[2.7.1]: https://github.com/Hical61/Hical/compare/v2.7.0...v2.7.1
[2.7.0]: https://github.com/Hical61/Hical/compare/v2.6.8...v2.7.0
[2.6.8]: https://github.com/Hical61/Hical/compare/v2.6.7...v2.6.8
[2.6.7]: https://github.com/Hical61/Hical/compare/v2.6.6...v2.6.7
[2.6.6]: https://github.com/Hical61/Hical/compare/v2.6.5...v2.6.6
[2.6.5]: https://github.com/Hical61/Hical/compare/v2.6.4...v2.6.5
[2.6.4]: https://github.com/Hical61/Hical/compare/v2.6.3...v2.6.4
[2.6.3]: https://github.com/Hical61/Hical/compare/v2.6.2...v2.6.3
[2.6.2]: https://github.com/Hical61/Hical/compare/v2.6.1...v2.6.2
[2.6.1]: https://github.com/Hical61/Hical/compare/v2.6.0...v2.6.1
[2.6.0]: https://github.com/Hical61/Hical/compare/v2.5.2...v2.6.0
[2.5.2]: https://github.com/Hical61/Hical/compare/v2.5.1...v2.5.2
[2.5.1]: https://github.com/Hical61/Hical/compare/v2.5.0...v2.5.1
[2.5.0]: https://github.com/Hical61/Hical/compare/v2.4.0...v2.5.0
[2.4.0]: https://github.com/Hical61/Hical/compare/v2.3.0...v2.4.0
[2.3.0]: https://github.com/Hical61/Hical/compare/v2.2.0...v2.3.0
[2.2.0]: https://github.com/Hical61/Hical/compare/v2.1.0...v2.2.0
[2.1.0]: https://github.com/Hical61/Hical/compare/v2.0.0...v2.1.0
[2.0.0]: https://github.com/Hical61/Hical/compare/v1.0.1...v2.0.0
[1.0.1]: https://github.com/Hical61/Hical/compare/v1.0.0...v1.0.1
[1.0.0]: https://github.com/Hical61/Hical/releases/tag/v1.0.0
