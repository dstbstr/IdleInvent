#include <EconomyHeadless/Session.h>
#include <EconomyTool/FitnessFiles.h>
#include <EconomyTool/GrowthCurve.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <EconomyTool/Ui/PlaylistFiles.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <thread>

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
			Server = {};
			std::error_code error;
			std::filesystem::remove_all(Directory, error);
			EXPECT_FALSE(error) << error.message();
		}
		Json Call(const char* method, Json params = Json::object()) {
			auto response = Server.Handle(Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", std::move(params)}}.dump());
			EXPECT_TRUE(response);
			return response.value_or(Json{});
		}
		Json PollGeneration(const Json& job, auto ready) {
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
			do {
				auto response = Call("generation.status", job);
				if(!response.contains("result") || ready(response["result"])) return response;
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			} while(std::chrono::steady_clock::now() < deadline);
			ADD_FAILURE() << "Timed out waiting for generation status";
			return Json::object();
		}
		std::string Path(const char* name) {
			auto path = (Directory / name).u8string();
			return {path.begin(), path.end()};
		}
		Json SaveExample(const std::string& cost = "2 + x") {
			Ui::Scenario scenario{"Starter", {.Name = "Example", .Generators = {
				{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{cost}}}, .TimePerIncome = OneSecond}}},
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

TEST_F(AnalysisRpcTest, ExplicitEraProfilesRoundTripAndValidateThroughRpc) {
	auto defaults = Call("fitness.defaults")["result"];
	defaults["progression_phase"]["first_tier"] = 1;
	defaults["progression_phase"]["era_count"] = 14;
	defaults["progression_phase"]["growth"] = 0.75;
	defaults["maximum_wait"]["unit"] = "expected_era_percent";
	defaults["final_tier_unlock"]["weight"] = 1;
	auto saved = Call("fitness.profiles.save", {{"path", Path("profiles.json")}, {"name", "Eras"}, {"targets", defaults}});
	ASSERT_TRUE(saved.contains("result")) << saved.dump();
	auto listed = Call("fitness.profiles.list", {{"path", Path("profiles.json")}});
	ASSERT_TRUE(listed.contains("result")) << listed.dump();
	EXPECT_EQ(listed["result"]["profiles"]["Eras"], defaults);
	defaults["progression_phase"]["growth"] = 0;
	EXPECT_TRUE(Call("fitness.profiles.save", {{"path", Path("invalid.json")}, {"name", "Invalid"}, {"targets", defaults}}).contains("error"));
}

TEST_F(AnalysisRpcTest, ListsClickAcademyTemplateWithoutChangingTheSession) {
	ASSERT_TRUE(Call("economy.new", {{"name", "Unsaved economy"}}).contains("result"));
	auto before = Call("economy.inspect");
	auto response = Call("economy.templates.list");
	ASSERT_TRUE(response.contains("result")) << response.dump();
	auto& templates = response["result"]["templates"];
	ASSERT_EQ(templates.size(), 2u);
	EXPECT_EQ(templates[0]["id"], "click_academy");
	EXPECT_EQ(templates[0]["name"], "Click Academy");
	auto& generators = templates[0]["generators"];
	ASSERT_EQ(generators.size(), 5u);
	EXPECT_EQ(generators[0]["name"], "Students");
	EXPECT_EQ(generators[4]["name"], "States");
	EXPECT_EQ(generators[0]["income"]["family"], "linear");
	EXPECT_EQ(generators[0]["costs"]["clicks"]["family"], "exponential");
	EXPECT_EQ(Call("economy.inspect"), before);
}

TEST_F(AnalysisRpcTest, ClickShareProfilesScoreNormalizedRunsAndGeneration) {
	Ui::Scenario scenario{"Click shares", {.Name = "Click test", .Generators = {
		{.Name = "Starter", .OutputResource = "food", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{"5 * 2 ^ x"}}}},
		{.Name = "Next", .OutputResource = "food", .Income = GE::Curve{"10 * x"}, .Costs = {{"food", GE::Curve{"6 * 2 ^ x"}}}}
	}, .Click = GE::ClickRule{"food", "1 + x", "food", "1000000"}},
		{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 30, .Generators = {{.Count = 1}, {}}, .Targets = {{"food", 20}}}};
	auto run = Ui::RunSimulation(scenario.Economy, scenario.Inputs);
	ASSERT_TRUE(run) << run.error();
	ASSERT_TRUE(Ui::EconomyFiles(Directory / "economies").Save(1, scenario.Economy, false).Committed);
	Ui::ScenarioFiles store(Directory / "economies");
	auto scenarioId = store.CreateScenario(1, scenario);
	auto runId = store.SaveRun(1, scenarioId, *run);
	auto targets = Call("fitness.defaults")["result"];
	for(auto& target : targets) target["weight"] = 0;
	targets["opening_click_share"] = {{"minimum", 0}, {"maximum", 100}, {"weight", 1}, {"penalty_distance", 25}};
	targets["later_click_share"] = targets["opening_click_share"];
	auto profilePath = Path("profiles.json");
	ASSERT_TRUE(Call("fitness.profiles.save", {{"path", profilePath}, {"name", "Click shares"}, {"targets", targets}}).contains("result"));
	EXPECT_EQ(Call("fitness.profiles.list", {{"path", profilePath}})["result"]["profiles"]["Click shares"], targets);
	Json params{{"root", Path("economies")}, {"economy_id", 1}, {"scenario_id", scenarioId}, {"run_id", runId},
		{"profiles_path", profilePath}, {"profile", "Click shares"}};
	auto scored = Call("fitness.evaluate", params);
	ASSERT_TRUE(scored.contains("result")) << scored.dump();
	EXPECT_EQ(scored["result"]["score"], 1);
	for(auto key : {"opening_click_share", "later_click_share"}) {
		auto& metric = scored["result"]["metrics"][key];
		EXPECT_EQ(metric["unit"], "percent_of_resource_income");
		EXPECT_GT(metric["phase_seconds"].get<double>(), 0);
		EXPECT_GT(metric["average"].get<double>(), 0);
		EXPECT_FALSE(metric["minimum"].is_null());
	}
	params.erase("run_id");
	params["settings"] = {{"strategy", "greedy"}, {"starts", 1}, {"variations", 2}, {"finalists", 1},
		{"max_passes", 1}, {"optimizer_passes", 1}, {"optimizer_restarts", 0}, {"workers", 1}, {"vary_income", true}};
	auto generated = Call("generation.run", params);
	ASSERT_TRUE(generated.contains("result")) << generated.dump();
	EXPECT_EQ(generated["result"]["baseline_score"], 1);
	for(auto& candidate : generated["result"]["candidates"]) EXPECT_EQ(candidate["save_error"], "");
	params["settings"]["vary_income"] = false;
	params["settings"]["vary_costs"] = false;
	params["settings"]["vary_click_income"] = true;
	params["settings"]["target_match"] = 0.5;
	generated = Call("generation.run", params);
	ASSERT_TRUE(generated.contains("result")) << generated.dump();
	EXPECT_EQ(generated["result"]["stop"], "Target match");
	ASSERT_FALSE(generated["result"]["candidates"].empty());
	EXPECT_EQ(generated["result"]["candidates"][0]["magnitudes"].size(), 1u);
	params["settings"]["target_match"] = 101;
	EXPECT_TRUE(Call("generation.run", params).contains("error"));
}

TEST_F(AnalysisRpcTest, PrestigeScenariosSupportSearchFitnessAndGenerationWithoutChangingTheOriginal) {
	auto params = SaveExample("1000 * 2 ^ x");
	Ui::EconomyFiles economies(Directory / "economies");
	Source.Economy.Prestige = GE::PrestigeRule{"food", "2 * 2 ^ p"};
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	Json inputs{{"goal", "resource_balance"}, {"targets", {{"food", 12}}}, {"generators", Json::array({{{"count", 1}}})},
		{"strategy", "milestone_hybrid"}};
	auto invalid = inputs;
	invalid["prestige"] = {{"resource", "food"}, {"requirement", "3 * 2 ^ p"}};
	EXPECT_TRUE(Call("scenario.create", {{"root", Path("economies")}, {"economy_id", 1}, {"name", "Override"}, {"inputs", invalid}}).contains("error"));
	auto created = Call("scenario.create", {{"root", Path("economies")}, {"economy_id", 1}, {"name", "Prestige"}, {"inputs", inputs}});
	ASSERT_TRUE(created.contains("result")) << created.dump();
	params.erase("run_id");
	params["scenario_id"] = created["result"]["scenario_id"];
	auto response = Call("simulation.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	EXPECT_GT(response["result"]["prestige_level"].get<size_t>(), 0u);
	EXPECT_EQ(response["result"]["purchase_count"], 0);
	EXPECT_EQ(response["result"]["action_count"], response["result"]["prestige_level"]);
	params["run_id"] = response["result"]["run_id"];
	auto targets = Call("fitness.defaults")["result"];
	for(auto& target : targets) target["weight"] = 0;
	targets["completion_time"]["weight"] = 1;
	params["targets"] = targets;
	auto fitness = Call("fitness.evaluate", params);
	ASSERT_TRUE(fitness.contains("result")) << fitness.dump();
	EXPECT_EQ(fitness["result"]["purchase_count"], 0);
	params.erase("run_id");
	params["settings"] = {{"strategy", "milestone_hybrid"}, {"starts", 1}, {"variations", 1}, {"finalists", 1},
		{"max_passes", 1}, {"optimizer_passes", 1}, {"optimizer_restarts", 0}, {"workers", 1}};
	auto generated = Call("generation.run", params);
	ASSERT_TRUE(generated.contains("result")) << generated.dump();
	ASSERT_FALSE(generated["result"]["candidates"].empty());
	auto candidate = generated["result"]["candidates"][0];
	EXPECT_EQ(candidate["save_error"], "");
	auto variant = candidate["variation_id"].get<size_t>();
	auto scenario = Ui::ScenarioFiles(Directory / "economies", variant).ListScenarios(1).at(1).Value;
	ASSERT_TRUE(scenario && scenario->Economy.Prestige);
	EXPECT_EQ(economies.Load(1, variant).Prestige, Source.Economy.Prestige);
	EXPECT_EQ(scenario->Economy.Prestige->Requirement, "2 * 2 ^ p");
	EXPECT_FALSE(Ui::ScenarioFiles(Directory / "economies").ListScenarios(1).at(1).Value->Economy.Prestige);
	params["settings"]["strategy"] = "astar";
	EXPECT_TRUE(Call("generation.run", params).contains("error"));
}

TEST_F(AnalysisRpcTest, PrestigeCyclesAndPacingMetricsRoundTripAndScreenGeneratedEconomies) {
	auto params = SaveExample("1000 * 2 ^ x");
	Ui::EconomyFiles economies(Directory / "economies");
	Source.Economy.Prestige = GE::PrestigeRule{"food", "2 * 4 ^ p"};
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	Json inputs{{"goal", "resource_balance"}, {"targets", {{"food", 100}}}, {"time_limit_seconds", 110},
		{"generators", Json::array({{{"count", 1}, {"payout_elapsed_seconds", 0.5}}})},
		{"strategy", "prestige_cycles"}};
	auto created = Call("scenario.create", {{"root", Path("economies")}, {"economy_id", 1}, {"name", "Cycles"}, {"inputs", inputs}});
	ASSERT_TRUE(created.contains("result")) << created.dump();
	params.erase("run_id");
	params["scenario_id"] = created["result"]["scenario_id"];
	auto response = Call("simulation.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	EXPECT_EQ(response["result"]["elapsed_seconds"], 39.5);
	EXPECT_EQ(response["result"]["prestige_level"], 2);
	params["run_id"] = response["result"]["run_id"];
	auto stored = Ui::ScenarioFiles(Directory / "economies").ListRuns(1, params["scenario_id"].get<size_t>()).at(params["run_id"].get<size_t>()).Value;
	ASSERT_TRUE(stored);
	EXPECT_EQ(stored->Inputs.Strategy, GE::StrategyKind::PrestigeCycles);
	EXPECT_EQ(Ui::RunLabel(*stored, 1, 0), "Run 1: Prestige Cycles 1");
	auto targets = Call("fitness.defaults")["result"];
	for(auto& target : targets) target["weight"] = 0;
	targets["prestige_count"] = {{"minimum", 2}, {"maximum", 2}, {"weight", 2}, {"penalty_distance", 1}};
	targets["prestige_cycle"]["weight"] = 1;
	targets["prestige_cycle"]["growth"] = 1.4;
	targets["forced_wait"]["weight"] = 2;
	targets["progression_phase"]["weight"] = 1;
	auto profilePath = Path("profiles.json");
	ASSERT_TRUE(Call("fitness.profiles.save", {{"path", profilePath}, {"name", "Cycles"}, {"targets", targets}}).contains("result"));
	EXPECT_EQ(Call("fitness.profiles.list", {{"path", profilePath}})["result"]["profiles"]["Cycles"], targets);
	params["profiles_path"] = profilePath;
	params["profile"] = "Cycles";
	auto scored = Call("fitness.evaluate", params);
	ASSERT_TRUE(scored.contains("result")) << scored.dump();
	EXPECT_EQ(scored["result"]["metrics"]["prestige_count"]["penalty"], 0);
	EXPECT_EQ(scored["result"]["metrics"]["purchase_rate"]["average"], 0);
	EXPECT_EQ(scored["result"]["metrics"]["forced_wait"]["total_seconds"], 16.5);
	EXPECT_EQ(scored["result"]["metrics"]["strategic_wait"]["total_seconds"], 23);
	EXPECT_EQ(scored["result"]["metrics"]["prestige_cycle"]["growth"], 1.4);
	EXPECT_EQ(scored["result"]["metrics"]["prestige_cycle"]["shares_percent"].size(), 3u);
	EXPECT_NEAR(scored["result"]["metrics"]["prestige_cycle"]["shares_percent"][2].get<double>(), 100 * 34 / 39.5, 1e-10);
	params.erase("run_id");
	params["settings"] = {{"strategy", "prestige_cycles"}, {"starts", 1}, {"variations", 1}, {"finalists", 1},
		{"max_passes", 2}, {"optimizer_passes", 1}, {"optimizer_restarts", 0}, {"workers", 1},
		{"vary_costs", false}, {"vary_prestige_requirement", true}, {"vary_prestige_bonus", true},
		{"minimum_first_prestige", 3}, {"maximum_first_prestige", 3}, {"minimum_prestige_growth", 5}, {"maximum_prestige_growth", 5},
		{"minimum_prestige_bonus", 1.75}, {"maximum_prestige_bonus", 1.75}};
	auto generated = Call("generation.run", params);
	ASSERT_TRUE(generated.contains("result")) << generated.dump();
	ASSERT_FALSE(generated["result"]["candidates"].empty());
	auto candidate = generated["result"]["candidates"][0];
	EXPECT_EQ(candidate["save_error"], "");
	auto runs = Ui::ScenarioFiles(Directory / "economies", candidate["variation_id"].get<size_t>()).ListRuns(1, 1);
	ASSERT_TRUE(runs.at(1).Value);
	EXPECT_EQ(runs.at(1).Value->Inputs.Strategy, GE::StrategyKind::PrestigeCycles);
	auto& rule = runs.at(1).Value->Economy.Prestige;
	ASSERT_TRUE(rule);
	EXPECT_EQ(rule->Requirement, "3 * 5 ^ p");
	EXPECT_EQ(rule->BonusPerLevel, 1.75);
	EXPECT_EQ(candidate["prestige"]["bonus_per_level"], 1.75);
	EXPECT_EQ(runs.at(1).Value->Result.Elapsed, OneSecond * 31 + OneSecond / 2);
	params["scenario_id"] = 1;
	EXPECT_TRUE(Call("generation.run", params).contains("error"));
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

TEST_F(AnalysisRpcTest, AccelerationAndMaximumWaitRoundTripAndScoreThroughRpc) {
	auto params = SaveExample();
	auto targets = Call("fitness.defaults")["result"];
	for(auto& target : targets) target["weight"] = 0;
	targets["accelerating_stretches"]["weight"] = 3;
	targets["maximum_wait"]["weight"] = 1;
	targets["progression_phase"]["weight"] = 2;
	auto path = Path("profiles.json");
	ASSERT_TRUE(Call("fitness.profiles.save", {{"path", path}, {"name", "Acceleration"}, {"targets", targets}}).contains("result"));
	EXPECT_EQ(Call("fitness.profiles.list", {{"path", path}})["result"]["profiles"]["Acceleration"], targets);
	params["profiles_path"] = path;
	params["profile"] = "Acceleration";
	auto scored = Call("fitness.evaluate", params);
	ASSERT_TRUE(scored.contains("result")) << scored.dump();
	auto expected = EvaluateFitness(Source, FitnessFiles(Directory / "profiles.json").Load().at("Acceleration"));
	ASSERT_TRUE(expected);
	EXPECT_DOUBLE_EQ(scored["result"]["score"].get<double>(), expected->Score);
	EXPECT_DOUBLE_EQ(scored["result"]["metrics"]["accelerating_stretches"]["average"].get<double>(), *expected->Measurements[5].Value);
	EXPECT_DOUBLE_EQ(scored["result"]["metrics"]["maximum_wait"]["average"].get<double>(), *expected->Measurements[6].Value);
	EXPECT_DOUBLE_EQ(scored["result"]["metrics"]["progression_phase"]["penalty"].get<double>(), *expected->Measurements[7].Penalty);
	EXPECT_EQ(scored["result"]["metrics"]["progression_phase"]["shares_percent"], expected->ProgressionPhaseShares);
	params.erase("profiles_path");
	params.erase("profile");
	auto legacy = Call("fitness.defaults")["result"];
	legacy.erase("accelerating_stretches");
	legacy.erase("maximum_wait");
	legacy.erase("progression_phase");
	params["targets"] = legacy;
	scored = Call("fitness.evaluate", params);
	ASSERT_TRUE(scored.contains("result"));
	EXPECT_EQ(scored["result"]["metrics"]["maximum_wait"]["weight_fraction"], 0);
	EXPECT_EQ(scored["result"]["metrics"]["progression_phase"]["weight_fraction"], 0);
}

TEST_F(AnalysisRpcTest, FeedbackAppendsContinuousHumanAssessmentsAndListsHistoricalData) {
	auto params = SaveExample();
	params["feedback"] = {{"fun", 1}, {"pacing_satisfaction", 0.812345}, {"difficulty", 0.5},
		{"pacing_speed", 0}, {"participant", "P01"}, {"notes", "Opening felt slow."}};
	EXPECT_EQ(Call("feedback.save", params)["error"]["code"], -32602);
	auto human = Ui::ReplayHuman(Source.Economy, Source.Inputs, {{}, OneSecond * 20, GE::SimulationStop::ObjectiveReached});
	ASSERT_TRUE(human);
	Ui::ScenarioFiles store(Directory / "economies");
	auto runId = store.SaveRun(1, 1, *human);
	params["run_id"] = runId;
	auto first = Call("feedback.save", params);
	ASSERT_TRUE(first.contains("result")) << first.dump();
	params["feedback"] = {{"fun", nullptr}, {"notes", "Reconsidered after other playtests."}};
	auto second = Call("feedback.save", params);
	ASSERT_TRUE(second.contains("result")) << second.dump();
	EXPECT_NE(first["result"]["assessment_id"], second["result"]["assessment_id"]);
	for(auto invalid : {Json(-0.01), Json(1.01), Json(3.5), Json(true), Json("0.5"), Json(4294967296ULL)}) {
		params["feedback"] = {{"difficulty", invalid}};
		EXPECT_EQ(Call("feedback.save", params)["error"]["code"], -32602);
	}
	params["feedback"] = {{"pacing", 5}};
	EXPECT_EQ(Call("feedback.save", params)["error"]["code"], -32602);
	params["feedback"] = Json::object();
	EXPECT_EQ(Call("feedback.save", params)["error"]["code"], -32602);
	store.DeleteScenario(1, 1);
	auto listed = Call("feedback.list", {{"root", Path("economies")}, {"economy_id", 1}});
	ASSERT_TRUE(listed.contains("result")) << listed.dump();
	auto rows = listed["result"]["assessments"];
	ASSERT_EQ(rows.size(), 2u);
	EXPECT_EQ(rows[0]["fun"], 1);
	EXPECT_EQ(rows[0]["pacing_satisfaction"], 0.812345);
	EXPECT_EQ(rows[0]["pacing_speed"], 0);
	EXPECT_EQ(rows[0]["difficulty"], 0.5);
	EXPECT_EQ(rows[0]["participant"], "P01");
	EXPECT_EQ(rows[0]["scale"], "unit_interval");
	EXPECT_EQ(rows[0]["human_elapsed_seconds"], 20);
	EXPECT_TRUE(rows[0]["recorded_at"].get<std::string>().ends_with("Z"));
	EXPECT_TRUE(rows[1]["fun"].is_null());
	EXPECT_TRUE(rows[1]["pacing_satisfaction"].is_null());
	EXPECT_TRUE(listed["result"]["unreadable_assessments"].empty());
	EXPECT_TRUE(Call("feedback.list", {{"root", Path("economies")}, {"economy_id", 1}, {"variation_id", 2}})["result"]["assessments"].empty());
}

TEST_F(AnalysisRpcTest, PlaylistsQueueDuplicatesAndCompleteOnlyAfterMatchingFeedback) {
	auto params = SaveExample();
	ASSERT_TRUE(Ui::EconomyFiles(Directory / "economies").Save(1, Source.Economy, false).Committed);
	Json request{{"root", Path("economies")}};
	EXPECT_TRUE(Call("playlist.list", request)["result"]["items"].empty());
	EXPECT_EQ(Call("playlist.create", request)["error"]["code"], -32601);
	request["items"] = Json::array({{{"economy_id", 1}, {"scenario_id", 1}}, {{"economy_id", 1}, {"variation_id", nullptr}, {"scenario_id", 1}}});
	auto added = Call("playlist.add", request);
	ASSERT_TRUE(added.contains("result")) << added.dump();
	auto items = added["result"]["items"];
	ASSERT_EQ(items.size(), 2u);
	EXPECT_NE(items[0]["item_id"], items[1]["item_id"]);
	request["items"][1]["scenario_id"] = 0;
	EXPECT_EQ(Call("playlist.add", request)["error"]["code"], -32602);
	Ui::PlaylistFiles files(Directory / "economies");
	auto item = files.Begin();
	request["seed"] = 42;
	auto shuffled = Call("playlist.shuffle", request);
	EXPECT_EQ(shuffled["result"]["items"][0]["item_id"], item.Id);
	auto human = Ui::ReplayHuman(Source.Economy, Source.Inputs, {{}, OneSecond * 20, {}, Ui::PlaylistSource{"Pacing study", item.Id}});
	ASSERT_TRUE(human);
	params["run_id"] = Ui::ScenarioFiles(Directory / "economies").SaveRun(1, 1, *human);
	params["feedback"] = {{"fun", 0.75}, {"difficulty", 0.5}};
	std::ofstream(Directory / "economies" / "playlists.json.tmp") << "existing";
	auto saved = Call("feedback.save", params);
	ASSERT_TRUE(saved.contains("result")) << saved.dump();
	EXPECT_FALSE(saved["result"]["playlist_completed"].get<bool>());
	EXPECT_FALSE(saved["result"]["playlist_error"].get<std::string>().empty());
	EXPECT_EQ(files.Load().size(), 2u);
	std::filesystem::remove(Directory / "economies" / "playlists.json.tmp");
	request["item_id"] = item.Id;
	request["assessment_id"] = saved["result"]["assessment_id"];
	EXPECT_TRUE(Call("playlist.complete", request)["result"]["removed"].get<bool>());
	EXPECT_FALSE(Call("playlist.complete", request)["result"]["removed"].get<bool>());
	auto remaining = Call("playlist.list", request)["result"]["items"];
	ASSERT_EQ(remaining.size(), 1u);
	request["item_id"] = remaining[0]["item_id"];
	EXPECT_EQ(Call("playlist.complete", request)["error"]["code"], -32602);
	auto next = files.Begin();
	human->Human->Playlist->ItemId = next.Id;
	params["run_id"] = Ui::ScenarioFiles(Directory / "economies").SaveRun(1, 1, *human);
	auto completed = Call("feedback.save", params);
	ASSERT_TRUE(completed.contains("result")) << completed.dump();
	EXPECT_TRUE(completed["result"]["playlist_completed"].get<bool>());
	EXPECT_TRUE(Call("playlist.list", request)["result"]["items"].empty());
	auto feedback = Call("feedback.list", params)["result"]["assessments"];
	ASSERT_EQ(feedback.size(), 2u);
	EXPECT_EQ(feedback[1]["playlist"]["item_id"], next.Id);
}

TEST_F(AnalysisRpcTest, CustomGrowthEquationsRoundTripAndDriveSampling) {
	Json left{{"expression", "2 * x + 1"}}, right{{"expression", "12 + x ^ 2"}};
	auto generated = Call("growth.generate", {{"curve", left}});
	ASSERT_TRUE(generated.contains("result")) << generated.dump();
	EXPECT_EQ(generated["result"]["expression"], left["expression"]);
	auto sampled = Call("growth.sample", {{"left", generated["result"]}, {"right", right}, {"horizon", 3}});
	ASSERT_TRUE(sampled.contains("result")) << sampled.dump();
	auto samples = sampled["result"]["samples"];
	ASSERT_EQ(samples.size(), 3u);
	EXPECT_DOUBLE_EQ(samples[0]["seconds"].get<double>(), 6);
	EXPECT_DOUBLE_EQ(samples[1]["seconds"].get<double>(), 13.0 / 4);
	EXPECT_DOUBLE_EQ(samples[2]["seconds"].get<double>(), 16.0 / 6);
	for(auto expression : {Json("x + )"), Json(""), Json(3), Json(nullptr)})
		EXPECT_EQ(Call("growth.generate", {{"curve", {{"expression", expression}}}})["error"]["code"], -32602);
	EXPECT_EQ(Call("growth.sample", {{"left", {{"expression", "unknown"}}}, {"right", right}})["error"]["code"], -32602);
	EXPECT_TRUE(Call("growth.generate", {{"curve", left}}).contains("result"));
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
	changed["purchase_wait"]["curve"] = "2 + x";
	changed["streak_length"]["curve"] = "1 + x / 10";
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

TEST_F(AnalysisRpcTest, FinalWaitSupportsSecondsPercentAndLegacyRequests) {
	auto params = SaveExample();
	auto targets = Call("fitness.defaults")["result"];
	for(auto key : {"purchase_wait", "streak_length", "completion_time", "optimization_gain"}) targets[key]["weight"] = 0;
	targets["final_wait"] = {{"minimum", 30}, {"maximum", 30}, {"weight", 2}, {"penalty_distance", 30}, {"unit", "seconds"}};
	params["targets"] = targets;
	auto scored = Call("fitness.evaluate", params);
	ASSERT_TRUE(scored.contains("result")) << scored.dump();
	auto elapsed = std::chrono::duration<double>(Source.Result.Elapsed).count();
	auto tail = std::chrono::duration<double>(Source.Result.Elapsed - Source.Result.Actions.back().Elapsed).count();
	EXPECT_DOUBLE_EQ(scored["result"]["metrics"]["final_wait"]["average"].get<double>(), tail);
	EXPECT_EQ(scored["result"]["metrics"]["final_wait"]["unit"], "seconds");
	params["targets"]["final_wait"]["unit"] = "completion_percent";
	scored = Call("fitness.evaluate", params);
	ASSERT_TRUE(scored.contains("result")) << scored.dump();
	EXPECT_DOUBLE_EQ(scored["result"]["metrics"]["final_wait"]["average"].get<double>(), 100 * (tail / elapsed));
	auto path = Path("profiles.json");
	ASSERT_TRUE(Call("fitness.profiles.save", {{"path", path}, {"name", "Tail"}, {"targets", params["targets"]}}).contains("result"));
	EXPECT_EQ(Call("fitness.profiles.list", {{"path", path}})["result"]["profiles"]["Tail"], params["targets"]);
	params["targets"]["final_wait"]["unit"] = "unknown";
	EXPECT_EQ(Call("fitness.evaluate", params)["error"]["code"], -32602);
	params["targets"] = Call("fitness.defaults")["result"];
	params["targets"].erase("final_wait");
	EXPECT_TRUE(Call("fitness.evaluate", params).contains("result"));
}

TEST_F(AnalysisRpcTest, InvalidProfilesAndMalformedFilesAreNotOverwritten) {
	auto path = Path("profiles.json");
	auto defaults = Call("fitness.defaults")["result"];
	auto bad = defaults;
	bad["purchase_wait"]["penalty_distance"] = 0;
	EXPECT_EQ(Call("fitness.profiles.save", {{"path", path}, {"name", "Bad"}, {"targets", bad}})["error"]["code"], -32602);
	EXPECT_FALSE(std::filesystem::exists(Directory / "profiles.json"));
	for(auto curve : {Json("unknown"), Json(1), Json(nullptr), Json("0")}) {
		bad = defaults;
		bad["purchase_wait"]["curve"] = curve;
		EXPECT_EQ(Call("fitness.profiles.save", {{"path", path}, {"name", "Bad"}, {"targets", bad}})["error"]["code"], -32602);
	}
	bad = defaults;
	bad["completion_time"]["curve"] = "x";
	EXPECT_EQ(Call("fitness.profiles.save", {{"path", path}, {"name", "Bad"}, {"targets", bad}})["error"]["code"], -32602);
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
	params.erase("profile");
	params.erase("profiles_path");
	settings["purchase_wait"]["curve"] = "2 * x";
	settings["purchase_wait"]["weight"] = 1;
	params["targets"] = settings;
	auto curved = Call("fitness.evaluate", params);
	ASSERT_TRUE(curved.contains("result")) << curved.dump();
	FitnessTargets curveTargets;
	curveTargets.PurchaseWait.Curve = "2 * x";
	curveTargets.PurchaseWait.Weight = 1;
	curveTargets.StreakLength.Weight = 0;
	curveTargets.CompletionTime = {0, 10000, 1, 1800};
	auto curveScore = EvaluateFitness(Source, curveTargets);
	ASSERT_TRUE(curveScore) << curveScore.error();
	EXPECT_DOUBLE_EQ(curved["result"]["score"].get<double>(), curveScore->Score);
	params["targets"]["purchase_wait"]["curve"] = "1 / (x - 2)";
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

TEST_F(AnalysisRpcTest, CreatesScenarioRunsAllStrategiesAndScoresWithoutEditingTheSource) {
	ASSERT_TRUE(Call("economy.new", {{"name", "Clicks"}}).contains("result"));
	ASSERT_TRUE(Call("generator.add", {{"name", "Students"}}).contains("result"));
	ASSERT_TRUE(Call("generator.set_output", {{"generator", "Students"}, {"value", "clicks"}}).contains("result"));
	ASSERT_TRUE(Call("generator.set_income", {{"generator", "Students"}, {"value", "x ^ 2"}}).contains("result"));
	ASSERT_TRUE(Call("generator.set_interval", {{"generator", "Students"}, {"milliseconds", 1000}}).contains("result"));
	ASSERT_TRUE(Call("cost.add", {{"generator", "Students"}, {"resource", "clicks"}, {"curve", "10 * 1.15 ^ x"}}).contains("result"));
	ASSERT_TRUE(Call("economy.save_as", {{"path", Path("economy_1.txt")}}).contains("result"));
	auto original = Call("economy.inspect");
	Json inputs{{"goal", "resource_balance"}, {"time_limit_seconds", 100}, {"targets", {{"clicks", 20}}},
		{"generators", Json::array({{{"count", 1}}})}};
	Json setup{{"root", Path("")}, {"economy_id", 1}, {"name", "Reach 20 clicks"}, {"inputs", inputs}};
	auto created = Call("scenario.create", setup);
	ASSERT_TRUE(created.contains("result")) << created.dump();
	EXPECT_EQ(created["result"]["scenario_id"], 1);
	for(auto strategy : {"greedy", "lookahead", "random", "opportunist"}) {
		Json params{{"root", Path("")}, {"economy_id", 1}, {"scenario_id", 1}, {"strategy", strategy}, {"lookahead_depth", 1}, {"seed", 42}};
		auto run = Call("simulation.run", params);
		ASSERT_TRUE(run.contains("result")) << run.dump();
		EXPECT_EQ(run["result"]["stop"], "objective_reached");
		params["run_id"] = run["result"]["run_id"];
		EXPECT_TRUE(Call("fitness.evaluate", params).contains("result"));
	}
	Ui::ScenarioFiles store(Directory);
	auto runs = store.ListRuns(1, 1);
	ASSERT_EQ(runs.size(), 4u);
	ASSERT_TRUE(runs.at(2).Value);
	EXPECT_EQ(runs.at(2).Value->Inputs.Strategy, GE::StrategyKind::Lookahead);
	EXPECT_EQ(runs.at(2).Value->Inputs.LookaheadDepth, 1);
	EXPECT_EQ(runs.at(3).Value->Inputs.Seed, 42u);
	ASSERT_TRUE(runs.at(4).Value);
	EXPECT_EQ(runs.at(4).Value->Inputs.Strategy, GE::StrategyKind::Opportunist);
	EXPECT_EQ(Ui::RunLabel(*runs.at(4).Value, 4, 3), "Run 4: Opportunist");
	EXPECT_EQ(Call("economy.inspect"), original);
	EXPECT_EQ(Call("simulation.run", {{"root", Path("")}, {"economy_id", 1}, {"scenario_id", 1}, {"strategy", "bad"}})["error"]["code"], -32602);
	EXPECT_TRUE(Call("simulation.run", {{"root", Path("")}, {"economy_id", 1}, {"scenario_id", 99}}).contains("error"));
	setup["inputs"]["generators"][0]["count"] = -1;
	EXPECT_EQ(Call("scenario.create", setup)["error"]["code"], -32602);
	setup["inputs"]["generators"][0]["count"] = 1.5;
	EXPECT_EQ(Call("scenario.create", setup)["error"]["code"], -32602);
	EXPECT_EQ(store.ListScenarios(1).size(), 1u);
}

TEST_F(AnalysisRpcTest, SearchPresetsCanBeReusedWithIndependentScopesAndDefaultKeepOne) {
	auto params = SaveExample("2 + x ^ 2");
	params.erase("run_id");
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	Json preset{{"path", Path("presets.json")}, {"name", "Quick"},
		{"settings", {{"starts", 2}, {"variations", 4}, {"max_passes", 2}, {"stalled_passes", 2},
			{"optimizer_passes", 1}, {"workers", 1}, {"strategy", "opportunist"}, {"optimizer", "forward_pass"}}}};
	ASSERT_TRUE(Call("generation.presets.save", preset).contains("result"));
	EXPECT_TRUE(Call("generation.presets.save", preset).contains("error"));
	auto listed = Call("generation.presets.list", {{"path", Path("presets.json")}});
	ASSERT_TRUE(listed.contains("result")) << listed.dump();
	EXPECT_EQ(listed["result"]["presets"]["Quick"]["keep"], 1);
	params["presets_path"] = Path("presets.json");
	params["preset"] = "Quick";
	params["settings"] = {{"seed", 42}, {"vary_costs", false}, {"vary_income", false}, {"vary_intervals", true}};
	auto response = Call("generation.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	ASSERT_EQ(response["result"]["candidates"].size(), 1u);
	auto candidate = response["result"]["candidates"][0];
	EXPECT_EQ(candidate["save_error"], "");
	auto vid = candidate["variation_id"].get<size_t>();
	auto economy = economies.Load(1, vid);
	EXPECT_EQ(economy.Name, "Example - Interval 1");
	EXPECT_EQ(economy.Generators[0].Costs.at("food").GetExpression(), Source.Economy.Generators[0].Costs.at("food").GetExpression());
	EXPECT_EQ(economy.Generators[0].Income.GetExpression(), Source.Economy.Generators[0].Income.GetExpression());
	auto run = Ui::ScenarioFiles(Directory / "economies", vid).ListRuns(1, candidate["scenario_id"].get<size_t>()).at(candidate["optimized_run_id"].get<size_t>()).Value;
	ASSERT_TRUE(run);
	EXPECT_EQ(run->Inputs.Strategy, GE::StrategyKind::Opportunist);
	ASSERT_TRUE(run->HillClimb);
	EXPECT_EQ(run->HillClimb->Execution.Mode, GE::HillClimbMode::ForwardPass);
	params["settings"]["distinct"] = false;
	EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	params["settings"].erase("distinct");
	params["settings"]["vary_intervals"] = false;
	EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	params["settings"]["vary_costs"] = "yes";
	EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
}

TEST_F(AnalysisRpcTest, HybridRunsRoundTripAndCanScreenGeneratedCandidates) {
	auto params = SaveExample("2 + x ^ 2");
	params.erase("run_id");
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	params["strategy"] = "hybrid";
	params["lookahead_depth"] = 2;
	params["seed"] = 42;
	auto response = Call("simulation.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	auto runs = Ui::ScenarioFiles(Directory / "economies").ListRuns(1, 1);
	auto run = runs.at(response["result"]["run_id"].get<size_t>()).Value;
	ASSERT_TRUE(run);
	EXPECT_EQ(run->Inputs.Strategy, GE::StrategyKind::Hybrid);
	EXPECT_EQ(run->Inputs.LookaheadDepth, 2);
	EXPECT_EQ(Ui::RunLabel(*run, 2, 0), "Run 2: Hybrid 2");
	params["settings"] = {{"strategy", "hybrid"}, {"lookahead_depth", 1}, {"starts", 1}, {"variations", 2},
		{"max_passes", 1}, {"optimizer_passes", 1}, {"workers", 1}};
	auto generation = Call("generation.run", params);
	ASSERT_TRUE(generation.contains("result")) << generation.dump();
	ASSERT_FALSE(generation["result"]["candidates"].empty());
	auto candidate = generation["result"]["candidates"][0];
	EXPECT_EQ(candidate["save_error"], "");
	auto generated = Ui::ScenarioFiles(Directory / "economies", candidate["variation_id"].get<size_t>()).ListRuns(1, 1).at(1).Value;
	ASSERT_TRUE(generated);
	EXPECT_EQ(generated->Inputs.Strategy, GE::StrategyKind::Hybrid);
}

TEST_F(AnalysisRpcTest, MilestoneHybridRunsAndGenerationPreserveStrategyAndIndividualActions) {
	auto params = SaveExample("2 + x ^ 2");
	params.erase("run_id");
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	params["strategy"] = "milestone_hybrid";
	params["lookahead_depth"] = 1;
	auto response = Call("simulation.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	auto run = Ui::ScenarioFiles(Directory / "economies").ListRuns(1, 1).at(response["result"]["run_id"].get<size_t>()).Value;
	ASSERT_TRUE(run);
	EXPECT_EQ(run->Inputs.Strategy, GE::StrategyKind::MilestoneHybrid);
	EXPECT_EQ(Ui::RunLabel(*run, 2, 0), "Run 2: Milestone Hybrid 1");
	EXPECT_EQ(run->Result.Actions.size(), response["result"]["purchase_count"].get<size_t>());
	params["settings"] = {{"strategy", "milestone_hybrid"}, {"lookahead_depth", 1}, {"starts", 1}, {"variations", 2},
		{"max_passes", 1}, {"optimizer_passes", 1}, {"workers", 1}, {"vary_thresholds", true}};
	auto generation = Call("generation.run", params);
	ASSERT_TRUE(generation.contains("result")) << generation.dump();
	ASSERT_FALSE(generation["result"]["candidates"].empty());
	auto candidate = generation["result"]["candidates"][0];
	EXPECT_EQ(candidate["save_error"], "");
	auto generated = Ui::ScenarioFiles(Directory / "economies", candidate["variation_id"].get<size_t>()).ListRuns(1, 1).at(1).Value;
	ASSERT_TRUE(generated);
	EXPECT_EQ(generated->Inputs.Strategy, GE::StrategyKind::MilestoneHybrid);
	EXPECT_EQ(generated->Result.Stop, GE::SimulationStop::ObjectiveReached);
}

TEST_F(AnalysisRpcTest, AStarRunsPersistProofStatisticsAndCanScreenCandidates) {
	auto params = SaveExample("2 + x ^ 2");
	params.erase("run_id");
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	params["strategy"] = "astar";
	auto response = Call("simulation.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	ASSERT_TRUE(response["result"].contains("astar"));
	auto stats = response["result"]["astar"];
	EXPECT_FALSE(stats["optimal"].get<bool>());
	EXPECT_EQ(stats["stop"], "Restricted search complete");
	EXPECT_EQ(stats["neighbors"], 2);
	auto run = Ui::ScenarioFiles(Directory / "economies").ListRuns(1, 1).at(response["result"]["run_id"].get<size_t>()).Value;
	ASSERT_TRUE(run);
	EXPECT_EQ(run->Inputs.Strategy, GE::StrategyKind::AStar);
	EXPECT_EQ(Ui::RunLabel(*run, 2, 0), "Run 2: A* 2-choice");
	ASSERT_TRUE(run->Result.AStar);
	EXPECT_EQ(run->Result.AStar->Expanded, stats["expanded"]);
	EXPECT_EQ(run->Result.AStar->Stored, stats["stored"]);
	EXPECT_EQ(run->Result.AStar->LowerBound, run->Result.Elapsed);
	EXPECT_EQ(run->Result.AStar->Stop, "Restricted search complete");
	EXPECT_FALSE(run->Result.AStar->Optimal);
	EXPECT_EQ(run->Result.AStar->Neighbors, 2u);
	auto prepared = Ui::PrepareSimulation(run->Economy, run->Inputs);
	ASSERT_TRUE(prepared);
	auto unrestricted = GE::RunAStar(run->Economy, prepared->first, prepared->second, {.Neighbors = 0});
	ASSERT_TRUE(unrestricted);
	run->Result = std::move(*unrestricted);
	Ui::ScenarioFiles files(Directory / "economies");
	auto unrestrictedId = files.SaveRun(1, 1, *run);
	auto loaded = files.ListRuns(1, 1).at(unrestrictedId).Value;
	ASSERT_TRUE(loaded && loaded->Result.AStar);
	EXPECT_EQ(loaded->Result.AStar->Neighbors, 0u);
	EXPECT_TRUE(loaded->Result.AStar->Optimal);
	EXPECT_EQ(loaded->Result.AStar->Stop, "Optimal");
	EXPECT_EQ(Ui::RunLabel(*loaded, 2, 0), "Run 2: A*");
	params["settings"] = {{"strategy", "astar"}, {"starts", 1}, {"variations", 2},
		{"max_passes", 1}, {"optimizer_passes", 1}, {"workers", 1}};
	auto generation = Call("generation.run", params);
	ASSERT_TRUE(generation.contains("result")) << generation.dump();
	ASSERT_FALSE(generation["result"]["candidates"].empty());
	auto candidate = generation["result"]["candidates"][0];
	EXPECT_EQ(candidate["save_error"], "");
	auto generated = Ui::ScenarioFiles(Directory / "economies", candidate["variation_id"].get<size_t>()).ListRuns(1, 1);
	ASSERT_TRUE(generated.at(1).Value);
	EXPECT_EQ(generated.at(1).Value->Inputs.Strategy, GE::StrategyKind::AStar);
	ASSERT_TRUE(generated.at(1).Value->Result.AStar);
	EXPECT_EQ(generated.at(1).Value->Result.AStar->Neighbors, 2u);
	EXPECT_FALSE(generated.at(1).Value->Result.AStar->Optimal);
	ASSERT_TRUE(generated.at(2).Value);
	EXPECT_FALSE(generated.at(2).Value->Result.AStar);
}

TEST_F(AnalysisRpcTest, ThresholdGenerationPersistsGlobalBonusesInEconomiesScenariosAndRuns) {
	auto params = SaveExample("2 + x ^ 2");
	params.erase("run_id");
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	params["settings"] = {{"seed", 42}, {"starts", 1}, {"variations", 2}, {"keep", 1}, {"finalists", 1}, {"workers", 1},
		{"max_passes", 1}, {"optimizer_passes", 1}, {"vary_thresholds", true}, {"vary_costs", false},
		{"minimum_threshold_multiplier", 2}, {"maximum_threshold_multiplier", 50}, {"threshold_jitter_percent", 0},
		{"generate_cost_thresholds", true}, {"minimum_cost_threshold_multiplier", 2}, {"maximum_cost_threshold_multiplier", 3}};
	auto response = Call("generation.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	ASSERT_EQ(response["result"]["candidates"].size(), 1u);
	auto c = response["result"]["candidates"][0];
	EXPECT_EQ(c["save_error"], "");
	EXPECT_EQ(c["threshold_multipliers"], Json::array({2, 14, 50, 2, 2, 2, 2, 2.25, 3}));
	auto variation = c["variation_id"].get<size_t>();
	auto economy = economies.Load(1, variation);
	Ui::ScenarioFiles files(Directory / "economies", variation);
	auto scenario = files.ListScenarios(1).at(c["scenario_id"].get<size_t>()).Value;
	auto run = files.ListRuns(1, c["scenario_id"].get<size_t>()).at(c["source_run_id"].get<size_t>()).Value;
	ASSERT_TRUE(scenario);
	ASSERT_TRUE(run);
	for(auto* snapshot : {&economy, &scenario->Economy, &run->Economy}) {
		ASSERT_EQ(snapshot->Generators[0].Thresholds.size(), 6u);
		EXPECT_TRUE(snapshot->Generators[0].Thresholds[1].AllGenerators);
		EXPECT_FALSE(snapshot->Generators[0].Thresholds[0].AllGenerators);
		Math::VarMap vars{{"x", 5}, {"Farm_Count", 5}};
		EXPECT_DOUBLE_EQ(snapshot->Generators[0].GetIncomePerPayout(vars), 20);
		auto& cost = snapshot->Generators[0].Costs.begin()->second;
		ASSERT_EQ(cost.Thresholds.size(), 3u);
		EXPECT_DOUBLE_EQ(cost.Evaluate(vars), (2 + 25) * 2);
		vars["x"] = 25;
		EXPECT_DOUBLE_EQ(cost.Evaluate(vars), (2 + 625) * 2 * 2.25 * 3);
	}
	params["settings"]["threshold_jitter_percent"] = -1;
	EXPECT_TRUE(Call("generation.run", params).contains("error"));
}

TEST_F(AnalysisRpcTest, GeneratesPlayableVariationsWithRescorableRuns) {
	auto params = SaveExample("2 + x ^ 2");
	params.erase("run_id");
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	params["settings"] = {{"seed", 42}, {"starts", 2}, {"variations", 3}, {"keep", 2}, {"finalists", 2}, {"workers", 2},
		{"max_passes", 2}, {"stalled_passes", 2}, {"optimizer_passes", 1}, {"optimizer_seconds", 10}, {"search_seconds", 30}};
	::testing::internal::CaptureStderr();
	::testing::internal::CaptureStdout();
	auto response = Call("generation.run", params);
	auto output = ::testing::internal::GetCapturedStdout();
	auto diagnostics = ::testing::internal::GetCapturedStderr();
	EXPECT_TRUE(output.empty()) << output;
	EXPECT_TRUE(diagnostics.empty()) << diagnostics;
	ASSERT_TRUE(response.contains("result")) << response.dump();
	auto& result = response["result"];
	EXPECT_EQ(result["stop"], "Pass limit");
	EXPECT_EQ(result["passes"], 2);
	EXPECT_EQ(result["evaluated"], 13);
	EXPECT_EQ(result["workers"], std::min(2u, std::max(1u, std::thread::hardware_concurrency())));
	EXPECT_GT(result["optimizer_evaluations"], 0);
	EXPECT_EQ(result["optimizer_completed_passes"], result["diagnostics"]["finalization"]["completed"]);
	auto& stats = result["diagnostics"];
	EXPECT_EQ(stats["screening"]["started"], result["evaluated"]);
	EXPECT_EQ(stats["screening"]["completed"].get<size_t>(), stats["forwarded"].get<size_t>()
		+ stats["duplicates"].get<size_t>() + stats["too_similar"].get<size_t>() + stats["filtered"].get<size_t>());
	EXPECT_EQ(stats["finalization"]["started"], stats["finalization_queued"]);
	EXPECT_EQ(stats["finalists_not_started"], 0);
	EXPECT_GT(stats["wall_seconds"].get<double>(), 0);
	EXPECT_EQ(stats["solver"]["search"]["calls"], 0);
	EXPECT_TRUE(stats["solver"]["rollout"]["self_seconds"].is_number());
	ASSERT_GT(result["candidates"].size(), 0u);
	EXPECT_LE(result["candidates"].size(), 2u);
	EXPECT_EQ(economies.Load(1).Name, Source.Economy.Name);
	Ui::ScenarioFiles store(Directory / "economies");
	EXPECT_EQ(store.ListRuns(1, 1).size(), 1u);
	for(auto& candidate : result["candidates"]) {
		EXPECT_EQ(candidate["save_error"], "");
		EXPECT_TRUE(candidate["shapes"].empty());
		EXPECT_TRUE(candidate["payout_intervals_seconds"].empty());
		EXPECT_EQ(candidate["economy_id"], 1);
		ASSERT_FALSE(candidate["variation_id"].is_null());
		ASSERT_FALSE(candidate["optimized_run_id"].is_null());
		auto score = Call("fitness.evaluate", {{"root", Path("economies")}, {"economy_id", candidate["economy_id"]},
			{"variation_id", candidate["variation_id"]}, {"scenario_id", candidate["scenario_id"]}, {"run_id", candidate["optimized_run_id"]}});
		ASSERT_TRUE(score.contains("result")) << score.dump();
		EXPECT_DOUBLE_EQ(score["result"]["score"].get<double>(), candidate["score"].get<double>());
		EXPECT_EQ(score["result"]["comparison_run_id"], candidate["source_run_id"]);
		auto variation = candidate["variation_id"].get<size_t>();
		auto scenario = candidate["scenario_id"].get<size_t>();
		auto source = Ui::ScenarioFiles(Directory / "economies", variation).ListRuns(1, scenario)
			.at(candidate["source_run_id"].get<size_t>()).Value;
		ASSERT_TRUE(source);
		EXPECT_EQ(source->Inputs.Strategy, GE::StrategyKind::ExtendedOpportunist);
		auto repeated = Call("simulation.run", {{"root", Path("economies")}, {"economy_id", 1},
			{"variation_id", variation}, {"scenario_id", scenario}, {"strategy", "extended_opportunist"}});
		ASSERT_TRUE(repeated.contains("result")) << repeated.dump();
		auto repeatedRun = Ui::ScenarioFiles(Directory / "economies", variation).ListRuns(1, scenario)
			.at(repeated["result"]["run_id"].get<size_t>()).Value;
		ASSERT_TRUE(repeatedRun);
		EXPECT_EQ(repeatedRun->Result.Elapsed, source->Result.Elapsed);
		ASSERT_EQ(repeatedRun->Result.Actions.size(), source->Result.Actions.size());
		for(size_t i = 0; i < source->Result.Actions.size(); ++i) {
			EXPECT_EQ(repeatedRun->Result.Actions[i].GeneratorIndex, source->Result.Actions[i].GeneratorIndex);
			EXPECT_EQ(repeatedRun->Result.Actions[i].Elapsed, source->Result.Actions[i].Elapsed);
		}
		auto replay = Call("simulation.run", {{"root", Path("economies")}, {"economy_id", candidate["economy_id"]},
			{"variation_id", candidate["variation_id"]}, {"scenario_id", candidate["scenario_id"]}, {"strategy", "lookahead"}, {"lookahead_depth", 1}});
		EXPECT_TRUE(replay.contains("result")) << replay.dump();
	}

	EXPECT_EQ(economies.List().size(), 1u);
	auto count = economies.ListVariations(1).size();
	auto listed = Call("economy.variations.list", {{"root", Path("economies")}, {"economy_id", 1}});
	ASSERT_TRUE(listed.contains("result")) << listed.dump();
	EXPECT_EQ(listed["result"]["variations"].size(), count);
	params["settings"]["keep"] = 0;
	::testing::internal::CaptureStderr();
	auto invalid = Call("generation.run", params);
	auto failure = ::testing::internal::GetCapturedStderr();
	EXPECT_EQ(invalid["error"]["code"], -32602);
	EXPECT_FALSE(invalid["error"]["message"].get<std::string>().empty());
	EXPECT_TRUE(failure.empty()) << failure;
	params["settings"]["keep"] = 2.5;
	EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	params["settings"]["keep"] = 2;
	params["settings"]["vary_income"] = "yes";
	EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	params["settings"]["vary_income"] = false;
	params["settings"]["vary_shapes"] = "yes";
	EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	params["settings"]["vary_shapes"] = false;
	for(auto key : {"share_income_family", "share_cost_family"}) {
		auto invalidParams = params;
		invalidParams["settings"][key] = "yes";
		EXPECT_EQ(Call("generation.run", invalidParams)["error"]["code"], -32602);
	}
	params["settings"]["vary_intervals"] = "yes";
	EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	params["settings"]["vary_intervals"] = true;
	for(auto bounds : {Json{{"minimum_interval_seconds", 0}}, Json{{"maximum_interval_seconds", 0.01}},
		Json{{"minimum_interval_seconds", "fast"}}, Json{{"maximum_interval_seconds", nullptr}}}) {
		auto invalidParams = params;
		invalidParams["settings"].update(bounds);
		EXPECT_EQ(Call("generation.run", invalidParams)["error"]["code"], -32602);
	}
	params["settings"]["vary_intervals"] = false;
	for(auto invalid : {Json(-1), Json(1.5), Json("2")}) {
		params["settings"]["workers"] = invalid;
		EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	}
	params["settings"]["workers"] = 1;
	for(auto invalidOptimizer : {Json("unknown"), Json(1), Json(nullptr)}) {
		params["settings"]["optimizer"] = invalidOptimizer;
		EXPECT_EQ(Call("generation.run", params)["error"]["code"], -32602);
	}
	EXPECT_EQ(economies.ListVariations(1).size(), count);
}

TEST_F(AnalysisRpcTest, AsynchronousGenerationReturnsSavedResultsAndCanBeCancelled) {
	auto params = SaveExample("2 + x ^ 2");
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	params["settings"] = {{"starts", 1}, {"variations", 4}, {"keep", 1}, {"max_passes", 1}, {"workers", 1}};
	auto invalid = params;
	invalid["settings"]["keep"] = 0;
	EXPECT_EQ(Call("generation.start", invalid)["error"]["code"], -32602);

	auto started = Call("generation.start", params);
	ASSERT_TRUE(started.contains("result")) << started.dump();
	auto job = started["result"];
	auto done = PollGeneration(job, [](const Json& status) { return status.value("done", false); });
	ASSERT_EQ(done["result"]["state"], "completed") << done.dump();
	auto& result = done["result"]["result"];
	EXPECT_EQ(result["evaluated"], 5);
	ASSERT_EQ(result["candidates"].size(), 1u);
	EXPECT_EQ(result["candidates"][0]["save_error"], "");
	EXPECT_EQ(economies.ListVariations(1).size(), 1u);
	EXPECT_EQ(Call("generation.status", job), done);
	EXPECT_EQ(Call("generation.cancel", job), done);

	params["settings"]["variations"] = 100000;
	auto next = Call("generation.start", params);
	ASSERT_TRUE(next.contains("result")) << next.dump();
	EXPECT_NE(next["result"], job);
	EXPECT_EQ(Call("generation.status", job)["error"]["code"], -32602);
	job = next["result"];
	auto running = PollGeneration(job, [](const Json& status) {
		return status.value("done", false) || status.at("progress").at("evaluated").get<size_t>() > 1;
	});
	ASSERT_EQ(running["result"]["state"], "running") << running.dump();
	EXPECT_TRUE(Call("fitness.defaults").contains("result"));
	EXPECT_TRUE(Call("generation.start", params).contains("error"));
	EXPECT_TRUE(Call("generation.run", params).contains("error"));
	EXPECT_EQ(Call("generation.cancel", job)["result"]["state"], "cancelling");
	auto cancelled = PollGeneration(job, [](const Json& status) { return status.value("done", false); });
	ASSERT_EQ(cancelled["result"]["state"], "cancelled") << cancelled.dump();
	EXPECT_EQ(cancelled["result"]["result"]["stop"], "Cancelled");
}

TEST_F(AnalysisRpcTest, CreatesVariationScenariosAndGeneratesSiblingsWithoutChangingTheOriginal) {
	auto base = SaveExample();
	Ui::EconomyFiles economies(Directory / "economies");
	ASSERT_TRUE(economies.Save(1, Source.Economy, false).Committed);
	auto variation = Source.Economy;
	variation.Name = "Variation one";
	variation.Generators[0].Income.SetExpression("2 * x");
	ASSERT_TRUE(economies.Save(1, variation, false, 1).Committed);
	Json params{{"root", Path("economies")}, {"economy_id", 1}, {"variation_id", 1}, {"scenario_id", 1}};
	auto create = params;
	create["name"] = "Variation scenario";
	create["inputs"] = {{"goal", "resource_balance"}, {"time_limit_seconds", 300}, {"targets", {{"food", 20}}},
		{"generators", Json::array({{{"count", 1}}})}};
	auto scenario = Call("scenario.create", create);
	ASSERT_TRUE(scenario.contains("result")) << scenario.dump();
	EXPECT_EQ(scenario["result"]["scenario_id"], 1);
	auto run = Call("simulation.run", params);
	ASSERT_TRUE(run.contains("result")) << run.dump();
	params["run_id"] = run["result"]["run_id"];
	EXPECT_TRUE(Call("fitness.evaluate", params).contains("result"));
	Ui::ScenarioFiles store(Directory / "economies", 1);
	ASSERT_TRUE(store.ListRuns(1, 1).at(1).Value);
	EXPECT_EQ(store.ListRuns(1, 1).at(1).Value->Economy.Name, variation.Name);
	EXPECT_EQ(Ui::ScenarioFiles(Directory / "economies").ListRuns(1, 1).size(), 1u);
	params["settings"] = {{"starts", 1}, {"variations", 2}, {"keep", 1}, {"finalists", 1}, {"max_passes", 1},
		{"vary_income", true}, {"vary_shapes", true}, {"vary_intervals", true},
		{"minimum_interval_seconds", 0.375}, {"maximum_interval_seconds", 0.375},
		{"strategy", "opportunist"}, {"optimizer", "forward_pass"},
		{"optimizer_passes", 1}, {"optimizer_restarts", 3}, {"seed", 42}, {"search_seconds", 30}, {"optimizer_seconds", 10}};
	auto generated = Call("generation.run", params);
	ASSERT_TRUE(generated.contains("result")) << generated.dump();
	ASSERT_EQ(generated["result"]["candidates"].size(), 1u);
	auto& candidate = generated["result"]["candidates"][0];
	EXPECT_EQ(candidate["save_error"], "");
	EXPECT_EQ(candidate["economy_id"], 1);
	EXPECT_EQ(candidate["variation_id"], 2);
	EXPECT_EQ(candidate["payout_intervals_seconds"], Json::array({0.375}));
	ASSERT_EQ(candidate["shapes"].size(), candidate["magnitudes"].size());
	EXPECT_EQ(candidate["shapes"].size(), 2u);
	for(auto& shape : candidate["shapes"]) {
		EXPECT_TRUE(shape.is_object());
		EXPECT_TRUE(shape.value("family", Json{}).is_string());
		EXPECT_TRUE(shape.value("parameter", Json{}).is_number());
	}
	auto optimized = Ui::ScenarioFiles(Directory / "economies", 2).ListRuns(1, 1);
	ASSERT_TRUE(optimized.at(1).Value) << optimized.at(1).Error;
	EXPECT_EQ(optimized.at(1).Value->Inputs.Strategy, GE::StrategyKind::Opportunist);
	ASSERT_TRUE(optimized.at(2).Value) << optimized.at(2).Error;
	ASSERT_TRUE(optimized.at(2).Value->HillClimb);
	EXPECT_EQ(optimized.at(1).Value->Economy.Generators[0].TimePerIncome, BaseTime{375});
	EXPECT_EQ(optimized.at(2).Value->Economy.Generators[0].TimePerIncome, BaseTime{375});
	EXPECT_EQ(optimized.at(2).Value->Inputs.Strategy, GE::StrategyKind::Opportunist);
	EXPECT_EQ(optimized.at(2).Value->HillClimb->Execution.Mode, GE::HillClimbMode::ForwardPass);
	EXPECT_EQ(optimized.at(2).Value->HillClimb->Execution.MaxPasses, 1);
	EXPECT_EQ(optimized.at(2).Value->HillClimb->Execution.MaxRestarts, 3);
	EXPECT_EQ(optimized.at(2).Value->HillClimb->Execution.Seed, 42);
	EXPECT_LE(optimized.at(2).Value->HillClimb->CompletedPasses, 1);
	EXPECT_EQ(economies.List().size(), 1u);
	EXPECT_EQ(economies.ListVariations(1).size(), 2u);
	EXPECT_EQ(economies.Load(1).Name, Source.Economy.Name);
	EXPECT_TRUE(Call("fitness.evaluate", base).contains("result"));
	for(auto invalid : {Json(-1), Json(1.5), Json("1"), Json(nullptr)}) {
		params["variation_id"] = invalid;
		create["variation_id"] = invalid;
		for(auto method : {"simulation.run", "fitness.evaluate", "generation.run"})
			EXPECT_EQ(Call(method, params)["error"]["code"], -32602) << method;
		EXPECT_EQ(Call("scenario.create", create)["error"]["code"], -32602);
	}
	EXPECT_EQ(store.ListScenarios(1).size(), 1u);
	EXPECT_EQ(economies.ListVariations(1).size(), 2u);
}

TEST_F(AnalysisRpcTest, DesignRunReportsCandidatesAndSavesOnlyWhenGivenRoot) {
	Json params{{"design", {{"goal", 1000}, {"prestige", 0}, {"milestones", 0}, {"candidates", 1}, {"target_match", nullptr}}},
		{"settings", {{"max_passes", 1}, {"starts", 1}, {"variations", 16}, {"workers", 1}}}};
	auto response = Call("design.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	auto candidate = response["result"]["candidates"].at(0);
	EXPECT_TRUE(candidate["economy_id"].is_null());
	EXPECT_TRUE(candidate["metrics"].contains("completion_time"));
	EXPECT_TRUE(candidate.contains("click"));
	auto root = (Directory / "economies").string();
	params["root"] = root;
	response = Call("design.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	candidate = response["result"]["candidates"].at(0);
	ASSERT_EQ(candidate["save_error"], "") << response.dump();
	Json ids{{"root", root}, {"economy_id", candidate["economy_id"]}, {"variation_id", candidate["variation_id"]}};
	EXPECT_EQ(Call("economy.list", {{"root", root}})["result"]["economies"].size(), 1u);
	EXPECT_EQ(Call("scenario.list", ids)["result"]["scenarios"].size(), 1u);
	ids["scenario_id"] = candidate["scenario_id"];
	auto runs = Call("run.list", ids)["result"]["runs"];
	ASSERT_FALSE(runs.empty());
	ids["run_id"] = candidate["source_run_id"];
	ids["max_passes"] = 1;
	auto optimized = Call("run.optimize", ids);
	ASSERT_TRUE(optimized.contains("result")) << optimized.dump();
	auto grouped = ids;
	grouped.update({{"optimizer", "grouped_pass"}, {"seconds", 5}, {"max_passes", 1}});
	auto groupedRun = Call("run.optimize", grouped);
	ASSERT_TRUE(groupedRun.contains("result")) << groupedRun.dump();
	EXPECT_GE(groupedRun["result"]["processing_seconds"], 0);
	grouped["optimizer"] = "unknown";
	EXPECT_TRUE(Call("run.optimize", grouped).contains("error"));
	ids.erase("run_id");
	EXPECT_EQ(Call("run.list", ids)["result"]["runs"].size(), runs.size() + 2);
	params["design"]["typo"] = 1;
	EXPECT_TRUE(Call("design.run", params).contains("error"));
}

TEST_F(AnalysisRpcTest, ParticleSwarmDesignUsesFixedCurvesAndReportsGenerationBudget) {
	Json params{{"design", {{"goal", 1000000}, {"play_minutes", 5}, {"candidates", 1}, {"target_match", nullptr}}},
		{"settings", {{"particle_swarm", true}, {"starts", 8}, {"max_passes", 3}, {"workers", 1},
			{"vary_intervals", false}, {"vary_click_shapes", false},
			{"vary_prestige_requirement", false}, {"vary_prestige_bonus", false},
			{"optimizer_seconds", 0.1}, {"optimizer_restarts", 0}}}};
	auto response = Call("design.run", params);
	ASSERT_TRUE(response.contains("result")) << response.dump();
	auto& result = response["result"];
	EXPECT_EQ(result["passes"], 3);
	EXPECT_EQ(result["evaluated"], 25);
	EXPECT_EQ(result["stop"], "Pass limit");
	ASSERT_FALSE(result["candidates"].empty()) << response.dump();
	EXPECT_EQ(result["candidates"][0]["magnitudes"].size(), 12u);
	params["targets"] = {{"forced_wait", {{"weight", 0}}}};
	auto reweighted = Call("design.run", params);
	ASSERT_TRUE(reweighted.contains("result")) << reweighted.dump();
	EXPECT_FALSE(reweighted["result"]["candidates"][0]["metrics"].contains("forced_wait"));
	params["targets"]["forced_wait"]["weight"] = -1;
	EXPECT_TRUE(Call("design.run", params).contains("error"));
	params.erase("targets");
	params["settings"]["vary_intervals"] = true;
	EXPECT_TRUE(Call("design.run", params).contains("error"));
}
