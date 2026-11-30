# 测试程序

# ASan/UBSan 构建下 test binary 启动较慢，默认 5 秒 discovery timeout 不够，统一提高到 30 秒
include(GoogleTest)
set(HICAL_TEST_DISCOVERY_TIMEOUT 30)

# 使用 TestHttpClient.h 的测试需要 picohttpparser include 路径
# （picohttpparser 是 hical_core 的 PRIVATE 实现细节，测试直接引用需单独声明）
set(TESTS_NEEDING_PICOHTTPPARSER
    test_middleware_body
    test_http_server
    test_websocket
    test_ws_advanced
    test_ws_pipeline
    test_integration
    test_graceful_shutdown
    test_error_handler
    test_expect_continue
    test_chunked_sse
    test_http_client
    test_http_server_perf
    test_optimistic_write
)

# 这几个测试整篇基于 C++20 回退路线的宏 API（HICAL_JSON / HICAL_ROUTES / HICAL_HANDLER），
# 而那些宏在 C++26 反射路径下被定义成空（MetaJson.h / MetaRoutes.h 的 #else 分支），
# 开反射时它们编不过。反射路径的测试是另外的 test_meta_anno / test_meta_schema /
# test_collect_member。
set(HICAL_CXX20_ONLY_TESTS
    test_reflection
    test_openapi
    test_compile_time_json
    test_perfect_hash_router
)

# helper：封装三行样板（add_executable + target_link_libraries + gtest_discover_tests）
function(hical_add_test name)
    if(HICAL_ENABLE_REFLECTION AND name IN_LIST HICAL_CXX20_ONLY_TESTS)
        message(STATUS "反射构建：跳过 ${name}（基于 C++20 宏 API）")
        return()
    endif()
    add_executable(${name} ${name}.cpp ${CMAKE_CURRENT_SOURCE_DIR}/test_main.cpp)
    target_link_libraries(${name} PRIVATE hical_core GTest::gtest)
    gtest_discover_tests(${name} DISCOVERY_TIMEOUT ${HICAL_TEST_DISCOVERY_TIMEOUT})
endfunction()

# --- 核心 / 网络层 ---
hical_add_test(test_basic)                # 基础功能冒烟测试
hical_add_test(test_error)                # 错误码
hical_add_test(test_asio_event_loop)      # AsioEventLoop
hical_add_test(test_asio_tcp_connection)  # GenericConnection (PlainConnection)
hical_add_test(test_memory_pool)          # MemoryPool 和 PmrBuffer
hical_add_test(test_asio_timer)           # AsioTimer
hical_add_test(test_timer_service)        # TimerService 集中式定时器
hical_add_test(test_ssl_connection)       # SSL 连接
hical_add_test(test_ssl_context)          # SslContext 配置（最低 TLS 版本等）
hical_add_test(test_coroutine)            # 协程工具
hical_add_test(test_tcp_server)           # TcpServer + EventLoopPool
hical_add_test(test_numa_topology)        # NUMA 拓扑检测与绑核验证

# --- HTTP 层 ---
hical_add_test(test_http_types)           # HTTP 类型
hical_add_test(test_http2_contract)       # 协议契约在 HTTP/2 ON/OFF 下都验证
if(HICAL_WITH_HTTP2)
    hical_add_test(test_http2_codec)
    hical_add_test(test_http2_alpn)
    hical_add_test(test_http2_lifecycle)
    hical_add_test(test_http2_drain)
    hical_add_test(test_http2_budget)
    hical_add_test(test_http2_headers)
    hical_add_test(test_http2_stream)
    hical_add_test(test_http2_flow_control)
    hical_add_test(test_http2_output)
    hical_add_test(test_http2_response)
    hical_add_test(test_http2_body)
    hical_add_test(test_http2_file)
    hical_add_test(test_http2_limits)
    hical_add_test(test_http2_stress)
    hical_add_test(test_http2_gzip)
    hical_add_test(test_http2_cancellation)
    hical_add_test(test_http2_transport)
    hical_add_test(test_http2_server)
    hical_add_test(test_http2_request)
    hical_add_test(test_http2_middleware)
endif()
hical_add_test(test_router)               # 路由器
hical_add_test(test_route_group)          # 路由组
hical_add_test(test_middleware)           # 中间件
hical_add_test(test_middleware_body)      # 中间件 body 声明接口
hical_add_test(test_http_server)          # HttpServer 集成
hical_add_test(test_http_framing)         # HTTP 请求格式验证
hical_add_test(test_websocket)            # WebSocket
hical_add_test(test_ws_advanced)          # WebSocket 高级功能（Binary/Close/Subprotocol/Context/Param/Hub/Heartbeat）
hical_add_test(test_ws_pipeline)          # WebSocket 单 read 多帧 drain（16 帧一次写、逐条回显）
hical_add_test(test_perfect_hash_router)  # PerfectHashRouter 正确性
hical_add_test(test_concepts)             # Concepts 编译期验证
hical_add_test(test_reflection)           # 反射层（MetaJson + MetaRoutes）
hical_add_test(test_ct_conv)              # CTConv 命名转换与整型转字符串
hical_add_test(test_meta_anno)            # C++26 注解框架（反射可用时才跑）
hical_add_test(test_meta_schema)          # C++26 JSON Schema（反射可用时才跑）
hical_add_test(test_collect_member)       # C++26 成员收集（反射可用时才跑）
hical_add_test(test_integration)          # 端到端集成
hical_add_test(test_cookie)               # Cookie 解析与 Set-Cookie
hical_add_test(test_static_files)         # 静态文件服务、ETag、路径遍历防护
hical_add_test(test_multipart)            # multipart/form-data 上传解析
hical_add_test(test_session)              # Session 生命周期与线程安全
hical_add_test(test_query_params)         # 查询参数解析
hical_add_test(test_form_params)          # 表单参数解析
hical_add_test(test_redirect)             # 重定向便捷方法
hical_add_test(test_cors)                 # CORS 中间件
hical_add_test(test_rate_limiter)         # 速率限制（Token Bucket）
hical_add_test(test_helmet)              # 安全头中间件
hical_add_test(test_health)              # 健康检查端点
hical_add_test(test_config_loader)       # 配置加载器
hical_add_test(test_jwt_auth)           # JWT Auth 中间件
hical_add_test(test_wildcard_route)       # 通配路由 `*path`
hical_add_test(test_compression)          # 响应压缩（gzip）
hical_add_test(test_chunked_sse)          # Chunked Transfer-Encoding + SSE
hical_add_test(test_graceful_shutdown)    # 优雅关机与信号处理
hical_add_test(test_periodic_task)        # 周期性任务接口层（注册、参数校验、时序守卫）
hical_add_test(test_error_handler)        # 全局错误处理器
hical_add_test(test_expect_continue)      # Expect: 100-continue
hical_add_test(test_http_server_perf)     # HttpServer 吞量基准测试
hical_add_test(test_http_client)          # 测试客户端（链式调用）
# 协程 HttpClient（接口骨架），仅在 HICAL_WITH_HTTP_CLIENT=ON 时构建，
# 否则 OFF 下测试目标会因为找不到客户端符号而链接失败。
if(HICAL_WITH_HTTP_CLIENT)
    hical_add_test(test_async_http_client)
    hical_add_test(test_http2_client)
    hical_add_test(test_http2_client_cancel)
    hical_add_test(test_http2_client_tls)
    hical_add_test(test_http2_pool)
endif()
hical_add_test(test_optimistic_write)     # 乐观同步写 + readBuf 提前归还
hical_add_test(test_compile_time_chain)  # 编译期中间件链与运行时 buildOptimizedChain 语义一致性
hical_add_test(test_compile_time_json)   # 编译期 JSON 直序列化
hical_add_test(test_json_writer)         # 零 DOM 增量 JSON writer

# --- 日志系统 ---
hical_add_test(test_log)                  # 日志系统主测试
hical_add_test(test_log_ndebug)           # 验证 TRACE 在 NDEBUG 下编译期消除
target_compile_definitions(test_log_ndebug PRIVATE NDEBUG)
hical_add_test(test_fixed_buffer)         # FixedBuffer 栈缓冲
hical_add_test(test_read_buffer_pool)     # ReadBufferPool 借还语义
hical_add_test(test_log_file)             # LogFile 文件轮转
hical_add_test(test_async_file_sink)      # AsyncFileSink 异步双缓冲
hical_add_test(test_log_formatter)        # TextFormatter + JsonFormatter
hical_add_test(test_log_channel)          # LogChannel 多通道
hical_add_test(test_log_middleware)       # LogMiddleware（trace-id 注入）
hical_add_test(test_log_admin)            # LogAdmin 动态级别端点

# --- OpenAPI（可选，仅当 HICAL_WITH_OPENAPI=ON）---
if(HICAL_WITH_OPENAPI)
    hical_add_test(test_openapi)          # OpenAPI 自动生成
    hical_add_test(test_json_contract)    # 检查宏轨和原生轨的 JSON 契约
    target_compile_definitions(test_json_contract PRIVATE
        HICAL_JSON_CONTRACT_EXPECT_NATIVE=$<BOOL:${HICAL_ENABLE_REFLECTION}>)
endif()

# --- 约束装饰器的编译期拦截（仅宏轨）---
# MIN/MAX/NOT_EMPTY/PATTERN/LENGTH 用错字段类型时靠 static_assert 拦，运行时不再检查。
# 这几条 static_assert 删掉或放宽，普通测试照样绿，所以这里用编译探测把「必须编不过」钉住。
if(NOT HICAL_ENABLE_REFLECTION)
    function(hical_expect_compile_failure name body)
        # 只编不链：默认的 try_compile 会去链接，探针没有 main 时必然失败，
        # 那样连「正确代码能过」都验证不了，探测就失去意义了。
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        try_compile(compiled SOURCE_FROM_CONTENT "${name}.cpp" "${body}"
            NO_CACHE
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
            CMAKE_FLAGS
                "-DINCLUDE_DIRECTORIES=${CMAKE_SOURCE_DIR}/src;${Boost_INCLUDE_DIRS}"
                # 主工程关了模块扫描，try_compile 的子工程不继承，GCC 下会卡在 .modmap。
                "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF"
            OUTPUT_VARIABLE probeOutput)
        if(compiled)
            message(FATAL_ERROR
                "约束装饰器应该拒绝这段代码，但它编过了：${name}。"
                "检查 MetaJson.h 里 HICAL_JSON_CHECK_ARITHMETIC_ / HICAL_JSON_CHECK_STRING_ 是否还在。")
        endif()
    endfunction()

    hical_expect_compile_failure(hical_min_on_string [=[
#include "core/MetaJson.h"
struct WrongType
{
    std::string label;
    HICAL_JSON(WrongType, MIN(label, 1))
};
]=])
    hical_expect_compile_failure(hical_notempty_on_int [=[
#include "core/MetaJson.h"
struct WrongType
{
    int count;
    HICAL_JSON(WrongType, NOT_EMPTY(count))
};
]=])
    hical_expect_compile_failure(hical_pattern_on_int [=[
#include "core/MetaJson.h"
struct WrongType
{
    int count;
    HICAL_JSON(WrongType, PATTERN(count, "^x$"))
};
]=])
    message(STATUS "约束装饰器的编译期拦截已确认（3 个反例都编不过）")
endif()

# --- 数据库中间件（可选，仅当 HICAL_WITH_DATABASE=ON）---
if(HICAL_WITH_DATABASE)
    hical_add_test(test_db_pool)          # 连接池（Mock 连接，不依赖真实 DB）
    hical_add_test(test_db_middleware)    # DB 中间件（Mock 连接池）
    hical_add_test(test_db_query_log)     # 查询日志中间件

    # PostgreSQL 后端（可选，仅当 HICAL_WITH_PGSQL=ON）
    if(HICAL_WITH_PGSQL)
        hical_add_test(test_pgsql_conn)     # PostgreSQL 连接与静态 SQL 集成（无实例时自动 SKIP）
        hical_add_test(test_pgsql_socket)   # PgSocketAdapter 异步等待（不依赖真实 PG）
        hical_add_test(test_pgsql_unit)     # PgStmtCache LRU 缓存纯单元测试（不依赖真实 PG）
    endif()
endif()

# --- MySQL 后端（可选，仅当 HICAL_WITH_MYSQL=ON）---
if(HICAL_WITH_MYSQL)
    hical_add_test(test_stmt_cache)       # MySQL PreparedStatement LRU 缓存
    hical_add_test(test_mysql_integration) # MySQL 集成（无实例时自动 SKIP）
endif()

# picohttpparser include 路径注入（TestHttpClient.h 直接引用 picohttpparser.h）
foreach(_test IN LISTS TESTS_NEEDING_PICOHTTPPARSER)
    target_include_directories(${_test} PRIVATE ${HICAL_PICOHTTPPARSER_INCLUDE_DIR})
endforeach()

# 原生互操作探针使用公开 API，由脚本驱动；不作为 GoogleTest 用例登记。
add_executable(http2_interop_server ${PROJECT_SOURCE_DIR}/docker/test/http2/server_probe.cpp)
target_link_libraries(http2_interop_server PRIVATE hical_core)
if(HICAL_WITH_HTTP_CLIENT)
    add_executable(http2_interop_client ${PROJECT_SOURCE_DIR}/docker/test/http2/client_probe.cpp)
    target_link_libraries(http2_interop_client PRIVATE hical_core)
endif()

# Google Benchmark 微基准测试（可选，HICAL_WITH_BENCHMARK=ON 时启用）
if(HICAL_WITH_BENCHMARK)
    add_subdirectory(benchmarks)
endif()
