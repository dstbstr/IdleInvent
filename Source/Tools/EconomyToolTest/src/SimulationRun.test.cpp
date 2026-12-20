#include <EconomyTool/Ui/SimulationRun.h>
#include <gtest/gtest.h>

#include <limits>

using namespace EconomyTool::Ui;

namespace {
	GE::Economy Farm() {
		return {.Name = "Example", .Generators = {{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"},
			.Costs = {{"food", GE::Curve{"2 + x"}}}, .TimePerIncome = OneSecond}}};
	}

	TEST(SimulationRunTest, ClearsRunsForChangedSettingsButNotStrategyOrSeed) {
		SimulationInputs original{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 5,
			.Balances = {{"food", 2}}, .Generators = {{.Count = 1}}, .Targets = {{"food", 3}}};
		auto result = RunSimulation(Farm(), original);
		ASSERT_TRUE(result) << result.error();
		std::vector<SimulationRun> runs{*result, *result};
		auto changed = original;
		ClearRunsIfSettingsChanged(original, changed, runs);
		EXPECT_EQ(runs.size(), 2);
		changed.Seed = 42;
		ClearRunsIfSettingsChanged(original, changed, runs);
		EXPECT_EQ(runs.size(), 2);
		changed.Strategy = GE::StrategyKind::Random;
		ClearRunsIfSettingsChanged(original, changed, runs);
		EXPECT_EQ(runs.size(), 2);
		auto random = RunSimulation(Farm(), changed);
		ASSERT_TRUE(random) << random.error();
		runs.push_back(*random);
		EXPECT_EQ(runs.front().Inputs.Strategy, GE::StrategyKind::Greedy);
		EXPECT_EQ(runs.back().Inputs.Strategy, GE::StrategyKind::Random);
		EXPECT_EQ(runs.back().Inputs.Seed, 42);

		auto verify = [&](const SimulationInputs& input) {
			std::vector<SimulationRun> existing{*result, *result};
			ClearRunsIfSettingsChanged(original, input, existing);
			EXPECT_TRUE(existing.empty());
		};
		changed = original; changed.Goal = GE::SimulationGoal::ResourceIncome; verify(changed);
		changed = original; changed.TimeLimitSeconds = 6; verify(changed);
		changed = original; changed.MaxActions++; verify(changed);
		changed = original; changed.MaxEvents++; verify(changed);
		changed = original; changed.Balances["food"] = 3; verify(changed);
		changed = original; changed.Generators[0].Count++; verify(changed);
		changed = original; changed.Generators[0].PayoutElapsedSeconds = 0.5; verify(changed);
		changed = original; changed.Targets["food"] = 4; verify(changed);
		changed = original; changed.Targets["wood"] = 4; verify(changed);
		changed = original; changed.Targets.clear(); verify(changed);
	}

	TEST(SimulationRunTest, UsesStartingStateAndRetainsRunSnapshot) {
		auto economy = Farm();
		SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance,
			.TimeLimitSeconds = 5, .Balances = {{"food", 2}}, .Generators = {{.Count = 1, .PayoutElapsedSeconds = 0.5}}, .Targets = {{"food", 3}}};
		auto run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		EXPECT_EQ(run->Result.Stop, GE::SimulationStop::ObjectiveReached);
		EXPECT_EQ(run->Result.Elapsed, BaseTime{500});
		EXPECT_EQ(run->Result.FinalState.Resources.GetBalance("food"), 3);
		economy.Name = "Changed";
		inputs.Balances["food"] = 0;
		inputs.Targets["food"] = 20;
		EXPECT_EQ(run->Economy.Name, "Example");
		EXPECT_EQ(run->Inputs.Balances.at("food"), 2);
		EXPECT_EQ(run->Options.Targets.at("food"), 3);
	}

	TEST(SimulationRunTest, RunsMultipleResourceGoalsAndRetainsSamples) {
		auto economy = Farm();
		economy.Generators.push_back({.Name = "Forest", .OutputResource = "wood", .Income = GE::Curve{"x"},
			.Costs = {{"wood", GE::Curve{"100"}}}, .TimePerIncome = OneSecond * 2});
		SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 4,
			.Generators = {{.Count = 1}, {.Count = 1}}, .Targets = {{"food", 1}, {"wood", 1}}};
		auto run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		EXPECT_EQ(run->Result.Stop, GE::SimulationStop::ObjectiveReached);
		EXPECT_EQ(run->Result.Elapsed, OneSecond * 2);
		EXPECT_EQ(run->Result.Samples.back().Resources.at("food").Balance, 2);
		EXPECT_EQ(run->Result.Samples.back().Resources.at("wood").Balance, 1);
		inputs.Targets["wood"] = 2;
		EXPECT_EQ(run->Options.Targets.at("wood"), 1);
	}

	TEST(SimulationRunTest, RunsMultipleGeneratorsWithSeededStrategy) {
		auto economy = Farm();
		economy.Generators[0].Costs = {{"crystal", GE::Curve{"1"}}};
		economy.Generators.push_back({.Name = "Forest", .OutputResource = "wood", .Costs = {{"food", GE::Curve{"1"}}}});
		SimulationInputs inputs{.TimeLimitSeconds = 2, .Strategy = GE::StrategyKind::Random, .Seed = 42,
			.Generators = {{.Count = 1}, {.Count = 0}}, .Targets = {{"food", 100}}};
		auto run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		ASSERT_FALSE(run->Result.Actions.empty());
		EXPECT_EQ(run->Result.Actions[0].GeneratorIndex, 1);
		EXPECT_EQ(run->Inputs.Seed, 42);
		EXPECT_EQ(run->Result.FinalState.Generators.size(), 2);
	}

	TEST(SimulationRunTest, TimeLimitTracksAllSelectedResourcesWithoutStoppingAtTargets) {
		auto economy = Farm();
		economy.Generators.push_back({.Name = "Forest", .OutputResource = "wood", .Income = GE::Curve{"x"},
			.Costs = {{"wood", GE::Curve{"100"}}}, .TimePerIncome = OneSecond * 2});
		SimulationInputs inputs{.TimeLimitSeconds = 2, .Generators = {{.Count = 1}, {.Count = 1}},
			.Targets = {{"food", 0}, {"wood", 0}}};
		auto run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		EXPECT_EQ(run->Result.Elapsed, OneSecond * 2);
		EXPECT_EQ(run->Result.Stop, GE::SimulationStop::ObjectiveReached);
		EXPECT_EQ(run->Result.Samples.back().Resources.at("food").Balance, 2);
		EXPECT_EQ(run->Result.Samples.back().Resources.at("wood").Balance, 1);
		inputs.Targets.clear();
		EXPECT_FALSE(RunSimulation(economy, inputs));
	}

	TEST(SimulationRunTest, RejectsInvalidInputAndUnsupportedEconomies) {
		SimulationInputs inputs{.Generators = {{}}, .Targets = {{"food", 1}}};
		inputs.TimeLimitSeconds = std::numeric_limits<double>::infinity();
		EXPECT_FALSE(RunSimulation(Farm(), inputs));
		inputs.TimeLimitSeconds = 1;
		inputs.Generators[0].Count = -1;
		EXPECT_FALSE(RunSimulation(Farm(), inputs));
		inputs.Generators[0].Count = 0;
		inputs.Generators[0].PayoutElapsedSeconds = 0.5;
		EXPECT_FALSE(RunSimulation(Farm(), inputs));
		inputs.Generators[0].PayoutElapsedSeconds = 0;
		inputs.Balances["food"] = -1;
		EXPECT_FALSE(RunSimulation(Farm(), inputs));
		inputs.Balances["food"] = 0;
		inputs.MaxEvents = 1000001;
		EXPECT_FALSE(RunSimulation(Farm(), inputs));
		inputs.MaxEvents = 100;
		inputs.Goal = GE::SimulationGoal::ResourceBalance;
		inputs.Targets.clear();
		EXPECT_FALSE(RunSimulation(Farm(), inputs));
		inputs.Targets["food"] = -1;
		EXPECT_FALSE(RunSimulation(Farm(), inputs));
		inputs.Targets["food"] = 1;
		auto economy = Farm();
		economy.Generators.push_back(economy.Generators[0]);
		EXPECT_FALSE(RunSimulation(economy, inputs));
	}
}
