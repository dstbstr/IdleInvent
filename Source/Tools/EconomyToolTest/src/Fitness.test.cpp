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
