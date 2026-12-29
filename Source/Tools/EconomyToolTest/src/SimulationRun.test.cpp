#include <EconomyTool/Ui/SimulationRun.h>
#include <gtest/gtest.h>

#include <chrono>
#include <limits>
#include <thread>

using namespace EconomyTool::Ui;

namespace {
	GE::Economy Farm() {
		return {.Name = "Example", .Generators = {{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"},
			.Costs = {{"food", GE::Curve{"2 + x"}}}, .TimePerIncome = OneSecond}}};
	}

	TEST(SimulationRunTest, LabelsRunsBySavedIdAndStrategy) {
		SimulationRun run;
		EXPECT_EQ(RunLabel(run, 4, 0), "Run 4: Greedy");
		run.HillClimb = HillClimbStats{};
		EXPECT_EQ(RunLabel(run, 4, 0), "Run 4: Greedy + Hill climb");
		run.HillClimb->Execution.Mode = GE::HillClimbMode::ForwardPass;
		EXPECT_EQ(RunLabel(run, 4, 0), "Run 4: Greedy + Forward pass");
		run.Inputs.Strategy = GE::StrategyKind::Lookahead;
		run.Inputs.LookaheadDepth = 3;
		run.HillClimb.reset();
		EXPECT_EQ(RunLabel(run, 3, 0), "Run 3: Lookahead 3");
		run.Inputs.Strategy = GE::StrategyKind::Random;
		EXPECT_EQ(RunLabel(run, std::nullopt, 1), "Run unsaved 2: Random");
		run.Options.Targets = {{"Stone", 100}};
		EXPECT_EQ(ObjectivePlotLabel(run, 2, 0, "Stone"), "Run 2: Random");
		run.Options.Targets.emplace("Wood", 100);
		EXPECT_EQ(ObjectivePlotLabel(run, 2, 0, "Stone"), "Run 2: Random: Stone");
		EXPECT_EQ(ObjectivePlotLabel(run, 2, 0, "Wood"), "Run 2: Random: Wood");
	}

	TEST(SimulationRunTest, ScoresHumanPlayAgainstBestAiRun) {
		SimulationRun ai;
		ai.Options.Targets = {{"food", 100}};
		ai.Options.Maximize = GE::TimeLimitMeasure::Balance;
		ai.Result.Samples.push_back({.Resources = {{"food", {.Balance = 200}}}});
		auto human = ai;
		human.Human = HumanRun{.Score = {{"food", 50}}};
		std::vector<SimulationRun> runs{ai, human};
		EXPECT_EQ(PercentOfBest(human, runs), 25);
		human.Human->Score.clear(); // Older saves only have the replay.
		EXPECT_EQ(PercentOfBest(human, runs), 100);
		EXPECT_FALSE(PercentOfBest(human, std::vector{human}));
		human.Options.Goal = GE::SimulationGoal::ResourceBalance;
		EXPECT_FALSE(PercentOfBest(human, runs));
	}

	TEST(SimulationRunTest, ReplaysHumanOrderWithoutClickTiming) {
		SimulationInputs inputs{.TimeLimitSeconds = 10, .MaxActions = 3,
			.Balances = {{"food", 3}}, .Generators = {{.Count = 1}}, .Targets = {{"food", 100}}};
		HumanRun human{.Purchases = {0, 0}, .Elapsed = BaseTime{8000}};
		auto result = ReplayHuman(Farm(), inputs, human);
		ASSERT_TRUE(result) << result.error();
		ASSERT_TRUE(result->Human);
		EXPECT_EQ(result->Human->Purchases, human.Purchases);
		EXPECT_EQ(result->Human->Elapsed, BaseTime{8000});
		ASSERT_EQ(result->Result.Actions.size(), 2);
		EXPECT_EQ(result->Result.Actions[0].Elapsed, ZeroTime);
		EXPECT_LT(result->Result.Actions[1].Elapsed, human.Elapsed);
		EXPECT_EQ(RunLabel(*result, 2, 0), "Run 2: Human");
		result->HillClimb = HillClimbStats{};
		EXPECT_EQ(RunLabel(*result, 2, 0), "Run 2: Human + Hill climb");
		human.Purchases = {1};
		EXPECT_FALSE(ReplayHuman(Farm(), inputs, human));
	}

	TEST(SimulationRunTest, PreservesRecordedPurchasesWhenReplayEndsAtGoal) {
		SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 10,
			.Balances = {{"food", 3}}, .Generators = {{.Count = 1}}, .Targets = {{"food", 3}}};
		HumanRun human{.Purchases = {0, 0}, .Elapsed = BaseTime{1000}};
		auto result = ReplayHuman(Farm(), inputs, human);
		ASSERT_TRUE(result) << result.error();
		EXPECT_TRUE(result->Result.Actions.empty());
		ASSERT_TRUE(result->Human);
		EXPECT_EQ(result->Human->Purchases, human.Purchases);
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
		changed.Strategy = GE::StrategyKind::Lookahead;
		changed.LookaheadDepth = 2;
		ClearRunsIfSettingsChanged(original, changed, runs);
		EXPECT_EQ(runs.size(), 3);
		auto lookahead = RunSimulation(Farm(), changed);
		ASSERT_TRUE(lookahead) << lookahead.error();
		EXPECT_EQ(lookahead->Inputs.LookaheadDepth, 2);
		changed.LookaheadDepth = 0;
		EXPECT_FALSE(RunSimulation(Farm(), changed));
		changed.LookaheadDepth = static_cast<int>(GE::MaxLookaheadDepth) + 1;
		EXPECT_FALSE(RunSimulation(Farm(), changed));

		auto verify = [&](const SimulationInputs& input) {
			std::vector<SimulationRun> existing{*result, *result};
			ClearRunsIfSettingsChanged(original, input, existing);
			EXPECT_TRUE(existing.empty());
		};
		changed = original; changed.Goal = GE::SimulationGoal::ResourceIncome; verify(changed);
		changed = original; changed.TimeLimitSeconds = 6; verify(changed);
		changed = original; changed.Maximize = GE::TimeLimitMeasure::Balance; verify(changed);
		changed = original; changed.MaxActions++; verify(changed);
		changed = original; changed.MaxEvents++; verify(changed);
		changed = original; changed.Balances["food"] = 3; verify(changed);
		changed = original; changed.Generators[0].Count++; verify(changed);
		changed = original; changed.Generators[0].PayoutElapsedSeconds = 0.5; verify(changed);
		changed = original; changed.Targets["food"] = 4; verify(changed);
		changed = original; changed.Targets["wood"] = 4; verify(changed);
		changed = original; changed.Targets.clear(); verify(changed);
	}

	TEST(SimulationRunTest, BackgroundWorkerCompletesCancelsAndCanRestart) {
		SimulationInputs inputs{.TimeLimitSeconds = 5, .Generators = {{.Count = 1}}, .Targets = {{"food", 1}}};
		BackgroundSimulation worker;
		auto wait = [&]() {
			std::optional<BackgroundSimulationResult> result;
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
			while(!(result = worker.Poll()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
			return result;
		};
		worker.Start(Farm(), inputs);
		EXPECT_TRUE(worker.Running());
		EXPECT_THROW(worker.Start(Farm(), inputs), std::logic_error);
		auto complete = wait();
		ASSERT_TRUE(complete);
		ASSERT_TRUE(*complete) << complete->error();
		ASSERT_TRUE(**complete);
		EXPECT_NE((**complete)->Result.Stop, GE::SimulationStop::Cancelled);
		EXPECT_FALSE(worker.Running());
		auto longInputs = inputs;
		longInputs.TimeLimitSeconds = 1000000;
		longInputs.MaxEvents = 1000000;
		auto economy = Farm();
		economy.Generators[0].Costs = {{"crystal", GE::Curve{"1"}}};
		worker.Start(economy, longInputs);
		worker.Cancel();
		auto cancelled = wait();
		ASSERT_TRUE(cancelled);
		ASSERT_TRUE(*cancelled) << cancelled->error();
		EXPECT_FALSE(**cancelled);
		worker.Start(Farm(), inputs);
		worker.ShutDown();
		EXPECT_FALSE(worker.Running());
	}

	TEST(SimulationRunTest, OptimizesPreviousAndOptimizedRuns) {
		SimulationInputs inputs{.TimeLimitSeconds = 5, .Generators = {{.Count = 1}}, .Targets = {{"food", 1}}};
		auto original = RunSimulation(Farm(), inputs);
		ASSERT_TRUE(original) << original.error();
		BackgroundSimulation worker;
		for(int pass = 0; pass < 2; ++pass) {
			worker.StartHillClimb(*original, {.Workers = 2, .BatchSize = 3});
			std::optional<BackgroundSimulationResult> completed;
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
			while(!(completed = worker.Poll()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
			ASSERT_TRUE(completed);
			ASSERT_TRUE(*completed) << completed->error();
			ASSERT_TRUE(**completed);
			ASSERT_TRUE((**completed)->HillClimb);
			EXPECT_TRUE((**completed)->HillClimb->Converged);
			EXPECT_GT((**completed)->HillClimb->CompletedPasses, 0);
			EXPECT_GT((**completed)->HillClimb->Evaluations, 0);
			EXPECT_EQ((**completed)->HillClimb->Execution.Workers, 2);
			EXPECT_EQ((**completed)->HillClimb->Execution.BatchSize, 3);
			EXPECT_GE((**completed)->Result.Samples.back().Resources.at("food").Income, original->Result.Samples.back().Resources.at("food").Income);
			*original = std::move(***completed);
		}
	}

	TEST(SimulationRunTest, BackgroundForwardPassKeepsHumanProvenanceAndPassBudget) {
		auto economy = Farm();
		economy.Generators[0].Costs = {{"food", GE::Curve{"0"}}};
		SimulationInputs inputs{.TimeLimitSeconds = 2, .MaxActions = 6, .Generators = {{.Count = 1}}, .Targets = {{"food", 0}}};
		auto source = ReplayHuman(economy, inputs, {.Purchases = {0, 0}, .Elapsed = OneSecond});
		ASSERT_TRUE(source) << source.error();
		BackgroundSimulation worker;
		worker.StartHillClimb(*source, {.Workers = 2, .Mode = GE::HillClimbMode::ForwardPass, .MaxPasses = 1});
		std::optional<BackgroundSimulationResult> completed;
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		while(!(completed = worker.Poll()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
		ASSERT_TRUE(completed);
		ASSERT_TRUE(*completed) << completed->error();
		ASSERT_TRUE(**completed);
		auto& run = ***completed;
		ASSERT_TRUE(run.HillClimb);
		EXPECT_EQ(run.HillClimb->Execution.Mode, GE::HillClimbMode::ForwardPass);
		EXPECT_EQ(run.HillClimb->Execution.MaxPasses, 1);
		EXPECT_EQ(run.HillClimb->CompletedPasses, 1);
		EXPECT_FALSE(run.HillClimb->Converged);
		EXPECT_EQ(run.Result.Actions.size(), 5);
		ASSERT_TRUE(run.HillClimb->SourceActions);
		EXPECT_EQ(run.HillClimb->SourceActions->size(), 2);
		EXPECT_EQ(run.HillClimb->SourceElapsed, source->Result.Elapsed);
		ASSERT_TRUE(run.Human);
		EXPECT_EQ(run.Human->Purchases, source->Human->Purchases);
	}

	TEST(SimulationRunTest, InterruptedHillClimbReturnsCompletedBaseline) {
		auto economy = Farm();
		economy.Generators[0].Costs = {{"food", GE::Curve{"0"}}};
		SimulationInputs inputs{.TimeLimitSeconds = 1000000, .MaxActions = 10, .MaxEvents = 1000000,
			.Generators = {{.Count = 1}}, .Targets = {{"food", 0}}};
		auto original = RunSimulation(economy, inputs);
		ASSERT_TRUE(original) << original.error();
		ASSERT_EQ(original->Result.Actions.size(), 10);
		BackgroundSimulation worker;
		worker.StartHillClimb(*original, {.Workers = 4, .BatchSize = 1});
		std::optional<GE::HillClimbProgress> progress;
		auto progressDeadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		while((!(progress = worker.Progress()) || !progress->BaselineReady) && std::chrono::steady_clock::now() < progressDeadline) std::this_thread::yield();
		ASSERT_TRUE(progress);
		ASSERT_TRUE(progress->BaselineReady);
		EXPECT_EQ(progress->CompletedPasses, 0);
		EXPECT_EQ(progress->Total, 21);
		EXPECT_LE(progress->Evaluated, progress->Total);
		ASSERT_FALSE(worker.Poll());
		auto completed = worker.ShutDown();
		ASSERT_TRUE(completed);
		ASSERT_TRUE(*completed) << completed->error();
		ASSERT_TRUE(**completed);
		ASSERT_TRUE((**completed)->HillClimb);
		EXPECT_FALSE((**completed)->HillClimb->Converged);
		EXPECT_EQ((**completed)->Result.Actions.size(), 10);
		EXPECT_EQ((**completed)->Result.Stop, GE::SimulationStop::ActionLimit);
		EXPECT_FALSE(worker.Progress());
		worker.Start(economy, inputs);
		EXPECT_FALSE(worker.Progress());
		worker.ShutDown();
		EXPECT_FALSE(worker.Progress());
	}

	TEST(SimulationRunTest, CancelsRunningLookaheadWithoutPartialResults) {
		auto economy = Farm();
		economy.Generators[0].Costs = {{"crystal", GE::Curve{"1"}}};
		SimulationInputs inputs{.TimeLimitSeconds = 1000000, .Strategy = GE::StrategyKind::Lookahead, .LookaheadDepth = 2,
			.MaxEvents = 1000000, .Generators = {{.Count = 1}}, .Targets = {{"food", 0}}};
		BackgroundSimulation worker;
		worker.Start(economy, inputs);
		std::this_thread::sleep_for(std::chrono::milliseconds{10});
		ASSERT_FALSE(worker.Poll());
		worker.Cancel();
		std::optional<BackgroundSimulationResult> result;
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		while(!(result = worker.Poll()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
		ASSERT_TRUE(result);
		ASSERT_TRUE(*result) << result->error();
		EXPECT_FALSE(**result);
	}

	TEST(SimulationRunTest, BackgroundWorkerReportsRunErrors) {
		SimulationInputs inputs;
		BackgroundSimulation worker;
		worker.Start(Farm(), inputs);
		std::optional<BackgroundSimulationResult> result;
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		while(!(result = worker.Poll()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
		ASSERT_TRUE(result);
		ASSERT_FALSE(*result);
		EXPECT_NE(result->error().find("target"), std::string::npos);
	}

	TEST(SimulationRunTest, ShutdownReturnsWorkerError) {
		BackgroundSimulation worker;
		EXPECT_FALSE(worker.ShutDown());
		worker.Start(Farm(), {});
		auto result = worker.ShutDown();
		ASSERT_TRUE(result);
		ASSERT_FALSE(*result);
		EXPECT_NE(result->error().find("target"), std::string::npos);
		EXPECT_FALSE(worker.Running());
		EXPECT_FALSE(worker.ShutDown());
	}

	TEST(SimulationRunTest, RecordsProcessingTimeInRunSnapshot) {
		auto economy = Farm();
		economy.Generators[0].Costs = {{"crystal", GE::Curve{"1"}}};
		SimulationInputs inputs{.TimeLimitSeconds = 1000, .Generators = {{.Count = 1}}, .Targets = {{"food", 0}}};
		auto started = std::chrono::steady_clock::now();
		auto run = RunSimulation(economy, inputs);
		auto elapsed = std::chrono::steady_clock::now() - started;
		ASSERT_TRUE(run) << run.error();
		EXPECT_GT(run->ProcessingTime, std::chrono::steady_clock::duration::zero());
		EXPECT_LE(run->ProcessingTime, elapsed);
		EXPECT_EQ(run->Result.Elapsed, OneSecond * 1000);
		auto snapshot = *run;
		EXPECT_EQ(snapshot.ProcessingTime, run->ProcessingTime);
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
