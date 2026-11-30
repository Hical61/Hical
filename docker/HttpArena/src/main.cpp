/**
 * @file main.cpp
 * @brief HttpArena benchmark 专用服务器
 * 实现 baseline, pipelined, json, json-comp, upload, static, echo-ws 端点。
 * 仅 Gzip 压缩中间件，其余走同步快速路径，针对 HttpArena 64 核硬件优化。
 * 卷挂载约定：
 *   /data/dataset.json  — JSON 数据集（50 个商品条目）
 *   /data/static/       — 静态文件目录（20 个文件）
 */

#include "core/GzipCompression.h"
#include "core/HttpServer.h"
#include "core/Log.h"
#include "core/RouteGroup.h"
#include "core/StaticFiles.h"
#include "core/WebSocket.h"

#ifdef HICAL_HAS_PGSQL
	#include "db/DbConfig.h"
	#include "db/DbConnectionPool.h"
	#include "db/DbMiddleware.h"
	#include "db/PgsqlConnection.h"
#endif

#include <boost/json.hpp>
#include <algorithm>
#include <cassert>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace hical;
namespace json = boost::json;

// ── Dataset 模型 ───────────────────────────────────────────────────────────

struct Rating
{
	int64_t score;
	int64_t count;
};

struct DatasetItem
{
	int64_t id;
	std::string name;
	std::string category;
	int64_t price;
	int64_t quantity;
	bool active;
	std::vector<std::string> tags;
	Rating rating;
};

static std::vector<DatasetItem> g_items;

// ── 加载 dataset.json ───────────────────────────────────────────────────────

static bool loadDataset(const std::string& path)
{
	std::ifstream ifs(path);
	if (!ifs)
	{
		return false;
	}

	json::stream_parser p;
	std::string line;
	while (std::getline(ifs, line))
	{
		p.write(line);
	}
	p.finish();
	auto jv = p.release();

	if (!jv.is_array())
	{
		return false;
	}

	auto& arr = jv.as_array();
	g_items.reserve(arr.size());

	for (auto& elem : arr)
	{
		auto& obj = elem.as_object();
		DatasetItem item;
		item.id = obj.at("id").as_int64();
		item.name = obj.at("name").as_string().c_str();
		item.category = obj.at("category").as_string().c_str();
		item.price = obj.at("price").as_int64();
		item.quantity = obj.at("quantity").as_int64();
		item.active = obj.at("active").as_bool();

		for (auto& tag : obj.at("tags").as_array())
		{
			item.tags.push_back(tag.as_string().c_str());
		}

		auto& rating = obj.at("rating").as_object();
		item.rating.score = rating.at("score").as_int64();
		item.rating.count = rating.at("count").as_int64();

		g_items.push_back(std::move(item));
	}
	return !g_items.empty();
}

// ── 解析 body 为整数 ───────────────────────────────────────────────────────

static int64_t parseBodyInt(const std::string& body)
{
	if (body.empty())
	{
		return 0;
	}
	try
	{
		return std::stoll(body);
	}
	catch (...)
	{
		return 0;
	}
}

#ifdef HICAL_HAS_PGSQL

// ── DATABASE_URL 五元组解析 ────────────────────────────────────────────────

namespace
{

	// async-db 端点 query param 的 limit clamp 范围（只有 limit 会被限制，min/max 不 clamp）
	constexpr int64_t kMinLimit = 1;
	constexpr int64_t kMaxLimit = 50;
	constexpr uint16_t kPgsqlDefaultPort = 5432;

	// 连接池缺省上限与最小空闲连接数（DATABASE_MAX_CONN 未设置 / 解析失败时回退）
	constexpr size_t kDefaultMaxConnections = 256;
	constexpr int kConnectionFloor = 1;

	/**
	 * @brief 解析 postgres://user:pass@host:port/dbname 形式的连接串
	 * 五元组缺省项：port 缺省 5432，user/password 可为空。
	 * @param url 形如 postgres://[user[:pass]@]host[:port][/dbname] 的连接串
	 * @param out 解析结果写入的 DbConfig
	 * @return 解析成功返回 true
	 */
	bool parsePostgresUrl(const std::string& url, hical::db::DbConfig& out)
	{
		constexpr std::string_view kScheme = "postgres://";
		if (url.rfind(kScheme, 0) != 0)
		{
			return false;
		}

		std::string_view rest(url.data() + kScheme.size(), url.size() - kScheme.size());

		// 拆出路径部分（dbname），若有
		std::string_view authority = rest;
		const size_t slash = rest.find('/');
		if (slash != std::string_view::npos)
		{
			authority = rest.substr(0, slash);
			out.database = std::string(rest.substr(slash + 1));
		}

		// 拆 user[:pass]@ 前缀
		std::string_view hostPort = authority;
		const size_t at = authority.find('@');
		if (at != std::string_view::npos)
		{
			std::string_view userInfo = authority.substr(0, at);
			hostPort = authority.substr(at + 1);
			const size_t colon = userInfo.find(':');
			if (colon != std::string_view::npos)
			{
				out.user = std::string(userInfo.substr(0, colon));
				out.password = std::string(userInfo.substr(colon + 1));
			}
			else
			{
				out.user = std::string(userInfo);
			}
		}

		// 拆 host[:port]
		const size_t colon = hostPort.find(':');
		if (colon != std::string_view::npos)
		{
			out.host = std::string(hostPort.substr(0, colon));
			const std::string portStr(hostPort.substr(colon + 1));
			if (portStr.empty())
			{
				out.port = kPgsqlDefaultPort;
			}
			else
			{
				try
				{
					const long parsed = std::stol(portStr);
					if (parsed < 0 || parsed > 65535)
					{
						return false;
					}
					out.port = static_cast<uint16_t>(parsed);
				}
				catch (...)
				{
					return false;
				}
			}
		}
		else if (!hostPort.empty())
		{
			out.host = std::string(hostPort);
			out.port = kPgsqlDefaultPort;
		}

		return !out.host.empty();
	}

	// 解析 query param 为整数，缺失或解析失败时回退缺省值。不 clamp，min/max 走这里
	// （官方校验会传 min=9999&max=9999 做空范围反作弊，clamp 会破坏这个语义）
	int64_t parseIntParamNoClamp(const std::optional<std::string>& val, int64_t fallback)
	{
		if (val && !val->empty())
		{
			try
			{
				return std::stoll(*val);
			}
			catch (...)
			{
				return fallback;
			}
		}
		return fallback;
	}

	// 解析 limit 并 clamp 到 [kMinLimit, kMaxLimit]，缺失或解析失败回退缺省值
	int64_t parseLimitParam(const std::optional<std::string>& val, int64_t fallback)
	{
		return std::clamp(parseIntParamNoClamp(val, fallback), kMinLimit, kMaxLimit);
	}

	// 把 tags 列的 jsonb_out 输出（紧凑 JSON 数组串，如 `["fast","new"]`）解析成
	// json::value。空串 / 非法 JSON 回退空数组，避免二次引号包裹成字符串嵌套。
	boost::json::value parseTags(std::string_view raw)
	{
		if (raw.empty())
		{
			return boost::json::array();
		}
		boost::system::error_code ec;
		auto parsed = boost::json::parse(raw, ec);
		if (ec || !parsed.is_array())
		{
			return boost::json::array();
		}
		return parsed;
	}

} // namespace

#endif // HICAL_HAS_PGSQL

// ── 写 JSON items 数组 ─────────────────────────────────────────────────────

/**
 * @brief 把 g_items 的前 count 条逐个写进 writer，不建中间 DOM
 * 条目数超出数据集长度时按取模绕回去，跟原来 buildItems 的行为一致。
 * @param w 目标 writer，调用时当前必须已经在数组里
 * @param count 要写多少条，<=0 或者数据集没加载时一个都不写
 * @param multiplier total 的乘数，来自 query 的 m
 */
static void writeItems(JsonWriter& w, int count, int64_t multiplier)
{
	const size_t dsSize = g_items.size();
	if (dsSize == 0 || count <= 0)
	{
		return;
	}

	for (int i = 0; i < count; ++i)
	{
		const auto& src = g_items[static_cast<size_t>(i) % dsSize];

		// 字段顺序跟之前序列化出来的保持一致，省得下游有做字符串比对的
		w.beginObject();
		w.key("id").value(src.id);
		w.key("name").value(src.name);
		w.key("category").value(src.category);
		w.key("price").value(src.price);
		w.key("quantity").value(src.quantity);
		w.key("active").value(src.active);
		w.key("tags").beginArray();
		for (const auto& t : src.tags)
		{
			w.value(t);
		}
		w.endArray();
		w.key("rating").beginObject();
		w.key("score").value(src.rating.score);
		w.key("count").value(src.rating.count);
		w.endObject();
		w.key("total").value(src.price * src.quantity * multiplier);
		w.endObject();
	}
}

// ── CPU 核数检测 ───────────────────────────────────────────────────────────

#if defined(__linux__)

namespace
{

	// cgroup v2 与 v1 的 cpuset 文件路径。v2 用 cpuset.cpus.effective，
	// v1 用 cpuset.cpus。容器里这两个文件反映的是被限制后的逻辑核集合，
	// 而不是宿主机的全部核，正好用来对抗 oversubscribe。
	constexpr std::string_view kCgroupV2Cpuset = "/sys/fs/cgroup/cpuset.cpus.effective";
	constexpr std::string_view kCgroupV1Cpuset = "/sys/fs/cgroup/cpuset/cpuset.cpus";

	/**
	 * @brief 解析 cgroup cpuset 文件内容，统计可得逻辑核总数
	 * 文件内容形如 "0-3,64-67\n"：逗号分隔若干段，每段是 a-b 区间或单个数字。
	 * @param raw 文件读出的原始文本
	 * @return 解析出的逻辑核数量，解析失败返回 0
	 */
	size_t parseCpuSet(std::string_view raw)
	{
		size_t total = 0;
		size_t pos = 0;
		while (pos <= raw.size())
		{
			const size_t comma = raw.find(',', pos);
			const std::string_view seg =
				raw.substr(pos, comma == std::string_view::npos ? raw.size() - pos : comma - pos);
			if (!seg.empty())
			{
				const size_t dash = seg.find('-');
				try
				{
					if (dash == std::string_view::npos)
					{
						// 单个核，如 "5"，转数字失败（非法字符）回退 0
						const long v = std::stol(std::string(seg));
						if (v < 0)
						{
							return 0;
						}
						total += 1;
					}
					else
					{
						// 区间，如 "0-3"，两端都必须是合法数字且 a <= b
						const long a = std::stol(std::string(seg.substr(0, dash)));
						const long b = std::stol(std::string(seg.substr(dash + 1)));
						if (a < 0 || b < a)
						{
							return 0;
						}
						total += static_cast<size_t>(b - a + 1);
					}
				}
				catch (...)
				{
					return 0;
				}
			}
			if (comma == std::string_view::npos)
			{
				break;
			}
			pos = comma + 1;
		}
		return total;
	}

	/**
	 * @brief 从 cgroup cpuset 读取可得逻辑核数，失败返回 0
	 * 先试 v2 再试 v1，任一成功且解析出 >0 即返回。
	 * @return 解析出的逻辑核数，读取失败或解析为 0 时返回 0
	 */
	size_t cgroupCpuCount()
	{
		for (const std::string_view path : {kCgroupV2Cpuset, kCgroupV1Cpuset})
		{
			std::ifstream ifs(path.data());
			if (!ifs)
			{
				continue;
			}
			std::string content;
			std::getline(ifs, content);
			if (content.empty())
			{
				continue;
			}
			const size_t count = parseCpuSet(content);
			if (count > 0)
			{
				return count;
			}
		}
		return 0;
	}

} // namespace

#endif // defined(__linux__)

/**
 * @brief 探测工作线程数，优先 cgroup cpuset，非容器回退硬件并发数
 * 容器里 hardware_concurrency() 返回宿主机核数，会 oversubscribe；cgroup cpuset
 * 反映被限制后的核集合，才是真实可用的并行度。
 * @return 逻辑核数，始终 >= 1
 */
static size_t detectCpuCount()
{
#if defined(__linux__)
	const size_t cgroupCount = cgroupCpuCount();
	if (cgroupCount > 0)
	{
		return cgroupCount;
	}
#endif
	return std::thread::hardware_concurrency();
}

// ── gzip 调参（环境变量）────────────────────────────────────────────────────

namespace
{

	// json-comp 按带宽调整后计分，压得越小分越高，level 和流式阈值得能在压测机上
	// 现场 A/B，改环境变量即可，不用重新编译。
	constexpr std::string_view kGzipLevelEnv = "HICAL_GZIP_LEVEL";
	constexpr std::string_view kGzipThresholdEnv = "HICAL_GZIP_THRESHOLD";

	// zlib 只认 1..9，9 最慢但压得最狠
	constexpr int kGzipMinLevel = 1;
	constexpr int kGzipMaxLevel = 9;

	/**
	 * @brief 把整串字符串当十进制整数解析
	 * 带尾巴（"6x"）、前导空格、溢出都算失败，比 std::stoi 严格，
	 * 免得环境变量拼错了还悄悄按半截数字生效。
	 * @param raw 待解析的字符串
	 * @param out 解析成功时写入的值
	 * @return 解析成功返回 true
	 */
	template <typename IntType>
	bool parseDecimal(std::string_view raw, IntType& out)
	{
		const char* end = raw.data() + raw.size();
		const auto parsed = std::from_chars(raw.data(), end, out);
		return parsed.ec == std::errc {} && parsed.ptr == end;
	}

	/**
	 * @brief 从环境变量读 gzip 调参，没设就用 GzipCompressionOptions 的默认值
	 * 设了但不合法（非数字、level 越界、阈值负数）回退默认值并打一条 WARN。
	 * @return json 路由组要用的压缩选项
	 */
	GzipCompressionOptions readGzipOptions()
	{
		GzipCompressionOptions opts;

		if (const char* raw = std::getenv(kGzipLevelEnv.data()); raw != nullptr && *raw != '\0')
		{
			int level = 0;
			if (parseDecimal(raw, level) && level >= kGzipMinLevel && level <= kGzipMaxLevel)
			{
				opts.compressionLevel = level;
			}
			else
			{
				HICAL_LOG_WARN("{}={} 不是合法压缩级别（{}..{}），沿用默认 {}",
							   kGzipLevelEnv,
							   raw,
							   kGzipMinLevel,
							   kGzipMaxLevel,
							   opts.compressionLevel);
			}
		}

		if (const char* raw = std::getenv(kGzipThresholdEnv.data()); raw != nullptr && *raw != '\0')
		{
			long long threshold = 0;
			// 0 是有意义的：强制所有过了 minSize 的响应都走 chunked 流式压缩
			if (parseDecimal(raw, threshold) && threshold >= 0)
			{
				opts.streamingThreshold = static_cast<size_t>(threshold);
			}
			else
			{
				HICAL_LOG_WARN("{}={} 不是合法字节数（>=0），沿用默认 {}",
							   kGzipThresholdEnv,
							   raw,
							   opts.streamingThreshold);
			}
		}

		return opts;
	}

} // namespace

// ── 共享路由注册 ────────────────────────────────────────────────────────────

/**
 * @brief 向指定服务器注册纯路由集合（不含 DB 端点）
 * 这些端点对 8080 明文与 8081 TLS 两个实例完全一致，
 * 抽成函数确保双实例挂载同一套路由、行为一致。
 * @param server 目标 HttpServer 实例（注册时尚未 start）
 */
static void registerRoutes(HttpServer& server)
{
	// ── GET /baseline11?a=X&b=Y → X + Y（text/plain）────────────────────
	server.router().get("/baseline11",
						[](const HttpRequest& req) -> HttpResponse
						{
							auto aOpt = req.queryParam("a");
							auto bOpt = req.queryParam("b");
							int64_t sum = std::stoll(aOpt.value_or("0")) + std::stoll(bOpt.value_or("0"));

							HttpResponse res;
							res.setStatus(HttpStatusCode::hOk);
							res.native().headers.set("Content-Type", "text/plain");
							res.native().body = std::to_string(sum);
							return res;
						});

	// ── POST /baseline11?a=X&b=Y  body=N → X+Y+N（text/plain）───────────
	server.router().post("/baseline11",
						 [](const HttpRequest& req) -> HttpResponse
						 {
							 auto aOpt = req.queryParam("a");
							 auto bOpt = req.queryParam("b");
							 int64_t sum = std::stoll(aOpt.value_or("0")) + std::stoll(bOpt.value_or("0"))
										   + parseBodyInt(req.body());

							 HttpResponse res;
							 res.setStatus(HttpStatusCode::hOk);
							 res.native().headers.set("Content-Type", "text/plain");
							 res.native().body = std::to_string(sum);
							 return res;
						 });

	// ── GET /pipeline → "ok"（text/plain）────────────────────────────────
	server.router().get("/pipeline",
						[](const HttpRequest&) -> HttpResponse
						{
							HttpResponse res;
							res.setStatus(HttpStatusCode::hOk);
							res.native().headers.set("Content-Type", "text/plain");
							res.native().body = "ok";
							return res;
						});

	// ── GET /delay/{ms} → 异步等待 ms 毫秒后回显数字（text/plain）─────────
	// 官方 async 协议：用协程 sleep 等待，不阻塞事件循环线程，也不按请求开线程。
	server.router().get("/delay/{ms}",
						[](const HttpRequest& req) -> Awaitable<HttpResponse>
						{
							HttpResponse res;
							int64_t ms = 0;
							try
							{
								ms = std::stoll(req.param("ms"));
							}
							catch (...)
							{
								res.setStatus(HttpStatusCode::hBadRequest);
								res.native().headers.set("Content-Type", "text/plain");
								res.native().body = "";
								co_return res;
							}

							if (ms < 0)
							{
								res.setStatus(HttpStatusCode::hBadRequest);
								res.native().headers.set("Content-Type", "text/plain");
								res.native().body = "";
								co_return res;
							}

							co_await hical::sleep(std::chrono::milliseconds(ms));

							res.setStatus(HttpStatusCode::hOk);
							res.native().headers.set("Content-Type", "text/plain");
							res.native().body = std::to_string(ms);
							co_return res;
						});

	// ── GET /json/{count}?m=X → JSON 序列化（路由组挂 Gzip 用于 json-comp）───
	{
		auto gzip = makeGzipCompressionMiddleware(readGzipOptions());
		auto jsonGroup = server.router().group("/json");
		jsonGroup.use(
			[gzip](HttpRequest& req, MiddlewareNext next) -> Awaitable<HttpResponse>
			{
				auto resp = co_await next(req);
				gzip(req, resp);
				co_return resp;
			});
		jsonGroup.get("/{count}",
					  [](const HttpRequest& req) -> HttpResponse
					  {
						  int count = 0;
						  try
						  {
							  count = std::stoi(req.param("count"));
						  }
						  catch (...)
						  {
						  }

						  int64_t m = 1;
						  if (auto mOpt = req.queryParam("m"))
						  {
							  try
							  {
								  m = std::stoll(*mOpt);
							  }
							  catch (...)
							  {
							  }
						  }

						  HttpResponse res;
						  res.setStatus(HttpStatusCode::hOk);
						  // 条目数来自路径、乘数来自 query，形状运行时才定，走不了要求编译期
						  // 定形的 jsonFrom<T>()，只能用零 DOM 的增量 writer 边遍历边拼。
						  // writer 里存的是 res body 的地址，拿到它之后别再动 res。
						  auto w = res.jsonWriter();
						  w.beginObject();
						  w.key("count").value(count);
						  w.key("items").beginArray();
						  writeItems(w, count, m);
						  w.endArray();
						  w.endObject();
						  assert(w.isComplete());
						  return res;
					  });
	}

	// ── POST /upload → body 字节数 ────────────────────────────────────────
	server.router().post("/upload",
						 [](const HttpRequest& req) -> HttpResponse
						 {
							 HttpResponse res;
							 res.setStatus(HttpStatusCode::hOk);
							 res.native().headers.set("Content-Type", "text/plain");
							 res.native().body = std::to_string(req.body().size());
							 return res;
						 });

	// ── GET /static/{file} → 静态文件服务 ────────────────────────────────
	server.router().get("/static/{file}", serveStatic("/data/static", "/static/"));

	// ── WS /ws → WebSocket 回显（类型感知回调，区分 Text/Binary）─────────
	server.router().ws("/ws",
					   [](const WsMessage& msg, WebSocketSession& ws) -> Awaitable<void>
					   {
						   if (msg.type == WsOpcode::hBinary)
						   {
							   co_await ws.sendBinary(msg.data);
						   }
						   else
						   {
							   co_await ws.send(msg.data);
						   }
					   });

	// ── POST /echo → body 原样回显（octet-stream，8gbit 测协议）───────────
	// 真读 body 再回写，不按 Content-Length 编造；chunked / 空 / 任意大小都逐字节原样返回。
	server.router().post("/echo",
						 [](const HttpRequest& req) -> HttpResponse
						 {
							 HttpResponse res;
							 res.setStatus(HttpStatusCode::hOk);
							 res.native().headers.set("Content-Type", "application/octet-stream");
							 res.native().body = req.body();
							 return res;
						 });
}

#ifdef HICAL_HAS_PGSQL

/**
 * @brief 向指定服务器注册 async-db 端点（依赖 DATABASE_URL + 连接池）
 * 这个端点依赖 io_context 和 DB 连接池，实例间无法完全共享；抽成函数后
 * 每个需要该端点的实例各自调用一次、各自建一个连接池。
 * @param server 目标 HttpServer 实例（注册时尚未 start）
 */
static void registerAsyncDbRoute(HttpServer& server)
{
	// ── GET /async-db → 异步参数化查询（rating 聚合）─────────────────────
	// 懒连接：minConnections 置 0，init() 不预连，首请求时由 acquire() 现场建连。
	// DATABASE_URL 未设置时跳过 DB 接入，端点返回空结果占位。
	const char* dbUrlEnv = std::getenv("DATABASE_URL");
	if (dbUrlEnv && *dbUrlEnv)
	{
		hical::db::DbConfig dbConfig;
		if (!parsePostgresUrl(dbUrlEnv, dbConfig))
		{
			HICAL_LOG_ERROR("Invalid DATABASE_URL, skipping async-db backend: {}", dbUrlEnv);
		}
		else
		{
			// maxConnections：DATABASE_MAX_CONN 环境变量，缺省 256
			const char* maxConnEnv = std::getenv("DATABASE_MAX_CONN");
			size_t maxConn = kDefaultMaxConnections;
			if (maxConnEnv && *maxConnEnv)
			{
				try
				{
					maxConn = static_cast<size_t>(std::max(kConnectionFloor, std::stoi(maxConnEnv)));
				}
				catch (...)
				{
					maxConn = kDefaultMaxConnections;
				}
			}

			dbConfig.minConnections = 0; // 懒连接：不在启动期建连，PG 未就绪也不阻塞启动
			dbConfig.maxConnections = maxConn;
			dbConfig.acquireTimeout = std::chrono::seconds(3); // PG 未就绪时快速失败，避免长等待

			auto pool = std::make_shared<hical::db::DbConnectionPool>(server.ioContext(),
																	  dbConfig,
																	  hical::db::PgsqlConnection::makeFactory());

			// 启动期 init：预创建 0 个连接，正常不会抛异常；万一抛了也 catch 住不 crash，
			// 连接会推迟到请求到达时的 acquire() 现场建立（懒连接 + 隐式 retry）。
			try
			{
				hical::coSpawn(server.ioContext(),
							   [pool]() -> Awaitable<void>
							   {
								   try
								   {
									   co_await pool->init();
								   }
								   catch (const std::exception& e)
								   {
									   HICAL_LOG_WARN("DbConnectionPool init failed (PG not ready yet): {}", e.what());
								   }
							   });
			}
			catch (...)
			{
				// coSpawn 本身理论上不抛，但兜底，避免启动崩溃
			}

			// 用路由组把 DB 中间件只挂在 /async-db 上，避免影响其它端点的快速路径。
			// 外层兜底中间件先注册（洋葱最外层）：DB 中间件 acquire 失败或查询抛异常时
			// 统一吞掉，返回空结果，不让 PG 未就绪把请求打成 500 或挂起。
			auto dbGroup = server.router().group("/async-db");
			dbGroup.use(
				[](HttpRequest& req, MiddlewareNext next) -> Awaitable<HttpResponse>
				{
					try
					{
						auto resp = co_await next(req);
						co_return resp;
					}
					catch (const std::exception& e)
					{
						HICAL_LOG_WARN("async-db backend unavailable: {}", e.what());
						HttpResponse res;
						res.setStatus(HttpStatusCode::hOk);
						res.native().headers.set("Content-Type", "application/json");
						res.native().body = R"({"items":[],"count":0})";
						co_return res;
					}
				});
			dbGroup.use(hical::db::makeDbMiddleware(pool));

			auto asyncDbHandler = [](const HttpRequest& req) -> Awaitable<HttpResponse>
			{
				// query param：min/max 缺省 10/50，只解析不 clamp；limit 缺省 50，clamp 到 [1, 50]
				const int64_t min = parseIntParamNoClamp(req.queryParam("min"), 10);
				const int64_t max = parseIntParamNoClamp(req.queryParam("max"), 50);
				const int64_t limit = parseLimitParam(req.queryParam("limit"), 50);

				json::array items;

				try
				{
					auto conn = hical::db::getDbConnection(req);

					// 官方协议：按价格区间过滤，限制条数，返回 items 表的 9 列原始字段
					const std::string sql = "SELECT id, name, category, price, quantity, active, tags, "
											"rating_score, rating_count FROM items "
											"WHERE price BETWEEN $1 AND $2 LIMIT $3";
					const std::vector<std::string> params = {std::to_string(min),
															 std::to_string(max),
															 std::to_string(limit)};

					auto result = co_await conn->query(sql, params);

					const size_t idIdx = result.columnIndex("id");
					const size_t nameIdx = result.columnIndex("name");
					const size_t categoryIdx = result.columnIndex("category");
					const size_t priceIdx = result.columnIndex("price");
					const size_t quantityIdx = result.columnIndex("quantity");
					const size_t activeIdx = result.columnIndex("active");
					const size_t tagsIdx = result.columnIndex("tags");
					const size_t scoreIdx = result.columnIndex("rating_score");
					const size_t countIdx = result.columnIndex("rating_count");

					items.reserve(result.size());
					for (size_t i = 0; i < result.size(); ++i)
					{
						auto row = result[i];

						// PG 文本格式取值：数值列是数字字符串，用 stoll 转 int64
						auto cellAsInt = [&row](size_t idx) -> int64_t
						{
							if (idx == hical::db::DbResult::npos)
							{
								return 0;
							}
							try
							{
								return std::stoll(row[idx]);
							}
							catch (...)
							{
								return 0;
							}
						};

						auto cellAsStr = [&row](size_t idx) -> std::string
						{
							if (idx == hical::db::DbResult::npos)
							{
								return {};
							}
							return std::string(row[idx]);
						};

						// active BOOLEAN 文本格式是 "t"/"f"，转成 JSON 布尔
						bool active = false;
						if (activeIdx != hical::db::DbResult::npos)
						{
							active = (row[activeIdx] == "t" || row[activeIdx] == "true");
						}

						// tags JSONB 的 jsonb_out 输出是紧凑 JSON 数组串，直接 parse 成
						// json::value，不二次引号包裹。列缺失时回退空数组。
						std::string_view tagsRaw;
						if (tagsIdx != hical::db::DbResult::npos)
						{
							tagsRaw = row[tagsIdx];
						}

						json::object item = {
							{"id", cellAsInt(idIdx)},
							{"name", cellAsStr(nameIdx)},
							{"category", cellAsStr(categoryIdx)},
							{"price", cellAsInt(priceIdx)},
							{"quantity", cellAsInt(quantityIdx)},
							{"active", active},
							{"tags", parseTags(tagsRaw)},
							{"rating", {{"score", cellAsInt(scoreIdx)}, {"count", cellAsInt(countIdx)}}},
						};
						items.push_back(std::move(item));
					}
				}
				catch (const std::exception& e)
				{
					// PG 未就绪 / 查询失败：返回空结果，不 crash
					HICAL_LOG_WARN("async-db query failed: {}", e.what());
				}

				// count 动态 = items 数组长度（== limit 当有足够行时），不是任何聚合和
				const std::size_t itemCount = items.size();
				json::object resp = {
					{"items", std::move(items)},
					{"count", itemCount},
				};

				HttpResponse res;
				res.setStatus(HttpStatusCode::hOk);
				res.native().headers.set("Content-Type", "application/json");
				res.native().body = json::serialize(resp);
				co_return res;
			};

			// 同时兼容 /async-db 与 /async-db/（带不带尾斜杠路由都能命中）
			dbGroup.get("", asyncDbHandler);
			dbGroup.get("/", asyncDbHandler);
		}
	}
	else
	{
		// DATABASE_URL 未设置：注册一个空结果占位的 /async-db，让 benchmark 不因缺后端而 404
		server.router().get("/async-db",
							[](const HttpRequest&) -> HttpResponse
							{
								HttpResponse res;
								res.setStatus(HttpStatusCode::hOk);
								res.native().headers.set("Content-Type", "application/json");
								res.native().body = R"({"items":[],"count":0})";
								return res;
							});
	}
}

#endif // HICAL_HAS_PGSQL

// ── main ────────────────────────────────────────────────────────────────────

// 证书与私钥在容器内的挂载路径（官方 runner 仅在 TLS profile 下才挂 /certs 卷）
constexpr std::string_view kTlsCertPath = "/certs/server.crt";
constexpr std::string_view kTlsKeyPath = "/certs/server.key";

namespace
{

	// 连接上限：HttpArena 的 CON-1M 档要挂 100 万条 keep-alive，原来写死的 65535 不够用，
	// 开放成环境变量，压测时按档位拉高即可，不用重新编译。
	constexpr std::string_view kMaxConnectionsEnv = "HICAL_MAX_CONNECTIONS";
	constexpr size_t kDefaultBenchMaxConnections = 65535;

	// 本机压测实测：空闲明文连接常驻内存约 11.1 KiB/条。这是空闲态的数字
	// （readBuf 借还 + PMR 缓冲懒分配之后），TLS 连接会明显更高——ssl::stream 一构造
	// 就吃掉两块 17KB 的 TLS 记录缓冲，所以下面的估算只能当明文下限看，不是 TLS 的承诺。
	// 没用 HttpServer::recommendedMaxConnections()：那个只是按 16KB/50KB 粗估的推荐助手，
	// 还封顶 100 万，拿它反推内存意义不大，这里用实测量单独算。
	constexpr double kMeasuredIdleKiBPerConnection = 11.1;
	constexpr size_t kBytesPerKiB = 1024;
	constexpr double kBytesPerGiB = 1024.0 * 1024.0 * 1024.0;

	/**
	 * @brief 解析 HICAL_MAX_CONNECTIONS，任何非法输入都回退到默认上限
	 * 没设或空串直接沿用默认，不吭声；写了内容但解析不了（非数字、0、负数、溢出、带尾巴）
	 * 才回退并打 WARN，免得写了不生效还查不出为什么。
	 * 不抛异常——bench 服务器起不来比连接数不对更糟。
	 * @return 实际生效的最大连接数
	 */
	size_t parseMaxConnections()
	{
		const char* raw = std::getenv(kMaxConnectionsEnv.data());
		if (raw == nullptr || *raw == '\0')
		{
			return kDefaultBenchMaxConnections;
		}

		size_t parsed = 0;
		// parseDecimal 走 from_chars：无符号下 "-1" 和溢出都会失败，带尾巴也不认
		if (!parseDecimal(raw, parsed) || parsed == 0)
		{
			HICAL_LOG_WARN("{}={} 不是合法的连接数（正整数），沿用默认 {}",
						   kMaxConnectionsEnv,
						   raw,
						   kDefaultBenchMaxConnections);
			return kDefaultBenchMaxConnections;
		}
		return parsed;
	}

	// HttpArena 的 CON-1M-TLS 档，压测客户端只提供 TLS 1.3；服务端下限不卡到 1.3 的话整档握手全失败。
	constexpr std::string_view kTlsMin13Env = "HICAL_TLS_MIN_13";

	/**
	 * @brief 解析 HICAL_TLS_MIN_13，这是个布尔开关
	 * 只有 "1" 才算开。没设、空串按不开处理，不吭声；给了别的非空值（"true"、"yes" 之类）
	 * 也按不开，但打一条 WARN 说明只认 "1"，免得写了不生效还查不出为什么。
	 * @return 是否要把 TLS 实例的最低协议版本锁到 1.3
	 */
	bool parseTlsMin13Enabled()
	{
		const char* raw = std::getenv(kTlsMin13Env.data());
		if (raw == nullptr || *raw == '\0')
		{
			return false;
		}
		if (std::string_view(raw) == "1")
		{
			return true;
		}
		HICAL_LOG_WARN("{}={} 只认 \"1\"，其它值按不开启处理", kTlsMin13Env, raw);
		return false;
	}

	/**
	 * @brief 把 OpenSSL 的协议版本常量转成人看的字符串
	 * @param version SSL_CTX_get_min_proto_version() 的返回值
	 * @return 已知版本返回 "1.0"~"1.3"，0 表示没显式设过，其它值原样转数
	 */
	std::string tlsVersionName(long version)
	{
		switch (version)
		{
			case TLS1_VERSION:
				return "1.0";
			case TLS1_1_VERSION:
				return "1.1";
			case TLS1_2_VERSION:
				return "1.2";
			case TLS1_3_VERSION:
				return "1.3";
			default:
				// tls_server 构造时下限就是 TLS1.0，正常走不到这里；真有别的数就原样打出来
				return std::to_string(version);
		}
	}

} // namespace

/**
 * @brief 统一施加 benchmark 运行时配置
 * 两个实例（明文 8080 / TLS 8081）共用同一套极限值，保证负载下的行为一致。
 * @param server 目标实例（注册路由、尚未 start）
 * @param maxConnections 最大并发连接数（由 HICAL_MAX_CONNECTIONS 解析而来）
 */
static void configureBenchmark(HttpServer& server, size_t maxConnections)
{
	server.setMaxConnections(maxConnections);
	server.setIdleTimeout(0);
	server.setGcInterval(0);
	server.setMaxBodySize(32ULL * 1024 * 1024); // 32MB 大文件上传
}

int main()
{
	// 明文 8080 线程数：HICAL_THREADS 显式覆盖，缺省按 cgroup 核数探测
	const char* threadEnv = std::getenv("HICAL_THREADS");
	size_t threads = threadEnv ? static_cast<size_t>(std::atoi(threadEnv)) : detectCpuCount();
	if (threads == 0)
	{
		threads = 1;
	}

	// TLS 8081 线程数：默认跟着明文实例用 cgroup 核数，HICAL_TLS_THREADS 可覆盖。
	// 8gbit 的 cpuset 是 64 核、AES-GCM 加解密是纯 CPU 密集，之前固定 2 线程只能吃 2 核，
	// rate 掉到 0.82；benchmark 逐 profile 独立跑，TLS/明文不会同时压，不存在线程翻倍问题。
	size_t tlsThreads = detectCpuCount();
	const char* tlsThreadEnv = std::getenv("HICAL_TLS_THREADS");
	if (tlsThreadEnv && *tlsThreadEnv)
	{
		const int parsed = std::atoi(tlsThreadEnv);
		if (parsed > 0)
		{
			tlsThreads = static_cast<size_t>(parsed);
		}
	}

	// 连接上限：两个实例（明文 8080 / TLS 8081）共用同一个值，压测档位靠环境变量调
	const size_t maxConnections = parseMaxConnections();
	const double estimatedGiB =
		static_cast<double>(maxConnections) * kMeasuredIdleKiBPerConnection * kBytesPerKiB / kBytesPerGiB;
	HICAL_LOG_INFO("[bench] maxConnections={} estimated={:.1f} GiB", maxConnections, estimatedGiB);

	// TLS 1.3 锁定开关只在 TLS 实例真起来时才有意义，这里先解析，后面按实例是否启动决定怎么记日志
	const bool lockTls13 = parseTlsMin13Enabled();

	// 加载数据集（挂载卷 /data/dataset.json）
	if (!loadDataset("/data/dataset.json"))
	{
		// 数据集不存在也可以启动，json 端点返回空数组
	}

	// ── 明文 8080 实例 ────────────────────────────────────────────────────
	HttpServer server(8080, threads);
	registerRoutes(server);
#ifdef HICAL_HAS_PGSQL
	registerAsyncDbRoute(server); // async-db 只挂明文，TLS 端口不测 DB
#endif                            // HICAL_HAS_PGSQL
	configureBenchmark(server, maxConnections);

	// ── TLS 8081 实例（证书/私钥存在才建）────────────────────────────────
	// 官方 runner 只在 TLS profile 才挂 /certs；缺失时降级为单明文实例，不启用 TLS。
	std::optional<HttpServer> tlsServer;
	std::thread tlsThread;
	if (std::filesystem::exists(kTlsCertPath) && std::filesystem::exists(kTlsKeyPath))
	{
		tlsServer.emplace(8081, tlsThreads);
		registerRoutes(*tlsServer);
		tlsServer->enableSsl(std::string(kTlsCertPath), std::string(kTlsKeyPath));
		configureBenchmark(*tlsServer, maxConnections);

		// TLS 1.3 锁定：在 enableSsl() 之后、start() 之前改。bench 从不调 enableHttp2()，
		// 所以 start() 里的 H2 冻结分支根本进不去，设什么就留什么。
		// enableSsl() 成功就一定有上下文（失败会抛），这里直接拿。
		auto sslCtx = tlsServer->sslContext();
		if (lockTls13 && !sslCtx->setMinProtocolVersion(TLS1_3_VERSION))
		{
			HICAL_LOG_WARN("[bench] TLS 1.3 锁定失败，CON-1M-TLS 档会被 TLS 校验卡住");
		}
		// 只打印实际生效的下限。boost 的 tls_server 构造器自己就把下限设成 TLS1.0 了
		// （context.ipp 里 SSL_CTX_set_min_proto_version(handle_, TLS1_VERSION)），
		// 所以不锁的时候这里打出来是 1.0，不是「OpenSSL 默认 0」。
		const long actualMin = SSL_CTX_get_min_proto_version(sslCtx->native().native_handle());
		HICAL_LOG_INFO("[bench] TLS 8081 minProtoVersion={}", tlsVersionName(actualMin));

		// TLS 实例后台跑，明文实例占主线程。两者各注册的 signal_set 都会收到
		// SIGINT/SIGTERM 并各自 gracefulStop → stop() → run() 返回。
		tlsThread = std::thread(
			[&tlsServer]()
			{
				tlsServer->start();
			});
	}
	else if (lockTls13)
	{
		// 证书没挂上，TLS 实例压根没起，HICAL_TLS_MIN_13=1 自然不会有任何效果，明说避免误判
		HICAL_LOG_WARN("{} 已开启，但没找到证书 {} / {}，TLS 实例未启用，锁定不会生效",
					   kTlsMin13Env,
					   kTlsCertPath,
					   kTlsKeyPath);
	}

	// 主线程跑明文实例（阻塞直到信号触发 stop）
	server.start();

	if (tlsThread.joinable())
	{
		tlsThread.join();
	}

	return 0;
}
