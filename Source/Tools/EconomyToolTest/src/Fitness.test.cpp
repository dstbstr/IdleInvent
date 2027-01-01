#include <EconomyTool/Fitness.h>
#include <gtest/gtest.h>

#include <cmath>
#include <limits>

using namespace EconomyTool;

namespace {
	Ui::SimulationRun Example() {
		Ui::SimulationRun run;
		run.Economy = {.Name = "Example", .Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{"x + 1"}}}},
			{.Name = "Forest", .OutputResource = "wood", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{"x + 1"}}}}
		}};
		run.Inputs.Goal = GE::SimulationGoal::ResourceBalance;
		run.Inputs.Targets = {{"food", 100}};
		run.Options.Goal = run.Inputs.Goal;
		run.Options.Targets = run.Inputs.Targets;
		run.Result.Stop = GE::SimulationStop::ObjectiveReached;
		run.Result.Elapsed = OneSecond * 40;
		run.Result.Actions = {{0, OneSecond * 2}, {0, OneSecond * 6}, {1, OneSecond * 12}, {0, OneSecond * 20}};
		return run;
	}

	FitnessTargets Targets() {
		return {.PurchaseWait = {2, 8, 2, 10}, .StreakLength = {1, 2, 1, 5},
			.CompletionTime = {40, 40, 1, 40}, .OptimizationGain = {0, 100, 0, 100}};
	}

	Ui::SimulationRun ClickShareExample() {
		auto run = Example();
		run.Economy.Generators[1].OutputResource = "food";
		run.Economy.Click = GE::ClickRule{"food", "1 + x", "food", "1"};
		run.Economy.Prestige = GE::PrestigeRule{"food", "100 * 10 ^ p"};
		run.Inputs.Generators = {{.Count = 1}, {}};
		run.Options.Clicking = GE::ClickMode::ThreePerSecond;
		run.Result.Elapsed = 7 * OneSecond;
		run.Result.Actions = {{3, OneSecond}, {1, 2 * OneSecond}, {2, 4 * OneSecond}, {3, 5 * OneSecond}, {1, 6 * OneSecond}};
		run.Result.Samples.clear();
		for(auto [second, rate] : std::vector<std::pair<int, double>>{{0, 6}, {1, 6}, {1, 12}, {2, 24}, {3, 12}, {4, 12}, {5, 24}, {6, 48}, {7, 48}})
			run.Result.Samples.push_back({.Elapsed = second * OneSecond, .Resources = {{"food", {.Income = rate}}, {"wood", {.Income = 1000000}}}});
		return run;
	}

	FitnessTargets ClickShareTargets() {
		FitnessTargets targets;
		targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
		targets.OpeningClickShare = {50, 50, 1, 25};
		targets.LaterClickShare = {25, 25, 1, 25};
		return targets;
	}
}

TEST(FitnessTest, FinalTierUnlockScoresFirstReachAndPenalizesMissingOrStartingOwnership) {
	auto run = Example();
	run.Result.Elapsed = 100 * OneSecond;
	run.Economy.Prestige = GE::PrestigeRule{"food", "100 * 10 ^ p"};
	run.Result.Actions = {{0, OneSecond}, {1, 75 * OneSecond}, {2, 80 * OneSecond}, {1, 90 * OneSecond}};
	FitnessTargets targets;
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.FinalTierUnlock.Weight = 1;
	auto profile = EvaluateFitness(run, targets);
	ASSERT_TRUE(profile) << profile.error();
	EXPECT_DOUBLE_EQ(*profile->Measurements[17].Value, 75);
	EXPECT_DOUBLE_EQ(profile->Score, 1);
	run.Result.Actions = {{0, OneSecond}};
	EXPECT_DOUBLE_EQ(EvaluateFitness(run, targets)->Score, 0);
	run.Inputs.Generators = {{}, {.Count = 1}};
	auto owned = EvaluateFitness(run, targets);
	ASSERT_TRUE(owned) << owned.error();
	EXPECT_DOUBLE_EQ(*owned->Measurements[17].Value, 0);
	EXPECT_LT(owned->Score, 1);
	targets.FinalTierUnlock.Maximum = 101;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
}

TEST(FitnessTest, ExplicitErasSpanPrestigeAndSeparateOpeningAndTerminalPush) {
	auto run = Example();
	run.Economy.Generators.push_back(run.Economy.Generators.back());
	run.Economy.Generators.back().Name = "Terminal";
	run.Economy.Prestige = GE::PrestigeRule{"food", "100 * 10 ^ p"};
	run.Result.Elapsed = 100 * OneSecond;
	run.Result.Actions = {{0, 10 * OneSecond}, {0, 15 * OneSecond}, {1, 20 * OneSecond},
		{3, 25 * OneSecond}, {0, 30 * OneSecond}, {2, 40 * OneSecond}};
	FitnessTargets targets;
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.ProgressionPhase = {100, 100, 1, 50};
	targets.EraCount = 2;
	targets.EraGrowth = 2;
	targets.MaximumWaitEraPercent = true;
	targets.MaximumWait = {0, 50, 1, 50};
	auto profile = EvaluateFitness(run, targets);
	ASSERT_TRUE(profile) << profile.error();
	EXPECT_EQ(profile->EraActualSeconds, (std::vector<double>{10, 20}));
	EXPECT_EQ(profile->EraExpectedSeconds, (std::vector<double>{10, 20}));
	EXPECT_EQ(profile->EraMaximumWaitPercent, (std::vector<double>{50, 50}));
	EXPECT_DOUBLE_EQ(profile->Score, 1);
	auto stretched = run;
	stretched.Result.Elapsed *= 10;
	for(auto& action : stretched.Result.Actions) action.Elapsed *= 10;
	auto scaled = EvaluateFitness(stretched, targets);
	ASSERT_TRUE(scaled) << scaled.error();
	EXPECT_DOUBLE_EQ(scaled->Score, profile->Score);
	EXPECT_EQ(scaled->EraMaximumWaitPercent, profile->EraMaximumWaitPercent);
	run.Result.Elapsed = 200 * OneSecond;
	EXPECT_DOUBLE_EQ(EvaluateFitness(run, targets)->Score, 1);
	targets.EraGrowth = 0.5;
	EXPECT_LT(EvaluateFitness(run, targets)->Score, 1);
	run.Result.Actions.erase(run.Result.Actions.begin() + 2);
	auto skipped = EvaluateFitness(run, targets);
	ASSERT_TRUE(skipped) << skipped.error();
	EXPECT_LT(skipped->Score, 1);
}

TEST(FitnessTest, ExplicitErasPenalizeMissingTiersAndRejectInvalidConfigurations) {
	auto run = Example();
	run.Economy.Generators.push_back(run.Economy.Generators.back());
	run.Economy.Generators.back().Name = "Terminal";
	run.Result.Actions = {{0, 10 * OneSecond}};
	FitnessTargets targets;
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.ProgressionPhase = {75, 125, 1, 50};
	targets.EraCount = 2;
	auto profile = EvaluateFitness(run, targets);
	ASSERT_TRUE(profile) << profile.error();
	EXPECT_LT(profile->Score, 1);
	EXPECT_EQ(profile->EraActualSeconds.back(), 0);
	auto single = targets;
	single.EraCount = 1;
	EXPECT_DOUBLE_EQ(EvaluateFitness(run, single)->Score, 0);
	targets.EraGrowth = 0;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets.EraGrowth = 0.75;
	EXPECT_TRUE(ValidateFitnessTargets(targets));
	targets.EraCount = 3;
	EXPECT_FALSE(EvaluateFitness(run, targets));
	targets.EraCount = 0;
	targets.MaximumWaitEraPercent = true;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
}

TEST(FitnessTest, ClickSharesWeightTimeAndPenaltiesAcrossUpgradesResetsAndFinalWait) {
	auto run = ClickShareExample();
	run.Human = Ui::HumanRun{.Elapsed = 100 * OneSecond, .ClickCount = 1000};
	auto profile = EvaluateFitness(run, ClickShareTargets());
	ASSERT_TRUE(profile) << profile.error();
	EXPECT_EQ(profile->ClickPhaseSeconds, (std::array<double, 2>{4, 3}));
	EXPECT_DOUBLE_EQ(*profile->Measurements[13].Value, 50);
	EXPECT_NEAR(*profile->Measurements[14].Value, 100.0 / 3, 1e-10);
	EXPECT_DOUBLE_EQ(*profile->Measurements[14].Minimum, 25);
	EXPECT_DOUBLE_EQ(*profile->Measurements[14].Maximum, 50);
	EXPECT_NEAR(*profile->Measurements[14].Penalty, 1.0 / 6, 1e-10);
	EXPECT_NEAR(profile->Score, 11.0 / 12, 1e-10);
	auto idle = ClickShareTargets();
	idle.LaterClickShare = {0, 10, 1, 25};
	auto heavy = idle;
	heavy.LaterClickShare = {25, 50, 1, 25};
	EXPECT_GT(EvaluateFitness(run, heavy)->Score, EvaluateFitness(run, idle)->Score);
}

TEST(FitnessTest, LateClickShareCoversOnlyTheFinalThirdOfTheRun) {
	auto targets = ClickShareTargets();
	targets.OpeningClickShare.Weight = targets.LaterClickShare.Weight = 0;
	targets.LateClickShare = {50, 60, 1, 25};
	auto profile = EvaluateFitness(ClickShareExample(), targets);
	ASSERT_TRUE(profile) << profile.error();
	// The final third of 7 s is [14/3, 7): 4/3 s at 50% click share, then 1 s at 25%.
	EXPECT_GT(*profile->Measurements[15].Penalty, 0);
	EXPECT_NEAR(*profile->Measurements[15].Value, 275.0 / 7, 1e-10);
	EXPECT_LT(profile->Score, 1);
}

TEST(FitnessTest, ClickShareUnavailablePhasesAndLegacyNoClickRunsAreExplicit) {
	auto run = ClickShareExample();
	auto openingOnly = run;
	openingOnly.Result.Actions = {{3, OneSecond}};
	auto openingTargets = ClickShareTargets();
	EXPECT_FALSE(EvaluateFitness(openingOnly, openingTargets));
	openingTargets.LaterClickShare.Weight = 0;
	auto opening = EvaluateFitness(openingOnly, openingTargets);
	ASSERT_TRUE(opening) << opening.error();
	EXPECT_EQ(opening->ClickPhaseSeconds[0], 7);
	EXPECT_FALSE(opening->Measurements[14].Value);
	run.Inputs.Generators[1].Count = 1;
	auto targets = ClickShareTargets();
	EXPECT_FALSE(EvaluateFitness(run, targets));
	targets.OpeningClickShare.Weight = 0;
	auto later = EvaluateFitness(run, targets);
	ASSERT_TRUE(later) << later.error();
	EXPECT_EQ(later->ClickPhaseSeconds[0], 0);
	EXPECT_EQ(later->ClickPhaseSeconds[1], 7);
	run.Economy.Click.reset();
	run.Result.Actions = {{1, 2 * OneSecond}};
	run.Options.Clicking = GE::ClickMode::Unsupported;
	auto noClicks = EvaluateFitness(run, targets);
	ASSERT_TRUE(noClicks) << noClicks.error();
	EXPECT_EQ(noClicks->Measurements[14].Value, 0);
	run.Result.Samples.clear();
	EXPECT_FALSE(EvaluateFitness(run, targets));
	targets.LaterClickShare.Weight = 0;
	targets.CompletionTime.Weight = 1;
	EXPECT_TRUE(EvaluateFitness(run, targets));
}

TEST(FitnessTest, ClickSharesRejectInvalidTargetsAndNonNormalizedSamples) {
	auto run = ClickShareExample();
	auto targets = ClickShareTargets();
	targets.OpeningClickShare.Maximum = 101;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets = ClickShareTargets();
	targets.LaterClickShare.Curve = "x";
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets = ClickShareTargets();
	run.Options.Clicking = GE::ClickMode::Manual;
	EXPECT_FALSE(EvaluateFitness(run, targets));
	run.Options.Clicking = GE::ClickMode::ThreePerSecond;
	run.Result.Samples[2].Resources["food"].Income = 1;
	EXPECT_FALSE(EvaluateFitness(run, targets));
}

TEST(FitnessTest, HumanTimeUsesActualElapsedAndFastestMatchingBenchmarkAcrossStrategies) {
	auto human = Example();
	human.Human = Ui::HumanRun{.Elapsed = 100 * OneSecond, .Stop = GE::SimulationStop::ObjectiveReached};
	auto opportunist = Example(), hybrid = Example();
	opportunist.Inputs.Strategy = GE::StrategyKind::Opportunist;
	opportunist.Result.Elapsed = 90 * OneSecond;
	hybrid.Inputs.Strategy = GE::StrategyKind::Hybrid;
	hybrid.Result.Elapsed = 86 * OneSecond;
	std::vector benchmarks{opportunist, hybrid, human};
	auto comparison = CompareHumanTime(human, benchmarks);
	ASSERT_TRUE(comparison);
	EXPECT_DOUBLE_EQ(comparison->HumanSeconds, 100);
	EXPECT_DOUBLE_EQ(comparison->BestSeconds, 86);
	EXPECT_DOUBLE_EQ(comparison->PacePercent, 86);
	human.Human->Elapsed = 80 * OneSecond;
	EXPECT_DOUBLE_EQ(CompareHumanTime(human, benchmarks)->PacePercent, 107.5);
}

TEST(FitnessTest, PrestigeRestartsProgressionPhasesAndBreaksPurchaseStreaks) {
	auto run = Example();
	run.Inputs.Generators = {{.Count = 1}, {}};
	run.Economy.Prestige = GE::PrestigeRule{"food", "2 * 2 ^ p"};
	run.Result.Actions = {{1, 10 * OneSecond}, {2, 20 * OneSecond}, {1, 30 * OneSecond}};
	run.Result.Elapsed = 40 * OneSecond;
	auto profile = EvaluateFitness(run, Targets());
	ASSERT_TRUE(profile) << profile.error();
	EXPECT_EQ(profile->Purchases, 2u);
	EXPECT_EQ(profile->LongestStreak, 1u);
	EXPECT_EQ(profile->Measurements[0].Value, 10);
	EXPECT_EQ(profile->ProgressionPhaseShares, (std::vector<double>{50, 50}));
	run.Result.Actions = {{1, 5 * OneSecond}, {2, 30 * OneSecond}, {1, 35 * OneSecond}};
	auto wait = EvaluateFitness(run, Targets());
	ASSERT_TRUE(wait);
	EXPECT_DOUBLE_EQ(wait->LongestWait, 25);
	EXPECT_EQ(wait->Measurements[6].Value, 25);
	auto noPrestige = run;
	noPrestige.Economy.Prestige.reset();
	EXPECT_FALSE(EvaluateFitness(noPrestige, Targets()));
	run.Human = Ui::HumanRun{.Elapsed = 40 * OneSecond, .Stop = GE::SimulationStop::ObjectiveReached};
	EXPECT_FALSE(CompareHumanTime(run, std::vector{noPrestige}));
}

TEST(FitnessTest, ClickUpgradesCountAsPurchasesWithoutAdvancingGeneratorPhase) {
	auto run = Example();
	run.Inputs.Generators = {{.Count = 1}, {}};
	run.Economy.Click = GE::ClickRule{"food", "1 + x", "food", "1"};
	run.Result.Actions = {{3, 10 * OneSecond}, {1, 20 * OneSecond}, {3, 30 * OneSecond}};
	auto profile = EvaluateFitness(run, Targets());
	ASSERT_TRUE(profile) << profile.error();
	EXPECT_EQ(profile->Purchases, 3u);
	EXPECT_EQ(profile->ProgressionPhaseShares, (std::vector<double>{50, 50}));
	run.Result.Actions[0].GeneratorIndex = 2;
	EXPECT_FALSE(EvaluateFitness(run, Targets()));
}

TEST(FitnessTest, WaitsSplitAtAffordableActionsIncludingPrestigeAndFinalPush) {
	auto run = Example();
	run.Economy.Generators.resize(1);
	run.Economy.Generators[0].Costs.at("food") = GE::Curve{"5"};
	run.Economy.Prestige = GE::PrestigeRule{"food", "2 * 10 ^ p"};
	run.Inputs.Generators = {{.Count = 1}};
	run.Inputs.Targets["food"] = 20;
	auto replay = Ui::ReplayHuman(run.Economy, run.Inputs, {{0}, OneSecond * 15, GE::SimulationStop::ObjectiveReached});
	ASSERT_TRUE(replay) << replay.error();
	auto targets = Targets();
	targets.ForcedWait.Weight = 1;
	auto result = EvaluateFitness(*replay, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_EQ(result->Measurements[10].Value, 12); // One purchase by 5 s.
	EXPECT_EQ(result->ForcedSeconds, 3);
	EXPECT_EQ(result->StrategicSeconds, 12);
	EXPECT_EQ(result->Measurements[11].Value, 2);
	EXPECT_EQ(result->Measurements[12].Value, 9);
}

TEST(FitnessTest, GrowingCyclesScoreAgainstGeometricDurations) {
	auto run = Example();
	run.Economy.Prestige = GE::PrestigeRule{"food"};
	run.Result.Actions = {{2, OneSecond * 10}, {2, OneSecond * 30}};
	run.Result.Elapsed = OneSecond * 70;
	FitnessTargets targets;
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = 0;
	targets.PrestigeCycle = {99, 101, 1, 50};
	targets.PrestigeCycleGrowth = 2;
	auto result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result);
	EXPECT_EQ(result->Measurements[9].Penalty, 0);
	EXPECT_NEAR(result->PrestigeCycleTargets.back(), 400.0 / 7, 1e-10);
	targets.PrestigeCycleGrowth = 1;
	EXPECT_GT(*EvaluateFitness(run, targets)->Measurements[9].Penalty, 0);
	targets.PrestigeCycleGrowth = 0;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
}

TEST(FitnessTest, PrestigeFitnessCountsResetsAndPenalizesUnevenCyclesIncludingFinalPush) {
	auto run = Example();
	run.Economy.Prestige = GE::PrestigeRule{"food", "2 * 2 ^ p"};
	run.Result.Elapsed = OneSecond * 100;
	run.Result.Actions = {{2, 20 * OneSecond}, {2, 40 * OneSecond}, {2, 60 * OneSecond}, {2, 80 * OneSecond}};
	FitnessTargets targets;
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.PrestigeCount = {4, 4, 1, 1};
	targets.PrestigeCycle = {100, 100, 1, 50};
	auto balanced = EvaluateFitness(run, targets);
	ASSERT_TRUE(balanced) << balanced.error();
	EXPECT_DOUBLE_EQ(balanced->Score, 1);
	EXPECT_EQ(balanced->Measurements[8].Value, 4);
	EXPECT_EQ(balanced->PrestigeCycleShares, (std::vector<double>{20, 20, 20, 20, 20}));
	run.Result.Actions = {{2, 10 * OneSecond}, {2, 20 * OneSecond}, {2, 30 * OneSecond}, {2, 40 * OneSecond}};
	auto tail = EvaluateFitness(run, targets);
	ASSERT_TRUE(tail);
	EXPECT_EQ(tail->PrestigeCycleShares, (std::vector<double>{10, 10, 10, 10, 60}));
	EXPECT_NEAR(*tail->Measurements[9].Penalty, 0.56, 1e-12);
	EXPECT_LT(tail->Score, balanced->Score);
	run.Result.Actions.clear();
	auto none = EvaluateFitness(run, targets);
	ASSERT_TRUE(none);
	EXPECT_EQ(none->Measurements[8].Value, 0);
	EXPECT_EQ(none->Measurements[8].Penalty, 0.8);
	EXPECT_EQ(none->PrestigeCycleShares, (std::vector<double>{100}));
	run.Result.Actions = {{2, ZeroTime}};
	auto instantReset = EvaluateFitness(run, targets);
	ASSERT_TRUE(instantReset);
	EXPECT_EQ(instantReset->PrestigeCycleShares, (std::vector<double>{0, 100}));
	run.Economy.Prestige.reset();
	run.Result.Actions.clear();
	EXPECT_FALSE(EvaluateFitness(run, targets));
	run.Economy.Prestige = GE::PrestigeRule{"food", "2 * 2 ^ p"};
	run.Result.Elapsed = ZeroTime;
	EXPECT_FALSE(EvaluateFitness(run, targets));
	targets.PrestigeCount.Minimum = 3.5;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets.PrestigeCount.Minimum = 4;
	targets.PrestigeCycle.Curve = "x";
	EXPECT_FALSE(ValidateFitnessTargets(targets));
}

TEST(FitnessTest, HumanTimeRejectsUnmatchedIncompleteAndReplayBenchmarks) {
	auto human = Example();
	human.Human = Ui::HumanRun{.Elapsed = 100 * OneSecond, .Stop = GE::SimulationStop::ObjectiveReached};
	auto changedEconomy = Example(), changedGoal = Example(), incomplete = Example();
	changedEconomy.Economy.Generators[0].Income = GE::Curve{"2 * x"};
	changedGoal.Inputs.Targets["food"] = 200;
	incomplete.Result.Stop = GE::SimulationStop::TimeLimit;
	std::vector benchmarks{changedEconomy, changedGoal, incomplete, human};
	EXPECT_FALSE(CompareHumanTime(human, benchmarks));
	auto optimized = human;
	optimized.HillClimb.emplace();
	benchmarks.push_back(optimized);
	EXPECT_DOUBLE_EQ(CompareHumanTime(human, benchmarks)->PacePercent, 40);
	human.Human->Stop.reset();
	EXPECT_FALSE(CompareHumanTime(human, benchmarks));
	human.Human->Stop = GE::SimulationStop::ObjectiveReached;
	human.Human->Elapsed = ZeroTime;
	EXPECT_FALSE(CompareHumanTime(human, benchmarks));
	human.Human->Elapsed = OneSecond;
	human.Inputs.Goal = GE::SimulationGoal::TimeLimit;
	EXPECT_FALSE(CompareHumanTime(human, benchmarks));
}

TEST(FitnessTest, ProgressionPhasePenalizesFrontLoadingAndSkippedTiersButNotRevisits) {
	auto run = Example();
	auto generator = run.Economy.Generators.front();
	run.Economy.Generators.resize(5, generator);
	run.Inputs.Generators = {{.Count = 1}, {}, {}, {}, {}};
	run.Result.Elapsed = 100 * OneSecond;
	run.Result.Actions = {{1, 20 * OneSecond}, {0, 30 * OneSecond}, {2, 40 * OneSecond},
		{3, 60 * OneSecond}, {4, 80 * OneSecond}};
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = targets.OptimizationGain.Weight = 0;
	targets.ProgressionPhase.Weight = 1;
	auto balanced = EvaluateFitness(run, targets);
	ASSERT_TRUE(balanced);
	EXPECT_EQ(balanced->ProgressionPhaseShares, (std::vector<double>{20, 20, 20, 20, 20}));
	EXPECT_DOUBLE_EQ(balanced->Score, 1);
	run.Result.Actions = {{1, 50 * OneSecond}, {2, 75 * OneSecond}, {3, 88 * OneSecond}, {4, 94 * OneSecond}};
	auto frontLoaded = EvaluateFitness(run, targets);
	ASSERT_TRUE(frontLoaded);
	EXPECT_EQ(frontLoaded->ProgressionPhaseShares, (std::vector<double>{50, 25, 13, 6, 6}));
	EXPECT_NEAR(frontLoaded->Score, 1 - (2.0 / 3 + 2 * (20.0 / 70)) / 5, 1e-12);
	run.Result.Actions = {{3, 50 * OneSecond}, {1, 70 * OneSecond}, {4, 80 * OneSecond}};
	auto skipped = EvaluateFitness(run, targets);
	ASSERT_TRUE(skipped);
	EXPECT_EQ(skipped->ProgressionPhaseShares, (std::vector<double>{50, 0, 0, 30, 20}));
	EXPECT_LT(skipped->Score, frontLoaded->Score);
	run.Inputs.Generators[3].Count = 1;
	auto startingHigher = EvaluateFitness(run, targets);
	ASSERT_TRUE(startingHigher);
	EXPECT_EQ(startingHigher->ProgressionPhaseShares, (std::vector<double>{0, 0, 0, 80, 20}));
	run.Result.Actions.clear();
	EXPECT_EQ(EvaluateFitness(run, targets)->ProgressionPhaseShares, (std::vector<double>{0, 0, 0, 100, 0}));
	run.Result.Elapsed = ZeroTime;
	EXPECT_FALSE(EvaluateFitness(run, targets));
	targets.ProgressionPhase.Minimum = -1;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets.ProgressionPhase.Minimum = 50;
	targets.ProgressionPhase.Curve = "x";
	EXPECT_FALSE(ValidateFitnessTargets(targets));
}

TEST(FitnessTest, MeasuresIntervalsAndMaximalStreaksIncludingFirstAndLast) {
	auto result = EvaluateFitness(Example(), Targets());
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(result->Score, 1);
	EXPECT_EQ(result->Purchases, 4u);
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Value, 5);
	EXPECT_DOUBLE_EQ(*result->Measurements[1].Value, 4.0 / 3);
	EXPECT_DOUBLE_EQ(*result->Measurements[2].Value, 40);
	EXPECT_FALSE(result->Measurements[3].Value);
	EXPECT_DOUBLE_EQ(result->LongestWait, 8);
	EXPECT_EQ(result->LongestStreak, 2u);
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Minimum, 2);
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Maximum, 8);
	EXPECT_DOUBLE_EQ(*result->Measurements[1].Minimum, 1);
	EXPECT_DOUBLE_EQ(*result->Measurements[1].Maximum, 2);
	EXPECT_DOUBLE_EQ(*result->Measurements[2].Minimum, 40);
	EXPECT_DOUBLE_EQ(*result->Measurements[2].Maximum, 40);
	EXPECT_FALSE(result->Measurements[3].Minimum);
	EXPECT_FALSE(result->Measurements[3].Maximum);
	EXPECT_DOUBLE_EQ(result->Measurements[0].Contribution, 0.5);
	EXPECT_DOUBLE_EQ(result->Measurements[1].Contribution, 0.25);
	EXPECT_DOUBLE_EQ(result->Measurements[2].Contribution, 0.25);
	EXPECT_DOUBLE_EQ(result->Measurements[3].Contribution, 0);
}

TEST(FitnessTest, AccelerationRewardsSustainedDecreasesRatherThanIsolatedDipsOrFlatWaits) {
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.AcceleratingStretches.Weight = 1;
	auto measure = [&](std::initializer_list<int> waits) {
		auto run = Example();
		run.Result.Actions.clear();
		auto elapsed = ZeroTime;
		for(auto wait : waits) {
			elapsed += wait * OneSecond;
			run.Result.Actions.push_back({0, elapsed});
		}
		run.Result.Elapsed = elapsed;
		auto result = EvaluateFitness(run, targets);
		EXPECT_TRUE(result);
		return result.value().Measurements[5].Value.value();
	};
	EXPECT_DOUBLE_EQ(measure({8, 6, 4, 2}), 75);
	EXPECT_DOUBLE_EQ(measure({8, 4, 6, 2}), 100.0 / 3);
	EXPECT_DOUBLE_EQ(measure({2, 4, 6, 8}), 0);
	EXPECT_DOUBLE_EQ(measure({4, 4, 4, 4}), 0);
	EXPECT_DOUBLE_EQ(measure({0, 0, 0}), 0);
	EXPECT_DOUBLE_EQ(measure({4}), 0);
	EXPECT_DOUBLE_EQ(measure({}), 0);
}

TEST(FitnessTest, TierChangesResetAccelerationAndMaximumWaitIncludesOpeningAndTail) {
	auto run = Example();
	run.Result.Actions = {{0, 8 * OneSecond}, {0, 14 * OneSecond}, {0, 18 * OneSecond},
		{1, 28 * OneSecond}, {1, 36 * OneSecond}, {1, 42 * OneSecond}};
	run.Result.Elapsed = 42 * OneSecond;
	auto targets = Targets();
	targets.AcceleratingStretches.Weight = 2;
	targets.MaximumWait = {0, 30, 1, 30};
	targets.PurchaseWait.Curve = "10";
	auto result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result);
	EXPECT_NEAR(*result->Measurements[5].Value, 100 * (8.0 / 3) / 5, 1e-12);
	EXPECT_DOUBLE_EQ(*result->Measurements[6].Value, 10);
	EXPECT_DOUBLE_EQ(*result->Measurements[6].Penalty, 0);
	run.Result.Elapsed += 60 * OneSecond;
	targets.FinalWaitUnits = FinalWaitUnit::CompletionPercent;
	result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result);
	EXPECT_DOUBLE_EQ(*result->Measurements[6].Value, 60);
	EXPECT_DOUBLE_EQ(*result->Measurements[6].Penalty, 0.5);
	EXPECT_DOUBLE_EQ(result->LongestWait, 10);
	run.Result.Actions.clear();
	result = EvaluateFitness(run, targets);
	EXPECT_FALSE(result);
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = 0;
	targets.PurchaseWait.Curve.reset();
	result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result);
	EXPECT_DOUBLE_EQ(*result->Measurements[6].Value, 102);
	targets.AcceleratingStretches.Maximum = 101;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets.AcceleratingStretches.Maximum = 100;
	targets.MaximumWait.Curve = "x";
	EXPECT_FALSE(ValidateFitnessTargets(targets));
}

TEST(FitnessTest, SavingBeyondTheFinalWaitTargetCountsTowardsMaximumWait) {
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.FinalWait = {10, 25, 1, 15};
	targets.FinalWaitUnits = FinalWaitUnit::CompletionPercent;
	targets.MaximumWait = {0, 30, 1, 30};
	auto run = Example();
	run.Options.Goal = GE::SimulationGoal::TimeLimit;
	run.Options.Maximize = GE::TimeLimitMeasure::Balance;
	run.Result.Actions = {{0, 10 * OneSecond}, {0, 75 * OneSecond}};
	run.Result.Elapsed = 100 * OneSecond;
	auto result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(*result->Measurements[6].Value, 65);
	run.Result.Actions.clear();
	result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(*result->Measurements[6].Value, 75);
}

TEST(FitnessTest, BuyingNothingGetsTheFullPurchasePacePenalty) {
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.PurchaseRate = {10, 60, 1, 30};
	auto run = Example();
	run.Result.Actions.clear();
	auto result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(*result->Measurements[10].Penalty, 1);
}

TEST(FitnessTest, OpeningCostScoresPowersOfTenAsRescaledToTheTimedTarget) {
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.OpeningCost = {0, 3, 1, 4};
	auto run = Example();
	run.Economy.Generators[0].Costs.at("food").SetExpression("100000 * 2 ^ x");
	run.Economy.Generators[1].Costs.at("food").SetExpression("1000000 * 2 ^ x");
	auto fixed = EvaluateFitness(run, targets);
	ASSERT_TRUE(fixed) << fixed.error();
	EXPECT_NEAR(*fixed->Measurements[16].Value, 5, 1e-9);
	EXPECT_NEAR(*fixed->Measurements[16].Penalty, 2.0 / 6, 1e-9);
	run.Inputs.Goal = run.Options.Goal = GE::SimulationGoal::TimeLimit;
	run.Options.Maximize = GE::TimeLimitMeasure::Balance;
	run.Result.Samples = {{.Elapsed = run.Result.Elapsed, .Resources = {{"food", {.Balance = 100000}}}}};
	auto timed = EvaluateFitness(run, targets);
	ASSERT_TRUE(timed) << timed.error();
	EXPECT_NEAR(*timed->Measurements[16].Value, 2, 1e-9);
	EXPECT_NEAR(*timed->Measurements[16].Penalty, 0, 1e-9);
	run.Result.Samples.back().Resources.at("food").Balance = 0;
	EXPECT_FALSE(EvaluateFitness(run, targets));
	targets.OpeningCost.Curve = "x";
	EXPECT_FALSE(EvaluateFitness(run, targets));
}

TEST(FitnessTest, FinalWaitIsSeparateFromPurchaseWaitsAndSupportsBothUnits) {
	auto targets = Targets();
	targets.FinalWait = {30, 30, 2, 30};
	auto run = Example();
	run.Result.Elapsed = 50 * OneSecond;
	auto seconds = EvaluateFitness(run, targets);
	ASSERT_TRUE(seconds) << seconds.error();
	EXPECT_DOUBLE_EQ(*seconds->Measurements[0].Value, 5);
	EXPECT_DOUBLE_EQ(*seconds->Measurements[4].Value, 30);
	EXPECT_DOUBLE_EQ(*seconds->Measurements[4].Penalty, 0);
	EXPECT_DOUBLE_EQ(seconds->Measurements[4].WeightFraction, 1.0 / 3);
	targets.FinalWaitUnits = FinalWaitUnit::CompletionPercent;
	targets.FinalWait = {60, 60, 2, 10};
	auto percent = EvaluateFitness(run, targets);
	ASSERT_TRUE(percent) << percent.error();
	EXPECT_DOUBLE_EQ(*percent->Measurements[4].Value, 60);
	EXPECT_DOUBLE_EQ(*percent->Measurements[4].Penalty, 0);
	targets.FinalWait = {50, 50, 2, 10};
	percent = EvaluateFitness(run, targets);
	ASSERT_TRUE(percent);
	EXPECT_DOUBLE_EQ(*percent->Measurements[4].Penalty, 0.5);
}

TEST(FitnessTest, FinalWaitHandlesNoPurchasesImmediateFinishAndInvalidTargets) {
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	targets.FinalWait = {40, 40, 2, 30};
	auto run = Example();
	run.Result.Actions.clear();
	auto result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(result->Score, 1);
	EXPECT_DOUBLE_EQ(*result->Measurements[4].Value, 40);
	targets.FinalWaitUnits = FinalWaitUnit::CompletionPercent;
	targets.FinalWait = {100, 100, 2, 5};
	result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result);
	EXPECT_DOUBLE_EQ(*result->Measurements[4].Value, 100);
	run.Result.Elapsed = ZeroTime;
	result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result);
	EXPECT_DOUBLE_EQ(*result->Measurements[4].Value, 0);
	targets.FinalWait.Maximum = 101;
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets.FinalWait = {-1, 30, 2, 30};
	EXPECT_FALSE(ValidateFitnessTargets(targets));
	targets.FinalWait = {30, 30, 2, 30};
	targets.FinalWaitUnits = static_cast<FinalWaitUnit>(99);
	EXPECT_FALSE(ValidateFitnessTargets(targets));
}

TEST(FitnessTest, PenalizesEachWaitInsteadOfHidingOutliersInTheMean) {
	auto targets = Targets();
	targets.PurchaseWait = {5, 5, 1, 3};
	targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	auto result = EvaluateFitness(Example(), targets);
	ASSERT_TRUE(result) << result.error();
	// Waits 2,4,6,8 have mean 5 but penalties 0.5,0.25,0.25,0.5.
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Value, 5);
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Penalty, 0.375);
	EXPECT_DOUBLE_EQ(result->Score, 0.625);
}

TEST(FitnessTest, CombinesWeightsAndUsesPenaltyDistanceInMeasurementUnits) {
	auto targets = Targets();
	targets.CompletionTime = {0, 0, 2, 40};
	targets.PurchaseWait.Weight = 1;
	targets.StreakLength.Weight = 1;
	auto result = EvaluateFitness(Example(), targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(*result->Measurements[2].Penalty, 0.5);
	EXPECT_DOUBLE_EQ(result->Score, 0.75);
	double contributions = 0, fractions = 0;
	for(auto& metric : result->Measurements) {
		contributions += metric.Contribution;
		fractions += metric.WeightFraction;
		EXPECT_GE(metric.Contribution, 0);
		EXPECT_LE(metric.Contribution, metric.WeightFraction);
	}
	EXPECT_DOUBLE_EQ(contributions, result->Score);
	EXPECT_DOUBLE_EQ(fractions, 1);
	EXPECT_DOUBLE_EQ(result->Measurements[0].Contribution, 0.25);
	EXPECT_DOUBLE_EQ(result->Measurements[1].Contribution, 0.25);
	EXPECT_DOUBLE_EQ(result->Measurements[2].Contribution, 0.25);
	for(auto* target : {&targets.PurchaseWait, &targets.StreakLength, &targets.CompletionTime}) target->Weight *= 10;
	auto scaled = EvaluateFitness(Example(), targets);
	ASSERT_TRUE(scaled);
	EXPECT_DOUBLE_EQ(scaled->Score, result->Score);
}

TEST(FitnessTest, MeasuresSignedOptimizationGainOnlyForComparableCompletedObjectives) {
	auto run = Example();
	auto baseline = run;
	baseline.Result.Elapsed = OneSecond * 80;
	EXPECT_FALSE(EvaluateFitness(run, Targets(), &baseline));
	run.HillClimb = Ui::HillClimbStats{};
	run.HillClimb->SourceActions = baseline.Result.Actions;
	run.HillClimb->SourceElapsed = baseline.Result.Elapsed;
	EXPECT_TRUE(IsOptimizationOf(run, baseline));
	auto result = EvaluateFitness(run, Targets(), &baseline);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(*result->Measurements[3].Value, 100);
	EXPECT_DOUBLE_EQ(*result->Measurements[3].Minimum, 100);
	EXPECT_DOUBLE_EQ(*result->Measurements[3].Maximum, 100);
	EXPECT_DOUBLE_EQ(result->Measurements[3].WeightFraction, 0);
	EXPECT_DOUBLE_EQ(result->Measurements[3].Contribution, 0);
	auto targets = Targets();
	targets.OptimizationGain.Weight = 4;
	auto weighted = EvaluateFitness(run, targets, &baseline);
	ASSERT_TRUE(weighted) << weighted.error();
	EXPECT_DOUBLE_EQ(weighted->Measurements[3].Contribution, 0.5);
	EXPECT_DOUBLE_EQ(weighted->Score, 1);
	result = EvaluateFitness(baseline, Targets(), &run);
	ASSERT_TRUE(result);
	EXPECT_DOUBLE_EQ(*result->Measurements[3].Value, 100);
	baseline.Inputs.Targets["food"] = 101;
	EXPECT_FALSE(EvaluateFitness(run, Targets(), &baseline));
	baseline = run;
	baseline.Economy.Generators[0].Income = GE::Curve{"2 * x"};
	EXPECT_FALSE(EvaluateFitness(run, Targets(), &baseline));
	baseline = run;
	baseline.Result.Stop = GE::SimulationStop::ActionLimit;
	EXPECT_FALSE(EvaluateFitness(run, Targets(), &baseline));
	baseline = run;
	run.Result.Elapsed = ZeroTime;
	EXPECT_FALSE(EvaluateFitness(run, Targets(), &baseline));
}

TEST(FitnessTest, OptimizationLinksRejectDifferentSeedsAndTracesAndSupportLegacyHumanRuns) {
	auto source = Example();
	auto optimized = source;
	optimized.HillClimb = Ui::HillClimbStats{};
	EXPECT_FALSE(IsOptimizationOf(optimized, source));
	optimized.HillClimb->SourceActions = source.Result.Actions;
	optimized.HillClimb->SourceElapsed = source.Result.Elapsed;
	EXPECT_TRUE(IsOptimizationOf(optimized, source));
	++optimized.Inputs.Seed;
	EXPECT_FALSE(IsOptimizationOf(optimized, source));
	optimized.Inputs.Seed = source.Inputs.Seed;
	optimized.HillClimb->SourceActions->front().Elapsed += OneSecond;
	EXPECT_FALSE(IsOptimizationOf(optimized, source));
	source.Human = Ui::HumanRun{.Purchases = {0, 0, 1, 0}, .Elapsed = OneSecond * 50};
	optimized = source;
	optimized.HillClimb = Ui::HillClimbStats{};
	EXPECT_TRUE(IsOptimizationOf(optimized, source));
	optimized.Human->Purchases.push_back(1);
	EXPECT_FALSE(IsOptimizationOf(optimized, source));
}

TEST(FitnessTest, RejectsIncompleteRunsAndUnavailableWeightedMeasurements) {
	auto run = Example();
	for(auto stop : {GE::SimulationStop::TimeLimit, GE::SimulationStop::ActionLimit, GE::SimulationStop::EventLimit, GE::SimulationStop::Cancelled}) {
		run.Result.Stop = stop;
		EXPECT_FALSE(EvaluateFitness(run, Targets()));
	}
	run = Example();
	run.Result.Actions.clear();
	EXPECT_FALSE(EvaluateFitness(run, Targets()));
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = 0;
	auto result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_FALSE(result->Measurements[0].Value);
	EXPECT_FALSE(result->Measurements[0].Minimum);
	EXPECT_FALSE(result->Measurements[0].Maximum);
	EXPECT_DOUBLE_EQ(result->Measurements[0].Contribution, 0);
	EXPECT_DOUBLE_EQ(result->Measurements[0].WeightFraction, 0);
	EXPECT_DOUBLE_EQ(result->Measurements[2].Contribution, 1);
	EXPECT_DOUBLE_EQ(result->Score, 1);
	targets.OptimizationGain.Weight = 1;
	EXPECT_FALSE(EvaluateFitness(run, targets));
}

TEST(FitnessTest, HandlesZeroWaitsSingleStreakAndMalformedTraces) {
	auto run = Example();
	run.Result.Actions = {{0, ZeroTime}, {0, ZeroTime}, {0, OneSecond}};
	auto result = EvaluateFitness(run, Targets());
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Value, 1.0 / 3);
	EXPECT_DOUBLE_EQ(*result->Measurements[1].Value, 3);
	EXPECT_EQ(result->LongestStreak, 3u);
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Minimum, 0);
	EXPECT_DOUBLE_EQ(*result->Measurements[0].Maximum, 1);
	EXPECT_DOUBLE_EQ(*result->Measurements[1].Minimum, 3);
	EXPECT_DOUBLE_EQ(*result->Measurements[1].Maximum, 3);
	run.Result.Actions[0].GeneratorIndex = 5;
	EXPECT_FALSE(EvaluateFitness(run, Targets()));
	run = Example();
	run.Result.Actions[1].Elapsed = OneSecond;
	EXPECT_FALSE(EvaluateFitness(run, Targets()));
	run = Example();
	run.Result.Actions.back().Elapsed = OneSecond * 41;
	EXPECT_FALSE(EvaluateFitness(run, Targets()));
}

TEST(FitnessTest, RejectsInvalidProfilesAndKeepsLargeWeightsBounded) {
	for(auto value : {-1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
		auto targets = Targets();
		targets.PurchaseWait.Weight = value;
		EXPECT_FALSE(EvaluateFitness(Example(), targets));
		targets = Targets(); targets.PurchaseWait.PenaltyDistance = value;
		EXPECT_FALSE(EvaluateFitness(Example(), targets));
	}
	auto targets = Targets();
	targets.PurchaseWait.Minimum = 9;
	EXPECT_FALSE(EvaluateFitness(Example(), targets));
	targets = Targets(); targets.PurchaseWait.PenaltyDistance = 0;
	EXPECT_FALSE(EvaluateFitness(Example(), targets));
	targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	EXPECT_FALSE(EvaluateFitness(Example(), targets));
	targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = std::numeric_limits<double>::max();
	auto result = EvaluateFitness(Example(), targets);
	ASSERT_TRUE(result);
	EXPECT_TRUE(std::isfinite(result->Score));
	EXPECT_GE(result->Score, 0);
	EXPECT_LE(result->Score, 1);
}

TEST(FitnessTest, ScoresRealSimulationRunsIncludingFixedDurationCompletion) {
	auto economy = Example().Economy;
	Ui::SimulationInputs inputs{.TimeLimitSeconds = 10, .Balances = {{"food", 10}}, .Generators = {{.Count = 1}, {}}, .Targets = {{"food", 100}}};
	auto run = Ui::RunSimulation(economy, inputs);
	ASSERT_TRUE(run) << run.error();
	EXPECT_EQ(run->Result.Stop, GE::SimulationStop::ObjectiveReached);
	auto targets = Targets();
	auto result = EvaluateFitness(*run, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(*result->Measurements[2].Value, 10);
	EXPECT_FALSE(EvaluateFitness(*run, targets, &*run));
}

TEST(FitnessTest, CurveTargetsMatchOrderedOneBasedWaitsAndPenalizeReordering) {
	auto targets = Targets();
	targets.PurchaseWait.Curve = "2 * x";
	targets.PurchaseWait.PenaltyDistance = 100;
	targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	auto run = Example();
	auto exact = EvaluateFitness(run, targets);
	ASSERT_TRUE(exact) << exact.error();
	EXPECT_DOUBLE_EQ(exact->Score, 1);
	EXPECT_DOUBLE_EQ(*exact->Measurements[0].Value, 5);
	run.Result.Actions = {{0, OneSecond * 8}, {0, OneSecond * 14}, {1, OneSecond * 18}, {0, OneSecond * 20}};
	auto reordered = EvaluateFitness(run, targets);
	ASSERT_TRUE(reordered) << reordered.error();
	auto relativeError = std::sqrt((9 + 0.25 + 1.0 / 9 + 0.5625) / 4);
	EXPECT_NEAR(*reordered->Measurements[0].Penalty, relativeError / (1 + relativeError), 1e-12);
	EXPECT_LT(reordered->Score, exact->Score);
	EXPECT_DOUBLE_EQ(*reordered->Measurements[0].Value, 5);
}

TEST(FitnessTest, CurveDistanceIsRelativeAndIncludesZeroWaits) {
	auto targets = Targets();
	targets.PurchaseWait.Curve = "2";
	targets.PurchaseWait.PenaltyDistance = 100;
	targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	auto run = Example();
	run.Result.Actions = {{0, OneSecond * 4}};
	auto small = EvaluateFitness(run, targets);
	ASSERT_TRUE(small) << small.error();
	EXPECT_DOUBLE_EQ(small->Score, 0.5);
	targets.PurchaseWait.Curve = "20";
	run.Result.Actions = {{0, OneSecond * 22}};
	auto large = EvaluateFitness(run, targets);
	ASSERT_TRUE(large) << large.error();
	EXPECT_NEAR(large->Score, 1 / 1.1, 1e-12);
	run.Result.Actions = {{0, ZeroTime}};
	auto zero = EvaluateFitness(run, targets);
	ASSERT_TRUE(zero) << zero.error();
	EXPECT_DOUBLE_EQ(zero->Score, 0.5);
}

TEST(FitnessTest, CurveErrorDoesNotDiluteALongOpeningWaitWithManyExactPurchases) {
	auto run = Example();
	run.Result.Actions.clear();
	run.Result.Elapsed = OneSecond * 500;
	for(int i = 0; i < 100; ++i) run.Result.Actions.push_back({0, OneSecond * (185 + 2 * i)});
	auto targets = Targets();
	targets.PurchaseWait.Curve = "2";
	targets.PurchaseWait.PenaltyDistance = 100;
	targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	auto result = EvaluateFitness(run, targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_NEAR(*result->Measurements[0].Penalty, 915.0 / 1015, 1e-12);
	EXPECT_LT(result->Score, 0.1);
}

TEST(FitnessTest, StreakCurvesUseTheFirstPurchaseOfEachMaximalStreakIncludingTheLast) {
	auto targets = Targets();
	targets.StreakLength.Curve = "1 + (x - 3) * (x - 4) / 6";
	targets.PurchaseWait.Weight = targets.CompletionTime.Weight = 0;
	auto result = EvaluateFitness(Example(), targets);
	ASSERT_TRUE(result) << result.error();
	EXPECT_DOUBLE_EQ(result->Score, 1);
	EXPECT_DOUBLE_EQ(*result->Measurements[1].Value, 4.0 / 3);
}

TEST(FitnessTest, RejectsInvalidAndLaterUndefinedCurveTargetsAndScalarCurves) {
	for(auto expression : {"", "x +", "other + x", "0", "0 - x", "1 / (x - 1)"}) {
		auto targets = Targets();
		targets.PurchaseWait.Curve = expression;
		EXPECT_FALSE(ValidateFitnessTargets(targets)) << expression;
	}
	auto targets = Targets();
	targets.PurchaseWait.Curve = "3 - x";
	ASSERT_TRUE(ValidateFitnessTargets(targets));
	auto later = EvaluateFitness(Example(), targets);
	ASSERT_FALSE(later);
	EXPECT_NE(later.error().find("purchase 3"), std::string::npos);
	for(auto* target : {&targets.CompletionTime, &targets.OptimizationGain, &targets.FinalWait}) {
		target->Curve = "2";
		EXPECT_FALSE(ValidateFitnessTargets(targets));
		target->Curve.reset();
	}
	targets = Targets();
	targets.PurchaseWait.Curve = "2 * x";
	auto empty = Example();
	empty.Result.Actions.clear();
	EXPECT_FALSE(EvaluateFitness(empty, targets));
}
