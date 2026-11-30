/**
 * @file HttpServer.h
 * @brief HTTP 服务器顶层门面
 */

#pragma once

#include "Router.h"
#include "Middleware.h"
#include "HttpRequest.h"
#include "HttpResponse.h"
#include "Coroutine.h"
#include "SslContext.h"
#include "IdleFd.h"
#include "IdleScanner.h"
#include "TimerService.h"
#ifdef HICAL_HAS_HTTP2
	#include "Http2Options.h"
#endif
#include "../asio/AsioEventLoop.h"
#include "../asio/EventLoopPool.h"
#include <boost/asio.hpp>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace hical
{

#ifdef HICAL_HAS_HTTP2
	namespace detail
	{
		class HttpConnectionRegistry;
		class Http2ServiceBudget;
	} // namespace detail
#endif

	/**
	 * @brief HTTP 服务器
	 * 高层封装：自己起 acceptLoop 管连接，整合 EventLoopPool + Router + 中间件管道。
	 * 提供简洁的 API 配置路由、中间件，一键启动。
	 * 用法：
	 * ```cpp
	 * hical::HttpServer server(8080);    // 监听 0.0.0.0:8080
	 * server.listen("127.0.0.1", 8080);  // 可选：改成只监听本机回环
	 * server.router().get("/", handler);
	 * server.use(logMiddleware);
	 * server.start();                    // 阻塞
	 * ```
	 * 构造三选一：`HttpServer()`（端口 0 + 单线程）、`HttpServer(port)`、
	 * `HttpServer(port, ioThreads)`。端口传 0 表示交给系统分配，启动之后用 `endpoint()`
	 * 或 `port()` 查实际端口。监听地址默认 `0.0.0.0`，想只监听某块网卡就在 `start()`
	 * 之前调 `listen()`，几个 listen 入口都只能在 `start()` 之前调。
	 * @note 线程模型
	 * 采用 1 Thread : 1 io_context 架构。baseLoop_ 运行 accept/signal/GC，
	 * ioPool_ 中的 worker loop 处理连接 I/O。每个 worker loop 单线程运行，
	 * 同一 loop 上的协程天然串行，无需 strand。当 ioThreads > 1 时，
	 * 不同 loop 上的路由 handler 仍可能并发调用。
	 */
	class HttpServer
	{
	public:
		/**
		 * @brief 默认构造单线程 HTTP 服务器，等价于 HttpServer(0, 1)
		 * 端口传 0 表示交给系统挑，所以 start() 之后绑的是个随机端口，不是某个固定值。
		 * 想要固定端口就写 HttpServer(port)，或者构造完再 listen(port) / listen(ip, port)。
		 */
		explicit HttpServer();

		/**
		 * @brief 构造 HTTP 服务器
		 * @param port 监听端口（监听地址默认为 0.0.0.0，可用 listen() 在 start() 前改）
		 * @param ioThreads IO 线程数（默认 1，即单线程）
		 */
		explicit HttpServer(uint16_t port, size_t ioThreads = 1);

		~HttpServer();

		/**
		 * @brief 获取路由器引用（用于注册路由）
		 * @return 路由器引用
		 */
		[[nodiscard]] Router& router();

		/**
		 * @brief 添加中间件
		 * @param middleware 中间件处理器
		 */
		void use(MiddlewareHandler middleware);

		/**
		 * @brief 添加命名中间件（启用 profiling 时记录名称用于统计）
		 * @param name 中间件名称
		 * @param middleware 中间件处理器
		 */
		void use(const std::string& name, MiddlewareHandler middleware);

		/**
		 * @brief 添加同步前置中间件（无协程帧开销）
		 * 认证、限流这类只做判断的中间件用这个，省掉协程帧。
		 * 示例：
		 * ```cpp
		 * server.use(makeJwtAuthMiddleware({.secret = "..."}));
		 * server.use(makeRateLimiterMiddleware({.config = {100.0, 200.0}}));
		 * ```
		 * @param before 前置处理器（返回 nullopt 继续，返回 HttpResponse 拦截）
		 */
		void use(SyncBeforeHandler before);

		/**
		 * @brief 添加同步前/后中间件（无协程帧开销）
		 * @param before 前置处理器
		 * @param after 后置处理器（可为空）
		 */
		void use(SyncBeforeHandler before, SyncAfterHandler after);

		/**
		 * @brief 添加命名同步中间件（启用 profiling 时记录名称用于统计）
		 * @param name 中间件名称
		 * @param before 前置处理器
		 * @param after 后置处理器（可为空）
		 */
		void use(const std::string& name, SyncBeforeHandler before, SyncAfterHandler after = nullptr);

		/**
		 * @brief 添加同步后置中间件（无协程帧开销）
		 * 只有出口逻辑，没有前置逻辑。helmet、gzip 这类只改响应的中间件直接用这个：
		 * ```cpp
		 * server.use(makeHelmetMiddleware());
		 * server.use(makeGzipCompressionMiddleware());
		 * ```
		 * 多个 after 之间按注册逆序执行：后注册的在洋葱里更靠内，它的 after 先跑。
		 * @param after 后置处理器
		 */
		void use(SyncAfterHandler after);

		/**
		 * @brief 添加命名同步后置中间件（启用 profiling 时记录名称用于统计）
		 * @param name 中间件名称
		 * @param after 后置处理器
		 */
		void use(const std::string& name, SyncAfterHandler after);

		/**
		 * @brief 添加需要请求 body 的中间件
		 * 语义同 use()，额外声明这一层要读请求 body。链构建时会在第一个声明者之前插一道
		 * body 门，声明者排到门之后，验签类中间件才拿得到完整 req.body()。
		 * 只在真需要读 body 时用：声明了会让该层之前的无效请求也走一遍读 body。
		 * @param middleware 中间件处理器
		 */
		void useBody(MiddlewareHandler middleware);

		/**
		 * @brief 添加需要请求 body 的命名中间件（启用 profiling 时记录名称用于统计）
		 * @param name 中间件名称
		 * @param middleware 中间件处理器
		 */
		void useBody(const std::string& name, MiddlewareHandler middleware);

		/**
		 * @brief 添加需要请求 body 的同步前/后中间件（无协程帧开销）
		 * @param before 前置处理器（返回 nullopt 继续，返回 HttpResponse 拦截）
		 * @param after 后置处理器（可为空）
		 */
		void useBody(SyncBeforeHandler before, SyncAfterHandler after = nullptr);

		/**
		 * @brief 添加需要请求 body 的命名同步中间件（启用 profiling 时记录名称用于统计）
		 * @param name 中间件名称
		 * @param before 前置处理器
		 * @param after 后置处理器（可为空）
		 */
		void useBody(const std::string& name, SyncBeforeHandler before, SyncAfterHandler after = nullptr);

#ifdef HICAL_ENABLE_MIDDLEWARE_PROFILING
		/**
		 * @brief 获取中间件计时统计快照
		 * @return 各层中间件的统计数据
		 * @note 管线里只要带了 Sync 中间件（认证、限流这类），这个函数就返回空 vector——别当成统计没开：
		 *       profiling 链挂不上 Sync 条目，整条管线会退回普通链，统计对象也一并清掉，
		 *       启动日志里会有一条 WARN 说明原因
		 */
		[[nodiscard]] std::vector<MiddlewarePipeline::TimingSnapshot> middlewareStats() const;
#endif

		/**
		 * @brief 启用 SSL/TLS
		 * 必须在 start() 之前调用。
		 * @param certFile 证书文件路径
		 * @param keyFile 私钥文件路径
		 */
		void enableSsl(const std::string& certFile, const std::string& keyFile);

		/**
		 * @brief 获取 enableSsl() 建好的 SSL 上下文
		 * 想调 setMinProtocolVersion() 这类必须在 start() 之前生效的参数，从这里拿到实例再改。
		 * start() 之后 H2 构建会冻结协议配置，那时再调只能在冻结窗口外被拒。
		 * @return 未调用 enableSsl() 时为空；否则与服务器内部持有的是同一个实例
		 */
		[[nodiscard]] std::shared_ptr<SslContext> sslContext() const noexcept;

#ifdef HICAL_HAS_HTTP2
		/**
		 * @brief 设置 HTTP/2 资源配置，必须在 start() 之前调用
		 * @param options 资源预算；非法配置抛 invalid_argument
		 * @note 与 enableSsl() 的调用顺序无关；start() 时没有 TLS 会明确报错
		 */
		void enableHttp2(Http2Options options = {});

		/**
		 * @brief 获取已占用的 TCP 连接槽数量快照，允许跨线程查询
		 * @return 包括尚未启动的会话和握手；每个 TCP 连接只占一个槽
		 */
		[[nodiscard]] size_t activeConnectionCount() const noexcept;

		/**
		 * @brief 获取独立控制表的登记数量快照，允许跨线程查询
		 * @return 启动配置尚未发布或未启用 HTTP/2 时为 0；该快照与连接槽快照不保证同时取得
		 */
		[[nodiscard]] size_t controlledConnectionCount() const;
#endif

		/**
		 * @brief 设置最大请求体大小
		 * @param bytes 最大字节数（默认 1MB）
		 */
		void setMaxBodySize(size_t bytes);

		/**
		 * @brief 设置最大请求头大小
		 * @param bytes 最大字节数（默认 8KB）
		 */
		void setMaxHeaderSize(size_t bytes);

		/**
		 * @brief 设置最大并发连接数
		 * @param maxConns 最大连接数（0 表示不限制，默认 10000）
		 * @note 过大的值可能在低配服务器上被连接洪水攻击导致 OOM。
		 * 可使用 recommendedMaxConnections() 根据可用内存计算推荐值。
		 */
		void setMaxConnections(size_t maxConns);

		/**
		 * @brief 根据可用内存计算推荐的最大连接数（明文口径）
		 * 按每连接约 16KB 估算（readBuf 借还 + PmrBuffer 懒分配后空闲约 8KB，
		 * 再加活跃连接临时缓冲和 socket 开销），
		 * 预留 30% 内存给业务逻辑和系统开销。
		 * @param availableMemoryMB 可用内存（MB）
		 * @return 推荐的最大连接数（最多 100 万；只管推荐值，setMaxConnections 不受此限）
		 */
		[[nodiscard]] static size_t recommendedMaxConnections(size_t availableMemoryMB);

		/**
		 * @brief 根据可用内存计算推荐的最大连接数（区分明文/TLS）
		 * TLS 连接下 ssl::stream 一构造出来就 eager 分配两个 17KB 的 TLS 记录缓冲
		 * （Boost 的 stream_core，output/input 各一块，跟有没有收发数据无关），
		 * 空闲连接光 SSL 层就多占约 34KB，故 TLS 口径按每连接约 50KB 估算
		 * （16KB 明文开销 + 34KB TLS 缓冲）。
		 * @param availableMemoryMB 可用内存（MB）
		 * @param isTls 是否为 TLS 连接
		 * @return 推荐的最大连接数（最多 100 万；只管推荐值，setMaxConnections 不受此限）
		 */
		[[nodiscard]] static size_t recommendedMaxConnections(size_t availableMemoryMB, bool isTls);

		/**
		 * @brief 设置空闲连接超时时间
		 * @param seconds 超时秒数（0 表示不超时，默认 60 秒）
		 */
		void setIdleTimeout(double seconds);

		/**
		 * @brief 设置内存池 GC 间隔
		 * @param seconds GC 间隔秒数（0 表示关闭自动 GC，默认 60 秒）
		 */
		void setGcInterval(double seconds);

		/**
		 * @brief 设置优雅关机超时时间
		 * @param seconds 有限非负秒数（默认 30 秒，0 表示立即强制关闭）
		 * @throw std::invalid_argument 秒数为负数或非有限值
		 * @note 允许跨线程更新；已开始的排空仍使用开始时取得的期限
		 */
		void setShutdownTimeout(double seconds);

		/**
		 * @brief 错误处理器类型
		 * 当路由 handler 或中间件抛出异常时调用，返回自定义错误响应。
		 * @param e 捕获的异常
		 * @param req 当前请求
		 * @return 错误响应
		 */
		using ErrorHandler = std::function<HttpResponse(const std::exception& e, const HttpRequest& req)>;

		/**
		 * @brief 设置全局错误处理器
		 * @param handler 错误处理回调
		 * @note 必须在 start() 之前调用
		 */
		void setErrorHandler(ErrorHandler handler);

		/**
		 * @brief 注册周期性任务
		 * 任务由 HttpServer 统一管理生命周期：start() 时自动启动，stop() 时自动
		 * 取消定时器并让协程退出，调用方不需要自己管停止标志。
		 * @param name 任务名（日志与统计用）
		 * @param interval 周期间隔
		 * @param callback 每次触发的协程体
		 * @throw std::logic_error 当 start() 已调用后注册
		 * @throw std::invalid_argument interval 非正或 callback 为空
		 * @note 必须在 start() 之前调用
		 */
		void addPeriodicTask(const std::string& name,
							 std::chrono::milliseconds interval,
							 std::function<Awaitable<void>()> callback);

		/**
		 * @brief 启动服务器（阻塞）
		 * 调用后阻塞当前线程，直到 stop() 被调用。
		 * @warning 当 ioThreads > 1 时，路由 handler 可能被多个线程并发调用，
		 * handler 中访问的任何共享状态必须自行保证线程安全。
		 */
		void start();

		/**
		 * @brief 停止服务器
		 */
		void stop();

		/**
		 * @brief 发起优雅停机：停止接纳新连接/流，等待已有请求完成，超时后强制关闭。
		 * 可从所属 loop 或其他线程调用；本调用立即返回，start() 等全部任务收尾后才返回。
		 * 仅对已启动的服务器生效，重复调用无副作用；对象必须存活到 start() 返回。
		 */
		void gracefulStop();

		/**
		 * @brief 服务器是否正在运行
		 * @return true 如果正在运行
		 */
		[[nodiscard]] bool isRunning() const;

		/**
		 * @brief 设置监听地址
		 * 只监听给定 endpoint（比如仅本机 127.0.0.1），必须在 start() 之前调用。
		 * 不调用时监听 0.0.0.0（IPv4）+ 构造时传入的端口。
		 * @param ep 监听地址，IPv4/IPv6 由地址族决定
		 */
		void listen(const boost::asio::ip::tcp::endpoint& ep);

		/**
		 * @brief 设置监听 IP 和端口
		 * @param ip IP 地址字符串（IPv4 点分十进制或 IPv6 字面量）
		 * @param port 端口号（0 表示由系统分配）
		 * @throw ip 不是合法 IP 字面量时抛出 boost::system::system_error
		 */
		void listen(const std::string& ip, uint16_t port);

		/**
		 * @brief 设置监听端口并绑定通配地址（0.0.0.0，所有 IPv4 接口）
		 * 会覆盖之前 listen(...) 设过的地址，即切回默认的「全接口监听」。
		 * @param port 端口号（0 表示由系统分配）
		 */
		void listenAny(uint16_t port);

		/**
		 * @brief 获取监听地址与实际端口
		 * start() 之前返回配置的地址中端口可能还是 0，start() 之后为内核实际分配的端口。
		 * @return 监听 endpoint
		 */
		[[nodiscard]] boost::asio::ip::tcp::endpoint endpoint() const;

		/**
		 * @brief 获取监听端口
		 * start() 之前返回配置的地址中端口可能还是 0，start() 之后为内核实际分配的端口。
		 * @return 端口号
		 */
		[[nodiscard]] uint16_t port() const;

		/**
		 * @brief 获取底层 io_context 引用
		 * 用于创建需要 io_context 的外部组件（如数据库连接池）。
		 * @warning 不要在 start() 之后手动调用 ioCtx.run()
		 * @return io_context 引用
		 */
		[[nodiscard]] boost::asio::io_context& ioContext();

		/**
		 * @brief 已发起的响应写次数（合批效果诊断 / 测试用）
		 * 一次「写一趟」记一笔：批里的多个响应合成一次写只算一笔，文件响应按一次调用算一笔。
		 * 不追求 syscall 级精确，看的是响应到 socket 之间走了几趟。
		 * 只有先调过 enableResponseWriteCount() 才有数，否则恒为 0。
		 * @return 本 server 全部连接累计的写次数
		 */
		[[nodiscard]] size_t responseWriteCount() const;

		/**
		 * @brief 打开响应写次数统计（诊断 / 测试用）
		 * 默认关着：计数器是所有 worker 共用的一个原子量，热路径上每条响应都 fetch_add
		 * 会变成跨核弹 cache line，跟合批省 syscall 的目的正好对着干。
		 * 打开后 handleSession 在建连接时取一次计数器指针，之后本连接每条响应才记账。
		 * 重复调没关系（本质就是置个标志，幂等），因为测试里可能好几个用例共用一套 setup。
		 * @throw std::logic_error 已经在 start() 之后才调——那时连接都建好了，
		 *        再打开只能统计到一半，没意义，直接拦下来
		 */
		void enableResponseWriteCount();

	private:
		// accept 占位之后即拥有计数，作为协程参数移交，未启动的帧也能归还。
		class ConnectionReservation
		{
		public:
			/**
			 * @brief 接管已占用的全局连接槽，并占用目标 loop 的负载
			 * @param server 拥有已占用全局槽的服务器
			 * @param loopConnections 目标 loop 的连接计数
			 */
			ConnectionReservation(HttpServer& server, std::atomic<size_t>& loopConnections) noexcept;
			/**
			 * @brief 转移计数所有权，原守卫不再归还
			 * @param other 转出所有权的守卫
			 */
			ConnectionReservation(ConnectionReservation&& other) noexcept;
			~ConnectionReservation();

			ConnectionReservation(const ConnectionReservation&) = delete;
			ConnectionReservation& operator=(const ConnectionReservation&) = delete;
			ConnectionReservation& operator=(ConnectionReservation&&) = delete;

		private:
			HttpServer* server_;
			std::atomic<size_t>* loopConnections_;
		};

		// 两条 accept 路径共用：连接上限、负载占位、TLS 包装与投递。
		template <typename SpawnFn>
		bool commitAcceptedSocket(boost::asio::ip::tcp::socket socket,
								  std::atomic<size_t>& loopConnections,
								  SpawnFn&& spawn);

		// 协程式连接监听（每个 acceptor 独立运行）
		Awaitable<void> acceptLoop(boost::asio::ip::tcp::acceptor& acceptor,
								   IdleFd& idleFd,
								   std::atomic<size_t>& acceptorConnections);

		// 协程式 HTTP 会话处理（模板化，支持 tcp::socket 和 ssl::stream<tcp::socket>）
		template <typename SocketType>
		Awaitable<void> handleSession(SocketType socket, ConnectionReservation reservation);

		// 协程式 WebSocket 会话处理（headers 已从 readBuf 拷贝为 owned，调用前已 release readBuf）
		Awaitable<void> handleWebSocket(boost::asio::ip::tcp::socket socket,
										std::string wsKey,
										std::string wsExtensions,
										std::string wsProtocol,
										const Router::WsRoute& wsRoute);

		// 协程式 SSE 会话处理（接管 socket，发送响应头后持续推送）
		Awaitable<void> handleSseSession(boost::asio::ip::tcp::socket socket, const Router::SseRoute& sseRoute);

		// 内存池定期 GC 协程
		Awaitable<void> gcLoop();

		// 停止所有 loop（baseLoop + ioPool）
		void stopAllLoops();

		// 关闭所有 acceptor（stop/gracefulStop 共用）
		void closeAllAcceptors();

		// 仅在 base loop 执行；生命周期控制锁保护 owner 指针，不在此方法内重复取锁。
		void beginGracefulStopOnLoop();

		struct StopControl;
		std::shared_ptr<StopControl> stopControl_;

		// 会话帧归还计数时会检查关服状态，三个 atomic 都必须比 io_context 活得久。
		std::atomic<size_t> activeConnections_ {0};
		std::atomic<bool> draining_ {false};
		std::atomic<bool> running_ {false};

		// 响应写次数，同上：handleSession 的协程帧会引用它，必须比 io_context 活得久
		std::atomic<size_t> responseWriteCount_ {0};

		// 写次数统计的开关，默认关。handleSession 建连接时读一次（relaxed 够用：
		// 只要求 start() 之前那次写对它之后的读可见，中间没有别的数据要靠它排序），
		// 关着就把 nullptr 传给 recordResponseWrite，生产路径只剩一次空指针判断
		std::atomic<bool> writeCountEnabled_ {false};

		// 监听 IP 与端口
		// listenAddr_ 只在 start() 之前写，之后只读，不用原子。
		// port_ 必须原子: 端口 0 时 start() 会回写内核分配的端口，而 port() 可能被别的线程轮询。
		boost::asio::ip::address listenAddr_ {boost::asio::ip::address_v4::any()};
		std::atomic<uint16_t> port_;
		std::atomic<bool> listenLock_ {false};

		size_t ioThreads_;
#ifdef HICAL_HAS_HTTP2
		// start 配置阶段创建一次，在 started_ 的 release/acquire 发布后只读。
		// 声明在 io_context 前，确保销毁残留会话帧时控制表仍然存活。
		std::unique_ptr<detail::HttpConnectionRegistry> connectionRegistry_;
#endif
		AsioEventLoop baseLoop_;                // 主 loop（accept + signal + GC）
		std::unique_ptr<EventLoopPool> ioPool_; // IO 线程池（ioThreads-1 个 worker loop）

		// idleScanners_ 在 baseLoop_/ioPool_ 之后声明 → 先析构。
		// 让 ~IdleScanner 的 timer 在 io_context 还活着时自然销毁。
		// 原注释担心 Guard::~Guard 回调 scanner->unregisterEntry() 时 scanner 已死
		// 的问题，在当前 releaseWork 路径下不成立——stop() 的 closeAll 关闭所有 socket，
		// 协程在 baseLoop_.run() 返回前已退出，Guard 析构在 scanner 析构前已完成。
		std::vector<std::unique_ptr<IdleScanner>> idleScanners_;

		// 每个 loop 一个 TimerService（跟 allLoops 一一对应），sleep() 靠
		// currentThreadTimerService() 拿它。同样声明在 baseLoop_/ioPool_ 之后 → 先析构，
		// 保证服务里的 timer 在 io_context 还活着时才销毁。
		// stop() 不碰它：shutdown() 会把没触发的回调直接扔掉，而挂在 sleep 上的协程就靠
		// 那个回调唤醒，提前关掉会让它永远醒不过来、baseLoop_.run() 收不了尾。等到
		// 析构阶段再扔就无所谓了，那时候循环已经退出。
		std::vector<std::unique_ptr<TimerService>> timerServices_;

		// SO_REUSEPORT 多 acceptor，不支持时回退单 acceptor
		std::vector<std::unique_ptr<boost::asio::ip::tcp::acceptor>> acceptors_;
		std::vector<std::unique_ptr<IdleFd>> idleFds_;
		bool reusePortEnabled_ {false};

		Router router_;
		MiddlewarePipeline middlewarePipeline_;

		std::shared_ptr<SslContext> sslCtx_;
#ifdef HICAL_HAS_HTTP2
		std::optional<Http2Options> http2Options_;
		std::shared_ptr<detail::Http2ServiceBudget> http2ServiceBudget_;
#endif

		// start() 后配置不可改
		std::atomic<bool> started_ {false};

		// WebSocket 升级专用的预构建中间件链（finalHandler 返回 200 占位）
		MiddlewareNext wsMiddlewareChain_;

		// 请求大小限制
		size_t maxBodySize_ {1024 * 1024}; // 1MB
		size_t maxHeaderSize_ {8192};      // 8KB

		// 连接数限制（0 表示不限制，默认 10000）
		// atomic：accept 协程在多个 acceptor 线程并发读它，运行时也允许动态调整
		std::atomic<size_t> maxConnections_ {10000};

		// 空闲连接超时（秒，0 表示不超时）
		double idleTimeout_ {60.0};

		// fd 耗尽处理：已移至 idleFds_（每个 acceptor 配独立 IdleFd）

		// 内存池 GC 间隔（秒，0 表示关闭自动 GC）
		double gcInterval_ {60.0};

		// 优雅关机
		std::atomic<double> shutdownTimeout_ {30.0};

		// 全局错误处理器
		ErrorHandler errorHandler_;

		// gcLoop 的 timer，放成员上是为了 stop 时能从外面 cancel 掉
		std::optional<boost::asio::steady_timer> gcTimer_;

		// 只在 base loop 操作；强制关闭或最后一个连接退出时取消，避免空服仍等待旧期限。
		std::optional<boost::asio::steady_timer> shutdownTimer_;

		// signal_set 放成员上——stop() 得能 cancel 它，不然 async_wait 会卡住 run() 不退
		std::optional<boost::asio::signal_set> signals_;

		// 周期性任务描述。start() 时每个任务起一个循环协程跑在 baseLoop_ 上，
		// stop() 时置 stopRequested + cancel 定时器让协程退出。
		// 注册只允许发生在 start() 之前，那时还是单线程，所以 periodicTasks_ 不用加锁；
		// start() 之后 addPeriodicTask 直接抛异常，容器不再变化。
		//
		// 存 unique_ptr 而不是直接放值：PeriodicTask 里那个 std::atomic<bool> 不可拷贝
		// 也不可移动，vector 扩容时搬不动元素（编译不过）。换成 unique_ptr 后容器搬的是
		// 指针，元素地址稳定，循环协程可以放心持有 PeriodicTask*。
		//
		// periodicTasks_ 声明在 baseLoop_/ioPool_ 之后 → 先析构。里面的 steady_timer
		// 在 stop() 已 cancel，这里只是兜底，保证就算走了非正常路径，timer 也在
		// io_context 还活着时先销毁。
		struct PeriodicTask
		{
			std::string name;
			std::chrono::milliseconds interval;
			std::function<Awaitable<void>()> callback;
			std::shared_ptr<boost::asio::steady_timer> timer; // 协程体内创建，stop() 时 cancel
			std::atomic<bool> stopRequested {false};          // stop() 置位，协程每轮检查决定是否退出
		};

		// 周期任务循环协程：等 interval → 跑 callback → 再等下一轮，直到 stopRequested。
		// 详见 HttpServer.cpp 里关于「周期语义」和「异常不终止任务」的注释。
		Awaitable<void> runPeriodicTask(PeriodicTask* task);

		std::vector<std::unique_ptr<PeriodicTask>> periodicTasks_;
	};

} // namespace hical
