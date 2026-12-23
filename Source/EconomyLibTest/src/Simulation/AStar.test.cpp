#include <GE/Simulation/EventSimulation.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <thread>

namespace {
	using namespace GE;

	class Replay : public SimulationStrategy {
	public:
		std::vector<size_t> Sequence;
		size_t Position{};
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override {
			return Position < Sequence.size() ? std::optional{Sequence[Position++]} : std::nullopt;
		}
	};

	Economy Example() {
		return {.Generators = {
			{.Name = "A", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"2 * 1.2 ^ x"}}}},
			{.Name = "B", .OutputResource = "food", .Income = Curve{"3 * x ^ 2"}, .Costs = {{"food", Curve{"8 * 1.3 ^ x"}}},
				.Thresholds = {{.Index = 2, .IncomeMultiplier = 2}}}
		}};
	}

	TEST(AStarTest, MatchesExhaustivePurchasePathsWithDiscreteAndMixedPayouts) {
		for(bool mixed : {false, true}) for(double balance : {0.0, 3.0, 12.0}) {
			auto economy = Example();
			SimulationState state{.Generators = {{1, ZeroTime}, {}}};
			if(mixed) {
				economy.Generators[0].TimePerIncome = BaseTime{713};
				economy.Generators[1].TimePerIncome = BaseTime{1646};
				state.Generators[0].PayoutElapsed = BaseTime{321};
			}
			state.Resources.AddBalance("food", balance);
			SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
				.MaxActions = 7, .Targets = {{"food", 100}}};
			auto optimum = options.TimeLimit;
			for(size_t length = 0; length <= options.MaxActions; ++length) {
				for(size_t mask = 0; mask < (size_t{1} << length); ++mask) {
					Replay replay;
					for(size_t bit = 0; bit < length; ++bit) replay.Sequence.push_back((mask >> bit) & 1);
					auto run = RunEventSimulation(economy, state, options, replay);
					ASSERT_TRUE(run) << run.error();
					if(run->Stop == SimulationStop::ObjectiveReached) optimum = std::min(optimum, run->Elapsed);
				}
			}
			for(bool heuristic : {false, true}) {
				auto result = RunAStar(economy, state, options, {.UseHeuristic = heuristic, .Neighbors = 0});
				ASSERT_TRUE(result) << result.error();
				ASSERT_TRUE(result->AStar);
				EXPECT_TRUE(result->AStar->Optimal) << result->AStar->Stop;
				EXPECT_EQ(result->Elapsed, optimum);
				EXPECT_LE(result->AStar->InitialLowerBound, optimum);
				EXPECT_EQ(result->AStar->LowerBound, optimum);
				Replay replay;
				for(auto& action : result->Actions) replay.Sequence.push_back(action.GeneratorIndex);
				auto checked = RunEventSimulation(economy, state, options, replay);
				ASSERT_TRUE(checked);
				EXPECT_EQ(checked->Elapsed, result->Elapsed);
				EXPECT_EQ(checked->Events, result->Events);
				ASSERT_EQ(checked->Actions.size(), result->Actions.size());
				for(size_t i = 0; i < checked->Actions.size(); ++i)
					EXPECT_EQ(checked->Actions[i].Elapsed, result->Actions[i].Elapsed);
			}
		}
	}

	TEST(AStarTest, RestrictedNeighborsMatchEnumeratedPathsAndKeepUnrestrictedIncumbent) {
		auto economy = Example();
		economy.Generators.push_back({.Name = "C", .OutputResource = "food", .Income = Curve{"15*x"},
			.Costs = {{"food", Curve{"15 * 1.2 ^ x"}}}});
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
			.MaxActions = 6, .Targets = {{"food", 100}}};
		for(double balance : {0.0, 20.0}) {
			state.Resources = Wallet{};
			state.Resources.AddBalance("food", balance);
			auto incumbent = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0);
			ASSERT_TRUE(incumbent);
			for(size_t neighbors : {2u, 3u}) {
				SCOPED_TRACE(::testing::Message() << "balance=" << balance << " neighbors=" << neighbors);
				auto expected = incumbent->Stop == SimulationStop::ObjectiveReached ? incumbent->Elapsed : options.TimeLimit;
				std::vector<size_t> bestSequence;
				size_t combinations = 1;
				for(size_t length = 0; length <= options.MaxActions; ++length, combinations *= 3) {
					for(size_t path = 0; path < combinations; ++path) {
						Replay replay;
						auto digits = path;
						bool allowed = true;
						for(size_t k = 0; k < length; ++k, digits /= 3) {
							auto next = digits % 3;
							if(k) {
								auto last = replay.Sequence.back();
								auto first = neighbors == 3 && last ? last - 1 : last;
								if(next < first || next > last + 1) allowed = false;
							}
							replay.Sequence.push_back(next);
						}
						if(!allowed) continue;
						auto run = RunEventSimulation(economy, state, options, replay);
						ASSERT_TRUE(run);
						if(run->Stop == SimulationStop::ObjectiveReached && run->Elapsed < expected) {
							expected = run->Elapsed;
							bestSequence = replay.Sequence;
						}
					}
				}
				auto run = RunAStar(economy, state, options, {.Neighbors = neighbors});
				ASSERT_TRUE(run) << run.error();
				ASSERT_TRUE(run->AStar);
				EXPECT_EQ(run->Stop, SimulationStop::ObjectiveReached);
				EXPECT_EQ(run->Elapsed, expected) << ::testing::PrintToString(bestSequence);
				auto dijkstra = RunAStar(economy, state, options, {.UseHeuristic = false, .Neighbors = neighbors});
				ASSERT_TRUE(dijkstra);
				EXPECT_EQ(dijkstra->Stop, SimulationStop::ObjectiveReached);
				EXPECT_EQ(dijkstra->Elapsed, expected);
				EXPECT_FALSE(run->AStar->Optimal);
				EXPECT_EQ(run->AStar->Stop, "Restricted search complete");
				EXPECT_EQ(run->AStar->Neighbors, neighbors);
				if(incumbent->Stop != SimulationStop::ObjectiveReached || run->Elapsed < incumbent->Elapsed) {
					for(size_t k = 1; k < run->Actions.size(); ++k) {
						auto last = run->Actions[k - 1].GeneratorIndex, next = run->Actions[k].GeneratorIndex;
						EXPECT_LE(next, last + 1);
						EXPECT_GE(next, neighbors == 3 && last ? last - 1 : last);
					}
				}
			}
		}
		EXPECT_FALSE(RunAStar(economy, state, options, {.Neighbors = 1}));
		EXPECT_FALSE(RunAStar(economy, state, options, {.Neighbors = 4}));
	}

	TEST(AStarTest, HandlesLimitsFreePurchasesAndCancellationWithoutFalseProofs) {
		auto economy = Example();
		SimulationState state{.Generators = {{1, ZeroTime}, {}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
			.MaxActions = 20, .Targets = {{"food", 100}}};
		auto baseline = RunEventSimulation(economy, state, options, StrategyKind::Opportunist, 0);
		ASSERT_TRUE(baseline);
		auto limited = RunAStar(economy, state, options, {.MaxNodes = 1});
		ASSERT_TRUE(limited) << limited.error();
		ASSERT_TRUE(limited->AStar);
		EXPECT_EQ(limited->AStar->Stop, "Node limit");
		EXPECT_FALSE(limited->AStar->Optimal);
		EXPECT_EQ(limited->AStar->Stored, 1u);
		EXPECT_LE(limited->Elapsed, baseline->Elapsed);
		auto timed = RunAStar(economy, state, options, {.Seconds = 1e-9});
		ASSERT_TRUE(timed);
		EXPECT_FALSE(timed->AStar->Optimal);
		EXPECT_EQ(timed->AStar->Stop, "Time limit");
		std::stop_source stop;
		stop.request_stop();
		auto cancelled = RunAStar(economy, state, options, {}, stop.get_token());
		ASSERT_TRUE(cancelled);
		EXPECT_EQ(cancelled->Stop, SimulationStop::Cancelled);
		EXPECT_TRUE(cancelled->Actions.empty());
		auto longOptions = options;
		longOptions.Targets["food"] = 1e12;
		longOptions.TimeLimit = OneSecond * 86400;
		longOptions.MaxActions = 1000;
		std::stop_source duringSearch;
		std::jthread cancel([&] {
			std::this_thread::sleep_for(std::chrono::milliseconds{10});
			duringSearch.request_stop();
		});
		cancelled = RunAStar(economy, state, longOptions, {}, duringSearch.get_token());
		ASSERT_TRUE(cancelled);
		EXPECT_EQ(cancelled->Stop, SimulationStop::Cancelled);
		EXPECT_TRUE(cancelled->Actions.empty());
		for(auto& generator : economy.Generators) generator.Costs.at("food") = Curve{"0"};
		options.MaxActions = 4;
		auto free = RunAStar(economy, state, options, {.Neighbors = 0});
		ASSERT_TRUE(free) << free.error();
		EXPECT_TRUE(free->AStar->Optimal);
		EXPECT_LT(free->Actions.size(), options.MaxActions);
		options.MaxEvents = 1;
		auto events = RunAStar(economy, state, options);
		ASSERT_TRUE(events);
		EXPECT_LE(events->Events, options.MaxEvents);
		EXPECT_FALSE(events->AStar->Optimal);
		EXPECT_EQ(events->AStar->Stop, "Exhausted");
		options.Targets["food"] = 0;
		auto done = RunAStar(economy, state, options, {.Neighbors = 0});
		ASSERT_TRUE(done);
		EXPECT_TRUE(done->AStar->Optimal);
		EXPECT_EQ(done->Elapsed, ZeroTime);
	}

	TEST(AStarTest, RejectsUnsafeHeuristicAssumptions) {
		SimulationState state{.Generators = {{1, ZeroTime}, {}}};
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 100,
			.MaxActions = 20, .Targets = {{"food", 100}}};
		auto economy = Example();
		economy.Generators[0].Income = Curve{"x + B_Count"};
		EXPECT_FALSE(RunAStar(economy, state, options));
		economy = Example();
		economy.Generators[1].Income = Curve{"100 / (x + 1)"};
		EXPECT_FALSE(RunAStar(economy, state, options));
		economy = Example();
		economy.Generators[1].PayoutIntervalMultiplier = Curve{"1 + x"};
		EXPECT_FALSE(RunAStar(economy, state, options));
		economy = Example();
		EXPECT_FALSE(RunAStar(economy, state, options, {.MaxNodes = 0}));
		EXPECT_FALSE(RunAStar(economy, state, options, {.Seconds = -1}));
		options.Goal = SimulationGoal::TimeLimit;
		EXPECT_FALSE(RunAStar(economy, state, options));
	}
}
