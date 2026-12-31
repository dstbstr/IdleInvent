#include <GE/Economy/GeneratorMarshaller.h>
#include <sstream>
#include <GE/Simulation/EventSimulation.h>
#include <GE/Simulation/ExperimentalStrategies.h>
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

	TEST(EventSimulationTest, RejectsUnimplementedClickEconomiesInsteadOfIgnoringClicks) {
		auto economy = Example();
		economy.Click = ClickRule{"food", "1 + x", "food", "10"};
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.TimeLimit = OneSecond * 10};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_FALSE(result);
		EXPECT_NE(result.error().find("Click mechanics"), std::string::npos);
	}

	TEST(EventSimulationTest, AutomaticClickThresholdBonusesStackAndRespectPrestige) {
		struct Wait : SimulationStrategy {
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override {
				return std::nullopt;
			}
		} strategy;
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"100"}}}}},
			.Prestige = PrestigeRule{"food", "100 * 10 ^ p"},
			.Click = ClickRule{"food", "1", "food", "100", {{10, 2}, {25, 2.6}}, {{10, 1.2}}}};
		SimulationOptions options{.TimeLimit = OneSecond, .Clicking = ClickMode::ThreePerSecond};
		options.PrestigeResetCounts = {0};
		for(auto [level, expected] : {std::pair{9u, 9.0}, {10u, 18.0}, {25u, 46.8}}) {
			SimulationState state{.Generators = {{}}, .PrestigeLevel = 2, .ClickUpgrades = level};
			auto result = RunEventSimulation(economy, state, options, strategy);
			ASSERT_TRUE(result) << result.error();
			EXPECT_NEAR(result->FinalState.Resources.GetBalance("food"), expected, 1e-10);
		}
	}

	TEST(EventSimulationTest, TimeLimitMeasureDecidesWhetherSpendingIsWorthIt) {
		// The only purchase costs 8 and earns back 2 before time runs out.
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"8"}}}}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 10, .Targets = {{"food", 0}}};
		auto income = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 1);
		ASSERT_TRUE(income) << income.error();
		EXPECT_EQ(income->Actions.size(), 1);
		options.Maximize = TimeLimitMeasure::Balance;
		auto balance = RunEventSimulation(economy, state, options, StrategyKind::Lookahead, 0, 1);
		ASSERT_TRUE(balance) << balance.error();
		EXPECT_TRUE(balance->Actions.empty());
		EXPECT_EQ(balance->FinalState.Resources.GetBalance("food"), 10);
	}

	TEST(EventSimulationTest, ClickPayoutsAndUpgradesUseExactThreePerSecond) {
		struct Upgrade : SimulationStrategy {
			bool Bought{};
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
				if(Bought) return std::nullopt;
				auto index = context.EconomyData.Generators.size() + 1;
				auto found = std::ranges::find(candidates, index, &PurchaseCandidate::GeneratorIndex);
				if(found == candidates.end()) return std::unexpected("Missing click upgrade.");
				EXPECT_EQ(found->Wait, BaseTime{667});
				Bought = true;
				return index;
			}
		} strategy;
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"100"}}}}},
			.Click = ClickRule{"food", "1 + x", "food", "2"}};
		SimulationState state{.Generators = {{0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 10,
			.Targets = {{"food", 4}}, .Clicking = ClickMode::ThreePerSecond};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, BaseTime{1334});
		ASSERT_EQ(result->Actions.size(), 1);
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 2);
		EXPECT_EQ(result->Actions[0].Elapsed, BaseTime{667});
		EXPECT_EQ(result->FinalState.ClickUpgrades, 1);
		EXPECT_EQ(result->FinalState.ClickPhase, 2);
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 4);
	}

	TEST(EventSimulationTest, ClicksAreBatchedBetweenOtherEvents) {
		struct Wait : SimulationStrategy {
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override { return std::nullopt; }
		} strategy;
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .TimePerIncome = OneSecond * 60, .Income = Curve{"x"}, .Costs = {{"food", Curve{"1000000"}}}}},
			.Click = ClickRule{"food", "1", "food", "1000000"}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 90, .Clicking = ClickMode::ThreePerSecond};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 271);
		EXPECT_EQ(result->Events, 1);
		EXPECT_EQ(result->Samples.size(), 3);

		options.MaxEvents = 1;
		auto limited = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(limited) << limited.error();
		EXPECT_EQ(limited->Stop, SimulationStop::EventLimit);
		EXPECT_EQ(limited->Elapsed, OneSecond * 60);
		EXPECT_EQ(limited->FinalState.Resources.GetBalance("food"), 181);
	}

	TEST(EventSimulationTest, PrestigeResetsClickUpgradesAndPayoutPhase) {
		struct Reset : SimulationStrategy {
			bool Done{};
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override {
				if(Done) return std::nullopt;
				Done = true;
				return 1;
			}
		} strategy;
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"100"}}}}},
			.Prestige = PrestigeRule{"food", "2 * 10 ^ p"}, .Click = ClickRule{"food", "1 + x", "food", "10"}};
		SimulationState state{.Generators = {{0, ZeroTime}}, .ClickUpgrades = 1};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 10,
			.Targets = {{"food", 5}}, .PrestigeResetCounts = {0}, .Clicking = ClickMode::ThreePerSecond};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 1);
		EXPECT_EQ(result->Actions[0].Elapsed, BaseTime{334});
		EXPECT_EQ(result->FinalState.ClickUpgrades, 0);
		EXPECT_EQ(result->FinalState.PrestigeLevel, 1);
		EXPECT_EQ(result->Elapsed, BaseTime{1334});
	}

	TEST(EventSimulationTest, ExperimentalPrestigeResetsOnlyWhenItIsFaster) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1000000"}}}}},
			.Prestige = PrestigeRule{"food", "10 * 10 ^ p"}};
		for(auto level : {0u, 1u, 2u}) {
			// Resetting costs requirement / (level + 1) seconds and then income grows from level + 1 to level + 2.
			auto breakEven = 10.0 * std::pow(10.0, level) * (level + 2);
			for(auto scale : {0.8, 1.2}) {
				SimulationState state{.Generators = {{1, ZeroTime}}, .PrestigeLevel = level};
				SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100000,
					.Targets = {{"food", breakEven * scale}}, .PrestigeResetCounts = {1}};
				auto result = Experimental::RunPrestigeThresholdOpportunist(economy, state, options);
				ASSERT_TRUE(result) << result.error();
				EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
				EXPECT_EQ(result->FinalState.PrestigeLevel, scale > 1 ? level + 1 : level) << "level " << level;
			}
		}
	}

	TEST(EventSimulationTest, ExperimentalPrestigeThresholdPreservesPlainOpportunist) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"10"}}}}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 1000, .Targets = {{"food", 100}}};
		auto baseline = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0);
		auto experimental = Experimental::RunPrestigeThresholdOpportunist(economy, state, options);
		ASSERT_TRUE(baseline) << baseline.error();
		ASSERT_TRUE(experimental) << experimental.error();
		EXPECT_EQ(experimental->Elapsed, baseline->Elapsed);
		ASSERT_EQ(experimental->Actions.size(), baseline->Actions.size());
		for(size_t i = 0; i < baseline->Actions.size(); ++i) {
			EXPECT_EQ(experimental->Actions[i].GeneratorIndex, baseline->Actions[i].GeneratorIndex);
			EXPECT_EQ(experimental->Actions[i].Elapsed, baseline->Actions[i].Elapsed);
		}
		economy.Prestige = PrestigeRule{"other", "10"};
		EXPECT_FALSE(Experimental::RunPrestigeThresholdOpportunist(economy, state, options));
	}

	TEST(EventSimulationTest, ExperimentalPrestigePurchasesMustPayBackBeforeReset) {
		// The first purchase costs 10, adds 1 per second, and pays for itself at 20 seconds.
		for(auto [requirement, buys] : {std::pair{"20 * 100 ^ p", false}, {"40 * 100 ^ p", true}}) {
			Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"},
				.Costs = {{"food", Curve{"10 * 10 ^ (x - 1)"}}}}}, .Prestige = PrestigeRule{"food", requirement}};
			SimulationState state{.Generators = {{1, ZeroTime}}};
			SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 1000,
				.Targets = {{"food", 300}}, .PrestigeResetCounts = {1}};
			auto result = Experimental::RunPrestigeThresholdOpportunist(economy, state, options);
			ASSERT_TRUE(result) << result.error();
			ASSERT_GE(result->Actions.size(), 2u);
			auto& reset = result->Actions[buys ? 1 : 0];
			if(buys) {
				EXPECT_EQ(result->Actions[0].GeneratorIndex, 0u);
				EXPECT_EQ(result->Actions[0].Elapsed, OneSecond * 10);
			}
			EXPECT_EQ(reset.GeneratorIndex, 1u);
			EXPECT_EQ(reset.Elapsed, OneSecond * (buys ? 30 : 20));
		}
	}

	TEST(EventSimulationTest, ExperimentalPrestigeCyclesRepeatAndExtendThePreviousCycle) {
		Economy economy{.Generators = {
			{.Name = "A", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"10 * 1.15 ^ x"}}}, .Thresholds = {{10, 3, 1}, {25, 3, 1}}},
			{.Name = "B", .OutputResource = "food", .Income = Curve{"8 * x"}, .Costs = {{"food", Curve{"100 * 1.2 ^ x"}}}, .Thresholds = {{10, 3, 1}}}
		}, .Prestige = PrestigeRule{"food", "2000 * 2 ^ p"}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = OneSecond * 7200, .PrestigeResetCounts = {1, 0}};
		auto result = Experimental::RunExtendedBundleOpportunist(economy, state, options, true);
		ASSERT_TRUE(result) << result.error();
		EXPECT_GT(result->FinalState.PrestigeLevel, 10u);
		std::vector<std::vector<size_t>> cycles(1);
		for(auto& action : result->Actions) {
			if(action.GeneratorIndex == 2) cycles.emplace_back();
			else cycles.back().push_back(action.GeneratorIndex);
		}
		for(size_t i = 1; i + 1 < cycles.size(); ++i) {
			ASSERT_GE(cycles[i].size(), cycles[i - 1].size()) << "cycle " << i;
			EXPECT_TRUE(std::equal(cycles[i - 1].begin(), cycles[i - 1].end(), cycles[i].begin())) << "cycle " << i;
		}
	}

	TEST(EventSimulationTest, ExperimentalMilestoneCreditsProgressWithoutDoubleCounting) {
		for(auto [count, value] : {std::pair{0u, 22.4}, {1u, 41.8}, {2u, 61.2}, {3u, 80.6}, {4u, 100.0}, {5u, 22.4}}) {
			for(auto delta : {-0.01, 0.01}) {
				Economy economy{.Generators = {
					{.Name = "Milestone", .OutputResource = "food", .Income = Curve{"3 * x"},
						.Costs = {{"food", Curve{"1"}}}, .Thresholds = {{5, 112.0 / 15.0, 1}}},
					{.Name = "Other", .OutputResource = "food", .Income = Curve{std::to_string(value + delta) + " * x"},
						.Costs = {{"food", Curve{"1"}}}}
				}};
				SimulationState state{.Generators = {{count, ZeroTime}, {1, ZeroTime}}};
				state.Resources.AddBalance("food", 1);
				SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
					.MaxActions = 1, .Targets = {{"food", 1000000}}};
				auto result = Experimental::RunMilestoneOpportunist(economy, state, options, false);
				ASSERT_TRUE(result) << result.error();
				ASSERT_EQ(result->Actions.size(), 1u);
				EXPECT_EQ(result->Actions[0].GeneratorIndex, delta < 0 ? 0u : 1u) << "count " << count;
			}
		}
	}

	TEST(EventSimulationTest, ExperimentalBundleComparesFullCostAndCommitsToMilestone) {
		Economy economy{.Generators = {
			{.Name = "Milestone", .OutputResource = "food", .Income = Curve{"x"},
				.Costs = {{"food", Curve{"1"}}}, .Thresholds = {{5, 20, 1}}},
			{.Name = "Other", .OutputResource = "food", .Income = Curve{"5 * x"}, .Costs = {{"food", Curve{"1"}}}}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		state.Resources.AddBalance("food", 100000);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
			.MaxActions = 4, .Targets = {{"food", 1000000}}};
		auto result = Experimental::RunMilestoneBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 4u);
		for(auto& action : result->Actions) EXPECT_EQ(action.GeneratorIndex, 0u);
		options.MaxActions = 3;
		result = Experimental::RunMilestoneBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions.front().GeneratorIndex, 1u);
		options.MaxActions = 4;
		economy.Generators[0].Costs["food"] = Curve{"1 + 1000 * x"};
		result = Experimental::RunMilestoneBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions.front().GeneratorIndex, 1u);
	}

	TEST(EventSimulationTest, ExperimentalGlobalBundlePaysForEveryMissingGeneratorInReverseOrder) {
		Economy economy{.Generators = {
			{.Name = "A", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}, .Thresholds = {{10, 100, 1, true}}},
			{.Name = "B", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}},
			{.Name = "C", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}},
			{.Name = "D", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}},
			{.Name = "E", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}}
		}};
		SimulationState state{.Generators = {{5, ZeroTime}, {10, ZeroTime}, {5, ZeroTime}, {25, ZeroTime}, {25, ZeroTime}}};
		state.Resources.AddBalance("food", 10000);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
			.MaxActions = 10, .Targets = {{"food", 1000000000}}};
		auto result = Experimental::RunExtendedBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 10u);
		for(size_t i = 0; i < 10; ++i) EXPECT_EQ(result->Actions[i].GeneratorIndex, i < 5 ? 2u : 0u);
		options.MaxActions = 9;
		result = Experimental::RunExtendedBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 0u);
		options.MaxActions = 10;
		economy.Generators[0].Costs["food"] = Curve{"1 + 25 * C_Count"};
		result = Experimental::RunExtendedBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 1u);
	}

	TEST(EventSimulationTest, ExperimentalClickBundleAccountsForUpgradeCostsAndThresholds) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"},
			.Costs = {{"food", Curve{"1"}}}}},
			.Click = ClickRule{"food", "1 + x", "food", "1", {{5, 100}}, {}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		state.Resources.AddBalance("food", 1000);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
			.MaxActions = 5, .Targets = {{"food", 1000000}}, .Clicking = ClickMode::ThreePerSecond};
		auto result = Experimental::RunExtendedBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Actions.size(), 5u);
		for(auto& action : result->Actions) EXPECT_EQ(action.GeneratorIndex, 2u);
		economy.Click->Cost = "1 + 100000 * x";
		result = Experimental::RunExtendedBundleOpportunist(economy, state, options, false);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions[0].GeneratorIndex, 2u);
		ASSERT_GE(result->Actions.size(), 2u);
		EXPECT_EQ(result->Actions[1].GeneratorIndex, 0u);
	}

	TEST(EventSimulationTest, ExperimentalMilestoneHandlesThresholdKindsAndRestartsProgress) {
		for(auto kind : {0, 1, 2, 3}) {
			for(auto delta : {-0.01, 0.01}) {
				auto count = kind == 3 ? 5u : 0u;
				auto value = kind == 3 ? 18.0 : 6.0;
				Economy economy{.Generators = {
					{.Name = "Milestone", .OutputResource = "food", .Income = Curve{"3 * x"},
						.Costs = {{"food", Curve{"1"}}}},
					{.Name = "Other", .OutputResource = "food", .Income = Curve{std::to_string(value + delta) + " * x"},
						.Costs = {{"food", Curve{"1"}}}}
				}};
				auto& generator = economy.Generators[0];
				if(kind == 0) generator.Thresholds = {{5, 2, 1}};
				if(kind == 1) generator.Income.Thresholds = {{5, 2}};
				if(kind == 2) generator.PayoutIntervalMultiplier.Thresholds = {{5, 0.5}};
				if(kind == 3) generator.Thresholds = {{5, 2, 1}, {10, 2, 1}};
				SimulationState state{.Generators = {{count, ZeroTime}, {1, ZeroTime}}};
				state.Resources.AddBalance("food", 1);
				SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
					.MaxActions = 1, .Targets = {{"food", 1000000}}};
				auto result = Experimental::RunMilestoneOpportunist(economy, state, options, false);
				ASSERT_TRUE(result) << result.error();
				ASSERT_EQ(result->Actions.size(), 1u);
				EXPECT_EQ(result->Actions[0].GeneratorIndex, delta < 0 ? 0u : 1u) << "kind " << kind;
			}
		}
	}

	TEST(EventSimulationTest, ClickClockPersistsAcrossSimulationSegments) {
		struct Wait : SimulationStrategy {
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override { return std::nullopt; }
		} strategy;
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"100"}}}}},
			.Click = ClickRule{"food", "1", "food", "10"}};
		SimulationState state{.Generators = {{0, ZeroTime}}};
		SimulationOptions options{.TimeLimit = BaseTime{500}, .Clicking = ClickMode::ThreePerSecond};
		auto first = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(first) << first.error();
		EXPECT_EQ(first->FinalState.Resources.GetBalance("food"), 1);
		EXPECT_EQ(first->FinalState.ClickPhase, 500);
		auto second = RunEventSimulation(economy, first->FinalState, options, strategy);
		ASSERT_TRUE(second) << second.error();
		EXPECT_EQ(second->FinalState.Resources.GetBalance("food"), 3);
		EXPECT_EQ(second->FinalState.ClickPhase, 0);
	}

	TEST(EventSimulationTest, PrestigeCyclesCanPlanClickUpgrades) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"10000"}}}}},
			.Prestige = PrestigeRule{"food", "1000 * 10 ^ p"}, .Click = ClickRule{"food", "1 + 4 * x", "food", "2 * 100 ^ x"}};
		SimulationState state{.Generators = {{0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 30,
			.Targets = {{"food", 50}}, .PrestigeResetCounts = {0}, .Clicking = ClickMode::ThreePerSecond};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		ASSERT_FALSE(result->Actions.empty());
		EXPECT_EQ(result->Actions.front().GeneratorIndex, 2);
		EXPECT_EQ(result->Actions.front().Elapsed, BaseTime{667});
	}

	TEST(EventSimulationTest, ClickBenchmarkFixedWork) {
		Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"10 * 1.15 ^ x"}}}},
			{.Name = "School", .OutputResource = "food", .Income = Curve{"10 * x"}, .Costs = {{"food", Curve{"100 * 1.15 ^ x"}}}},
			{.Name = "College", .OutputResource = "food", .Income = Curve{"100 * x"}, .Costs = {{"food", Curve{"1000 * 1.15 ^ x"}}}}
		}, .Prestige = PrestigeRule{"food", "100 * 10 ^ p"},
			.Click = ClickRule{"food", "1 * 1.15 ^ x", "food", "10 * 1.2 ^ x", {{5, 2}, {10, 2}}, {{10, 1.2}}}};
		for(auto& generator : economy.Generators) generator.Thresholds = {{5, 2, 1}, {10, 2, 1}};
		SimulationState state{.Generators = {{0, ZeroTime}, {0, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 1200,
			.MaxActions = 1000, .MaxEvents = 100000, .Targets = {{"food", 10000}},
			.PrestigeResetCounts = {0, 0, 0}, .Clicking = ClickMode::ThreePerSecond};
		auto started = std::chrono::steady_clock::now();
		std::string trace;
		SolverProfile profile;
		for(int repeat = 0; repeat < 3; ++repeat) {
			auto result = RunProfiledEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42, 1, {}, profile);
			ASSERT_TRUE(result) << result.error();
			ASSERT_EQ(result->Stop, SimulationStop::ObjectiveReached);
			std::string actions = std::to_string(result->Elapsed.count()) + ":" + std::to_string(result->Events);
			for(auto& action : result->Actions)
				actions += ";" + std::to_string(action.GeneratorIndex) + "@" + std::to_string(action.Elapsed.count());
			if(repeat == 0) trace = actions;
			else EXPECT_EQ(actions, trace);
		}
		RecordProperty("seconds", std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count()));
		RecordProperty("trace", trace);
		EXPECT_EQ(trace,
			"53001:99;0@3334;0@6334;0@9334;0@11667;0@14334;3@22334;0@24001;0@25668;0@27001;"
			"0@28001;0@29668;0@30001;0@31001;0@32001;0@33001;0@34001;1@35001;0@36001;1@37001;"
			"0@37001;1@38001;1@39001;1@40001;1@41001;1@42001;1@42001;1@43001;1@44001;2@45001;"
			"2@46001;2@47001;2@48001;2@49001;1@50001;4@50001;4@50001;4@50001;4@50001;4@50001;"
			"2@50001;4@50001;4@50001;1@51001;4@51001;4@51001;4@51001;4@51001;0@51001;4@51001;"
			"4@51001;0@51001");
		RecordProperty("rollouts", std::to_string(profile.Stages[static_cast<size_t>(SolverStage::Rollout)].Calls));
		RecordProperty("click_requests", std::to_string(profile.Click.Requests));
		RecordProperty("click_parses", std::to_string(profile.Click.Parses));
		RecordProperty("click_evaluations", std::to_string(profile.Click.Evaluations));
		RecordProperty("click_hits", std::to_string(profile.Click.Hits));
		EXPECT_EQ(profile.Click.Parses, 6u);
		EXPECT_GT(profile.Click.Hits, profile.Click.Evaluations);
	}

	TEST(EventSimulationTest, CurveLiteralCacheRefreshesOnEditsAndDefersConversionErrors) {
		Curve curve{"1.25 + x"};
		EXPECT_DOUBLE_EQ(curve.Evaluate({{"x", 2}}), 3.25);
		curve.SetExpression("2.5 * x");
		auto copy = curve;
		EXPECT_DOUBLE_EQ(copy.Evaluate({{"x", 2}}), 5);
		curve.SetExpression("missing + " + std::string(400, '9'));
		try {
			(void)curve.Evaluate({});
			FAIL();
		} catch(const std::invalid_argument& error) {
			EXPECT_STREQ(error.what(), "Unknown variable: missing");
		}
		EXPECT_THROW(curve.Evaluate({{"missing", 1}}), std::out_of_range);
		EXPECT_DOUBLE_EQ(copy.Evaluate({{"x", 2}}), 5);
	}

	TEST(EventSimulationTest, ScalarCurvePreservesThresholdsAndNamedVariableFallback) {
		Curve curve{"2 * x"};
		curve.Thresholds = {{5, 2}, {10, 3}};
		for(auto x : {0.0, 5.0, 10.0})
			EXPECT_DOUBLE_EQ(curve.Evaluate(x), curve.Evaluate(Math::VarMap{{"x", x}}));
		curve.SetExpression("other_Count + x");
		EXPECT_DOUBLE_EQ(curve.Evaluate(Math::VarMap{{"x", 2}, {"other_Count", 3}}), 5);
		EXPECT_THROW(curve.Evaluate(2), std::invalid_argument);
		curve.SetExpression("3 * x");
		EXPECT_DOUBLE_EQ(curve.Evaluate(2), 6);
		curve.Thresholds = {{-1, 2}};
		EXPECT_THROW(curve.Evaluate(2), std::invalid_argument);
	}

	TEST(EventSimulationTest, ClickEvaluatorReusesCurvesAndValuesAcrossThresholdsAndPrestige) {
		Economy economy{.Prestige = PrestigeRule{"food", "100 * 10 ^ p"},
			.Click = ClickRule{"food", "1 + x", "food", "10 * 1.2 ^ x", {{5, 2}, {10, 3}}, {{10, 1.2}}}};
		ClickEvaluator cached(economy);
		for(auto [upgrades, prestige] : {std::pair{0u, 0u}, {5u, 0u}, {10u, 0u}, {10u, 1u}, {0u, 2u}}) {
			auto expected = EvaluateClick(economy, upgrades, prestige);
			auto actual = cached.Evaluate(upgrades, prestige);
			ASSERT_TRUE(expected && actual);
			EXPECT_DOUBLE_EQ(actual->Income, expected->Income);
			EXPECT_DOUBLE_EQ(actual->UpgradeCost, expected->UpgradeCost);
			auto repeated = cached.Evaluate(upgrades, prestige);
			ASSERT_TRUE(repeated);
			EXPECT_DOUBLE_EQ(repeated->Income, actual->Income);
		}
		EXPECT_EQ(cached.Stats().Parses, 2u);
		EXPECT_EQ(cached.Stats().Evaluations, 5u);
		EXPECT_EQ(cached.Stats().Hits, 5u);
	}

	TEST(EventSimulationTest, ClickEvaluatorPreservesErrorOrderAndDoesNotCacheInvalidValues) {
		Economy economy{.Click = ClickRule{"food", "1 / x", "food", "10"}};
		ClickEvaluator cached(economy);
		auto invalid = cached.Evaluate(0, 0);
		ASSERT_FALSE(invalid);
		EXPECT_EQ(invalid.error(), "Cannot evaluate click curves: Division by zero");
		EXPECT_FALSE(cached.Evaluate(0, 0));
		EXPECT_TRUE(cached.Evaluate(1, 0));
		EXPECT_EQ(cached.Stats().Hits, 0u);
		EXPECT_EQ(cached.Stats().Parses, 2u);
		for(auto kind : {0, 1, 2, 3}) {
			auto broken = economy;
			broken.Click->Income = "1 + x";
			if(kind == 0) broken.Click->IncomeThresholds = {{-1, 2}};
			if(kind == 1) broken.Click->Cost = "missing";
			if(kind == 2) broken.Click->OutputResource.clear();
			if(kind == 3) broken.Click.reset();
			ClickEvaluator evaluator(broken);
			auto original = EvaluateClick(broken, 0, 0);
			auto result = evaluator.Evaluate(0, 0);
			ASSERT_FALSE(original);
			ASSERT_FALSE(result);
			EXPECT_EQ(original.error(), result.error());
		}
		auto broken = economy;
		broken.Click->Income = "missing";
		broken.Click->CostThresholds = {{-1, 2}};
		ClickEvaluator evaluator(broken);
		auto result = evaluator.Evaluate(0, 0);
		ASSERT_FALSE(result);
		EXPECT_EQ(evaluator.Stats().Parses, 1u);
		EXPECT_NE(result.error().find("Cannot evaluate click curves:"), std::string::npos);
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

	TEST(EventSimulationTest, SolverProfilesRemainIndependentAcrossConcurrentRuns) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food",
			.Income = Curve{"x"}, .Costs = {{"food", Curve{"10"}}}}},
			.Click = ClickRule{"food", "1 + x", "food", "10 * 1.2 ^ x"}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
			.Targets = {{"food", 100}}, .Clicking = ClickMode::ThreePerSecond};
		SolverProfile serial;
		auto baseline = RunProfiledEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1, {}, serial);
		ASSERT_TRUE(baseline);
		std::array<SolverProfile, 2> profiles;
		std::array<std::optional<std::expected<EventSimulationResult, std::string>>, 2> results;
		{
			std::jthread first([&] {
				results[0] = RunProfiledEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1, {}, profiles[0]);
			});
			std::jthread second([&] {
				results[1] = RunProfiledEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1, {}, profiles[1]);
			});
		}
		for(size_t run = 0; run < profiles.size(); ++run) {
			ASSERT_TRUE(results[run] && *results[run]);
			EXPECT_EQ((**results[run]).Elapsed, baseline->Elapsed);
			for(size_t stage = 0; stage < serial.Stages.size(); ++stage)
				EXPECT_EQ(profiles[run].Stages[stage].Calls, serial.Stages[stage].Calls);
			EXPECT_EQ(profiles[run].Click.Parses, 2u);
			EXPECT_EQ(profiles[run].Click.Requests, serial.Click.Requests);
			EXPECT_EQ(profiles[run].Click.Hits, serial.Click.Hits);
			EXPECT_GT(profiles[run].Click.Hits, 0u);
		}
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
		SolverProfile profile;
		auto repeated = RunProfiledEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42, 1, {}, profile);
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
		for(auto stage : {SolverStage::Search, SolverStage::Plans, SolverStage::Rollout, SolverStage::Branch, SolverStage::Wait}) {
			auto& timing = profile.Stages[static_cast<size_t>(stage)];
			EXPECT_GT(timing.Calls, 0u);
			EXPECT_GT(timing.Seconds, 0);
			EXPECT_GE(timing.Seconds, timing.SelfSeconds);
		}
		EXPECT_GT(profile.Stages[static_cast<size_t>(SolverStage::Search)].Seconds,
			profile.Stages[static_cast<size_t>(SolverStage::Search)].SelfSeconds);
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

	TEST(EventSimulationTest, PrestigeIsAnOptionalSearchActionAndOptimizationPreservesResets) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food",
			.Income = Curve{"x"}, .Costs = {{"food", Curve{"1000"}}}}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		economy.Prestige = PrestigeRule{"food", "2 * 2 ^ p"};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 30,
			.MaxActions = 20, .MaxEvents = 100, .Targets = {{"food", 12}},
			.PrestigeResetCounts = {1}};
		auto baseline = RunEventSimulation(economy, state, options, StrategyKind::Hybrid, 42);
		ASSERT_TRUE(baseline);
		EXPECT_EQ(baseline->Elapsed, OneSecond * 12);
		auto result = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42);
		ASSERT_TRUE(result) << result.error();
		EXPECT_LT(result->Elapsed, baseline->Elapsed);
		EXPECT_GT(result->FinalState.PrestigeLevel, 0u);
		for(auto mode : {HillClimbMode::BestNeighbor, HillClimbMode::ForwardPass, HillClimbMode::GroupedPass})
			for(auto workers : {size_t{1}, size_t{2}})
				for(auto sequence : {std::vector<size_t>{}, std::vector<size_t>{1, 1}}) {
					auto optimized = RunHillClimb(economy, state, options, sequence, {}, {}, {.Workers = workers, .Mode = mode, .MaxPasses = 1});
					ASSERT_TRUE(optimized) << optimized.error();
					ASSERT_TRUE(*optimized);
					EXPECT_LE((**optimized).Best.Elapsed, OneSecond * 8);
					EXPECT_GT((**optimized).Best.FinalState.PrestigeLevel, 0u);
				}
		options.MaxActions = 1;
		auto limited = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42);
		ASSERT_TRUE(limited);
		EXPECT_LE(limited->Actions.size(), 1u);
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::AStar, 42));
		economy.Prestige->Requirement = "2 / (p + 1)";
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42));
		economy.Prestige->Requirement = "unknown";
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42));
	}

	TEST(EventSimulationTest, PrestigeCyclesComparesFinishLevelsWithTickAccurateFreshResets) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food",
			.Income = Curve{"x"}, .Costs = {{"food", Curve{"1000000"}}}}}};
		SimulationState state{.Generators = {{1, BaseTime{500}}}};
		economy.Prestige = PrestigeRule{"food", "2 * 4 ^ p"};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 110,
			.Targets = {{"food", 100}}, .PrestigeResetCounts = {1}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		EXPECT_EQ(result->Elapsed, BaseTime{39500});
		EXPECT_EQ(result->FinalState.PrestigeLevel, 2u);
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 102);
		ASSERT_EQ(result->Actions.size(), 2u);
		EXPECT_EQ(result->Actions[0].Elapsed, BaseTime{1500});
		EXPECT_EQ(result->Actions[1].Elapsed, BaseTime{5500});
		EXPECT_EQ(result->Events, 42u);
		EXPECT_EQ(result->Samples.back().Elapsed, result->Elapsed);
		SolverProfile profile;
		auto repeated = RunProfiledEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42, 1, {}, profile);
		ASSERT_TRUE(repeated);
		EXPECT_EQ(result->Elapsed, repeated->Elapsed);
		EXPECT_EQ(result->Stop, repeated->Stop);
		ASSERT_EQ(result->Actions.size(), repeated->Actions.size());
		for(size_t i = 0; i < result->Actions.size(); ++i) {
			EXPECT_EQ(result->Actions[i].GeneratorIndex, repeated->Actions[i].GeneratorIndex);
			EXPECT_EQ(result->Actions[i].Elapsed, repeated->Actions[i].Elapsed);
		}
		for(auto stage : {SolverStage::Finish, SolverStage::Cycle, SolverStage::Replay, SolverStage::Reset}) {
			auto& timing = profile.Stages[static_cast<size_t>(stage)];
			EXPECT_GT(timing.Calls, 0u);
			EXPECT_GE(timing.Seconds, timing.SelfSeconds);
		}
		auto calls = profile.Stages[static_cast<size_t>(SolverStage::Search)].Calls;
		auto unprofiled = RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42);
		ASSERT_TRUE(unprofiled);
		EXPECT_EQ(profile.Stages[static_cast<size_t>(SolverStage::Search)].Calls, calls);
		options.TimeLimit = OneSecond * 40;
		auto tight = RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42);
		ASSERT_TRUE(tight);
		EXPECT_EQ(tight->Elapsed, result->Elapsed);
		EXPECT_EQ(tight->Stop, SimulationStop::ObjectiveReached);
		options.TimeLimit = OneSecond * 110;
		options.MaxActions = 1;
		auto actionLimited = RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42);
		ASSERT_TRUE(actionLimited);
		EXPECT_TRUE(actionLimited->Actions.empty());
		EXPECT_EQ(actionLimited->Elapsed, BaseTime{99500});
		options.MaxActions = 100;
		options.MaxEvents = 4;
		auto eventLimited = RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42);
		ASSERT_TRUE(eventLimited);
		EXPECT_EQ(eventLimited->Stop, SimulationStop::EventLimit);
		EXPECT_LE(eventLimited->Events, options.MaxEvents);
		options.MaxEvents = 1000;
		options.Targets["food"] = 2;
		auto goalFirst = RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42);
		ASSERT_TRUE(goalFirst);
		EXPECT_TRUE(goalFirst->Actions.empty());
		EXPECT_EQ(goalFirst->Elapsed, BaseTime{1500});
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42, 0));
		economy.Prestige.reset();
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42));
	}

	TEST(EventSimulationTest, PrestigeCyclesCancellationDiscardsPartialResults) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food",
			.Income = Curve{"x"}, .Costs = {{"food", Curve{"2 ^ x"}}}}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		economy.Prestige = PrestigeRule{"food", "100 * 2 ^ p"};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 86400,
			.MaxActions = 10000, .MaxEvents = 1000000, .Targets = {{"food", 1e12}},
			.PrestigeResetCounts = {1}};
		std::stop_source cancellation;
		std::jthread cancel([&] { std::this_thread::sleep_for(std::chrono::milliseconds{10}); cancellation.request_stop(); });
		SolverProfile profile;
		auto result = RunProfiledEventSimulation(economy, state, options, StrategyKind::PrestigeCycles, 42, 3, cancellation.get_token(), profile);
		ASSERT_TRUE(result);
		EXPECT_EQ(result->Stop, SimulationStop::Cancelled);
		EXPECT_TRUE(result->Actions.empty());
		EXPECT_GT(profile.Stages[static_cast<size_t>(SolverStage::Finish)].Calls, 0u);
		EXPECT_GT(profile.Stages[static_cast<size_t>(SolverStage::Finish)].Seconds, 0);
	}

	TEST(EventSimulationTest, PrestigeRespectsGoalPriorityAndRunWideLimits) {
		struct Reset : SimulationStrategy {
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate>) override {
				return std::optional<size_t>{context.EconomyData.Generators.size()};
			}
		} reset;
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		economy.Prestige = PrestigeRule{"food", "2 * 2 ^ p"};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 30,
			.Targets = {{"food", 2}}, .PrestigeResetCounts = {1}};
		auto goal = RunEventSimulation(economy, state, options, reset);
		ASSERT_TRUE(goal);
		EXPECT_EQ(goal->Stop, SimulationStop::ObjectiveReached);
		EXPECT_TRUE(goal->Actions.empty());
		options.Targets["food"] = 100;
		options.TimeLimit = OneSecond * 2;
		auto timed = RunEventSimulation(economy, state, options, reset);
		ASSERT_TRUE(timed);
		EXPECT_EQ(timed->Stop, SimulationStop::TimeLimit);
		EXPECT_TRUE(timed->Actions.empty());
		options.TimeLimit = OneSecond * 30;
		options.MaxEvents = 2;
		auto events = RunEventSimulation(economy, state, options, reset);
		ASSERT_TRUE(events);
		EXPECT_EQ(events->Stop, SimulationStop::EventLimit);
		EXPECT_TRUE(events->Actions.empty());
		options.MaxEvents = 100;
		options.MaxActions = 1;
		auto actions = RunEventSimulation(economy, state, options, reset);
		ASSERT_TRUE(actions);
		EXPECT_EQ(actions->Stop, SimulationStop::ActionLimit);
		EXPECT_EQ(actions->FinalState.PrestigeLevel, 1u);
		EXPECT_EQ(actions->Elapsed, OneSecond * 2);
		std::stop_source cancellation;
		cancellation.request_stop();
		auto cancelled = RunEventSimulation(economy, state, options, reset, cancellation.get_token());
		ASSERT_TRUE(cancelled);
		EXPECT_EQ(cancelled->Stop, SimulationStop::Cancelled);
		EXPECT_TRUE(cancelled->Actions.empty());
	}

	TEST(EventSimulationTest, MilestoneHybridPlansClickUpgradesBeforePrestige) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food",
			.Income = Curve{"x"}, .Costs = {{"food", Curve{"1000000"}}}}},
			.Prestige = PrestigeRule{"food", "200 * 10 ^ p"},
			.Click = ClickRule{"food", "1 + 10 * x", "food", "5 * 1.5 ^ x"}};
		SimulationState state{.Generators = {{}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 20000,
			.Targets = {{"food", 2000}}, .PrestigeResetCounts = {1}, .Clicking = ClickMode::ThreePerSecond};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		auto reset = std::ranges::find(result->Actions, size_t{1}, &SimulationAction::GeneratorIndex);
		ASSERT_NE(reset, result->Actions.end());
		EXPECT_NE(std::ranges::find(result->Actions.begin(), reset, size_t{2}, &SimulationAction::GeneratorIndex), reset);
	}

	TEST(EventSimulationTest, MilestoneHybridBuildsTowardPrestigeAndResetsAtFirstEligibility) {
		Economy economy{.Generators = {{.Name = "Farm", .OutputResource = "food",
			.Income = Curve{"x"}, .Costs = {{"food", Curve{"10 * 2 ^ x"}}}}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		economy.Prestige = PrestigeRule{"food", "100 * 10 ^ p"};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 20000,
			.Targets = {{"food", 10000}}, .PrestigeResetCounts = {1}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Stop, SimulationStop::ObjectiveReached);
		auto reset = std::ranges::find(result->Actions, size_t{1}, &SimulationAction::GeneratorIndex);
		ASSERT_NE(reset, result->Actions.end());
		ASSERT_NE(reset, result->Actions.begin());
		auto eligible = std::ranges::find_if(result->Samples, [](auto& sample) { return sample.Resources.at("food").Balance >= 100; });
		ASSERT_NE(eligible, result->Samples.end());
		EXPECT_EQ(reset->Elapsed, eligible->Elapsed);
		economy.Prestige.reset();
		auto baseline = RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 42);
		ASSERT_TRUE(baseline);
		EXPECT_LT(result->Elapsed, baseline->Elapsed);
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

	TEST(EventSimulationTest, SharedTickPaysMidCyclePurchasesInFullAndSpeedsUpOnlyForGlobalMilestones) {
		struct BuyOnce : SimulationStrategy {
			bool Bought{};
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate> candidates) override {
				if(Bought || candidates.empty()) return std::nullopt;
				Bought = true;
				return size_t{1};
			}
		} strategy;
		auto generator = [](std::string name) {
			return Generator{.Name = std::move(name), .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}},
				.TimePerIncome = OneSecond * 9, .Thresholds = {{.Index = 1, .SpeedMultiplier = 5}, {.Index = 1, .SpeedMultiplier = 2, .AllGenerators = true}}};
		};
		Economy economy{.Generators = {generator("Farm"), generator("Mill")}, .IncomeTick = OneSecond * 4};
		SimulationState state{.Generators = {{1, OneSecond * 3}, {0, OneSecond * 3}}};
		state.Resources.AddBalance("food", 1);
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .Resource = "food", .TimeLimit = OneSecond * 3};
		auto result = RunEventSimulation(economy, state, options, strategy);
		ASSERT_TRUE(result) << result.error();
		// Buying the Mill completes the global milestone, so the 4 s tick becomes 2 s and is immediately due.
		EXPECT_EQ(result->FinalState.Resources.GetBalance("food"), 4);
		EXPECT_EQ(result->FinalState.Generators[0].PayoutElapsed, result->FinalState.Generators[1].PayoutElapsed);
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

namespace GE {
	namespace {
		Economy Chain() {
			return {.Name = "Chain", .Generators = {
				{.Name = "Miners", .OutputResource = "points", .Income = Curve{"x"}, .Costs = {{"points", Curve{"10"}}},
					.Thresholds = {{.Index = 3, .IncomeMultiplier = 2}}},
				{.Name = "Drills", .Income = Curve{"x"}, .Costs = {{"points", Curve{"1000"}}}, .Produces = "Miners"}}};
		}
	}

	TEST(GeneratorChainTest, ProducedUnitsAddIncomeButNotCostsOrMilestones) {
		auto economy = Chain();
		SimulationState state{.Generators = {{1, ZeroTime}, {2, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .TimeLimit = OneSecond * 3, .Targets = {{"points", 1000000}}};
		auto result = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(result) << result.error();
		auto& miners = result->FinalState.Generators[0];
		// Payouts happen together using the amounts owned before them: 1, 3, then 5 miners.
		// Miners buy 1 more at t=3 once 9 points become 10.
		EXPECT_DOUBLE_EQ(miners.Produced, 6);
		EXPECT_EQ(result->FinalState.Generators[1].Count, 2u);
		EXPECT_DOUBLE_EQ(result->FinalState.Generators[1].Produced, 0);
	}

	TEST(GeneratorChainTest, RejectsInvalidChainsAndUnsupportedStrategies) {
		auto economy = Chain();
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .TimeLimit = OneSecond, .Targets = {{"points", 100}}};
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::MilestoneHybrid, 0));
		economy.Generators[1].Produces = "Drills";
		EXPECT_FALSE(RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0));
	}

	TEST(GeneratorChainTest, OpportunistBuysProducersOnlyWhenTheyPayBackInTime) {
		auto economy = Chain();
		SimulationState state{.Resources = {}, .Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		state.Resources.AddBalance("points", 1000);
		economy.Generators[0].Costs.at("points") = Curve{"1000000"};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .TimeLimit = OneSecond * 10,
			.Maximize = TimeLimitMeasure::Balance, .Targets = {{"points", 1000000}}};
		// One drill returns about t^2 / 2 points, so 1000 points take about 45 seconds.
		auto result = RunEventSimulation(economy, state, options, StrategyKind::ExtendedOpportunist, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->FinalState.Generators[1].Count, 0u);
		options.TimeLimit = OneSecond * 100;
		result = RunEventSimulation(economy, state, options, StrategyKind::ExtendedOpportunist, 0);
		ASSERT_TRUE(result) << result.error();
		EXPECT_GT(result->FinalState.Generators[1].Count, 0u);
	}

	TEST(GeneratorChainTest, HillClimbReplaysAndImprovesChainPurchases) {
		auto economy = Chain();
		economy.Generators[0].Costs.at("points") = Curve{"10 * 1.5 ^ x"};
		SimulationState state{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		SimulationOptions options{.Goal = SimulationGoal::TimeLimit, .TimeLimit = OneSecond * 120,
			.Maximize = TimeLimitMeasure::Balance, .Targets = {{"points", 1000000}}};
		auto source = RunEventSimulation(economy, state, options, StrategyKind::Greedy, 0);
		ASSERT_TRUE(source) << source.error();
		std::vector<size_t> sequence;
		for(auto& action : source->Actions) sequence.push_back(action.GeneratorIndex);
		auto result = RunHillClimb(economy, state, options, sequence);
		ASSERT_TRUE(result && *result) << result.error();
		EXPECT_GE((*result)->Best.Samples.back().Resources.at("points").Balance, source->Samples.back().Resources.at("points").Balance);
	}

	TEST(GeneratorChainTest, TextFormatRoundTripsProducedGenerator) {
		std::stringstream stream;
		SerializeGenerators(Chain(), stream);
		auto loaded = DeserializeGenerators(stream);
		EXPECT_EQ(loaded.Generators[1].Produces, "Miners");
		EXPECT_TRUE(loaded.Generators[1].OutputResource.empty());
	}
}
