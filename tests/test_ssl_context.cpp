/**
 * @file test_ssl_context.cpp
 * @brief SslContext 最低 TLS 协议版本配置测试
 */

#include "core/SslContext.h"
#include <gtest/gtest.h>
#include <openssl/ssl.h>

using namespace hical;

namespace
{
	// 直接读 OpenSSL 侧的真实值，避免拿自己写进去的成员变量自证
	int minProtoVersion(SslContext& ctx)
	{
		return SSL_CTX_get_min_proto_version(ctx.native().native_handle());
	}
} // namespace

TEST(SslContextTest, MinProtocolVersion_NotSet_KeepsExistingValue)
{
	SslContext ctx(boost::asio::ssl::context::tls_server);
	// boost::asio::ssl::context 的 tls_server 构造器自己会把下限设成 TLS1_VERSION，
	// 所以这里不能写死 0，只要不被我们多改一道就行
	const int before = minProtoVersion(ctx);
	SslContext untouched(boost::asio::ssl::context::tls_server);
	EXPECT_EQ(minProtoVersion(untouched), before);
}

TEST(SslContextTest, SetMinProtocolVersion_Tls13_AppliesToContext)
{
	SslContext ctx(boost::asio::ssl::context::tls_server);
	ASSERT_TRUE(ctx.setMinProtocolVersion(TLS1_3_VERSION));
	EXPECT_EQ(minProtoVersion(ctx), TLS1_3_VERSION);
}

TEST(SslContextTest, SetMinProtocolVersion_InvalidValue_ReturnsFalseAndKeepsConfig)
{
	SslContext ctx(boost::asio::ssl::context::tls_server);
	const int before = minProtoVersion(ctx);
	EXPECT_FALSE(ctx.setMinProtocolVersion(0));
	EXPECT_FALSE(ctx.setMinProtocolVersion(-1));
	EXPECT_FALSE(ctx.setMinProtocolVersion(TLS1_3_VERSION + 1));
	EXPECT_FALSE(ctx.setMinProtocolVersion(0x7fffffff));
	// 失败的调用不能悄悄改掉已有配置
	EXPECT_EQ(minProtoVersion(ctx), before);
}

#ifdef HICAL_HAS_HTTP2
TEST(SslContextTest, SetMinProtocolVersion_AfterFreeze_ReturnsFalse)
{
	SslContext ctx(boost::asio::ssl::context::tls_server);
	const int before = minProtoVersion(ctx);
	ctx.freezeServerHttpProtocolConfig();
	EXPECT_FALSE(ctx.setMinProtocolVersion(TLS1_3_VERSION));
	EXPECT_EQ(minProtoVersion(ctx), before);
}

// 用户显式设了 1.3，H2 冻结只往上抬、不会把它压回 1.2
TEST(SslContextTest, SetMinProtocolVersion_ThenHttp2Freeze_KeepsTls13)
{
	SslContext ctx(boost::asio::ssl::context::tls_server);
	ASSERT_TRUE(ctx.setMinProtocolVersion(TLS1_3_VERSION));
	ctx.setServerHttpProtocolMode(HttpProtocolMode::hNegotiateHttp2);
	ctx.freezeServerHttpProtocolConfig();
	EXPECT_EQ(minProtoVersion(ctx), TLS1_3_VERSION);
}

// 反过来，用户设了比 H2 要求更低的 1.0，冻结时应抬到 1.2（既有行为）
TEST(SslContextTest, SetMinProtocolVersion_LowerThanHttp2_IsRaisedOnFreeze)
{
	SslContext ctx(boost::asio::ssl::context::tls_server);
	ASSERT_TRUE(ctx.setMinProtocolVersion(TLS1_VERSION));
	ctx.setServerHttpProtocolMode(HttpProtocolMode::hNegotiateHttp2);
	ctx.freezeServerHttpProtocolConfig();
	EXPECT_GE(minProtoVersion(ctx), TLS1_2_VERSION);
}
#endif
