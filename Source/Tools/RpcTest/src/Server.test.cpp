#include <Rpc/Server.h>
#include <gtest/gtest.h>

#include <sstream>
#include <streambuf>

namespace {
	using namespace Rpc;

	TEST(RpcServerTest, DispatchesNamedAndPositionalParameters) {
		Server server;
		ASSERT_TRUE(server.Register("echo", [](const Json& params) -> Result { return params; }));
		auto named = server.Handle(R"({"jsonrpc":"2.0","id":"a","method":"echo","params":{"name":"Farm.~~"}})");
		ASSERT_TRUE(named);
		EXPECT_EQ(*named, Json::parse(R"({"jsonrpc":"2.0","id":"a","result":{"name":"Farm.~~"}})"));
		auto positional = server.Handle(R"({"jsonrpc":"2.0","id":1,"method":"echo","params":[1,2]})");
		ASSERT_TRUE(positional);
		EXPECT_EQ((*positional)["result"], Json::array({1, 2}));
	}

	TEST(RpcServerTest, RejectsInvalidAndDuplicateRegistrations) {
		Server server;
		Handler handler = [](const Json&) -> Result { return nullptr; };
		EXPECT_FALSE(server.Register("", handler));
		EXPECT_FALSE(server.Register("rpc.internal", handler));
		EXPECT_FALSE(server.Register("empty", {}));
		EXPECT_TRUE(server.Register("echo", handler));
		EXPECT_FALSE(server.Register("echo", handler));
	}

	TEST(RpcServerTest, ReportsProtocolErrorsAndPreservesNullIds) {
		Server server;
		auto parse = server.Handle("{");
		ASSERT_TRUE(parse);
		EXPECT_EQ((*parse)["error"]["code"], -32700);
		auto overflow = server.Handle("1e9999");
		ASSERT_TRUE(overflow);
		EXPECT_EQ((*overflow)["error"]["code"], -32700);
		for(auto request : {R"({})", R"({"jsonrpc":"1.0","method":"x","id":1})", R"({"jsonrpc":"2.0","method":"x","id":true})", R"({"jsonrpc":"2.0","method":"x","id":1,"params":"bad"})", "[]", "42"}) {
			auto response = server.Handle(request);
			ASSERT_TRUE(response) << request;
			EXPECT_EQ((*response)["error"]["code"], -32600) << request;
			EXPECT_TRUE((*response)["id"].is_null());
		}
		auto missing = server.Handle(R"({"jsonrpc":"2.0","id":null,"method":"missing"})");
		ASSERT_TRUE(missing);
		EXPECT_EQ((*missing)["error"]["code"], -32601);
		EXPECT_TRUE((*missing)["id"].is_null());
	}

	TEST(RpcServerTest, ReturnsHandlerErrorsAndData) {
		Server server;
		ASSERT_TRUE(server.Register("validate", [](const Json&) -> Result {
			return std::unexpected(Error{.Code = -32602, .Message = "Invalid params", .Data = Json{{"field", "name"}}});
		}));
		auto response = server.Handle(R"({"jsonrpc":"2.0","id":7,"method":"validate"})");
		ASSERT_TRUE(response);
		EXPECT_EQ((*response)["id"], 7);
		EXPECT_EQ((*response)["error"]["code"], -32602);
		EXPECT_EQ((*response)["error"]["data"]["field"], "name");
		EXPECT_FALSE(response->contains("result"));
	}

	TEST(RpcServerTest, NotificationsExecuteWithoutResponses) {
		Server server;
		int calls = 0;
		ASSERT_TRUE(server.Register("change", [&](const Json&) -> Result { ++calls; return nullptr; }));
		EXPECT_FALSE(server.Handle(R"({"jsonrpc":"2.0","method":"change"})"));
		EXPECT_FALSE(server.Handle(R"({"jsonrpc":"2.0","method":"unknown"})"));
		EXPECT_EQ(calls, 1);
	}

	TEST(RpcServerTest, BatchesIncludeOnlyResponses) {
		Server server;
		int calls = 0;
		ASSERT_TRUE(server.Register("change", [&](const Json&) -> Result { ++calls; return calls; }));
		auto batch = server.Handle(R"([{"jsonrpc":"2.0","method":"change"},{"jsonrpc":"2.0","id":1,"method":"change"},false])");
		ASSERT_TRUE(batch);
		ASSERT_EQ(batch->size(), 2);
		EXPECT_EQ((*batch)[0]["result"], 2);
		EXPECT_EQ((*batch)[1]["error"]["code"], -32600);
		EXPECT_FALSE(server.Handle(R"([{"jsonrpc":"2.0","method":"change"}])"));
		EXPECT_EQ(calls, 3);
	}

	class CountingBuffer : public std::stringbuf {
	public:
		int FlushCount{0};
		int sync() override { ++FlushCount; return std::stringbuf::sync(); }
	};

	TEST(RpcServerTest, ProcessesOneMessagePerLineAndFlushesResponses) {
		Server server;
		ASSERT_TRUE(server.Register("echo", [](const Json& params) -> Result { return params; }));
		std::istringstream input("{\"jsonrpc\":\"2.0\",\"method\":\"echo\"}\n{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"echo\"}\nnot json\n");
		CountingBuffer buffer;
		std::ostream output(&buffer);
		ASSERT_TRUE(server.Run(input, output));
		EXPECT_EQ(buffer.FlushCount, 2);
		std::istringstream lines(buffer.str());
		std::string line;
		ASSERT_TRUE(std::getline(lines, line));
		EXPECT_EQ(Json::parse(line)["result"], Json::object());
		ASSERT_TRUE(std::getline(lines, line));
		EXPECT_EQ(Json::parse(line)["error"]["code"], -32700);
		EXPECT_FALSE(std::getline(lines, line));
	}

	TEST(RpcServerTest, ReportsInputAndOutputFailures) {
		Server server;
		std::istringstream input;
		input.setstate(std::ios::badbit);
		std::ostringstream output;
		EXPECT_FALSE(server.Run(input, output));
		std::istringstream valid("{}\n");
		output.setstate(std::ios::badbit);
		EXPECT_FALSE(server.Run(valid, output));
	}
}
