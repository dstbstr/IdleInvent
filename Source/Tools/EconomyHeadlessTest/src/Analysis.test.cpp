#include <EconomyHeadless/Session.h>
#include <EconomyTool/FitnessFiles.h>
#include <EconomyTool/GrowthCurve.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <gtest/gtest.h>

#include <chrono>
#include <fstream>

using Rpc::Json;
using namespace EconomyTool;

namespace {
	class AnalysisRpcTest : public ::testing::Test {
	protected:
		std::filesystem::path Directory;
		Rpc::Server Server;
		EconomyHeadless::Session Session;
		Ui::SimulationRun Source;

		void SetUp() override {
			Directory = std::filesystem::temp_directory_path() / ("EconomyAnalysisRpc_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			ASSERT_TRUE(std::filesystem::create_directory(Directory));
			ASSERT_TRUE(Session.Register(Server));
		}
		void TearDown() override {
			std::error_code error;
			std::filesystem::remove_all(Directory, error);
			EXPECT_FALSE(error) << error.message();
		}
		Json Call(const char* method, Json params = Json::object()) {
			auto response = Server.Handle(Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", std::move(params)}}.dump());
			EXPECT_TRUE(response);
			return response.value_or(Json{});
		}
		std::string Path(const char* name) {
			auto path = (Directory / name).u8string();
			return {path.begin(), path.end()};
		}
		Json SaveExample() {
			Ui::Scenario scenario{"Starter", {.Name = "Example", .Generators = {
				{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{"2 + x"}}}, .TimePerIncome = OneSecond}}},
				{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 300, .Generators = {{.Count = 1}}, .Targets = {{"food", 20}}}};
			auto run = Ui::RunSimulation(scenario.Economy, scenario.Inputs);
			if(!run) throw std::runtime_error(run.error());
			Source = *run;
			Ui::ScenarioFiles store(Directory / "economies");
			auto scenarioId = store.CreateScenario(1, scenario);
			auto runId = store.SaveRun(1, scenarioId, Source);
			return {{"root", Path("economies")}, {"economy_id", 1}, {"scenario_id", scenarioId}, {"run_id", runId}};
		}
	};
}

TEST_F(AnalysisRpcTest, GeneratesAllCurveFamiliesWithoutAnEconomySession) {
	std::array families{"constant", "logarithmic", "fractional_power", "linear", "polynomial", "exponential"};
	for(size_t i = 0; i < families.size(); ++i) {
		Json curve{{"family", families[i]}, {"scale", 2}, {"offset", 3}, {"degree", 3}, {"base", 1.2}, {"power", 0.6}, {"shift", 1}};
		auto response = Call("growth.generate", {{"curve", curve}});
		ASSERT_TRUE(response.contains("result")) << response.dump();
		auto expected = GrowthCurve{.Family = static_cast<GrowthFamily>(i), .Scale = 2, .Offset = 3, .Degree = 3, .Base = 1.2, .Power = 0.6, .Shift = 1}.Generate();
		ASSERT_TRUE(expected);
		EXPECT_EQ(response["result"]["expression"], expected->GetExpression());
		EXPECT_EQ(response["result"]["family"], families[i]);
	}
}

TEST_F(AnalysisRpcTest, SeededShuffleAndSamplingMeetPacingTargets) {
	Json params{{"seed", 42}, {"left_family", "polynomial"}, {"right_family", "exponential"},
		{"pacing", {{"horizon", 101}, {"turnaround_percent", 30}, {"initial_wait", 12}, {"minimum_wait", 1}, {"baseline_income", 2}}}};
	auto generated = Call("growth.shuffle", params);
	ASSERT_TRUE(generated.contains("result")) << generated.dump();
	EXPECT_EQ(generated, Call("growth.shuffle", params));
	auto pair = generated["result"];
	EXPECT_EQ(pair["seed"], 42);
	auto sampled = Call("growth.sample", {{"left", pair["left"]}, {"right", pair["right"]}, {"horizon", 101}, {"baseline_income", 2}});
	ASSERT_TRUE(sampled.contains("result")) << sampled.dump();
	auto samples = sampled["result"]["samples"];
	ASSERT_EQ(samples.size(), 101u);
	EXPECT_NEAR(samples[0]["seconds"].get<double>(), 12, 1e-6);
	EXPECT_NEAR(samples[30]["seconds"].get<double>(), 1, 1e-6);
	EXPECT_GT(samples[100]["seconds"].get<double>(), 1);
	EXPECT_EQ(samples[0]["purchase"], 1);
	EXPECT_EQ(samples[100]["purchase"], 101);
	auto bounded = Call("growth.sample", {{"left", {{"family", "constant"}}}, {"right", {{"family", "linear"}}}, {"horizon", 10000}});
	ASSERT_TRUE(bounded.contains("result")) << bounded.dump();
	EXPECT_EQ(bounded["result"]["samples"].size(), 501u);
	EXPECT_EQ(bounded["result"]["samples"].back()["purchase"], 10000);
}

TEST_F(AnalysisRpcTest, RejectsInvalidGrowthParametersAndKeepsServing) {
	for(auto curve : {Json{{"family", "unknown"}}, Json{{"scale", -1}}, Json{{"degree", 2.5}}, Json{{"degree", 4294967296ULL}}, Json{{"shift", "bad"}}})
		EXPECT_EQ(Call("growth.generate", {{"curve", curve}})["error"]["code"], -32602);
	EXPECT_EQ(Call("growth.shuffle", {{"seed", -1}})["error"]["code"], -32602);
	EXPECT_EQ(Call("growth.shuffle", {{"seed", 1.5}})["error"]["code"], -32602);
	EXPECT_EQ(Call("growth.shuffle", {{"left_family", "constant"}})["error"]["code"], -32602);
	EXPECT_EQ(Call("growth.shuffle", {{"pacing", {{"minimum_wait", 20}}}})["error"]["code"], -32602);
	EXPECT_EQ(Call("growth.sample", {{"left", Json::object()}, {"right", Json::object()}, {"horizon", 0}})["error"]["code"], -32602);
	EXPECT_EQ(Call("growth.generate", Json::array())["error"]["code"], -32602);
	EXPECT_TRUE(Call("growth.shuffle").contains("result"));
}

TEST_F(AnalysisRpcTest, ProfilesRoundTripWithTheDesktopStoreAndRequireExplicitOverwrite) {
	auto path = Path("profiles.json");
	auto defaults = Call("fitness.defaults")["result"];
	EXPECT_TRUE(Call("fitness.profiles.list", {{"path", path}})["result"]["profiles"].empty());
	ASSERT_TRUE(Call("fitness.profiles.save", {{"path", path}, {"name", "10-minute sprint"}, {"targets", defaults}}).contains("result"));
	EXPECT_EQ(FitnessFiles(Directory / "profiles.json").Load().at("10-minute sprint"), FitnessTargets{});
	auto changed = defaults;
	changed["completion_time"]["maximum"] = 600;
	EXPECT_TRUE(Call("fitness.profiles.save", {{"path", path}, {"name", "10-minute sprint"}, {"targets", changed}}).contains("error"));
	EXPECT_EQ(Call("fitness.profiles.list", {{"path", path}})["result"]["profiles"]["10-minute sprint"], defaults);
	ASSERT_TRUE(Call("fitness.profiles.save", {{"path", path}, {"name", "10-minute sprint"}, {"targets", changed}, {"overwrite", true}}).contains("result"));
	Rpc::Server reopened;
	EconomyHeadless::Session session;
	ASSERT_TRUE(session.Register(reopened));
	auto response = reopened.Handle(Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "fitness.profiles.list"}, {"params", {{"path", path}}}}.dump());
	ASSERT_TRUE(response);
	EXPECT_EQ((*response)["result"]["profiles"]["10-minute sprint"], changed);
}

TEST_F(AnalysisRpcTest, InvalidProfilesAndMalformedFilesAreNotOverwritten) {
	auto path = Path("profiles.json");
	auto defaults = Call("fitness.defaults")["result"];
	auto bad = defaults;
	bad["purchase_wait"]["penalty_distance"] = 0;
	EXPECT_EQ(Call("fitness.profiles.save", {{"path", path}, {"name", "Bad"}, {"targets", bad}})["error"]["code"], -32602);
	EXPECT_FALSE(std::filesystem::exists(Directory / "profiles.json"));
	EXPECT_TRUE(Call("fitness.profiles.save", {{"path", path}, {"name", " "}, {"targets", defaults}}).contains("error"));
	std::ofstream(Directory / "profiles.json") << "malformed";
	EXPECT_TRUE(Call("fitness.profiles.list", {{"path", path}}).contains("error"));
	EXPECT_TRUE(Call("fitness.profiles.save", {{"path", path}, {"name", "Sprint"}, {"targets", defaults}}).contains("error"));
	std::ifstream input(Directory / "profiles.json");
	std::string content;
	input >> content;
	EXPECT_EQ(content, "malformed");
}

TEST_F(AnalysisRpcTest, FitnessMatchesSharedScoringAndReportsContributions) {
	auto params = SaveExample();
	ASSERT_EQ(Source.Result.Stop, GE::SimulationStop::ObjectiveReached);
	ASSERT_FALSE(Source.Result.Actions.empty());
	auto expected = EvaluateFitness(Source, FitnessTargets{});
	ASSERT_TRUE(expected) << expected.error();
	auto response = Call("fitness.evaluate", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	auto& result = response["result"];
	EXPECT_DOUBLE_EQ(result["score"].get<double>(), expected->Score);
	EXPECT_EQ(result["purchase_count"], Source.Result.Actions.size());
	EXPECT_EQ(result["objective_type"], "resource_balance");
	EXPECT_EQ(result["objective_reached"], true);
	EXPECT_TRUE(result["comparison_run_id"].is_null());
	EXPECT_FALSE(result["metrics"].contains("optimization_gain"));
	EXPECT_TRUE(result["metrics"]["completion_time"]["minimum"].is_null());
	EXPECT_TRUE(result["metrics"]["completion_time"]["maximum"].is_null());
	double contributions = 0;
	for(auto& metric : result["metrics"]) contributions += metric["contribution"].get<double>();
	EXPECT_NEAR(contributions, expected->Score, 1e-12);
	auto settings = Call("fitness.defaults")["result"];
	settings["purchase_wait"]["weight"] = 0;
	settings["streak_length"]["weight"] = 0;
	settings["completion_time"]["minimum"] = 0;
	settings["completion_time"]["maximum"] = 10000;
	ASSERT_TRUE(Call("fitness.profiles.save", {{"path", Path("profiles.json")}, {"name", "Completion"}, {"targets", settings}}).contains("result"));
	params["profiles_path"] = Path("profiles.json");
	params["profile"] = "Completion";
	EXPECT_DOUBLE_EQ(Call("fitness.evaluate", params)["result"]["score"].get<double>(), 1);
	params["targets"] = settings;
	EXPECT_EQ(Call("fitness.evaluate", params)["error"]["code"], -32602);
}

TEST_F(AnalysisRpcTest, AutomaticallyChoosesFastestLinkedOptimizationAndIgnoresUnrelatedRuns) {
	auto params = SaveExample();
	Ui::ScenarioFiles store(Directory / "economies");
	auto optimized = Source;
	optimized.HillClimb = Ui::HillClimbStats{};
	optimized.HillClimb->SourceActions = Source.Result.Actions;
	optimized.HillClimb->SourceElapsed = Source.Result.Elapsed;
	Source.Result.Elapsed *= 2;
	optimized.HillClimb->SourceElapsed = Source.Result.Elapsed;
	auto slowerSource = store.SaveRun(1, 1, Source);
	params["run_id"] = slowerSource;
	auto bestId = store.SaveRun(1, 1, optimized);
	auto worse = optimized;
	worse.Result.Elapsed += OneSecond;
	store.SaveRun(1, 1, worse);
	auto unrelated = optimized;
	unrelated.HillClimb->SourceActions->clear();
	unrelated.Result.Elapsed -= OneSecond;
	store.SaveRun(1, 1, unrelated);
	std::ofstream(Directory / "economies" / "1" / "1" / "runs" / "run_99.json") << "bad";
	auto targets = Call("fitness.defaults")["result"];
	targets["optimization_gain"]["weight"] = 2;
	params["targets"] = targets;
	auto response = Call("fitness.evaluate", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	EXPECT_EQ(response["result"]["comparison_run_id"], bestId);
	EXPECT_DOUBLE_EQ(response["result"]["metrics"]["optimization_gain"]["average"].get<double>(), 100);
	EXPECT_EQ(response["result"]["unreadable_runs"].size(), 1u);
	params["run_id"] = bestId;
	auto reverse = Call("fitness.evaluate", params);
	ASSERT_TRUE(reverse.contains("result")) << reverse.dump();
	EXPECT_EQ(reverse["result"]["comparison_run_id"], slowerSource);
	EXPECT_DOUBLE_EQ(reverse["result"]["metrics"]["optimization_gain"]["average"].get<double>(), 100);
}

TEST_F(AnalysisRpcTest, MissingMalformedAndIncompleteRunsReturnErrorsNotScores) {
	auto params = SaveExample();
	params["run_id"] = 999;
	EXPECT_TRUE(Call("fitness.evaluate", params).contains("error"));
	params["run_id"] = 1;
	auto incomplete = Source;
	incomplete.Result.Stop = GE::SimulationStop::ActionLimit;
	Ui::ScenarioFiles store(Directory / "economies");
	params["run_id"] = store.SaveRun(1, 1, incomplete);
	auto response = Call("fitness.evaluate", params);
	EXPECT_TRUE(response.contains("error"));
	EXPECT_FALSE(response.contains("result"));
	params["run_id"] = 1;
	std::ofstream(Directory / "economies" / "1" / "1" / "runs" / "run_1.json", std::ios::trunc) << "bad";
	EXPECT_TRUE(Call("fitness.evaluate", params).contains("error"));
	params["run_id"] = -1;
	EXPECT_EQ(Call("fitness.evaluate", params)["error"]["code"], -32602);
	EXPECT_TRUE(Call("fitness.defaults").contains("result"));
}
