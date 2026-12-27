#include <EconomyHeadless/Session.h>
#include <gtest/gtest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <filesystem>

namespace fs = std::filesystem;
using Rpc::Json;

namespace {
	class SessionTest : public ::testing::Test {
	protected:
		fs::path Directory;
		Rpc::Server Server;
		EconomyHeadless::Session Session;

		void SetUp() override {
			auto directory = fs::temp_directory_path() / (std::string("EconomySessionTest_") + std::to_string(GetCurrentProcessId()) + "_" + ::testing::UnitTest::GetInstance()->current_test_info()->name());
			ASSERT_TRUE(fs::create_directory(directory));
			Directory = directory;
			ASSERT_TRUE(Session.Register(Server));
		}
		void TearDown() override {
			if(Directory.empty()) return;
			for(auto name : {L"one.txt", L"one Copy.txt", L"two.txt", L"other.txt", L"\u7d4c\u6e08.txt"}) {
				std::error_code error;
				fs::remove(Directory / name, error);
				EXPECT_FALSE(error) << error.message();
			}
			std::error_code error;
			EXPECT_TRUE(fs::remove(Directory, error));
			EXPECT_FALSE(error) << error.message();
		}
		Json Call(const char* method, Json params = Json::object()) {
			Json request = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", std::move(params)}};
			auto response = Server.Handle(request.dump());
			EXPECT_TRUE(response);
			return response.value_or(Json{});
		}
		std::string Path(const char* name) { return (Directory / name).string(); }
	};

	TEST_F(SessionTest, EditSaveReopenAndProtectUnsavedWork) {
		ASSERT_TRUE(Call("economy.new", {{"name", "Example"}}).contains("result"));
		ASSERT_TRUE(Call("generator.add", {{"name", "Farm.~~"}}).contains("result"));
		ASSERT_TRUE(Call("generator.set_output", {{"generator", "Farm.~~"}, {"value", "food"}}).contains("result"));
		EXPECT_TRUE(Call("economy.set_prestige", {{"type", "points"}}).contains("error"));
		ASSERT_TRUE(Call("economy.set_prestige", {{"type", "discrete"}, {"resource", "food"}, {"requirement", "100 * 10 ^ p"}}).contains("result"));
		ASSERT_TRUE(Call("generator.set_income", {{"generator", "Farm.~~"}, {"value", "2x"}}).contains("result"));
		ASSERT_TRUE(Call("cost.add", {{"generator", "Farm.~~"}, {"resource", "Gold"}, {"curve", "3x"}}).contains("result"));
		ASSERT_TRUE(Call("threshold.add", {{"generator", "Farm.~~"}, {"count", 10}, {"income_multiplier", 2}, {"speed_multiplier", 3}}).contains("result"));
		EXPECT_TRUE(Call("economy.open", {{"path", Path("missing.txt")}}).contains("error"));
		EXPECT_TRUE(Call("economy.close").contains("error"));
		EXPECT_TRUE(Call("economy.save").contains("error"));
		ASSERT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}}).contains("result"));
		EXPECT_FALSE(Call("economy.inspect")["result"]["dirty"].get<bool>());
		ASSERT_TRUE(Call("economy.close").contains("result"));
		ASSERT_TRUE(Call("economy.open", {{"path", Path("one.txt")}}).contains("result"));
		auto economy = Call("economy.inspect")["result"]["economy"];
		ASSERT_EQ(economy["generators"].size(), 1);
		EXPECT_EQ(economy["generators"][0]["output_resource"], "food");
		EXPECT_EQ(economy["generators"][0]["income"], "2x");
		EXPECT_EQ(economy["generators"][0]["costs"]["Gold"], "3x");
		EXPECT_EQ(economy["generators"][0]["thresholds"][0]["count"], 10);
		EXPECT_EQ(economy["prestige"]["type"], "discrete");
		EXPECT_EQ(economy["prestige"]["requirement"], "100 * 10 ^ p");
		ASSERT_TRUE(Call("economy.set_prestige", {{"type", "none"}}).contains("result"));
		EXPECT_FALSE(Call("economy.inspect")["result"]["economy"].contains("prestige"));
	}

	TEST_F(SessionTest, ClickThresholdsRoundTripAndRejectInvalidMultipliersWithoutChangingRules) {
		ASSERT_TRUE(Call("economy.new", {{"name", "Click thresholds"}}).contains("result"));
		Json params{{"output_resource", "food"}, {"income", "1 + x"}, {"cost_resource", "food"}, {"cost", "10 * 2 ^ x"},
			{"income_thresholds", Json::array({{{"count", 10}, {"multiplier", 2.6}}})},
			{"cost_thresholds", Json::array({{{"count", 25}, {"multiplier", 1.2}}})}};
		ASSERT_TRUE(Call("economy.set_click", params).contains("result"));
		auto before = Call("economy.inspect")["result"]["economy"];
		ASSERT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}}).contains("result"));
		ASSERT_TRUE(Call("economy.close").contains("result"));
		ASSERT_TRUE(Call("economy.open", {{"path", Path("one.txt")}}).contains("result"));
		EXPECT_EQ(Call("economy.inspect")["result"]["economy"], before);
		params["income_thresholds"][0]["multiplier"] = -1;
		EXPECT_TRUE(Call("economy.set_click", params).contains("error"));
		EXPECT_EQ(Call("economy.inspect")["result"]["economy"], before);
		params["income_thresholds"][0]["count"] = 2.5;
		EXPECT_TRUE(Call("economy.set_click", params).contains("error"));
	}

	TEST_F(SessionTest, CurveThresholdsRoundTripThroughRpc) {
		ASSERT_TRUE(Call("economy.new", {{"name", "Example"}}).contains("result"));
		ASSERT_TRUE(Call("generator.add", {{"name", "Farm"}}).contains("result"));
		ASSERT_TRUE(Call("cost.add", {{"generator", "Farm"}, {"resource", "Gold"}}).contains("result"));
		ASSERT_TRUE(Call("generator.set_interval_curve", {{"generator", "Farm"}, {"value", "1.3"}}).contains("result"));
		for(auto curve : {"income", "interval", "cost"}) {
			ASSERT_TRUE(Call("curve_threshold.add", {{"generator", "Farm"}, {"curve", curve}, {"resource", "Gold"}, {"count", 100}, {"multiplier", 2}}).contains("result"));
		}
		ASSERT_TRUE(Call("curve_threshold.set", {{"generator", "Farm"}, {"curve", "cost"}, {"resource", "Gold"}, {"index", 0}, {"count", 200}, {"multiplier", 3000}}).contains("result"));
		EXPECT_TRUE(Call("curve_threshold.add", {{"generator", "Farm"}, {"curve", "cost"}, {"count", 1}, {"multiplier", 2}}).contains("error"));
		ASSERT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}}).contains("result"));
		auto before = Call("economy.inspect")["result"]["economy"];
		ASSERT_TRUE(Call("economy.close").contains("result"));
		ASSERT_TRUE(Call("economy.open", {{"path", Path("one.txt")}}).contains("result"));
		auto after = Call("economy.inspect")["result"]["economy"];
		EXPECT_EQ(after, before);
		EXPECT_EQ(after["generators"][0]["interval_curve"]["expression"], "1.3");
		EXPECT_EQ(after["generators"][0]["cost_curves"]["Gold"]["thresholds"][0]["multiplier"], 3000);
		ASSERT_TRUE(Call("curve_threshold.remove", {{"generator", "Farm"}, {"curve", "income"}, {"index", 0}}).contains("result"));
	}

	TEST_F(SessionTest, DuplicateUsesActiveEditsWithoutChangingSession) {
		ASSERT_TRUE(Call("economy.new", {{"name", "Saved"}}).contains("result"));
		ASSERT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}}).contains("result"));
		ASSERT_TRUE(Call("economy.set_name", {{"name", "Unsaved"}}).contains("result"));
		auto duplicate = Call("economy.duplicate", {{"source", Path("one.txt")}});
		ASSERT_TRUE(duplicate.contains("result")) << duplicate.dump();
		EXPECT_TRUE(Call("economy.inspect")["result"]["dirty"].get<bool>());
		EXPECT_EQ(Call("economy.inspect")["result"]["path"], Path("one.txt"));
		EXPECT_TRUE(Call("economy.open", {{"path", Path("one Copy.txt")}}).contains("error"));
		ASSERT_TRUE(Call("economy.open", {{"path", Path("one Copy.txt")}, {"force", true}}).contains("result"));
		EXPECT_EQ(Call("economy.inspect")["result"]["economy"]["name"], "Unsaved");
		ASSERT_TRUE(Call("economy.open", {{"path", Path("one.txt")}}).contains("result"));
		EXPECT_EQ(Call("economy.inspect")["result"]["economy"]["name"], "Saved");
		auto copy = Call("economy.duplicate", {{"source", Path("one Copy.txt")}, {"destination", Path("two.txt")}});
		ASSERT_TRUE(copy.contains("result")) << copy.dump();
		EXPECT_TRUE(Call("economy.duplicate", {{"source", Path("one.txt")}, {"destination", Path("two.txt")}}).contains("error"));
		ASSERT_TRUE(Call("economy.open", {{"path", Path("two.txt")}}).contains("result"));
		EXPECT_EQ(Call("economy.inspect")["result"]["economy"]["name"], "Unsaved");
	}

	TEST_F(SessionTest, FailedSaveAsAndInvalidEditsPreserveState) {
		ASSERT_TRUE(Call("economy.new", {{"name", "First"}}).contains("result"));
		ASSERT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}}).contains("result"));
		ASSERT_TRUE(Call("economy.new", {{"name", "Second"}}).contains("result"));
		EXPECT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}}).contains("error"));
		EXPECT_TRUE(Call("economy.save_as", {{"path", std::string("one\0two", 7)}}).contains("error"));
		EXPECT_TRUE(Call("economy.inspect")["result"]["path"].is_null());
		EXPECT_TRUE(Call("economy.inspect")["result"]["dirty"].get<bool>());
		ASSERT_TRUE(Call("generator.add", {{"name", "Farm"}}).contains("result"));
		EXPECT_TRUE(Call("generator.set_income", {{"generator", "Farm"}, {"value", "1/0"}}).contains("error"));
		EXPECT_EQ(Call("economy.inspect")["result"]["economy"]["generators"][0]["income"], "1");
		EXPECT_TRUE(Call("generator.set_interval", {{"generator", "Farm"}, {"milliseconds", -1}}).contains("error"));
		ASSERT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}, {"overwrite", true}}).contains("result"));
		EXPECT_FALSE(Call("economy.inspect")["result"]["dirty"].get<bool>());
	}

	TEST_F(SessionTest, GeneratorMutationsAndInvalidRequests) {
		ASSERT_TRUE(Call("economy.new", {{"name", "Example"}}).contains("result"));
		ASSERT_TRUE(Call("generator.add", {{"name", "Farm"}}).contains("result"));
		ASSERT_TRUE(Call("generator.add", {{"name", "Mine"}}).contains("result"));
		ASSERT_TRUE(Call("generator.rename", {{"generator", "Farm"}, {"value", "Field"}}).contains("result"));
		ASSERT_TRUE(Call("generator.set_interval", {{"generator", "Field"}, {"milliseconds", 500}}).contains("result"));
		ASSERT_TRUE(Call("cost.add", {{"generator", "Field"}, {"resource", "Gold"}}).contains("result"));
		ASSERT_TRUE(Call("cost.rename", {{"generator", "Field"}, {"resource", "Gold"}, {"value", "Wood"}}).contains("result"));
		ASSERT_TRUE(Call("cost.set_curve", {{"generator", "Field"}, {"resource", "Wood"}, {"value", "3x"}}).contains("result"));
		ASSERT_TRUE(Call("cost.add", {{"generator", "Field"}, {"resource", "Stone"}}).contains("result"));
		ASSERT_TRUE(Call("cost.remove", {{"generator", "Field"}, {"resource", "Stone"}}).contains("result"));
		ASSERT_TRUE(Call("threshold.add", {{"generator", "Field"}, {"count", 10}, {"income_multiplier", 2}, {"speed_multiplier", 3}}).contains("result"));
		ASSERT_TRUE(Call("threshold.add", {{"generator", "Field"}, {"count", 20}, {"income_multiplier", 4}, {"speed_multiplier", 5}}).contains("result"));
		ASSERT_TRUE(Call("threshold.set", {{"generator", "Field"}, {"index", 0}, {"count", 15}, {"income_multiplier", 6}, {"speed_multiplier", 7}}).contains("result"));
		ASSERT_TRUE(Call("threshold.remove", {{"generator", "Field"}, {"index", 1}}).contains("result"));
		ASSERT_TRUE(Call("generator.remove", {{"generator", "Mine"}}).contains("result"));
		ASSERT_TRUE(Call("economy.save_as", {{"path", Path("one.txt")}}).contains("result"));
		auto before = Call("economy.inspect")["result"];
		ASSERT_EQ(before["economy"]["generators"].size(), 1);
		auto generator = before["economy"]["generators"][0];
		EXPECT_EQ(generator["name"], "Field");
		EXPECT_EQ(generator["payout_interval_ms"], 500);
		EXPECT_EQ(generator["costs"], Json({{"Wood", "3x"}}));
		ASSERT_EQ(generator["thresholds"].size(), 1);
		EXPECT_EQ(generator["thresholds"][0], Json({{"count", 15}, {"income_multiplier", 6}, {"speed_multiplier", 7}, {"all_generators", false}}));
		EXPECT_TRUE(Call("generator.rename", {{"generator", "Field"}, {"value", ""}}).contains("error"));
		EXPECT_TRUE(Call("generator.remove", {{"generator", "Farm"}}).contains("error"));
		EXPECT_TRUE(Call("cost.rename", {{"generator", "Field"}, {"resource", "Missing"}, {"value", "Food"}}).contains("error"));
		EXPECT_TRUE(Call("threshold.remove", {{"generator", "Field"}, {"index", 2}}).contains("error"));
		EXPECT_TRUE(Call("threshold.set", {{"generator", "Field"}, {"index", -1}, {"count", 1}, {"income_multiplier", 1}, {"speed_multiplier", 1}}).contains("error"));
		EXPECT_TRUE(Call("generator.set_interval", {{"generator", "Field"}, {"milliseconds", "500"}}).contains("error"));
		EXPECT_EQ(Call("economy.inspect")["result"], before);
		ASSERT_TRUE(Call("economy.close").contains("result"));
		ASSERT_TRUE(Call("economy.open", {{"path", Path("one.txt")}}).contains("result"));
		EXPECT_EQ(Call("economy.inspect")["result"]["economy"], before["economy"]);
	}

	TEST_F(SessionTest, UnicodePathsRoundTripAndReportMissingFile) {
		auto utf8 = (Directory / L"\u7d4c\u6e08.txt").u8string();
		std::string path(utf8.begin(), utf8.end());
		ASSERT_TRUE(Call("economy.new", {{"name", "Example"}}).contains("result"));
		ASSERT_TRUE(Call("economy.save_as", {{"path", path}}).contains("result"));
		ASSERT_TRUE(Call("economy.close").contains("result"));
		ASSERT_TRUE(Call("economy.open", {{"path", path}}).contains("result"));
		EXPECT_EQ(Call("economy.inspect")["result"]["path"], path);
		ASSERT_TRUE(Call("economy.close").contains("result"));
		ASSERT_TRUE(fs::remove(Directory / L"\u7d4c\u6e08.txt"));
		auto error = Call("economy.open", {{"path", path}});
		ASSERT_TRUE(error.contains("error"));
		EXPECT_NE(error["error"]["message"].get<std::string>().find(path), std::string::npos);
	}
}
