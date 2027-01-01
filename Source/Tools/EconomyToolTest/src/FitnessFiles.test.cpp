#include <EconomyTool/FitnessFiles.h>
#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <limits>

using namespace EconomyTool;

namespace {
	class FitnessFilesTest : public ::testing::Test {
	protected:
		std::filesystem::path Root;
		void SetUp() override {
			Root = std::filesystem::temp_directory_path() / ("IdleInventFitness_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			std::filesystem::create_directories(Root);
		}
		void TearDown() override { std::filesystem::remove_all(Root); }
	};
}

TEST_F(FitnessFilesTest, RoundTripsNamedProfilesAndEveryTargetField) {
	FitnessFiles store(Root / "profiles.json");
	EXPECT_TRUE(store.Load().empty());
	FitnessTargets sprint, day;
	sprint.PurchaseWait = {1, 7, 3, 5};
	sprint.StreakLength = {2, 4, 0, 3};
	sprint.CompletionTime = {500, 600, 4, 60};
	sprint.OptimizationGain = {-20, 200, 1, 10};
	sprint.FinalWait = {5, 5, 2, 5};
	sprint.FinalWaitUnits = FinalWaitUnit::CompletionPercent;
	sprint.AcceleratingStretches = {75, 100, 3, 25};
	sprint.MaximumWait = {0, 30, 2, 30};
	sprint.ProgressionPhase = {60, 140, 3, 40};
	sprint.EraFirstTier = 1;
	sprint.EraCount = 14;
	sprint.EraGrowth = 0.75;
	sprint.MaximumWaitEraPercent = true;
	sprint.PrestigeCount = {3, 5, 2, 2};
	sprint.PrestigeCycle = {75, 125, 4, 25};
	sprint.PrestigeCycleGrowth = 1.4;
	sprint.ForcedWait.Weight = 2;
	sprint.StrategicWait.Weight = 0.5;
	sprint.PurchaseRate.Weight = 3;
	sprint.OpeningClickShare = {60, 90, 2, 20};
	sprint.LaterClickShare = {20, 40, 3, 15};
	sprint.LateClickShare = {10, 30, 2, 10};
	sprint.OpeningCost = {1, 4, 2, 3};
	sprint.FinalTierUnlock = {70, 85, 1, 25};
	day.CompletionTime = {80000, 90000, 2, 86400};
	store.Save({{"10-minute sprint", sprint}, {"1-day run", day}});
	auto loaded = FitnessFiles(Root / "profiles.json").Load();
	ASSERT_EQ(loaded.size(), 2u);
	EXPECT_EQ(loaded.at("10-minute sprint"), sprint);
	EXPECT_EQ(loaded.at("1-day run"), day);
	loaded.at("10-minute sprint").PurchaseWait.Weight = 8;
	store.Save(loaded);
	EXPECT_EQ(store.Load(), loaded);
	EXPECT_FALSE(std::filesystem::exists(Root / "profiles.json.tmp"));
	loaded.at("10-minute sprint").PurchaseWait.Curve = "2 + x ^ 1.2";
	loaded.at("10-minute sprint").StreakLength.Curve = "1 + x / 100";
	store.Save(loaded);
	EXPECT_EQ(store.Load(), loaded);
	EXPECT_NE(store.Load().at("10-minute sprint"), sprint);
}

TEST_F(FitnessFilesTest, LoadsLegacyFourMetricProfilesWithFinalWaitDisabled) {
	auto metric = R"({"minimum":1,"maximum":2,"weight":1,"penaltyDistance":5})";
	std::ofstream(Root / "profiles.json") << "{\"version\":1,\"profiles\":{\"Legacy\":[" << metric << ',' << metric << ',' << metric << ',' << metric << "]}}";
	FitnessFiles store(Root / "profiles.json");
	auto loaded = store.Load();
	EXPECT_EQ(loaded.at("Legacy").FinalWait, FitnessTargets{}.FinalWait);
	EXPECT_EQ(loaded.at("Legacy").FinalWaitUnits, FinalWaitUnit::Seconds);
	EXPECT_EQ(loaded.at("Legacy").AcceleratingStretches.Weight, 0);
	EXPECT_EQ(loaded.at("Legacy").MaximumWait.Weight, 0);
	store.Save(loaded);
	EXPECT_EQ(store.Load(), loaded);
}

TEST_F(FitnessFilesTest, LoadsFiveMetricProfilesWithNewMetricsDisabled) {
	auto metric = R"({"minimum":1,"maximum":2,"weight":1,"penaltyDistance":5})";
	std::ofstream(Root / "profiles.json") << "{\"version\":1,\"profiles\":{\"Legacy\":["
		<< metric << ',' << metric << ',' << metric << ',' << metric << ',' << metric << "]}}";
	auto loaded = FitnessFiles(Root / "profiles.json").Load();
	EXPECT_EQ(loaded.at("Legacy").AcceleratingStretches.Weight, 0);
	EXPECT_EQ(loaded.at("Legacy").MaximumWait.Weight, 0);
}

TEST_F(FitnessFilesTest, LoadsSevenMetricProfilesWithProgressionPhaseDisabled) {
	auto metric = R"({"minimum":1,"maximum":2,"weight":1,"penaltyDistance":5})";
	std::ofstream output(Root / "profiles.json");
	output << "{\"version\":1,\"profiles\":{\"Legacy\":[";
	for(size_t i = 0; i < 7; ++i) output << (i ? "," : "") << metric;
	output << "]}}";
	output.close();
	FitnessFiles files(Root / "profiles.json");
	auto loaded = files.Load();
	EXPECT_EQ(loaded.at("Legacy").ProgressionPhase.Weight, 0);
	files.Save(loaded);
	EXPECT_EQ(files.Load(), loaded);
}

TEST_F(FitnessFilesTest, LoadsEightMetricProfilesWithoutChangingPrestigeWeights) {
	auto metric = R"({"minimum":1,"maximum":2,"weight":1,"penaltyDistance":5})";
	std::ofstream output(Root / "profiles.json");
	output << "{\"version\":1,\"profiles\":{\"Legacy\":[";
	for(size_t i = 0; i < 8; ++i) output << (i ? "," : "") << metric;
	output << "]}}";
	output.close();
	FitnessFiles files(Root / "profiles.json");
	auto loaded = files.Load();
	EXPECT_EQ(loaded.at("Legacy").PrestigeCount.Weight, 0);
	EXPECT_EQ(loaded.at("Legacy").PrestigeCycle.Weight, 0);
	files.Save(loaded);
	EXPECT_EQ(files.Load(), loaded);
}

TEST_F(FitnessFilesTest, LoadsThirteenMetricProfilesWithClickSharesDisabled) {
	auto metric = R"({"minimum":1,"maximum":2,"weight":1,"penaltyDistance":5})";
	std::ofstream output(Root / "profiles.json");
	output << "{\"version\":1,\"profiles\":{\"Legacy\":[";
	for(size_t i = 0; i < 13; ++i) output << (i ? "," : "") << metric;
	output << "]}}";
	output.close();
	FitnessFiles files(Root / "profiles.json");
	auto loaded = files.Load();
	EXPECT_EQ(loaded.at("Legacy").OpeningClickShare.Weight, 0);
	EXPECT_EQ(loaded.at("Legacy").LaterClickShare.Weight, 0);
	files.Save(loaded);
	EXPECT_EQ(files.Load(), loaded);
}

TEST_F(FitnessFilesTest, LoadsSixteenMetricProfilesWithOpeningCostDisabled) {
	auto metric = R"({"minimum":1,"maximum":2,"weight":1,"penaltyDistance":5})";
	std::ofstream output(Root / "profiles.json");
	output << "{\"version\":1,\"profiles\":{\"Legacy\":[";
	for(size_t i = 0; i < 16; ++i) output << (i ? "," : "") << metric;
	output << "]}}";
	output.close();
	auto loaded = FitnessFiles(Root / "profiles.json").Load();
	EXPECT_EQ(loaded.at("Legacy").LateClickShare.Weight, 1);
	EXPECT_EQ(loaded.at("Legacy").OpeningCost.Weight, 0);
}

TEST_F(FitnessFilesTest, RejectsInvalidProfilesWithoutReplacingSavedData) {
	FitnessFiles store(Root / "profiles.json");
	std::map<std::string, FitnessTargets> original{{"Sprint", {}}};
	store.Save(original);
	EXPECT_THROW(store.Save({{" \t", {}}}), std::invalid_argument);
	auto invalid = original;
	invalid.at("Sprint").PurchaseWait.Weight = std::numeric_limits<double>::quiet_NaN();
	EXPECT_THROW(store.Save(invalid), std::invalid_argument);
	invalid = original;
	invalid.at("Sprint").StreakLength.PenaltyDistance = 0;
	EXPECT_THROW(store.Save(invalid), std::invalid_argument);
	invalid = original;
	invalid.at("Sprint").PurchaseWait.Curve = "unknown";
	EXPECT_THROW(store.Save(invalid), std::invalid_argument);
	EXPECT_EQ(store.Load(), original);
	std::ofstream(Root / "profiles.json.tmp") << "occupied";
	EXPECT_THROW(store.Save({{"Another", {}}}), std::runtime_error);
	EXPECT_EQ(store.Load(), original);
	EXPECT_TRUE(std::filesystem::exists(Root / "profiles.json.tmp"));
}

TEST_F(FitnessFilesTest, ReportsMalformedUnsupportedAndInvalidSavedProfiles) {
	FitnessFiles store(Root / "profiles.json");
	for(auto text : {"not json", "{\"version\":2,\"profiles\":{}}", "{\"version\":1,\"profiles\":{\"Bad\":[]}}"}) {
		std::ofstream(Root / "profiles.json", std::ios::trunc) << text;
		EXPECT_THROW(store.Load(), std::exception);
	}
}

TEST_F(FitnessFilesTest, ReportsCommitFailureAndCleansOnlyItsTemporaryFile) {
	std::filesystem::create_directory(Root / "blocked.json");
	FitnessFiles store(Root / "blocked.json");
	EXPECT_THROW(store.Save({{"Sprint", {}}}), std::system_error);
	EXPECT_TRUE(std::filesystem::is_directory(Root / "blocked.json"));
	EXPECT_FALSE(std::filesystem::exists(Root / "blocked.json.tmp"));
}
