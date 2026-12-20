#include <GE/Simulation/DeterministicSimulation.h>
#include <gtest/gtest.h>

namespace {
	using namespace GE;

	Economy Farm() {
		return Economy{.Name = "Example", .Generators = {{
			.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"},
			.Costs = {{"food", Curve{"2 + x"}}}, .TimePerIncome = OneSecond
		}}};
	}

	TEST(DeterministicSimulationTest, StartsFromSnapshotAndStopsBeforeSpendingTarget) {
		auto economy = Farm();
		SimulationStart start{.GeneratorCount = 1, .PayoutElapsed = BaseTime{500}};
		start.Resources.AddBalance("food", 2);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 3, .TimeLimit = OneSecond * 5};
		auto result = RunDeterministicSimulation(economy, start, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, BaseTime{500});
		EXPECT_TRUE(result->Actions.empty());
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 3);
		EXPECT_EQ(start.Resources.GetBalance("food"), 2);
		EXPECT_EQ(start.PayoutElapsed, BaseTime{500});
	}

	TEST(DeterministicSimulationTest, RecordsPurchasesAndWaitsForDiscretePayouts) {
		auto economy = Farm();
		SimulationStart start{.GeneratorCount = 1};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 4, .TimeLimit = OneSecond * 8};
		auto result = RunDeterministicSimulation(economy, start, options);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 0);
		EXPECT_EQ(result->Actions[0].Elapsed, OneSecond * 3);
		EXPECT_EQ(result->Elapsed, OneSecond * 5);
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 4);
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		ASSERT_FALSE(result->Samples.empty());
		EXPECT_EQ(result->Samples.back().Elapsed, result->Elapsed);
		EXPECT_EQ(result->Samples.back().ResourceBalance, 4);
		EXPECT_EQ(result->Samples.back().ResourceIncome, 2);
	}

	TEST(DeterministicSimulationTest, IncomeGoalUsesOnlyTheSelectedResource) {
		auto economy = Farm();
		SimulationStart start{.GeneratorCount = 2};
		SimulationOptions options{.Goal = SimulationGoal::ResourceIncome, .Resource = "gold", .Target = 1, .TimeLimit = OneSecond * 2};
		auto result = RunDeterministicSimulation(economy, start, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::TimeLimit);
		EXPECT_EQ(result->Elapsed, OneSecond * 2);
		EXPECT_DOUBLE_EQ(result->Samples.back().ResourceIncome, 0);
		options.Resource = "food";
		result = RunDeterministicSimulation(economy, start, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, ZeroTime);
	}

	TEST(DeterministicSimulationTest, ProcessesPayoutAtTimeLimitBeforeCheckingTarget) {
		auto economy = Farm();
		SimulationStart start{.GeneratorCount = 1};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 1, .TimeLimit = OneSecond};
		auto result = RunDeterministicSimulation(economy, start, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, OneSecond);
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 1);
	}

	TEST(DeterministicSimulationTest, LimitsFreePurchasesAndReportsUnreachableGoal) {
		auto economy = Farm();
		economy.Generators[0].Costs.clear();
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 10, .TimeLimit = OneSecond * 10, .MaxActions = 3};
		auto result = RunDeterministicSimulation(economy, {}, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ActionLimit);
		EXPECT_EQ(result->Actions.size(), 3);
		EXPECT_EQ(result->Elapsed, ZeroTime);
		economy = Farm();
		result = RunDeterministicSimulation(economy, {}, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::TimeLimit);
		EXPECT_EQ(result->Elapsed, options.TimeLimit);
	}

	TEST(DeterministicSimulationTest, SupportsFreeFirstPurchaseAndResumingPayoutProgress) {
		auto economy = Farm();
		economy.Generators[0].Costs["food"] = Curve{"x * 10"};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = BaseTime{1500}};
		auto first = RunDeterministicSimulation(economy, {}, options);
		ASSERT_TRUE(first) << first.error();
		ASSERT_EQ(first->Actions.size(), 1);
		EXPECT_EQ(first->Actions[0].Elapsed, ZeroTime);
		EXPECT_EQ(first->FinalState.PayoutElapsed, BaseTime{500});
		options.Goal = SimulationGoal::ResourceBalance;
		options.Target = 2;
		auto resumed = RunDeterministicSimulation(economy, first->FinalState, options);
		ASSERT_TRUE(resumed) << resumed.error();
		EXPECT_EQ(resumed->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(resumed->Elapsed, BaseTime{500});
		EXPECT_EQ(resumed->FinalState.Resources.GetBalance("food"), 2);
	}

	TEST(DeterministicSimulationTest, EventLimitBoundsNonPurchasingRuns) {
		auto economy = Farm();
		SimulationStart start{.GeneratorCount = 1};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "gold", .Target = 1, .TimeLimit = OneSecond * 10, .MaxEvents = 2};
		auto result = RunDeterministicSimulation(economy, start, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::EventLimit);
		EXPECT_EQ(result->Elapsed, OneSecond * 2);
		EXPECT_TRUE(result->Actions.empty());
	}

	TEST(DeterministicSimulationTest, RejectsInvalidInputAndUnsupportedEconomies) {
		auto economy = Farm();
		SimulationOptions options{.TimeLimit = OneSecond};
		auto result = RunDeterministicSimulation(economy, {}, options);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		economy.Generators.push_back(economy.Generators[0]);
		EXPECT_FALSE(RunDeterministicSimulation(economy, {}, options));
		economy = Farm();
		economy.Generators[0].Costs["food"] = Curve{"-1"};
		EXPECT_FALSE(RunDeterministicSimulation(economy, {}, options));
		EXPECT_FALSE(RunDeterministicSimulation(Farm(), SimulationStart{.PayoutElapsed = OneSecond}, options));
		options.TimeLimit = ZeroTime;
		EXPECT_FALSE(RunDeterministicSimulation(Farm(), {}, options));
	}
}
