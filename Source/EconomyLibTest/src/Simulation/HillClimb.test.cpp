#include <GE/Simulation/EventSimulation.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <thread>

namespace {
	using namespace GE;

	struct Replay : SimulationStrategy {
		std::span<const size_t> Sequence;
		size_t Position{};
		explicit Replay(std::span<const size_t> sequence) : Sequence(sequence) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate> candidates) override {
			if(Position == Sequence.size()) return std::optional<size_t>{};
			auto index = Sequence[Position++];
			if(std::none_of(candidates.begin(), candidates.end(), [index](const auto& candidate) { return candidate.GeneratorIndex == index; })) {
				Position = Sequence.size();
				return std::optional<size_t>{};
			}
			return std::optional<size_t>{index};
		}
	};

	Economy Example() {
		return {.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"food", Curve{"1"}}}, .TimePerIncome = OneSecond},
			{.Name = "Forest", .OutputResource = "wood", .Income = Curve{"x"}, .Costs = {{"food", Curve{"2"}}}, .TimePerIncome = OneSecond * 2},
			{.Name = "Mine", .OutputResource = "gold", .Income = Curve{"x"}, .Costs = {{"crystal", Curve{"1"}}}, .TimePerIncome = OneSecond}
		}};
	}

	struct Score {
		bool Reached{};
		BaseTime Elapsed{};
		double Progress{};
	};

	Score GetScore(const EventSimulationResult& result, const SimulationOptions& options) {
		Score score{.Reached = options.Goal != SimulationGoal::TimeLimit && result.Stop == SimulationStop::ObjectiveReached, .Elapsed = result.Elapsed};
		for(const auto& [resource, target] : options.Targets) {
			auto& values = result.Samples.back().Resources.at(resource);
			auto value = options.Goal == SimulationGoal::ResourceBalance ? values.Balance : values.Income;
			score.Progress += options.Goal == SimulationGoal::TimeLimit ? value : target > 0 ? std::min(value / target, 1.0) : 1.0;
		}
		return score;
	}

	bool Better(const Score& left, const Score& right) {
		if(left.Reached != right.Reached) return left.Reached;
		if(left.Reached && left.Elapsed != right.Elapsed) return left.Elapsed < right.Elapsed;
		return left.Progress > right.Progress;
	}

	void ExpectSame(const EventSimulationResult& actual, const EventSimulationResult& expected) {
		EXPECT_EQ(actual.Stop, expected.Stop);
		EXPECT_EQ(actual.Elapsed, expected.Elapsed);
		EXPECT_EQ(actual.Events, expected.Events);
		ASSERT_EQ(actual.Actions.size(), expected.Actions.size());
		for(size_t i = 0; i < actual.Actions.size(); ++i) {
			EXPECT_EQ(actual.Actions[i].GeneratorIndex, expected.Actions[i].GeneratorIndex);
			EXPECT_EQ(actual.Actions[i].Elapsed, expected.Actions[i].Elapsed);
		}
		ASSERT_EQ(actual.FinalState.Generators.size(), expected.FinalState.Generators.size());
		for(size_t i = 0; i < actual.FinalState.Generators.size(); ++i) {
			EXPECT_EQ(actual.FinalState.Generators[i].Count, expected.FinalState.Generators[i].Count);
			EXPECT_EQ(actual.FinalState.Generators[i].PayoutElapsed, expected.FinalState.Generators[i].PayoutElapsed);
		}
		auto resources = expected.FinalState.Resources;
		for(const auto& [resource, amount] : resources) EXPECT_DOUBLE_EQ(actual.FinalState.Resources.GetBalance(resource), amount);
		ASSERT_EQ(actual.Samples.size(), expected.Samples.size());
		for(size_t i = 0; i < actual.Samples.size(); ++i) {
			EXPECT_EQ(actual.Samples[i].Elapsed, expected.Samples[i].Elapsed);
			ASSERT_EQ(actual.Samples[i].Resources.size(), expected.Samples[i].Resources.size());
			for(const auto& [resource, values] : expected.Samples[i].Resources) {
				EXPECT_DOUBLE_EQ(actual.Samples[i].Resources.at(resource).Balance, values.Balance);
				EXPECT_DOUBLE_EQ(actual.Samples[i].Resources.at(resource).Income, values.Income);
			}
		}
	}

	TEST(HillClimbTest, MatchesFullReplayOfEveryNeighbor) {
		auto economy = Example();
		SimulationState state{.Generators = {{1, BaseTime{500}}, {}, {}}};
		state.Resources.AddBalance("food", 2);
		std::vector<size_t> sequence{0, 1, 0};
		for(auto goal : {SimulationGoal::TimeLimit, SimulationGoal::ResourceBalance, SimulationGoal::ResourceIncome}) {
			for(size_t limit : {size_t{2}, size_t{10}}) {
				SimulationOptions options{.Goal = goal, .TimeLimit = OneSecond * 5, .MaxActions = limit, .MaxEvents = 100,
					.Targets = {{"food", 8}, {"wood", 2}}};
				Replay replay(sequence);
				auto baseline = RunEventSimulation(economy, state, options, replay);
				ASSERT_TRUE(baseline) << baseline.error();
				std::vector<size_t> purchases;
				for(const auto& action : baseline->Actions) purchases.push_back(action.GeneratorIndex);
				auto expected = *baseline;
				auto score = GetScore(expected, options);
				size_t count = 0;
				auto evaluate = [&](const std::vector<size_t>& candidate) {
					Replay strategy(candidate);
					auto result = RunEventSimulation(economy, state, options, strategy);
					ASSERT_TRUE(result) << result.error();
					++count;
					auto next = GetScore(*result, options);
					if(Better(next, score)) { expected = std::move(*result); score = next; }
				};
				for(size_t pos = 0; pos <= purchases.size(); ++pos) {
					if(pos < purchases.size()) {
						auto candidate = purchases;
						candidate.erase(candidate.begin() + pos);
						evaluate(candidate);
						for(size_t index = 0; index < economy.Generators.size(); ++index) {
							if(index == purchases[pos]) continue;
							candidate = purchases; candidate[pos] = index; evaluate(candidate);
						}
					}
					for(size_t index = 0; index < economy.Generators.size(); ++index) {
						auto candidate = purchases;
						candidate.insert(candidate.begin() + pos, index);
						evaluate(candidate);
					}
				}
				for(auto execution : {HillClimbExecution{}, HillClimbExecution{4, 1}, HillClimbExecution{4, 3}, HillClimbExecution{4, 100}}) {
					auto actual = RunHillClimbPass(economy, state, options, sequence, {}, {}, execution);
					ASSERT_TRUE(actual) << actual.error();
					ASSERT_TRUE(*actual);
					EXPECT_TRUE((**actual).Complete);
					EXPECT_EQ((**actual).Evaluations, count);
					ExpectSame((**actual).Best, expected);
				}
			}
		}
	}

	TEST(HillClimbTest, FindsRemovalAndReplacementImprovements) {
		Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = Curve{"x"}, .Costs = {{"crystal", Curve{"1"}}}, .TimePerIncome = OneSecond},
			{.Name = "Forest", .OutputResource = "wood", .Income = Curve{"x"}, .Costs = {{"food", Curve{"5"}}}, .TimePerIncome = OneSecond}
		}};
		SimulationState state{.Generators = {{1, ZeroTime}, {}}};
		state.Resources.AddBalance("food", 5);
		SimulationOptions options{.Goal = SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 10, .Targets = {{"food", 6}}};
		std::vector<size_t> sequence{1};
		auto removal = RunHillClimbPass(economy, state, options, sequence);
		ASSERT_TRUE(removal) << removal.error();
		ASSERT_TRUE(*removal);
		EXPECT_TRUE((**removal).Improved);
		EXPECT_TRUE((**removal).Best.Actions.empty());
		EXPECT_EQ((**removal).Best.Elapsed, OneSecond);

		economy.Generators[0].Costs = {{"food", Curve{"1"}}};
		economy.Generators[1].OutputResource = "food";
		economy.Generators[1].Income = Curve{"10*x"};
		economy.Generators[1].Costs = {{"food", Curve{"1"}}};
		state = {.Generators = {{}, {}}};
		state.Resources.AddBalance("food", 1);
		options = {.TimeLimit = OneSecond * 2, .MaxActions = 1, .Targets = {{"food", 0}}};
		sequence = {0};
		auto replacement = RunHillClimbPass(economy, state, options, sequence);
		ASSERT_TRUE(replacement) << replacement.error();
		ASSERT_TRUE(*replacement);
		ASSERT_EQ((**replacement).Best.Actions.size(), 1);
		EXPECT_EQ((**replacement).Best.Actions[0].GeneratorIndex, 1);
		EXPECT_DOUBLE_EQ((**replacement).Best.Samples.back().Resources.at("food").Income, 10);
	}

	TEST(HillClimbTest, RepeatsPassesUntilLocalOptimum) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs = {{"food", Curve{"0"}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 2, .MaxActions = 4, .Targets = {{"food", 0}}};
		std::vector<size_t> empty;
		auto result = RunHillClimb(economy, state, options, empty);
		ASSERT_TRUE(result) << result.error();
		ASSERT_TRUE(*result);
		EXPECT_TRUE((**result).Converged);
		EXPECT_EQ((**result).CompletedPasses, 5);
		EXPECT_EQ((**result).Evaluations, 25);
		EXPECT_EQ((**result).Best.Actions.size(), 4);
		EXPECT_DOUBLE_EQ((**result).Best.Samples.back().Resources.at("food").Income, 5);

		std::vector<size_t> optimum(4, 0);
		auto pass = RunHillClimbPass(economy, state, options, optimum);
		ASSERT_TRUE(pass) << pass.error();
		ASSERT_TRUE(*pass);
		EXPECT_TRUE((**pass).Complete);
		EXPECT_FALSE((**pass).Improved);
		ExpectSame((**result).Best, (**pass).Best);
		auto repeated = RunHillClimb(economy, state, options, optimum);
		ASSERT_TRUE(repeated) << repeated.error();
		ASSERT_TRUE(*repeated);
		EXPECT_TRUE((**repeated).Converged);
		EXPECT_EQ((**repeated).CompletedPasses, 1);
		EXPECT_EQ((**repeated).Evaluations, 9);
		ExpectSame((**result).Best, (**repeated).Best);
	}

	TEST(HillClimbTest, ReportsPassProgressAndCancellation) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs = {{"food", Curve{"0"}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 2, .MaxActions = 4, .Targets = {{"food", 0}}};
		std::vector<size_t> empty;
		std::vector<HillClimbProgress> updates;
		auto report = [&](const HillClimbProgress& progress) { updates.push_back(progress); };
		auto result = RunHillClimb(economy, state, options, empty, {}, report);
		ASSERT_TRUE(result) << result.error();
		ASSERT_TRUE(*result);
		ASSERT_FALSE(updates.empty());
		EXPECT_FALSE(updates.front().BaselineReady);
		std::vector<size_t> totals, improvements;
		for(const auto& update : updates) {
			EXPECT_LE(update.Evaluated, update.Total);
			EXPECT_LE(update.Improvements, update.Evaluated);
			if(update.BaselineReady && update.Evaluated == update.Total) {
				EXPECT_EQ(update.CompletedPasses, totals.size());
				totals.push_back(update.Total);
				improvements.push_back(update.Improvements);
				if(update.Improvements) EXPECT_EQ(update.BestChangePosition, 0);
				else EXPECT_FALSE(update.BestChangePosition);
			}
		}
		EXPECT_EQ(totals, (std::vector<size_t>{1, 3, 5, 7, 9}));
		EXPECT_EQ(improvements, (std::vector<size_t>{1, 2, 3, 4, 0}));
		EXPECT_EQ((**result).Evaluations, 25);

		std::stop_source source;
		auto cancel = [&](const HillClimbProgress& progress) {
			if(progress.CompletedPasses == 1 && progress.Evaluated == 2) source.request_stop();
		};
		auto interrupted = RunHillClimb(economy, state, options, empty, source.get_token(), cancel);
		ASSERT_TRUE(interrupted) << interrupted.error();
		ASSERT_TRUE(*interrupted);
		EXPECT_FALSE((**interrupted).Converged);
		EXPECT_EQ((**interrupted).CompletedPasses, 1);
		EXPECT_EQ((**interrupted).Evaluations, 3);
		EXPECT_EQ((**interrupted).Best.Actions.size(), 2);
	}

	TEST(HillClimbTest, ParallelSearchReportsProgressAndMatchesSerial) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs = {{"food", Curve{"0"}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 2, .MaxActions = 8, .Targets = {{"food", 0}}};
		std::vector<size_t> empty;
		auto serial = RunHillClimb(economy, state, options, empty);
		ASSERT_TRUE(serial) << serial.error();
		ASSERT_TRUE(*serial);
		EXPECT_EQ(HillClimbExecution{}.BatchSize, 5);
		for(size_t batch : {size_t{1}, size_t{3}, size_t{5}, size_t{100}}) {
			std::vector<HillClimbProgress> updates;
			auto callingThread = std::this_thread::get_id();
			auto report = [&](const HillClimbProgress& progress) {
				EXPECT_EQ(std::this_thread::get_id(), callingThread);
				updates.push_back(progress);
			};
			auto parallel = RunHillClimb(economy, state, options, empty, {}, report, {4, batch});
			ASSERT_TRUE(parallel) << parallel.error();
			ASSERT_TRUE(*parallel);
			EXPECT_TRUE((**parallel).Converged);
			EXPECT_EQ((**parallel).CompletedPasses, (**serial).CompletedPasses);
			EXPECT_EQ((**parallel).Evaluations, (**serial).Evaluations);
			ExpectSame((**parallel).Best, (**serial).Best);
			ASSERT_FALSE(updates.empty());
			EXPECT_EQ(updates.back().Evaluated, updates.back().Total);
			EXPECT_EQ(updates.back().CompletedPasses + 1, (**parallel).CompletedPasses);
			for(const auto& update : updates) {
				EXPECT_LE(update.Evaluated, update.Total);
				EXPECT_LE(update.Improvements, update.Evaluated);
			}
		}
		EXPECT_FALSE(RunHillClimb(economy, state, options, empty, {}, {}, {0, 1}));
		EXPECT_FALSE(RunHillClimb(economy, state, options, empty, {}, {}, {2, 0}));
	}

	TEST(HillClimbTest, ParallelCancellationAndErrorsArePropagated) {
		auto economy = Example();
		economy.Generators.resize(1);
		economy.Generators[0].Costs = {{"food", Curve{"0"}}};
		SimulationState state{.Generators = {{1, ZeroTime}}};
		SimulationOptions options{.TimeLimit = OneSecond * 2, .MaxActions = 100, .Targets = {{"food", 0}}};
		std::vector<size_t> sequence(50, 0);
		std::stop_source source;
		auto report = [&](const HillClimbProgress& progress) {
			if(progress.BaselineReady && progress.Evaluated > 0) source.request_stop();
		};
		auto result = RunHillClimbPass(economy, state, options, sequence, source.get_token(), report, {4, 1});
		ASSERT_TRUE(result) << result.error();
		ASSERT_TRUE(*result);
		EXPECT_FALSE((**result).Complete);
		EXPECT_GT((**result).Evaluations, 0);
		EXPECT_GE((**result).Best.Actions.size(), sequence.size());

		economy.Generators[0].PayoutIntervalMultiplier.SetExpression("2 - x");
		economy.Generators.push_back({.Name = "Blocked", .OutputResource = "stone", .Costs = {{"crystal", Curve{"1"}}}});
		state.Generators.push_back({});
		auto failed = RunHillClimbPass(economy, state, options, {}, {}, {}, {4, 1});
		ASSERT_FALSE(failed);
		EXPECT_NE(failed.error().find("interval"), std::string::npos);
	}

	TEST(HillClimbTest, HandlesEmptyUnreachableAndCancelledSequences) {
		auto economy = Example();
		SimulationState state{.Generators = {{1, ZeroTime}, {}, {}}};
		SimulationOptions options{.TimeLimit = OneSecond * 5, .Targets = {{"food", 0}}};
		std::vector<size_t> empty;
		auto inserted = RunHillClimbPass(economy, state, options, empty);
		ASSERT_TRUE(inserted) << inserted.error();
		ASSERT_TRUE(*inserted);
		ASSERT_EQ((**inserted).Best.Actions.size(), 1);
		EXPECT_EQ((**inserted).Best.Actions[0].GeneratorIndex, 0);
		EXPECT_EQ((**inserted).Evaluations, economy.Generators.size());
		std::vector<size_t> unreachable{2, 0};
		auto stopped = RunHillClimbPass(economy, state, options, unreachable);
		ASSERT_TRUE(stopped) << stopped.error();
		ASSERT_TRUE(*stopped);
		ExpectSame((**stopped).Best, (**inserted).Best);
		std::vector<size_t> invalid{3};
		EXPECT_FALSE(RunHillClimbPass(economy, state, options, invalid));
		std::stop_source source;
		source.request_stop();
		auto cancelled = RunHillClimbPass(economy, state, options, empty, source.get_token());
		ASSERT_TRUE(cancelled) << cancelled.error();
		EXPECT_FALSE(*cancelled);
		auto cancelledSearch = RunHillClimb(economy, state, options, empty, source.get_token());
		ASSERT_TRUE(cancelledSearch) << cancelledSearch.error();
		EXPECT_FALSE(*cancelledSearch);
		EXPECT_FALSE(RunHillClimb(economy, state, options, invalid));
	}
}
