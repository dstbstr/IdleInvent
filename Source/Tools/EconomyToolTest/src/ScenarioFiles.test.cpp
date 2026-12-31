#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ScenarioFiles.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;
using namespace EconomyTool::Ui;

namespace {
	class ScenarioFilesTest : public ::testing::Test {
	protected:
		void SetUp() override {
			auto name = std::string("EconomyToolScenarioTest_") + std::to_string(GetCurrentProcessId()) + "_" + ::testing::UnitTest::GetInstance()->current_test_info()->name();
			auto directory = fs::temp_directory_path() / name;
			ASSERT_TRUE(fs::create_directory(directory));
			Root = std::move(directory);
		}

		void TearDown() override {
			if(Root.empty()) return;
			std::error_code error;
			fs::remove_all(Root, error);
			EXPECT_FALSE(error) << error.message();
		}

		GE::Economy Farm() {
			return {.Name = "Example", .Generators = {{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"},
				.Costs = {{"food", GE::Curve{"2 + x"}}}, .TimePerIncome = OneSecond}}};
		}

		Scenario MakeScenario() {
			SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 5,
				.Generators = {{.Count = 1}}, .Targets = {{"food", 3}}};
			return {"Starter", Farm(), inputs};
		}

		SimulationRun MakeRun(const Scenario& scenario) {
			auto inputs = scenario.Inputs;
			inputs.Strategy = GE::StrategyKind::Random;
			inputs.Seed = 42;
			inputs.LookaheadDepth = 2;
			auto result = RunSimulation(scenario.Economy, inputs);
			if(!result) throw std::runtime_error(result.error());
			return *result;
		}

		fs::path Root;
	};

	TEST_F(ScenarioFilesTest, ClickEconomySnapshotRoundTripsWithoutRunningTheSimulation) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		scenario.Economy.Click = GE::ClickRule{"food", "1 + x", "food", "10 * 2 ^ x", {{10, 2.6}}, {{25, 1.2}}};
		auto id = files.CreateScenario(1, scenario);
		auto loaded = files.ListScenarios(1).at(id);
		ASSERT_TRUE(loaded.Value) << loaded.Error;
		EXPECT_EQ(loaded.Value->Economy.Click, scenario.Economy.Click);
	}

	TEST_F(ScenarioFilesTest, TimeLimitMeasureSurvivesScenarioAndRunRoundTrips) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		scenario.Inputs.Goal = GE::SimulationGoal::TimeLimit;
		scenario.Inputs.Maximize = GE::TimeLimitMeasure::Balance;
		auto id = files.CreateScenario(1, scenario);
		EXPECT_EQ(files.ListScenarios(1).at(id).Value->Inputs.Maximize, GE::TimeLimitMeasure::Balance);
		auto runId = files.SaveRun(1, id, MakeRun(scenario));
		auto loaded = files.ListRuns(1, id).at(runId);
		ASSERT_TRUE(loaded.Value) << loaded.Error;
		EXPECT_EQ(loaded.Value->Options.Maximize, GE::TimeLimitMeasure::Balance);
	}

	TEST_F(ScenarioFilesTest, FilesSavedWithAnEventLimitStillLoad) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto id = files.CreateScenario(1, scenario);
		auto runId = files.SaveRun(1, id, MakeRun(scenario));
		size_t edited = 0;
		for(auto& entry : fs::recursive_directory_iterator(Root)) {
			if(entry.path().extension() != ".json") continue;
			auto value = nlohmann::json::parse(std::ifstream(entry.path()));
			if(!value.contains("inputs")) continue;
			value["inputs"]["maxEvents"] = 100000;
			if(value.contains("options")) { value["options"]["maxEvents"] = 100000; value["result"]["stop"] = "eventLimit"; }
			std::ofstream(entry.path()) << value;
			++edited;
		}
		EXPECT_EQ(edited, 2);
		auto loaded = files.ListScenarios(1).at(id);
		ASSERT_TRUE(loaded.Value) << loaded.Error;
		EXPECT_TRUE(SameScenarioSettings(loaded.Value->Inputs, scenario.Inputs));
		auto run = files.ListRuns(1, id).at(runId);
		ASSERT_TRUE(run.Value) << run.Error;
		EXPECT_EQ(run.Value->Result.Stop, GE::SimulationStop::EventLimit);
	}

	TEST_F(ScenarioFilesTest, ClickHumanReplayAndRunRoundTrip) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		scenario.Economy.Click = GE::ClickRule{"food", "1 + x", "food", "1"};
		scenario.Inputs.Generators[0].Count = 0;
		scenario.Inputs.Targets["food"] = 5;
		HumanRun human{.Purchases = {2}, .Elapsed = BaseTime{4000}, .ClickCount = 8, .Score = {{"food", 3}}};
		auto replay = ReplayHuman(scenario.Economy, scenario.Inputs, human);
		ASSERT_TRUE(replay) << replay.error();
		EXPECT_EQ(replay->Result.Elapsed, BaseTime{1334});
		EXPECT_EQ(replay->Result.FinalState.ClickUpgrades, 1u);
		auto scenarioId = files.CreateScenario(1, scenario);
		auto runId = files.SaveRun(1, scenarioId, *replay);
		auto loaded = files.ListRuns(1, scenarioId).at(runId);
		ASSERT_TRUE(loaded.Value) << loaded.Error;
		EXPECT_EQ(loaded.Value->Human->Elapsed, BaseTime{4000});
		EXPECT_EQ(loaded.Value->Human->ClickCount, 8u);
		EXPECT_EQ(loaded.Value->Human->Score.at("food"), 3);
		EXPECT_EQ(loaded.Value->Result.FinalState.ClickUpgrades, 1u);
		EXPECT_EQ(loaded.Value->Result.FinalState.ClickPhase, replay->Result.FinalState.ClickPhase);
		EXPECT_EQ(loaded.Value->Options.Clicking, GE::ClickMode::ThreePerSecond);
	}

	TEST_F(ScenarioFilesTest, PrestigeRulesActionsAndLevelSurviveRunAndFeedbackRoundTrips) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		scenario.Inputs.TimeLimitSeconds = 30;
		scenario.Inputs.Targets["food"] = 12;
		scenario.Economy.Prestige = GE::PrestigeRule{"food", "2 * 2 ^ p"};
		scenario.Economy.Generators[0].Costs.at("food") = GE::Curve{"1000"};
		auto id = files.CreateScenario(1, scenario);
		auto loaded = files.ListScenarios(1).at(id).Value;
		ASSERT_TRUE(loaded);
		EXPECT_TRUE(SameScenarioSettings(loaded->Inputs, scenario.Inputs));
		auto human = ReplayHuman(scenario.Economy, scenario.Inputs, {{1, 1}, OneSecond * 8, GE::SimulationStop::ObjectiveReached});
		ASSERT_TRUE(human) << human.error();
		EXPECT_EQ(human->Result.Elapsed, OneSecond * 8);
		EXPECT_EQ(human->Result.FinalState.PrestigeLevel, 2u);
		auto runId = files.SaveRun(1, id, *human);
		auto entry = files.ListRuns(1, id).at(runId);
		ASSERT_TRUE(entry.Value) << entry.Error;
		EXPECT_EQ(entry.Value->Result.FinalState.PrestigeLevel, 2u);
		EXPECT_EQ(entry.Value->Economy.Prestige, scenario.Economy.Prestige);
		EXPECT_EQ(entry.Value->Options.PrestigeResetCounts, (std::vector<size_t>{1}));
		EXPECT_EQ(entry.Value->Human->Purchases, (std::vector<size_t>{1, 1}));
		auto feedback = files.SaveFeedback(1, id, runId, {.Notes = "Prestiged twice"});
		auto saved = files.ListFeedback(1).at(feedback).Value;
		ASSERT_TRUE(saved);
		EXPECT_EQ(saved->Run.Result.FinalState.PrestigeLevel, 2u);
		auto directory = Root / "1" / std::to_string(id);
		for(auto& path : {directory / "scenario.json", directory / "runs" / ("run_" + std::to_string(runId) + ".json")}) {
			auto record = nlohmann::json::parse(std::ifstream(path));
			ASSERT_FALSE(record["inputs"].contains("prestige"));
			ASSERT_EQ(record["economy"]["prestige"]["type"], "discrete");
			record["inputs"]["prestige"] = record["economy"]["prestige"];
			record["inputs"]["prestige"].erase("type");
			record["economy"].erase("prestige");
			std::ofstream(path) << record.dump();
		}
		auto legacy = files.ListScenarios(1).at(id).Value;
		ASSERT_TRUE(legacy && legacy->LegacyPrestigeSnapshot);
		EXPECT_EQ(legacy->Economy.Prestige, scenario.Economy.Prestige);
		ASSERT_TRUE(files.ListRuns(1, id).at(runId).Value);
		human->Result.FinalState.PrestigeLevel = 3;
		EXPECT_THROW(files.SaveRun(1, id, *human), std::invalid_argument);
	}

	TEST_F(ScenarioFilesTest, SavesIncompleteNamedDraftsWithoutRunnableInputs) {
		ScenarioFiles files(Root);
		Scenario draft{"Unconfigured draft", GE::Economy{.Name = "Empty economy"}, SimulationInputs{}};
		auto id = files.CreateScenario(6, draft);
		auto entries = files.ListScenarios(6);
		ASSERT_TRUE(entries.at(id).Value) << entries.at(id).Error;
		EXPECT_EQ(entries.at(id).Value->Name, draft.Name);
		EXPECT_TRUE(entries.at(id).Value->Economy.Generators.empty());
		EXPECT_TRUE(entries.at(id).Value->Inputs.Targets.empty());
		EXPECT_TRUE(entries.at(id).Value->Inputs.Generators.empty());
		draft.Name = "Still a draft";
		auto outcome = files.SaveScenario(6, id, draft);
		EXPECT_TRUE(outcome.Committed);
		EXPECT_TRUE(outcome.Warning.empty());
		EXPECT_EQ(files.ListScenarios(6).at(id).Value->Name, draft.Name);
	}

	TEST_F(ScenarioFilesTest, FeedbackAppendsIndependentRatingsAndRetainsPlaythroughAfterSourceChanges) {
		ScenarioFiles files(Root, 3);
		auto scenario = MakeScenario();
		EconomyFiles economies(Root);
		ASSERT_TRUE(economies.Save(7, scenario.Economy, false, 3).Committed);
		auto scenarioId = files.CreateScenario(7, scenario);
		auto human = ReplayHuman(scenario.Economy, scenario.Inputs, {{}, OneSecond * 3, GE::SimulationStop::ObjectiveReached});
		ASSERT_TRUE(human);
		auto runId = files.SaveRun(7, scenarioId, *human);
		PlaytestFeedback first{1, 0.812345, 0.5, 0, "P01", "The early wait was too long.\nThe last generator wasn't needed."};
		auto firstId = files.SaveFeedback(7, scenarioId, runId, first);
		auto second = first;
		second.Fun = 0.314159;
		second.PacingSpeed = 0.7654321;
		auto secondId = files.SaveFeedback(7, scenarioId, runId, second);
		auto replayId = files.SaveRun(7, scenarioId, *human);
		auto thirdId = files.SaveFeedback(7, scenarioId, replayId, {.Notes = "Different on replay."});
		auto reopened = ScenarioFiles(Root, 3).ListFeedback(7);
		ASSERT_EQ(reopened.size(), 3u);
		ASSERT_TRUE(reopened.at(firstId).Value);
		EXPECT_EQ(reopened.at(firstId).Value->Feedback, first);
		EXPECT_EQ(reopened.at(secondId).Value->Feedback, second);
		EXPECT_EQ(reopened.at(thirdId).Value->RunId, replayId);
		EXPECT_FALSE(reopened.at(thirdId).Value->Feedback.Fun);
		EXPECT_TRUE(reopened.at(thirdId).Value->Feedback.Participant.empty());
		EXPECT_TRUE(reopened.at(firstId).Value->RecordedAt.ends_with("Z"));
		EXPECT_TRUE(ScenarioFiles(Root).ListFeedback(7).empty());
		EXPECT_TRUE(ScenarioFiles(Root, 4).ListFeedback(7).empty());
		EXPECT_TRUE(files.ListFeedback(8).empty());
		files.DeleteRun(7, scenarioId, runId);
		scenario.Inputs.TimeLimitSeconds = 10;
		ASSERT_TRUE(files.SaveScenario(7, scenarioId, scenario).Committed);
		files.DeleteScenario(7, scenarioId);
		reopened = files.ListFeedback(7);
		ASSERT_TRUE(reopened.at(firstId).Value) << reopened.at(firstId).Error;
		EXPECT_EQ(reopened.at(firstId).Value->Run.Inputs.TimeLimitSeconds, 5);
		EXPECT_EQ(reopened.at(firstId).Value->Run.Human->Elapsed, OneSecond * 3);
		EXPECT_EQ(reopened.at(firstId).Value->Feedback, first);
		auto newScenario = files.CreateScenario(7, scenario);
		auto laterHuman = ReplayHuman(scenario.Economy, scenario.Inputs, {{}, OneSecond * 3, {}});
		ASSERT_TRUE(laterHuman);
		auto laterId = files.SaveRun(7, newScenario, *laterHuman);
		auto otherParticipant = files.SaveFeedback(7, newScenario, laterId, {.Fun = 0.6, .Participant = "P02"});
		scenario.Economy.Generators[0].Income = GE::Curve{"2 * x"};
		ASSERT_TRUE(economies.Save(7, scenario.Economy, true, 3).Committed);
		EXPECT_TRUE(files.ListScenarios(7).empty());
		reopened = files.ListFeedback(7);
		ASSERT_EQ(reopened.size(), 4u);
		EXPECT_EQ(reopened.at(otherParticipant).Value->Feedback.Participant, "P02");
		EXPECT_EQ(reopened.at(firstId).Value->Run.Economy.Generators[0].Income.GetExpression(), "x");
	}

	TEST_F(ScenarioFilesTest, FeedbackRejectsInvalidRatingsAndNonHumanSourcesWithoutReplacingEvidence) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto scenarioId = files.CreateScenario(7, scenario);
		auto aiId = files.SaveRun(7, scenarioId, MakeRun(scenario));
		EXPECT_THROW(files.SaveFeedback(7, scenarioId, aiId, {.Fun = 0.6}), std::invalid_argument);
		auto human = ReplayHuman(scenario.Economy, scenario.Inputs, {{}, OneSecond * 3, {}});
		ASSERT_TRUE(human);
		auto humanId = files.SaveRun(7, scenarioId, *human);
		human->HillClimb = HillClimbStats{};
		auto optimizedId = files.SaveRun(7, scenarioId, *human);
		EXPECT_THROW(files.SaveFeedback(7, scenarioId, optimizedId, {.Fun = 0.6}), std::invalid_argument);
		EXPECT_THROW(files.SaveFeedback(7, scenarioId, 999, {.Fun = 0.6}), std::invalid_argument);
		for(auto feedback : {PlaytestFeedback{.Fun = -0.01}, PlaytestFeedback{.PacingSatisfaction = 1.01},
			PlaytestFeedback{.Difficulty = std::numeric_limits<double>::quiet_NaN()},
			PlaytestFeedback{.PacingSpeed = std::numeric_limits<double>::infinity()}, PlaytestFeedback{},
			PlaytestFeedback{.Participant = "P01", .Notes = " \t\n"}})
			EXPECT_THROW(files.SaveFeedback(7, scenarioId, humanId, feedback), std::invalid_argument);
		EXPECT_TRUE(files.ListFeedback(7).empty());
		auto id = files.SaveFeedback(7, scenarioId, humanId, {.Fun = 0, .PacingSatisfaction = 1, .Difficulty = 0.5});
		auto path = Root / "7" / "feedback" / ("feedback_" + std::to_string(id) + ".json");
		nlohmann::json original;
		{ std::ifstream input(path); input >> original; }
		for(auto invalid : {nlohmann::json(2.5), nlohmann::json(true), nlohmann::json(8), nlohmann::json("5")}) {
			auto damaged = original;
			damaged["fun"] = invalid;
			std::ofstream(path) << damaged.dump();
			auto entries = files.ListFeedback(7);
			EXPECT_FALSE(entries.at(id).Value);
			EXPECT_FALSE(entries.at(id).Error.empty());
		}
		auto next = files.SaveFeedback(7, scenarioId, humanId, {.Notes = "Preserve unreadable evidence too."});
		EXPECT_GT(next, id);
		EXPECT_FALSE(files.ListFeedback(7).at(id).Value);
		EXPECT_TRUE(files.ListFeedback(7).at(next).Value);
		auto pending = Root / "7" / "feedback" / ("feedback_" + std::to_string(next + 1) + ".json.tmp");
		std::ofstream(pending) << "Existing pending write";
		EXPECT_THROW(files.SaveFeedback(7, scenarioId, humanId, {.Fun = 0.8}), std::runtime_error);
		EXPECT_EQ(files.ListFeedback(7).size(), 2u);
		std::string untouched;
		{ std::ifstream input(pending); std::getline(input, untouched); }
		EXPECT_EQ(untouched, "Existing pending write");
		ASSERT_TRUE(fs::remove(pending));
		auto retried = files.SaveFeedback(7, scenarioId, humanId, {.Fun = 0.8});
		EXPECT_EQ(files.ListFeedback(7).at(retried).Value->Feedback.Fun, 0.8);
	}

	TEST_F(ScenarioFilesTest, FeedbackNormalizesLegacyRatingsWithoutRewritingOriginals) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto scenarioId = files.CreateScenario(7, scenario);
		auto human = ReplayHuman(scenario.Economy, scenario.Inputs, {{}, OneSecond * 3, {}});
		ASSERT_TRUE(human);
		auto runId = files.SaveRun(7, scenarioId, *human);
		auto id = files.SaveFeedback(7, scenarioId, runId, {0.5, 0.5, 0.5, 0.5});
		auto path = Root / "7" / "feedback" / ("feedback_" + std::to_string(id) + ".json");
		nlohmann::json record;
		{ std::ifstream input(path); input >> record; }
		EXPECT_EQ(record["version"], 2);
		EXPECT_EQ(record["scale"], "unit_interval");
		EXPECT_EQ(record["fun"], 0.5);
		record["version"] = 1;
		record.erase("scale");
		record["scalePoints"] = 7;
		for(int score = 1; score <= 7; ++score) {
			record["fun"] = score;
			record["pacingSatisfaction"] = nullptr;
			record["difficulty"] = 4;
			record["pacingSpeed"] = 7;
			auto original = record.dump();
			std::ofstream(path) << original;
			auto entries = files.ListFeedback(7);
			ASSERT_TRUE(entries.at(id).Value) << entries.at(id).Error;
			auto& feedback = entries.at(id).Value->Feedback;
			EXPECT_DOUBLE_EQ(*feedback.Fun, (score - 1) / 6.0);
			EXPECT_FALSE(feedback.PacingSatisfaction);
			EXPECT_EQ(feedback.Difficulty, 0.5);
			EXPECT_EQ(feedback.PacingSpeed, 1);
			std::string unchanged;
			{ std::ifstream input(path); std::getline(input, unchanged); }
			EXPECT_EQ(unchanged, original);
		}
		record["fun"] = 3.5;
		std::ofstream(path) << record.dump();
		EXPECT_FALSE(files.ListFeedback(7).at(id).Value);
	}

	TEST_F(ScenarioFilesTest, RejectsStructurallyInvalidScenarioSnapshotsButAcceptsDrafts) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto id = files.CreateScenario(8, scenario);
		auto path = Root / "8" / std::to_string(id) / "scenario.json";
		nlohmann::json original;
		{
			std::ifstream input(path);
			input >> original;
		}
		auto expectInvalid = [&](nlohmann::json malformed) {
			std::ofstream(path, std::ios::trunc) << malformed.dump(2);
			auto entries = files.ListScenarios(8);
			ASSERT_FALSE(entries.at(id).Value);
			EXPECT_FALSE(entries.at(id).Error.empty());
		};
		auto objectGenerators = original;
		objectGenerators["economy"]["generators"] = nlohmann::json::object();
		expectInvalid(std::move(objectGenerators));
		auto objectInputs = original;
		objectInputs["inputs"]["generators"] = nlohmann::json::object();
		expectInvalid(std::move(objectInputs));
		auto arrayTargets = original;
		arrayTargets["inputs"]["targets"] = nlohmann::json::array();
		expectInvalid(std::move(arrayTargets));
		auto wrongInputCount = original;
		wrongInputCount["inputs"]["generators"].clear();
		expectInvalid(std::move(wrongInputCount));
		std::ofstream(path, std::ios::trunc) << original.dump(2);
		ASSERT_TRUE(files.ListScenarios(8).at(id).Value);

		auto draft = Scenario{"Draft", GE::Economy{.Name = "Empty"}, SimulationInputs{}};
		auto draftId = files.CreateScenario(8, draft);
		EXPECT_TRUE(files.ListScenarios(8).at(draftId).Value);
	}

	TEST_F(ScenarioFilesTest, RoundTripsFullRunSnapshotAndMetadata) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto scenarioId = files.CreateScenario(7, scenario);
		auto run = MakeRun(scenario);
		run.Selected = false;
		run.HillClimb = HillClimbStats{17, 3, true, {4, 9, GE::HillClimbMode::ForwardPass, 5, 2, 42}, run.Result.Actions, run.Result.Elapsed, 2};
		auto runId = files.SaveRun(7, scenarioId, run);
		auto cancelled = run;
		cancelled.Result.Stop = GE::SimulationStop::Cancelled;
		EXPECT_THROW(files.SaveRun(7, scenarioId, cancelled), std::invalid_argument);
		EXPECT_EQ(scenarioId, 1);
		EXPECT_EQ(runId, 1);

		auto scenarios = files.ListScenarios(7);
		ASSERT_TRUE(scenarios.at(scenarioId).Value);
		EXPECT_EQ(scenarios.at(scenarioId).Value->Name, scenario.Name);
		EXPECT_EQ(scenarios.at(scenarioId).Value->Economy.Generators[0].Income.GetExpression(), "x");
		EXPECT_EQ(scenarios.at(scenarioId).Value->Inputs.Targets.at("food"), 3);

		auto runs = files.ListRuns(7, scenarioId);
		ASSERT_TRUE(runs.at(runId).Value) << runs.at(runId).Error;
		const auto& loaded = *runs.at(runId).Value;
		EXPECT_EQ(loaded.Economy.Name, run.Economy.Name);
		EXPECT_EQ(loaded.Inputs.Strategy, GE::StrategyKind::Random);
		EXPECT_EQ(loaded.Inputs.Seed, 42);
		EXPECT_EQ(loaded.Inputs.LookaheadDepth, 2);
		EXPECT_EQ(loaded.Options.Targets, run.Options.Targets);
		EXPECT_EQ(loaded.Result.Stop, run.Result.Stop);
		EXPECT_EQ(loaded.Result.Elapsed, run.Result.Elapsed);
		EXPECT_EQ(loaded.Result.Events, run.Result.Events);
		EXPECT_EQ(loaded.Result.Actions.size(), run.Result.Actions.size());
		ASSERT_EQ(loaded.Result.Samples.size(), run.Result.Samples.size());
		EXPECT_EQ(loaded.Result.Samples.back().Resources.at("food").Balance, run.Result.Samples.back().Resources.at("food").Balance);
		EXPECT_EQ(loaded.Result.FinalState.Generators[0].Count, run.Result.FinalState.Generators[0].Count);
		ASSERT_TRUE(loaded.HillClimb);
		EXPECT_EQ(loaded.HillClimb->Evaluations, 17);
		EXPECT_EQ(loaded.HillClimb->Execution.BatchSize, 9);
		EXPECT_EQ(loaded.HillClimb->Execution.Mode, GE::HillClimbMode::ForwardPass);
		EXPECT_EQ(loaded.HillClimb->Execution.MaxPasses, 5);
		EXPECT_EQ(loaded.HillClimb->Execution.MaxRestarts, 2);
		EXPECT_EQ(loaded.HillClimb->Execution.Seed, 42);
		EXPECT_EQ(loaded.HillClimb->Restarts, 2);
		ASSERT_TRUE(loaded.HillClimb->SourceActions);
		ASSERT_EQ(loaded.HillClimb->SourceActions->size(), run.Result.Actions.size());
		EXPECT_EQ(loaded.HillClimb->SourceElapsed, run.Result.Elapsed);
		for(size_t i = 0; i < run.Result.Actions.size(); ++i) {
			EXPECT_EQ((*loaded.HillClimb->SourceActions)[i].GeneratorIndex, run.Result.Actions[i].GeneratorIndex);
			EXPECT_EQ((*loaded.HillClimb->SourceActions)[i].Elapsed, run.Result.Actions[i].Elapsed);
		}
		EXPECT_FALSE(loaded.Selected);
		EXPECT_EQ(loaded.ProcessingTime, run.ProcessingTime);
		auto grouped = run;
		grouped.HillClimb->Execution.Mode = GE::HillClimbMode::GroupedPass;
		auto groupedId = files.SaveRun(7, scenarioId, grouped);
		EXPECT_EQ(files.ListRuns(7, scenarioId).at(groupedId).Value->HillClimb->Execution.Mode, GE::HillClimbMode::GroupedPass);
		auto path = Root / "7" / std::to_string(scenarioId) / "runs" / ("run_" + std::to_string(runId) + ".json");
		nlohmann::json oldFormat;
		{
			std::ifstream input(path);
			input >> oldFormat;
		}
		oldFormat.erase("human");
		oldFormat["hillClimb"].erase("sourceActions");
		oldFormat["hillClimb"].erase("sourceElapsedMilliseconds");
		oldFormat["hillClimb"].erase("mode");
		oldFormat["hillClimb"].erase("maxPasses");
		oldFormat["hillClimb"].erase("maxRestarts");
		oldFormat["hillClimb"].erase("seed");
		oldFormat["hillClimb"].erase("restarts");
		std::ofstream(path, std::ios::trunc) << oldFormat.dump(2);
		auto legacy = files.ListRuns(7, scenarioId);
		ASSERT_TRUE(legacy.at(runId).Value) << legacy.at(runId).Error;
		EXPECT_FALSE(legacy.at(runId).Value->Human);
		EXPECT_EQ(legacy.at(runId).Value->HillClimb->Execution.Mode, GE::HillClimbMode::BestNeighbor);
		EXPECT_EQ(legacy.at(runId).Value->HillClimb->Execution.MaxPasses, 0);
		EXPECT_EQ(legacy.at(runId).Value->HillClimb->Execution.MaxRestarts, 0);
		EXPECT_EQ(legacy.at(runId).Value->HillClimb->Restarts, 0);
		oldFormat["hillClimb"]["mode"] = "unknown";
		std::ofstream(path, std::ios::trunc) << oldFormat.dump(2);
		auto invalid = files.ListRuns(7, scenarioId);
		EXPECT_FALSE(invalid.at(runId).Value);
		EXPECT_NE(invalid.at(runId).Error.find("optimizer mode"), std::string::npos);
	}

	TEST_F(ScenarioFilesTest, RoundTripsHumanSequenceAndElapsedTime) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto scenarioId = files.CreateScenario(1, scenario);
		HumanRun human{.Purchases = {0}, .Elapsed = BaseTime{2345}};
		auto replay = ReplayHuman(scenario.Economy, scenario.Inputs, human);
		ASSERT_TRUE(replay) << replay.error();
		auto id = files.SaveRun(1, scenarioId, *replay);
		auto entries = files.ListRuns(1, scenarioId);
		ASSERT_TRUE(entries.at(id).Value) << entries.at(id).Error;
		ASSERT_TRUE(entries.at(id).Value->Human);
		EXPECT_EQ(entries.at(id).Value->Human->Purchases, human.Purchases);
		EXPECT_EQ(entries.at(id).Value->Human->Elapsed, human.Elapsed);
		EXPECT_FALSE(entries.at(id).Value->Human->Stop);
		BackgroundSimulation worker;
		worker.StartHillClimb(*entries.at(id).Value);
		std::optional<BackgroundSimulationResult> completed;
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		while(!(completed = worker.Poll()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
		ASSERT_TRUE(completed);
		ASSERT_TRUE(*completed) << completed->error();
		ASSERT_TRUE(**completed);
		ASSERT_TRUE((**completed)->HillClimb);
		ASSERT_TRUE((**completed)->HillClimb->SourceActions);
		EXPECT_EQ((**completed)->HillClimb->SourceActions->size(), replay->Result.Actions.size());
		EXPECT_EQ((**completed)->HillClimb->SourceElapsed, replay->Result.Elapsed);
		ASSERT_TRUE((**completed)->Human);
		auto optimizedId = files.SaveRun(1, scenarioId, ***completed);
		auto optimized = files.ListRuns(1, scenarioId);
		ASSERT_TRUE(optimized.at(optimizedId).Value) << optimized.at(optimizedId).Error;
		EXPECT_EQ(optimized.at(optimizedId).Value->Human->Purchases, human.Purchases);
		replay->Human->Elapsed = BaseTime{-1};
		EXPECT_THROW(files.SaveRun(1, scenarioId, *replay), std::invalid_argument);
		replay->Human->Elapsed = human.Elapsed;
		replay->Human->Purchases = {99};
		EXPECT_THROW(files.SaveRun(1, scenarioId, *replay), std::invalid_argument);
	}

	TEST_F(ScenarioFilesTest, ReloadedRunsCanBeOptimizedAndSaved) {
		auto scenario = MakeScenario();
		size_t scenarioId{};
		{
			ScenarioFiles files(Root);
			scenarioId = files.CreateScenario(1, scenario);
			files.SaveRun(1, scenarioId, MakeRun(scenario));
		}
		ScenarioFiles reopened(Root);
		auto runs = reopened.ListRuns(1, scenarioId);
		ASSERT_TRUE(runs.at(1).Value) << runs.at(1).Error;
		BackgroundSimulation worker;
		worker.StartHillClimb(*runs.at(1).Value);
		std::optional<BackgroundSimulationResult> completed;
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		while(!(completed = worker.Poll()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
		ASSERT_TRUE(completed);
		ASSERT_TRUE(*completed) << completed->error();
		ASSERT_TRUE(**completed);
		ASSERT_TRUE((**completed)->HillClimb);
		auto id = reopened.SaveRun(1, scenarioId, ***completed);
		auto reloaded = ScenarioFiles(Root).ListRuns(1, scenarioId);
		ASSERT_TRUE(reloaded.at(id).Value) << reloaded.at(id).Error;
		EXPECT_TRUE(reloaded.at(id).Value->HillClimb);
	}

	TEST_F(ScenarioFilesTest, ReportsMalformedScenariosAndRunsAndRejectsMismatchedResults) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto scenarioId = files.CreateScenario(1, scenario);
		auto run = MakeRun(scenario);
		auto runId = files.SaveRun(1, scenarioId, run);
		auto runPath = Root / "1" / "1" / "runs" / ("run_" + std::to_string(runId) + ".json");
		nlohmann::json original;
		{
			std::ifstream input(runPath);
			input >> original;
		}
		auto expectInvalid = [&](nlohmann::json corrupted) {
			std::ofstream(runPath, std::ios::trunc) << corrupted.dump(2);
			auto runs = files.ListRuns(1, scenarioId);
			ASSERT_FALSE(runs.at(runId).Value);
			EXPECT_FALSE(runs.at(runId).Error.empty());
		};
		auto badOptions = original;
		badOptions["options"]["targets"]["food"] = 4;
		expectInvalid(std::move(badOptions));
		auto badActions = original;
		badActions["result"]["actions"].push_back({{"generatorIndex", 999}, {"elapsedMilliseconds", 0}});
		expectInvalid(std::move(badActions));
		auto badFinalCount = original;
		badFinalCount["result"]["finalGenerators"][0]["count"] = badFinalCount["result"]["finalGenerators"][0]["count"].get<size_t>() + 1;
		expectInvalid(std::move(badFinalCount));
		auto badSampleKeys = original;
		badSampleKeys["result"]["samples"][0]["resources"].erase("food");
		expectInvalid(std::move(badSampleKeys));
		std::ofstream(runPath, std::ios::trunc) << "{ malformed";
		auto malformedRuns = files.ListRuns(1, scenarioId);
		ASSERT_FALSE(malformedRuns.at(runId).Value);
		EXPECT_FALSE(malformedRuns.at(runId).Error.empty());

		fs::create_directories(Root / "1" / "2");
		std::ofstream(Root / "1" / "2" / "scenario.json") << "{ malformed";
		auto scenarios = files.ListScenarios(1);
		ASSERT_TRUE(scenarios.contains(2));
		EXPECT_FALSE(scenarios.at(2).Value);
		EXPECT_FALSE(scenarios.at(2).Error.empty());

		auto mismatched = MakeRun(scenario);
		mismatched.Economy.Name = "Different";
		EXPECT_THROW(files.SaveRun(1, scenarioId, mismatched), std::invalid_argument);
	}

	TEST_F(ScenarioFilesTest, InvalidatesRunsOnlyWhenScenarioSettingsOrEconomyChange) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		auto scenarioId = files.CreateScenario(2, scenario);
		files.SaveRun(2, scenarioId, MakeRun(scenario));

		auto nameOnly = scenario;
		nameOnly.Name = "Renamed";
		auto nameOnlyResult = files.SaveScenario(2, scenarioId, nameOnly);
		EXPECT_TRUE(nameOnlyResult.Committed);
		EXPECT_TRUE(nameOnlyResult.Warning.empty());
		ASSERT_EQ(files.ListRuns(2, scenarioId).size(), 1);

		auto runSpecific = nameOnly;
		runSpecific.Inputs.Strategy = GE::StrategyKind::Lookahead;
		runSpecific.Inputs.Seed = 8;
		runSpecific.Inputs.LookaheadDepth = 3;
		files.SaveScenario(2, scenarioId, runSpecific);
		ASSERT_EQ(files.ListRuns(2, scenarioId).size(), 1);

		auto invalid = runSpecific;
		invalid.Inputs.TimeLimitSeconds = std::numeric_limits<double>::quiet_NaN();
		EXPECT_THROW(files.SaveScenario(2, scenarioId, invalid), std::exception);
		EXPECT_EQ(files.ListScenarios(2).at(scenarioId).Value->Inputs.TimeLimitSeconds, runSpecific.Inputs.TimeLimitSeconds);
		EXPECT_EQ(files.ListRuns(2, scenarioId).size(), 1);

		auto settingsChanged = runSpecific;
		++settingsChanged.Inputs.MaxActions;
		auto temporary = Root / "2" / std::to_string(scenarioId) / "scenario.json.tmp";
		std::ofstream(temporary) << "keep";
		EXPECT_THROW(files.SaveScenario(2, scenarioId, settingsChanged), std::runtime_error);
		EXPECT_EQ(files.ListScenarios(2).at(scenarioId).Value->Inputs.MaxActions, runSpecific.Inputs.MaxActions);
		EXPECT_EQ(files.ListRuns(2, scenarioId).size(), 1);
		{
			std::ifstream temporaryInput(temporary);
			std::string temporaryContents;
			temporaryInput >> temporaryContents;
			EXPECT_EQ(temporaryContents, "keep");
		}
		fs::remove(temporary);

		files.SaveScenario(2, scenarioId, settingsChanged);
		EXPECT_TRUE(files.ListRuns(2, scenarioId).empty());

		files.SaveRun(2, scenarioId, MakeRun(settingsChanged));
		auto economyChanged = settingsChanged;
		economyChanged.Economy.Name = "Changed economy";
		files.SaveScenario(2, scenarioId, economyChanged);
		EXPECT_TRUE(files.ListRuns(2, scenarioId).empty());
	}

	TEST_F(ScenarioFilesTest, DeletesRunsAndScenariosAndSurfacesMissingDeletes) {
		ScenarioFiles files(Root);
		auto scenarioId = files.CreateScenario(3, MakeScenario());
		auto runId = files.SaveRun(3, scenarioId, MakeRun(MakeScenario()));
		files.DeleteRun(3, scenarioId, runId);
		EXPECT_TRUE(files.ListRuns(3, scenarioId).empty());
		EXPECT_THROW(files.DeleteRun(3, scenarioId, runId), std::runtime_error);
		files.SaveRun(3, scenarioId, MakeRun(MakeScenario()));
		files.DeleteScenario(3, scenarioId);
		EXPECT_FALSE(fs::exists(Root / "3" / std::to_string(scenarioId)));
		EXPECT_TRUE(files.ListScenarios(3).empty());
		EXPECT_THROW(files.DeleteScenario(3, scenarioId), std::runtime_error);
	}

	TEST_F(ScenarioFilesTest, VariationsKeepIndependentScenariosRunsAndSurviveBaseEdits) {
		EconomyFiles economies(Root);
		ScenarioFiles original(Root), first(Root, 1), second(Root, 2);
		auto scenario = MakeScenario();
		for(auto variation : {std::optional<size_t>{}, std::optional<size_t>{1}, std::optional<size_t>{2}}) {
			ASSERT_TRUE(economies.Save(4, scenario.Economy, false, variation).Committed);
			ScenarioFiles store(Root, variation);
			EXPECT_EQ(store.CreateScenario(4, scenario), 1u);
			EXPECT_EQ(store.SaveRun(4, 1, MakeRun(scenario)), 1u);
		}
		EXPECT_EQ(original.CreateScenario(4, scenario), 2u);
		EXPECT_EQ(original.SaveRun(4, 2, MakeRun(scenario)), 1u);
		EXPECT_EQ(economies.List().size(), 1u);
		EXPECT_EQ(economies.ListVariations(4).size(), 2u);
		EXPECT_EQ(original.ListScenarios(4).size(), 2u);
		EXPECT_EQ(first.ListScenarios(4).size(), 1u);
		auto edited = scenario.Economy;
		edited.Name = "Edited";
		auto locked = CreateFileW((Root / "economy_4.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		ASSERT_NE(locked, INVALID_HANDLE_VALUE);
		EXPECT_THROW(economies.Save(4, edited, true), std::system_error);
		CloseHandle(locked);
		EXPECT_EQ(economies.Load(4).Name, scenario.Economy.Name);
		EXPECT_EQ(original.ListRuns(4, 1).size(), 1u);
		EXPECT_EQ(original.ListRuns(4, 2).size(), 1u);
		EXPECT_EQ(first.ListRuns(4, 1).size(), 1u);
		EXPECT_FALSE(fs::exists(Root / ".invalidated_4"));
		ASSERT_TRUE(economies.Save(4, edited, true).Committed);
		EXPECT_TRUE(original.ListScenarios(4).empty());
		EXPECT_EQ(first.ListRuns(4, 1).size(), 1u);
		EXPECT_EQ(second.ListRuns(4, 1).size(), 1u);
		EXPECT_EQ(economies.Load(4, 1).Name, scenario.Economy.Name);
		EXPECT_THROW(economies.Save(4, edited, false, 1), std::runtime_error);
		ASSERT_TRUE(economies.Save(4, edited, true, 1).Committed);
		EXPECT_TRUE(first.ListScenarios(4).empty());
		EXPECT_EQ(second.ListRuns(4, 1).size(), 1u);
		EXPECT_EQ(economies.Load(4, 2).Name, scenario.Economy.Name);
		EXPECT_EQ(original.CreateScenario(4, {"New base scenario", edited, scenario.Inputs}), 1u);
		second.DeleteRun(4, 1, 1);
		EXPECT_TRUE(second.ListRuns(4, 1).empty());
		second.DeleteScenario(4, 1);
		EXPECT_EQ(original.ListScenarios(4).size(), 1u);
		EXPECT_EQ(economies.Load(4, 2).Name, scenario.Economy.Name);
		fs::create_directories(Root / "4" / "variations" / "3");
		fs::create_directories(Root / "4" / "variations" / "03");
		auto variations = economies.ListVariations(4);
		ASSERT_EQ(variations.size(), 3u);
		EXPECT_FALSE(variations.at(3).Error.empty());
	}

	TEST_F(ScenarioFilesTest, EconomyOverwriteInvalidatesScenariosOnlyForActualChanges) {
		EconomyFiles economies(Root);
		ScenarioFiles scenarios(Root);
		auto scenario = MakeScenario();
		economies.Save(4, scenario.Economy, false);
		auto scenarioId = scenarios.CreateScenario(4, scenario);
		scenarios.SaveRun(4, scenarioId, MakeRun(scenario));

		auto unchangedResult = economies.Save(4, scenario.Economy, true);
		EXPECT_TRUE(unchangedResult.Committed);
		EXPECT_TRUE(unchangedResult.Warning.empty());
		ASSERT_EQ(scenarios.ListScenarios(4).size(), 1);
		ASSERT_EQ(scenarios.ListRuns(4, scenarioId).size(), 1);

		std::ofstream(Root / "economy_4.txt.tmp") << "occupied";
		auto changed = scenario.Economy;
		changed.Generators[0].OutputResource = "Agreements";
		EXPECT_THROW(economies.Save(4, changed, true), std::runtime_error);
		EXPECT_EQ(economies.Load(4).Generators[0].OutputResource, "food");
		EXPECT_EQ(scenarios.ListScenarios(4).size(), 1);
		EXPECT_EQ(scenarios.ListRuns(4, scenarioId).size(), 1);
		fs::remove(Root / "economy_4.txt.tmp");

		fs::create_directory(Root / ".invalidated_4");
		EXPECT_THROW(economies.Save(4, changed, true), std::runtime_error);
		EXPECT_EQ(economies.Load(4).Generators[0].OutputResource, "food");
		EXPECT_EQ(scenarios.ListRuns(4, scenarioId).size(), 1);
		fs::remove(Root / ".invalidated_4");

		auto changedResult = economies.Save(4, changed, true);
		EXPECT_TRUE(changedResult.Committed);
		EXPECT_TRUE(changedResult.Warning.empty());
		EXPECT_EQ(economies.Load(4).Generators[0].OutputResource, "Agreements");
		EXPECT_TRUE(scenarios.ListScenarios(4).empty());
	}
}

namespace {
	TEST_F(ScenarioFilesTest, GeneratorChainsRoundTripAndReplayProducedAmounts) {
		ScenarioFiles files(Root);
		auto scenario = MakeScenario();
		scenario.Economy.Generators.push_back({.Name = "Barn", .Income = GE::Curve{"x"},
			.Costs = {{"food", GE::Curve{"100"}}}, .Produces = "Farm"});
		scenario.Inputs.Generators.push_back({.Count = 1});
		auto id = files.CreateScenario(1, scenario);
		auto run = MakeRun(scenario);
		ASSERT_GT(run.Result.FinalState.Generators[0].Produced, 0);
		auto loaded = files.ListRuns(1, id);
		EXPECT_TRUE(loaded.empty());
		auto runId = files.SaveRun(1, id, run);
		auto saved = files.ListRuns(1, id).at(runId);
		ASSERT_TRUE(saved.Value) << saved.Error;
		EXPECT_EQ(saved.Value->Economy.Generators[1].Produces, "Farm");
		EXPECT_DOUBLE_EQ(saved.Value->Result.FinalState.Generators[0].Produced, run.Result.FinalState.Generators[0].Produced);
	}
}
