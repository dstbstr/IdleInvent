#include <GE/Simulation/EventSimulation.h>
#include <GE/Simulation/IStrategy.h>
#include <gtest/gtest.h>
#include <thread>

namespace {
	using namespace GE;

	Economy Example() {
		return {.Name = "Example", .Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"100"}}}, .TimePerIncome = OneSecond},
			{.Name = "Forest", .OutputResource = "wood", .Income = Curve{"x"}, .Costs = {{"food", Curve{"2"}}, {"wood", Curve{"1"}}}, .TimePerIncome = OneSecond * 2},
			{.Name = "Blocked", .OutputResource = "gold", .Costs = {{"crystal", Curve{"1"}}}}
		}};
	}

	TEST(EventSimulationTest, GreedyWaitsForMultipleResourcesAndSkipsUnreachable) {
		auto economy = Example();
		SimulationState state{.Generators = {{1, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = OneSecond * 3};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 5);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1);
		EXPECT_EQ(result->Actions[0].Elapsed, OneSecond * 2);
		EXPECT_EQ(result->FinalState.Generators[1].Count, 2);
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 1);
		EXPECT_EQ(result->FinalState.Generators[2].Count, 0);
		EXPECT_EQ(state.Generators[1].Count, 1);
	}

	TEST(EventSimulationTest, PurchasesRefreshCrossGeneratorIncomeIntervalsAndCosts) {
		struct Purchases : SimulationStrategy {
			size_t Position{};
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override {
				if(Position == 3) return std::optional<size_t>{};
				return std::optional<size_t>{Position++ == 0 ? 0u : 1u};
			}
		} strategy;
		Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x * (Forest_Count + 1)"},
				.Costs = {{"food", Curve{"1 + Forest_Count"}}}, .TimePerIncome = OneSecond},
			{.Name = "Forest", .OutputResource = "wood", .Income = Curve{"x"},
				.Costs = {{"food", Curve{"Farm_Count + x"}}}, .TimePerIncome = OneSecond * 4,
				.PayoutIntervalMultiplier = Curve{"1 / Farm_Count"}}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}, {1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 6, .Targets = {{"food", 0}, {"wood", 0}}};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 3);
		for(size_t i = 0; i < result->Actions.size(); ++i) {
			EXPECT_EQ(result->Actions[i].GeneratorIndex, i == 0 ? 0 : 1);
			EXPECT_EQ(result->Actions[i].Elapsed, OneSecond * (i + 1));
		}
		EXPECT_EQ(result->FinalState.Generators[0].Count, 2);
		EXPECT_EQ(result->FinalState.Generators[1].Count, 3);
		EXPECT_DOUBLE_EQ(result->FinalState.Resources.GetBalance("food"), 27);
		EXPECT_DOUBLE_EQ(result->FinalState.Resources.GetBalance("wood"), 7);
		EXPECT_DOUBLE_EQ(result->Samples.back().Resources.at("food").Income, 8);
		EXPECT_DOUBLE_EQ(result->Samples.back().Resources.at("wood").Income, 1.5);
		EXPECT_EQ(result->Events, 9);
	}

	TEST(EventSimulationTest, SimultaneousPayoutsCountBeforeObjectiveAndPurchase) {
		auto economy = Example();
		economy.Generators[0].TimePerIncome = OneSecond * 2;
		SimulationState state{.Generators = {{1, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "wood", .Target = 1, .TimeLimit = OneSecond * 2};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_TRUE(result->Actions.empty());
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 1);
		EXPECT_EQ(result->FinalState.Resources.GetBalance("wood"), 1);
	}

	TEST(EventSimulationTest, SeededRandomIsRepeatableAndNeverSelectsUnreachable) {
		auto economy = Example();
		economy.Generators[0].Costs["food"] = Curve{"2"};
		SimulationState state{.Generators = {{1, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = OneSecond * 20};
		for(auto kind : {StrategyKind::Random, StrategyKind::Greedy}) {
			auto first = RunEventSimulation(economy, state, options, kind, 42);
			auto second = RunEventSimulation(economy, state, options, kind, 42);
			ASSERT_TRUE(first) << first.error();
			ASSERT_TRUE(second) << second.error();
			ASSERT_FALSE(first->Actions.empty());
			ASSERT_EQ(first->Actions.size(), second->Actions.size());
			for(size_t i = 0; i < first->Actions.size(); ++i) {
				EXPECT_EQ(first->Actions[i].GeneratorIndex, second->Actions[i].GeneratorIndex);
				EXPECT_EQ(first->Actions[i].Elapsed, second->Actions[i].Elapsed);
				EXPECT_NE(first->Actions[i].GeneratorIndex, 2);
			}
		}
	}

	TEST(EventSimulationTest, RandomSeedChangesTheSelectedPurchase) {
		auto economy = Example();
		economy.Generators[0].Costs["food"] = Curve{"3"};
		economy.Generators[1].Costs = {{"food", Curve{"1"}}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = BaseTime{3500}};
		bool farm = false, forest = false;
		for(std::uint64_t seed = 0; seed < 16; ++seed) {
			auto result = RunEventSimulation(economy, state, options, StrategyKind::Random, seed);
			ASSERT_TRUE(result) << result.error();
			ASSERT_FALSE(result->Actions.empty());
			auto action = result->Actions[0];
			if(action.GeneratorIndex == 0) { farm = true; EXPECT_EQ(action.Elapsed, OneSecond * 3); }
			if(action.GeneratorIndex == 1) { forest = true; EXPECT_EQ(action.Elapsed, OneSecond); }
		}
		EXPECT_TRUE(farm);
		EXPECT_TRUE(forest);
	}

	TEST(EventSimulationTest, GreedyChoosesShortestWaitAndHonorsProgress) {
		auto economy = Example();
		economy.Generators[0].Costs["food"] = Curve{"3"};
		economy.Generators[1].Costs = {{"wood", Curve{"1"}}};
		SimulationState state{.Generators = {{1, BaseTime{500}}, {1, BaseTime{1500}}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = OneSecond * 2};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1);
		EXPECT_EQ(result->Actions[0].Elapsed, BaseTime{500});
	}

	TEST(EventSimulationTest, OpportunistPrefersHigherGainAndStopsWhenPaybackIsTooLate) {
		Economy economy{.Generators = {
			{.Name = "Small", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"5"}}}},
			{.Name = "Large", .OutputResource = "food", .Income = Curve{"20 * x"}, .Costs = {{"food", Curve{"9"}}}}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 100, .TimeLimit = OneSecond * 200, .MaxActions = 1};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 42);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1u);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1u);
		EXPECT_EQ(result->Actions[0].Elapsed, OneSecond * 9);
		options.Target = 8;
		result = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 42);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_TRUE(result->Actions.empty());
		EXPECT_EQ(result->Elapsed, OneSecond * 8);
	}

	TEST(EventSimulationTest, OpportunistAccountsForCrossGeneratorIncomeAndThresholds) {
		Economy economy{.Generators = {
			{.Name = "Small", .OutputResource = "food", .Income = Curve{"x * (1 + 3 * Large_Count)"}, .Costs = {{"food", Curve{"4"}}}},
			{.Name = "Large", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"5"}}}}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 100, .TimeLimit = OneSecond * 200, .MaxActions = 1};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1u);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1u);
		economy.Generators[0].Income = Curve{"x"};
		economy.Generators[1].Thresholds = {{1, 50, 1}};
		result = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1u);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1u);
		economy.Generators[1].Thresholds.clear();
		economy.Generators[0].PayoutIntervalMultiplier = Curve{"1 / (1 + 3 * Large_Count)"};
		result = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1u);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1u);
	}

	TEST(EventSimulationTest, OpportunistBootstrapsAndRejectsUnsupportedEconomies) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}}}};
		SimulationState state{.Generators = {{0, ZeroTime}}};
		state.Resources.AddBalance("food", 1);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 5, .TimeLimit = OneSecond * 10, .MaxActions = 1};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1u);
		EXPECT_EQ(result->Actions[0].Elapsed, ZeroTime);
		options.Goal = SimulationGoal::TimeLimit;
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0));
		options.Goal = SimulationGoal::ResourceBalance;
		options.Targets = {{"food", 5}, {"wood", 5}};
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0));
		options.Targets.clear();
		economy.Generators[0].Costs["wood"] = Curve{"1"};
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0));
		economy.Generators[0].Costs.erase("wood");
		economy.Generators[0].OutputResource = "wood";
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0));
	}

	TEST(EventSimulationTest, HybridCrossesAnInvestmentValleyAndReproducesItsPlan) {
		Economy economy{.Generators = {
			{.Name = "Starter", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"10000"}}}},
			{.Name = "School", .OutputResource = "food", .Income = Curve{"0.1 * x"}, .Costs = {{"food", Curve{"10"}}}}
		}};
		economy.Generators[1].Income.Thresholds = {{2, 100}};
		SimulationState state{.Generators = {{1, BaseTime{500}}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance,
			.TimeLimit = OneSecond * 200, .MaxActions = 100, .MaxEvents = 10000, .Targets = {{"food", 100}}};
		auto opportunist = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 42);
		ASSERT_TRUE(opportunist) << opportunist.error();
		EXPECT_TRUE(opportunist->Actions.empty());
		auto shallow = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 42, 1);
		ASSERT_TRUE(shallow) << shallow.error();
		EXPECT_TRUE(shallow->Actions.empty());
		for(size_t depth : {1u, 2u, 3u}) {
			auto hybrid = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, depth);
			auto repeated = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, depth);
			ASSERT_TRUE(hybrid) << hybrid.error();
			ASSERT_TRUE(repeated) << repeated.error();
			EXPECT_EQ(hybrid->Stop, SimulationStop::ObjectiveReached);
			EXPECT_LT(hybrid->Elapsed, opportunist->Elapsed);
			ASSERT_GE(hybrid->Actions.size(), 2u);
			EXPECT_EQ(hybrid->Actions[0].GeneratorIndex, 1u);
			EXPECT_EQ(hybrid->Actions[0].Elapsed, BaseTime{9500});
			EXPECT_EQ(hybrid->Elapsed, repeated->Elapsed);
			ASSERT_EQ(hybrid->Actions.size(), repeated->Actions.size());
			for(size_t i = 0; i < hybrid->Actions.size(); ++i) {
				EXPECT_EQ(hybrid->Actions[i].GeneratorIndex, repeated->Actions[i].GeneratorIndex);
				EXPECT_EQ(hybrid->Actions[i].Elapsed, repeated->Actions[i].Elapsed);
			}
		}
	}

	TEST(EventSimulationTest, HybridCanStopAndRespectsBudgetsValidationAndCancellation) {
		Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"5"}}}}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 6,
			.TimeLimit = OneSecond * 100, .MaxActions = 10, .MaxEvents = 1000};
		auto stopped = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 3);
		ASSERT_TRUE(stopped) << stopped.error();
		EXPECT_TRUE(stopped->Actions.empty());
		EXPECT_EQ(stopped->Elapsed, OneSecond * 6);
		options.Target = 100;
		options.MaxActions = 1;
		auto limited = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 3);
		ASSERT_TRUE(limited) << limited.error();
		EXPECT_LE(limited->Actions.size(), 1u);
		options.MaxActions = 10;
		options.MaxEvents = 3;
		limited = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 3);
		ASSERT_TRUE(limited) << limited.error();
		EXPECT_EQ(limited->Stop, SimulationStop::EventLimit);
		EXPECT_LE(limited->Events, 3u);
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 0));
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 4));
		options.Goal = SimulationGoal::TimeLimit;
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 1));
		options.Goal = SimulationGoal::ResourceBalance;
		economy.Generators[0].Costs["wood"] = Curve{"1"};
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 1));
		economy.Generators[0].Costs.erase("wood");
		options.MaxEvents = 1000000;
		options.Target = 1e12;
		options.TimeLimit = OneSecond * 86400;
		std::stop_source cancellation;
		std::jthread cancel([&] { std::this_thread::sleep_for(std::chrono::milliseconds{10}); cancellation.request_stop(); });
		auto cancelled = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 3, cancellation.get_token());
		ASSERT_TRUE(cancelled) << cancelled.error();
		EXPECT_EQ(cancelled->Stop, SimulationStop::Cancelled);
		EXPECT_TRUE(cancelled->Actions.empty());
	}

	TEST(EventSimulationTest, MilestoneHybridCommitsThroughLocalValleyWithSequentialCostsAndIncome) {
		Economy economy{.Generators = {
			{.Name = "Starter", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"10000"}}}},
			{.Name = "School", .OutputResource = "food", .Income = Curve{"0.01 * x"}, .Costs = {{"food", Curve{"10"}}}}
		}};
		economy.Generators[1].Thresholds = {{5, 10000, 1}};
		economy.Generators[1].Costs.at("food").Thresholds = {{2, 2}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 1000,
			.MaxActions = 100, .MaxEvents = 10000, .Targets = {{"food", 200}}};
		auto old = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 1);
		auto result = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1);
		auto repeated = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1);
		ASSERT_TRUE(old);
		ASSERT_TRUE(result) << result.error();
		ASSERT_TRUE(repeated);
		EXPECT_TRUE(old->Actions.empty());
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_LT(result->Elapsed, old->Elapsed);
		ASSERT_GE(result->Actions.size(), 5u);
		for(size_t i = 0; i < 5; ++i) EXPECT_EQ(result->Actions[i].GeneratorIndex, 1u);
		EXPECT_EQ(result->Actions[0].Elapsed, 10 * OneSecond);
		EXPECT_GT(result->Actions[2].Elapsed - result->Actions[1].Elapsed, 10 * OneSecond);
		EXPECT_EQ(result->Elapsed, repeated->Elapsed);
		ASSERT_EQ(result->Actions.size(), repeated->Actions.size());
		for(size_t i = 0; i < result->Actions.size(); ++i) {
			EXPECT_EQ(result->Actions[i].GeneratorIndex, repeated->Actions[i].GeneratorIndex);
			EXPECT_EQ(result->Actions[i].Elapsed, repeated->Actions[i].Elapsed);
		}
		economy.Generators[1].Thresholds.clear();
		economy.Generators[1].Income.Thresholds = {{5, 10000}};
		auto curveThreshold = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1);
		ASSERT_TRUE(curveThreshold);
		EXPECT_EQ(curveThreshold->Elapsed, result->Elapsed);
		options.MaxActions = 3;
		auto limited = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1);
		ASSERT_TRUE(limited);
		EXPECT_LE(limited->Actions.size(), 3u);
		options.MaxActions = 100;
		options.MaxEvents = 3;
		limited = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1);
		ASSERT_TRUE(limited);
		EXPECT_LE(limited->Events, 3u);
		options.MaxEvents = 10000;
		options.TimeLimit = 15 * OneSecond;
		limited = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1);
		ASSERT_TRUE(limited);
		EXPECT_EQ(limited->Stop, SimulationStop::TimeLimit);
		EXPECT_EQ(limited->Elapsed, options.TimeLimit);
		options.TimeLimit = 1000 * OneSecond;
		options.Targets["food"] = 10;
		auto finished = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1);
		ASSERT_TRUE(finished);
		EXPECT_EQ(finished->Stop, SimulationStop::ObjectiveReached);
		EXPECT_TRUE(finished->Actions.empty());
		EXPECT_EQ(finished->Elapsed, 10 * OneSecond);
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 0));
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 4));
		options.Goal = SimulationGoal::TimeLimit;
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1));
	}

	TEST(EventSimulationTest, MilestoneHybridCompletesGlobalBundleInReverseTierOrder) {
		Economy economy{.Generators = {
			{.Name = "Starter", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"10000"}}}},
			{.Name = "Middle", .OutputResource = "food", .Income = Curve{"0.01 * x"}, .Costs = {{"food", Curve{"10"}}}},
			{.Name = "Last", .OutputResource = "food", .Income = Curve{"0.01 * x"}, .Costs = {{"food", Curve{"10"}}}}
		}};
		for(auto& generator : economy.Generators) generator.Thresholds = {{5, 10000, 1, true}};
		SimulationState state{.Generators = {{5, ZeroTime}, {0, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 1000,
			.MaxActions = 100, .MaxEvents = 10000, .Targets = {{"food", 1000}}};
		auto old = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42, 1);
		ASSERT_TRUE(old);
		for(size_t depth : {1u, 2u}) {
			auto result = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, depth);
			ASSERT_TRUE(result) << result.error();
			EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
			EXPECT_LT(result->Elapsed, old->Elapsed);
			ASSERT_GE(result->Actions.size(), 10u);
			if(depth == 1)
				for(size_t i = 0; i < 10; ++i) EXPECT_EQ(result->Actions[i].GeneratorIndex, i < 5 ? 2u : 1u);
			for(size_t i = 0; i < 3; ++i) EXPECT_GE(result->FinalState.Generators[i].Count, 5u);
		}
		std::stop_source cancellation;
		cancellation.request_stop();
		auto cancelled = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 3, cancellation.get_token());
		ASSERT_TRUE(cancelled);
		EXPECT_EQ(cancelled->Stop, SimulationStop::Cancelled);
		EXPECT_TRUE(cancelled->Actions.empty());
	}

	TEST(EventSimulationTest, StrategyKeepsItsChoiceUntilAffordable) {
		struct ChooseFarm : SimulationStrategy {
			size_t Calls = 0;
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate> candidates) override {
				++Calls;
				for(const auto& candidate : candidates) if(candidate.GeneratorIndex == 0) return std::optional<size_t>{0};
				return std::optional<size_t>{};
			}
		} strategy;
		auto economy = Example();
		economy.Generators[0].Costs["food"] = Curve{"3"};
		economy.Generators[1].Costs = {{"food", Curve{"1"}}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = BaseTime{3500}};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 0);
		EXPECT_EQ(result->Actions[0].Elapsed, OneSecond * 3);
		EXPECT_EQ(strategy.Calls, 2);
	}

	TEST(EventSimulationTest, LookaheadDepthCanInvestInAnIntermediateResource) {
		Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"crystal", Curve{"1"}}}},
			{.Name = "Forest", .OutputResource = "wood", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}},
			{.Name = "Mine", .OutputResource = "gold", .Income = Curve{"x"}, .Costs = {{"wood", Curve{"1"}}}}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .TimeLimit = OneSecond * 5, .Targets = {{"gold", 0}}};
		auto shallow = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 1);
		auto deep = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 2);
		ASSERT_TRUE(shallow) << shallow.error();
		ASSERT_TRUE(deep) << deep.error();
		ASSERT_FALSE(shallow->Actions.empty());
		EXPECT_EQ(shallow->Actions[0].GeneratorIndex, 1);
		ASSERT_GE(deep->Actions.size(), 2);
		EXPECT_EQ(deep->Actions[0].GeneratorIndex, 1);
		EXPECT_EQ(deep->Actions[1].GeneratorIndex, 2);
		EXPECT_GT(deep->Samples.back().Resources.at("gold").Income, 0);
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 0));
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, MaxLookaheadDepth + 1));
	}

	TEST(EventSimulationTest, LookaheadUsesSeedForTiedPurchases) {
		Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"crystal", Curve{"1"}}}},
			{.Name = "Forest", .OutputResource = "wood", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}},
			{.Name = "Quarry", .OutputResource = "stone", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.TimeLimit = OneSecond * 3, .MaxActions = 1, .Targets = {{"gold", 0}}};
		bool forest = false, quarry = false;
		for(std::uint64_t seed = 0; seed < 16; ++seed) {
			auto first = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, seed, 1);
			auto second = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, seed, 1);
			ASSERT_TRUE(first) << first.error();
			ASSERT_TRUE(second) << second.error();
			ASSERT_EQ(first->Actions.size(), 1);
			ASSERT_EQ(second->Actions.size(), 1);
			EXPECT_EQ(first->Actions[0].GeneratorIndex, second->Actions[0].GeneratorIndex);
			forest |= first->Actions[0].GeneratorIndex == 1;
			quarry |= first->Actions[0].GeneratorIndex == 2;
		}
		EXPECT_TRUE(forest);
		EXPECT_TRUE(quarry);
	}

	TEST(EventSimulationTest, CancellationDiscardsResultsForEveryStrategy) {
		auto economy = Example();
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.TimeLimit = OneSecond * 3, .Targets = {{"food", 0}}};
		std::stop_source source;
		source.request_stop();
		for(auto kind : {StrategyKind::Greedy, StrategyKind::Random, StrategyKind::Lookahead}) {
			auto result = RunEventSimulation(economy, state, options, kind, 42, 2, source.get_token());
			ASSERT_TRUE(result) << result.error();
			EXPECT_EQ(result->Stop, SimulationStop::Cancelled);
			EXPECT_TRUE(result->Actions.empty());
			EXPECT_TRUE(result->Samples.empty());
			EXPECT_TRUE(result->FinalState.Generators.empty());
		}
	}

	TEST(EventSimulationTest, StrategyReceivesCancellationToken) {
		struct Cancel : SimulationStrategy {
			std::stop_source& Source;
			explicit Cancel(std::stop_source& source) : Source(source) {}
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate>) override {
				EXPECT_TRUE(context.StopToken.stop_possible());
				Source.request_stop();
				EXPECT_TRUE(context.StopToken.stop_requested());
				return std::optional<size_t>{};
			}
		};
		auto economy = Example();
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.TimeLimit = OneSecond * 3};
		std::stop_source source;
		Cancel strategy(source);
		auto result = RunEventSimulation(economy, state, options, strategy, source.get_token());
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::Cancelled);
		EXPECT_TRUE(result->Samples.empty());
	}

	TEST(EventSimulationTest, LookaheadCanStopAndHonorsProgressAndGoals) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs["food"] = Curve{"1"};
		SimulationState state{.Generators = {{1, BaseTime{500}}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 1, .TimeLimit = OneSecond * 3};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 2);
		ASSERT_TRUE(result) << result.error();
		EXPECT_TRUE(result->Actions.empty());
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, BaseTime{500});
	}

	TEST(EventSimulationTest, LookaheadStopsWhenBuyingReducesProgress) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs["food"] = Curve{"10"};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		state.Resources.AddBalance("food", 10);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 100, .TimeLimit = OneSecond * 3};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 1);
		ASSERT_TRUE(result) << result.error();
		EXPECT_TRUE(result->Actions.empty());
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 13);
	}

	TEST(EventSimulationTest, LookaheadChoosesSlowerHigherIncomePurchase) {
		Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}},
			{.Name = "Mill", .OutputResource = "food", .Income = Curve{"10 * x"}, .Costs = {{"food", Curve{"2"}}}}
		}};
		SimulationState state{.Generators = {{1, BaseTime{500}}, {}}};
		SimulationOptions options{.TimeLimit = OneSecond * 3, .Targets = {{"food", 0}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 1);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1);
		EXPECT_EQ(result->Actions[0].Elapsed, BaseTime{1500});
	}

	TEST(EventSimulationTest, LookaheadRespectsEventAndActionLimits) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs["food"] = Curve{"1"};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 3, .MaxActions = 1, .MaxEvents = 1, .Targets = {{"food", 0}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 2);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::EventLimit);
		EXPECT_EQ(result->Events, 1);
		EXPECT_TRUE(result->Actions.empty());
	}

	TEST(EventSimulationTest, LookaheadReachesMultipleIncomeGoalsWithinActionBudget) {
		auto economy = Example();
		economy.Generators.resize(2);
		economy.Generators[0].Costs["food"] = Curve{"1"};
		economy.Generators[1].Costs = {{"food", Curve{"1"}}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceIncome, .TimeLimit = OneSecond * 5,
			.MaxActions = 1, .Targets = {{"food", 1}, {"wood", 0.5}, {"unused", 0}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 3);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1);
		EXPECT_EQ(result->Elapsed, OneSecond);
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
	}

	TEST(EventSimulationTest, LookaheadPropagatesInvalidHypotheticalProduction) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs["food"] = Curve{"0"};
		economy.Generators[0].PayoutIntervalMultiplier.SetExpression("2 - x");
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond, .Targets = {{"food", 0}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 1);
		ASSERT_FALSE(result);
		EXPECT_NE(result.error().find("interval"), std::string::npos);
	}

	TEST(EventSimulationTest, StrategyFailuresAreReported) {
		struct Failure : SimulationStrategy {
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override {
				return std::unexpected("test failure");
			}
		} strategy;
		auto economy = Example();
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.TimeLimit = OneSecond};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_FALSE(result);
		EXPECT_NE(result.error().find("test failure"), std::string::npos);
	}

	TEST(EventSimulationTest, StrategyReceivesCurrentContext) {
		struct Inspect : SimulationStrategy {
			size_t Calls{};
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
				if(Calls++ == 0) return std::optional<size_t>{candidates.front().GeneratorIndex};
				EXPECT_EQ(context.Elapsed, OneSecond);
				EXPECT_EQ(context.Actions, 1);
				EXPECT_EQ(context.Events, 2);
				EXPECT_EQ(context.State.Generators[0].Count, 2);
				EXPECT_EQ(context.Options.TimeLimit, OneSecond * 3);
				return std::optional<size_t>{};
			}
		} strategy;
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs["food"] = Curve{"1"};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 3};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(strategy.Calls, 2);
	}

	TEST(EventSimulationTest, ShorterIntervalTriggersImmediatePayout) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs["food"] = Curve{"1"};
		economy.Generators[0].Thresholds = {{.Index = 2, .SpeedMultiplier = 2}};
		SimulationState state{.Generators = {{1, BaseTime{750}}}};
		state.Resources.AddBalance("food", 1);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .Resource = "food", .Target = 2, .TimeLimit = OneSecond};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Elapsed, ZeroTime);
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 2);
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
	}

	TEST(EventSimulationTest, CurveMilestonesAffectCostsAndInterval) {
		auto economy = Example();
		economy.Generators.resize(1);
		auto& generator = economy.Generators[0];
		generator.Costs["food"] = Curve{"1"};
		generator.Costs["food"].Thresholds = {{.Index = 1, .Multiplier = 10}};
		generator.PayoutIntervalMultiplier.SetExpression("1.3");
		generator.Income.Thresholds = {{.Index = 1, .Multiplier = 2}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = BaseTime{1300}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_TRUE(result->Actions.empty());
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 2);
	}

	TEST(EventSimulationTest, SlowerPayoutsCanReduceIncomeRateDespiteHigherPayout) {
		Economy economy{.Generators = {{.Name = "House", .OutputResource = "people", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1000000"}}}}}};
		auto& generator = economy.Generators[0];
		generator.Income.Thresholds = {{.Index = 50, .Multiplier = 2.3371134967839167}};
		generator.PayoutIntervalMultiplier.Thresholds = {{.Index = 50, .Multiplier = 2.478437941645982}};
		Math::VarMap vars;
		SetCount(vars, generator, 49);
		auto beforePayout = generator.GetIncomePerPayout(vars);
		auto beforeRate = generator.GetIncomePerSecond(vars);
		SetCount(vars, generator, 50);
		EXPECT_GT(generator.GetIncomePerPayout(vars), beforePayout);
		EXPECT_LT(generator.GetIncomePerSecond(vars), beforeRate);
		SimulationState state{.Generators = {{50, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "people", .TimeLimit = OneSecond};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_DOUBLE_EQ(result->Samples.front().ResourceIncome, generator.GetIncomePerSecond(vars));
	}

	TEST(EventSimulationTest, RejectsInvalidIntervalCurve) {
		auto economy = Example();
		economy.Generators[0].PayoutIntervalMultiplier.SetExpression("0");
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .TimeLimit = OneSecond};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		EXPECT_FALSE(result);
	}

	TEST(EventSimulationTest, IncomeObjectiveOnlyCountsSelectedResource) {
		auto economy = Example();
		SimulationState state{.Generators = {{2, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceIncome, .Resource = "wood", .Target = 0.5, .TimeLimit = OneSecond};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Elapsed, ZeroTime);
		EXPECT_DOUBLE_EQ(result->Samples.back().ResourceIncome, 0.5);
	}

	TEST(EventSimulationTest, BalanceTargetsMustBeMetTogether) {
		auto economy = Example();
		economy.Generators[0].Costs["food"] = Curve{"2 * x"};
		economy.Generators[1].Costs = {{"food", Curve{"100"}}};
		SimulationState state{.Generators = {{1, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 4,
			.Targets = {{"food", 2}, {"wood", 2}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, OneSecond * 4);
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions.front().Elapsed, OneSecond * 2);
		EXPECT_EQ(result->Samples.back().Resources.at("food").Balance, 4);
		EXPECT_EQ(result->Samples.back().Resources.at("wood").Balance, 2);
	}

	TEST(EventSimulationTest, IncomeTargetsCanBeReachedAfterPurchasing) {
		auto economy = Example();
		economy.Generators[1].Costs = {{"food", Curve{"1"}}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceIncome, .TimeLimit = OneSecond * 3,
			.Targets = {{"food", 1}, {"wood", 0.5}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, OneSecond);
		EXPECT_DOUBLE_EQ(result->Samples.back().Resources.at("wood").Income, 0.5);
	}

	TEST(EventSimulationTest, IncomeTargetsAndUnreachableTargets) {
		auto economy = Example();
		SimulationState state{.Generators = {{2, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceIncome, .TimeLimit = OneSecond,
			.Targets = {{"food", 2}, {"wood", 0.5}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Elapsed, ZeroTime);
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_DOUBLE_EQ(result->Samples.back().Resources.at("food").Income, 2);
		EXPECT_DOUBLE_EQ(result->Samples.back().Resources.at("wood").Income, 0.5);
		options.Targets["crystal"] = 1;
		result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::TimeLimit);
		EXPECT_DOUBLE_EQ(result->Samples.back().Resources.at("crystal").Income, 0);
		options.Targets["wood"] = -1;
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0));
	}
}
