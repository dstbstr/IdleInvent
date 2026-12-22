#include <EconomyTool/Generation.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <GE/Economy/GeneratorMarshaller.h>
#include <gtest/gtest.h>

#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>

using namespace EconomyTool;

namespace {
	Ui::Scenario Example() {
		GE::Economy economy{.Name = "Generation test", .Generators = {
			{.Name = "Students", .OutputResource = "clicks", .Income = GE::Curve{"x ^ 2"},
				.Costs = {{"clicks", GE::Curve{"5 * 1.15 ^ x"}}}, .TimePerIncome = OneSecond},
			{.Name = "Classes", .OutputResource = "clicks", .Income = GE::Curve{"10 * x ^ 2"},
				.Costs = {{"clicks", GE::Curve{"50 * 1.15 ^ x"}}}, .TimePerIncome = OneSecond}}};
		economy.Generators[0].Costs.at("clicks").Thresholds = {{3, 2}};
		return {"Reach 100", economy, {.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 120,
			.Generators = {{.Count = 1}, {}}, .Targets = {{"clicks", 100}}}};
	}

	GenerationSettings Settings() {
		return {.Seed = 42, .Starts = 2, .Variations = 3, .Keep = 3, .Finalists = 3, .VaryIncome = false, .Distinct = true,
			.MutationPercent = 30, .Strategy = GE::StrategyKind::Greedy, .LookaheadDepth = 1,
			.MaxPasses = 3, .StalledPasses = 3, .OptimizerPasses = 1, .SearchSeconds = 30, .OptimizerSeconds = 10, .Workers = 1};
	}

	FitnessTargets Targets() {
		return {.PurchaseWait = {1, 5, 2, 5}, .StreakLength = {1, 3, 1, 3}, .CompletionTime = {10, 20, 8, 20},
			.OptimizationGain = {0, 100, 1, 100}};
	}

	std::string Text(const GE::Economy& economy) { std::ostringstream text; GE::SerializeGenerators(economy, text); return text.str(); }
}

TEST(GenerationTest, PreservesShapesResourcesThresholdsAndOriginalAndRanksRescoredCandidates) {
	auto scenario = Example();
	auto original = Text(scenario.Economy);
	size_t reports = 0;
	auto result = GenerateEconomies(scenario, Targets(), Settings(), {}, [&](const GenerationProgress& progress) {
		++reports;
		EXPECT_LE(progress.Kept, 3u);
	});
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty());
	EXPECT_LE(result->Candidates.size(), 3u);
	EXPECT_EQ(result->Passes, 3u);
	EXPECT_EQ(result->Evaluated, 19u);
	EXPECT_EQ(result->Stop, "Pass limit");
	EXPECT_TRUE(result->BaselineScore);
	EXPECT_GT(reports, 0u);
	EXPECT_EQ(Text(scenario.Economy), original);
	double previous = 2;
	for(auto& candidate : result->Candidates) {
		EXPECT_LE(candidate.Fitness.Score, previous);
		previous = candidate.Fitness.Score;
		ASSERT_TRUE(candidate.Optimized);
		EXPECT_TRUE(IsOptimizationOf(*candidate.Optimized, candidate.Source));
		auto rescored = EvaluateFitness(*candidate.Optimized, Targets(), &candidate.Source);
		ASSERT_TRUE(rescored) << rescored.error();
		EXPECT_DOUBLE_EQ(rescored->Score, candidate.Fitness.Score);
		ASSERT_EQ(candidate.Magnitudes.size(), 2u);
		for(size_t i = 0; i < scenario.Economy.Generators.size(); ++i) {
			auto& before = scenario.Economy.Generators[i];
			auto& after = candidate.Source.Economy.Generators[i];
			EXPECT_EQ(after.Name, before.Name);
			EXPECT_EQ(after.OutputResource, before.OutputResource);
			EXPECT_EQ(after.TimePerIncome, before.TimePerIncome);
			EXPECT_EQ(after.Income.GetExpression(), before.Income.GetExpression());
			ASSERT_EQ(after.Costs.size(), before.Costs.size());
			for(double x : {0.0, 3.0, 10.0}) {
				auto vars = Math::VarMap{{"x", x}};
				EXPECT_NEAR(after.Costs.at("clicks").Evaluate(vars), before.Costs.at("clicks").Evaluate(vars) * candidate.Magnitudes[i], 1e-8);
			}
			EXPECT_EQ(after.Costs.at("clicks").Thresholds.size(), before.Costs.at("clicks").Thresholds.size());
		}
	}
	for(size_t i = 0; i < result->Candidates.size(); ++i) {
		for(size_t j = i + 1; j < result->Candidates.size(); ++j) {
			double difference = 0;
			for(size_t k = 0; k < result->Candidates[i].Magnitudes.size(); ++k)
				difference = std::max(difference, std::abs(std::log(result->Candidates[i].Magnitudes[k] / result->Candidates[j].Magnitudes[k])));
			EXPECT_GE(difference, std::log(1.02) - 1e-12);
		}
	}
}

TEST(GenerationTest, ReproducesPassLimitedSearchWithSeedAndCanVaryIncome) {
	auto settings = Settings();
	settings.VaryIncome = true;
	auto first = GenerateEconomies(Example(), Targets(), settings);
	auto second = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(first) << first.error();
	ASSERT_TRUE(second) << second.error();
	ASSERT_EQ(first->Candidates.size(), second->Candidates.size());
	ASSERT_FALSE(first->Candidates.empty());
	for(size_t i = 0; i < first->Candidates.size(); ++i) {
		auto& a = first->Candidates[i];
		auto& b = second->Candidates[i];
		EXPECT_EQ(a.Magnitudes, b.Magnitudes);
		EXPECT_DOUBLE_EQ(a.Fitness.Score, b.Fitness.Score);
		EXPECT_EQ(Text(a.Source.Economy), Text(b.Source.Economy));
		EXPECT_EQ(a.Magnitudes.size(), 4u);
		EXPECT_NE(a.Source.Economy.Generators[0].Income.GetExpression(), Example().Economy.Generators[0].Income.GetExpression());
	}
}

TEST(GenerationTest, ParallelWorkersPreserveSeededResultsAndShareOptimizerBudget) {
	for(auto strategy : {GE::StrategyKind::Greedy, GE::StrategyKind::Random, GE::StrategyKind::Lookahead}) {
		auto settings = Settings();
		settings.Strategy = strategy;
		settings.VaryIncome = true;
		settings.Starts = 1;
		settings.Variations = 7;
		settings.Finalists = 3;
		auto serial = GenerateEconomies(Example(), Targets(), settings);
		ASSERT_TRUE(serial) << serial.error();
		ASSERT_FALSE(serial->Candidates.empty());
		for(auto workers : {2, 8}) {
			settings.Workers = workers;
			auto parallel = GenerateEconomies(Example(), Targets(), settings);
			ASSERT_TRUE(parallel) << parallel.error();
			EXPECT_EQ(parallel->Evaluated, serial->Evaluated);
			EXPECT_EQ(parallel->Rejected, serial->Rejected);
			EXPECT_EQ(parallel->Passes, serial->Passes);
			EXPECT_EQ(parallel->Stop, serial->Stop);
			EXPECT_EQ(parallel->BaselineScore, serial->BaselineScore);
			EXPECT_EQ(parallel->OptimizerEvaluations, serial->OptimizerEvaluations);
			EXPECT_EQ(parallel->OptimizerCompletedPasses, serial->OptimizerCompletedPasses);
			EXPECT_EQ(parallel->OptimizerCompletedPasses, 1 + serial->Passes * 3);
			ASSERT_EQ(parallel->Candidates.size(), serial->Candidates.size());
			for(size_t i = 0; i < serial->Candidates.size(); ++i) {
				auto& a = serial->Candidates[i];
				auto& b = parallel->Candidates[i];
				EXPECT_EQ(a.Magnitudes, b.Magnitudes);
				EXPECT_DOUBLE_EQ(a.Fitness.Score, b.Fitness.Score);
				ASSERT_TRUE(b.Optimized);
				EXPECT_EQ(a.Optimized->Result.Elapsed, b.Optimized->Result.Elapsed);
				ASSERT_EQ(a.Optimized->Result.Actions.size(), b.Optimized->Result.Actions.size());
				for(size_t j = 0; j < a.Optimized->Result.Actions.size(); ++j) {
					EXPECT_EQ(a.Optimized->Result.Actions[j].GeneratorIndex, b.Optimized->Result.Actions[j].GeneratorIndex);
					EXPECT_EQ(a.Optimized->Result.Actions[j].Elapsed, b.Optimized->Result.Actions[j].Elapsed);
				}
				EXPECT_EQ(b.Optimized->HillClimb->Execution.Workers, parallel->Workers / std::min(parallel->Workers, size_t{3}));
			}
		}
	}
}

TEST(GenerationTest, ForwardOptimizerSharesBudgetAndPreservesScoringAndProvenance) {
	auto settings = Settings();
	settings.OptimizerMode = GE::HillClimbMode::ForwardPass;
	settings.OptimizerPasses = 2;
	auto serial = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(serial) << serial.error();
	ASSERT_FALSE(serial->Candidates.empty());
	settings.Workers = 4;
	auto parallel = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(parallel) << parallel.error();
	EXPECT_EQ(parallel->BaselineScore, serial->BaselineScore);
	EXPECT_EQ(parallel->OptimizerEvaluations, serial->OptimizerEvaluations);
	EXPECT_EQ(parallel->OptimizerCompletedPasses, serial->OptimizerCompletedPasses);
	ASSERT_EQ(parallel->Candidates.size(), serial->Candidates.size());
	for(size_t i = 0; i < parallel->Candidates.size(); ++i) {
		auto& candidate = parallel->Candidates[i];
		ASSERT_TRUE(candidate.Optimized);
		ASSERT_TRUE(candidate.Optimized->HillClimb);
		auto& stats = *candidate.Optimized->HillClimb;
		EXPECT_EQ(stats.Execution.Mode, GE::HillClimbMode::ForwardPass);
		EXPECT_EQ(stats.Execution.MaxPasses, 2);
		EXPECT_LE(stats.CompletedPasses, 2);
		EXPECT_EQ(stats.Execution.Workers, parallel->Workers / std::min(parallel->Workers, size_t{3}));
		EXPECT_TRUE(IsOptimizationOf(*candidate.Optimized, candidate.Source));
		auto rescored = EvaluateFitness(*candidate.Optimized, Targets(), &candidate.Source);
		ASSERT_TRUE(rescored) << rescored.error();
		EXPECT_DOUBLE_EQ(rescored->Score, candidate.Fitness.Score);
		EXPECT_EQ(candidate.Magnitudes, serial->Candidates[i].Magnitudes);
		EXPECT_DOUBLE_EQ(candidate.Fitness.Score, serial->Candidates[i].Fitness.Score);
		EXPECT_EQ(candidate.Optimized->Result.Elapsed, serial->Candidates[i].Optimized->Result.Elapsed);
	}
}

TEST(GenerationTest, ParallelProgressCancellationAndRejectionsStayOnTheCoordinator) {
	auto settings = Settings();
	settings.Workers = 4;
	auto thread = std::this_thread::get_id();
	std::stop_source stop;
	size_t evaluated = 0;
	auto partial = GenerateEconomies(Example(), Targets(), settings, stop.get_token(), [&](const GenerationProgress& progress) {
		EXPECT_EQ(std::this_thread::get_id(), thread);
		EXPECT_GE(progress.Evaluated, evaluated);
		evaluated = progress.Evaluated;
		if(progress.Kept > 0) stop.request_stop();
	});
	ASSERT_TRUE(partial) << partial.error();
	EXPECT_EQ(partial->Stop, "Cancelled");
	ASSERT_FALSE(partial->Candidates.empty());
	for(auto& candidate : partial->Candidates) {
		EXPECT_EQ(candidate.Source.Result.Stop, GE::SimulationStop::ObjectiveReached);
		ASSERT_TRUE(candidate.Optimized);
		EXPECT_EQ(candidate.Optimized->Result.Stop, GE::SimulationStop::ObjectiveReached);
		EXPECT_TRUE(EvaluateFitness(*candidate.Optimized, Targets(), &candidate.Source));
	}
	EXPECT_THROW(static_cast<void>(GenerateEconomies(Example(), Targets(), settings, {}, [](const GenerationProgress&) {
		throw std::runtime_error("Progress failure");
	})), std::runtime_error);
	auto invalid = Example();
	invalid.Inputs.MaxActions = 1;
	auto rejected = GenerateEconomies(invalid, Targets(), settings);
	ASSERT_FALSE(rejected);
	EXPECT_NE(rejected.error().find("No valid candidates"), std::string::npos);
	settings.SearchSeconds = 0.02;
	settings.MaxPasses = settings.StalledPasses = 100000;
	settings.Variations = 1000;
	auto started = std::chrono::steady_clock::now();
	auto timed = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(timed) << timed.error();
	EXPECT_EQ(timed->Stop, "Time budget");
	EXPECT_LT(std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(), 2);
}

TEST(GenerationTest, AutomaticAndExplicitWorkerBudgetsAreHardwareBounded) {
	auto hardware = std::max(1u, std::thread::hardware_concurrency());
	auto settings = Settings();
	settings.MaxPasses = 1;
	settings.Variations = settings.Finalists = 1;
	settings.Workers = 0;
	auto automatic = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(automatic) << automatic.error();
	EXPECT_EQ(automatic->Workers, std::max(1u, hardware - 1));
	settings.Workers = std::numeric_limits<int>::max();
	auto capped = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(capped) << capped.error();
	EXPECT_EQ(capped->Workers, hardware);
	EXPECT_EQ(capped->Evaluated, automatic->Evaluated);
	EXPECT_EQ(capped->OptimizerEvaluations, automatic->OptimizerEvaluations);
}

TEST(GenerationTest, ImprovesFitnessWithMagnitudeChangesRatherThanOnlyReturningValidEconomies) {
	auto settings = Settings();
	settings.MutationPercent = 80;
	settings.Variations = 8;
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.OptimizationGain.Weight = 0;
	targets.CompletionTime = {80, 100, 1, 30};
	auto result = GenerateEconomies(Example(), targets, settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_TRUE(result->BaselineScore);
	ASSERT_FALSE(result->Candidates.empty());
	EXPECT_GT(result->Candidates.front().Fitness.Score, *result->BaselineScore + 0.01);
	for(auto& candidate : result->Candidates) {
		ASSERT_TRUE(candidate.Optimized);
		EXPECT_LE(candidate.Optimized->HillClimb->CompletedPasses, 1u);
	}
}

TEST(GenerationTest, RejectsInvalidSettingsProfilesAndUnscorableCandidates) {
	auto settings = Settings();
	settings.Starts = 0;
	EXPECT_FALSE(GenerateEconomies(Example(), Targets(), settings));
	settings = Settings(); settings.MutationPercent = std::numeric_limits<double>::quiet_NaN();
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings = Settings(); settings.OptimizerSeconds = 0;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings = Settings(); settings.LookaheadDepth = 4;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings = Settings(); settings.Workers = -1;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings = Settings(); settings.OptimizerMode = static_cast<GE::HillClimbMode>(99);
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = 0;
	EXPECT_FALSE(GenerateEconomies(Example(), targets, Settings()));
	auto impossible = Example();
	impossible.Inputs.TimeLimitSeconds = 0;
	auto result = GenerateEconomies(impossible, Targets(), Settings());
	ASSERT_FALSE(result);
	EXPECT_NE(result.error().find("No valid candidates"), std::string::npos);
}

TEST(GenerationTest, CancellationTimeLimitAndStallLimitKeepOnlyCompletedCandidates) {
	std::stop_source cancelled;
	cancelled.request_stop();
	auto stopped = GenerateEconomies(Example(), Targets(), Settings(), cancelled.get_token());
	ASSERT_TRUE(stopped);
	EXPECT_EQ(stopped->Stop, "Cancelled");
	EXPECT_TRUE(stopped->Candidates.empty());
	auto settings = Settings();
	settings.SearchSeconds = 1e-9;
	auto timed = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(timed) << timed.error();
	EXPECT_EQ(timed->Stop, "Time budget");
	settings.SearchSeconds = 0.02;
	settings.MaxPasses = settings.StalledPasses = 100000;
	settings.Variations = 1000;
	auto started = std::chrono::steady_clock::now();
	auto active = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(active) << active.error();
	EXPECT_EQ(active->Stop, "Time budget");
	EXPECT_LT(std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(), 2);
	std::stop_source during;
	auto partial = GenerateEconomies(Example(), Targets(), Settings(), during.get_token(), [&](const GenerationProgress& progress) {
		if(progress.Kept > 0) during.request_stop();
	});
	ASSERT_TRUE(partial) << partial.error();
	EXPECT_EQ(partial->Stop, "Cancelled");
	ASSERT_FALSE(partial->Candidates.empty());
	for(auto& candidate : partial->Candidates) EXPECT_EQ(candidate.Source.Result.Stop, GE::SimulationStop::ObjectiveReached);
	settings = Settings(); settings.StalledPasses = 1; settings.MaxPasses = 20;
	auto perfect = Targets();
	perfect.PurchaseWait.Weight = perfect.StreakLength.Weight = perfect.OptimizationGain.Weight = 0;
	perfect.CompletionTime = {0, 120, 1, 120};
	auto stalled = GenerateEconomies(Example(), perfect, settings);
	ASSERT_TRUE(stalled) << stalled.error();
	EXPECT_EQ(stalled->Stop, "No improvement");
	EXPECT_LT(stalled->Passes, 20u);
}

TEST(GenerationTest, SavesPlayableVariationsAndRetriesPartialSavesWithoutDuplicatingRecords) {
	auto root = std::filesystem::temp_directory_path() / ("GenerationFiles_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directory(root);
	auto result = GenerateEconomies(Example(), Targets(), Settings());
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty());
	Ui::EconomyFiles economies(root);
	ASSERT_TRUE(economies.Save(1, Example().Economy, false).Committed);
	auto original = Text(economies.Load(1));
	SavedGenerationCandidate saved;
	SaveGenerationCandidate(root, 1, "Playtest", result->Candidates.front(), saved);
	ASSERT_TRUE(saved.EconomyId);
	EXPECT_EQ(*saved.EconomyId, 1u);
	ASSERT_TRUE(saved.VariationId);
	EXPECT_EQ(*saved.VariationId, 1u);
	ASSERT_TRUE(saved.ScenarioId);
	ASSERT_TRUE(saved.SourceRunId);
	ASSERT_TRUE(saved.OptimizedRunId);
	auto ids = saved;
	SaveGenerationCandidate(root, 1, "Playtest", result->Candidates.front(), saved);
	EXPECT_EQ(saved.EconomyId, ids.EconomyId);
	EXPECT_EQ(saved.VariationId, ids.VariationId);
	EXPECT_EQ(economies.List().size(), 1u);
	EXPECT_EQ(economies.ListVariations(1).size(), 1u);
	EXPECT_EQ(Text(economies.Load(1)), original);
	EXPECT_TRUE(std::filesystem::is_regular_file(root / "1" / "variations" / "1" / "economy.txt"));
	EXPECT_TRUE(Ui::ScenarioFiles(root).ListScenarios(1).empty());
	Ui::ScenarioFiles scenarios(root, saved.VariationId);
	auto runs = scenarios.ListRuns(*saved.EconomyId, *saved.ScenarioId);
	ASSERT_EQ(runs.size(), 2u);
	ASSERT_TRUE(runs.at(*saved.SourceRunId).Value) << runs.at(*saved.SourceRunId).Error;
	ASSERT_TRUE(runs.at(*saved.OptimizedRunId).Value) << runs.at(*saved.OptimizedRunId).Error;
	auto& source = *runs.at(*saved.SourceRunId).Value;
	auto& optimized = *runs.at(*saved.OptimizedRunId).Value;
	EXPECT_TRUE(IsOptimizationOf(optimized, source));
	auto rescored = EvaluateFitness(optimized, Targets(), &source);
	ASSERT_TRUE(rescored) << rescored.error();
	EXPECT_DOUBLE_EQ(rescored->Score, result->Candidates.front().Fitness.Score);
	auto scenario = scenarios.ListScenarios(*saved.EconomyId).at(*saved.ScenarioId).Value;
	ASSERT_TRUE(scenario);
	EXPECT_EQ(scenario->Name, "Playtest");
	EXPECT_TRUE(Ui::PrepareSimulation(scenario->Economy, scenario->Inputs));
	ASSERT_TRUE(economies.Save(1, result->Candidates.front().Source.Economy, false, 3).Committed);
	SavedGenerationCandidate partial{.EconomyId = 1, .VariationId = 3};
	auto blocked = root / "1" / "variations" / "3" / "1";
	std::ofstream(blocked) << "blocked scenario directory";
	EXPECT_THROW(SaveGenerationCandidate(root, 1, "Playtest", result->Candidates.front(), partial), std::filesystem::filesystem_error);
	ASSERT_TRUE(partial.VariationId);
	EXPECT_FALSE(partial.ScenarioId);
	std::filesystem::remove(blocked);
	SaveGenerationCandidate(root, 1, "Playtest", result->Candidates.front(), partial);
	EXPECT_EQ(economies.List().size(), 1u);
	EXPECT_EQ(economies.ListVariations(1).size(), 2u);
	EXPECT_EQ(Ui::ScenarioFiles(root, partial.VariationId).ListRuns(1, *partial.ScenarioId).size(), 2u);
	EXPECT_EQ(scenarios.ListRuns(1, *saved.ScenarioId).size(), 2u);
	ASSERT_TRUE(economies.Save(2, Example().Economy, false).Committed);
	EXPECT_THROW(SaveGenerationCandidate(root, 2, "Playtest", result->Candidates.front(), partial), std::invalid_argument);
	std::error_code error;
	std::filesystem::remove_all(root, error);
	EXPECT_FALSE(error) << error.message();
}

TEST(GenerationTest, ScoresFixedDurationScenariosWithoutOptimizationGain) {
	auto scenario = Example();
	scenario.Inputs.Goal = GE::SimulationGoal::TimeLimit;
	scenario.Inputs.TimeLimitSeconds = 15;
	auto result = GenerateEconomies(scenario, Targets(), Settings());
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty());
	auto effective = Targets();
	effective.OptimizationGain.Weight = 0;
	for(auto& candidate : result->Candidates) {
		ASSERT_TRUE(candidate.Optimized);
		auto score = EvaluateFitness(*candidate.Optimized, effective);
		ASSERT_TRUE(score) << score.error();
		EXPECT_DOUBLE_EQ(score->Score, candidate.Fitness.Score);
		EXPECT_FALSE(candidate.Fitness.Measurements[3].Value);
	}
}

TEST(GenerationTest, BackgroundWorkerCancelsAndReturnsCompletedCandidates) {
	BackgroundGeneration worker;
	auto settings = Settings();
	settings.MaxPasses = settings.StalledPasses = 100000;
	settings.Workers = 4;
	worker.Start(Example(), Targets(), settings);
	EXPECT_TRUE(worker.Running());
	EXPECT_THROW(worker.Start(Example(), Targets(), settings), std::logic_error);
	auto result = worker.ShutDown();
	ASSERT_TRUE(result);
	ASSERT_TRUE(*result) << result->error();
	EXPECT_EQ((**result).Stop, "Cancelled");
	EXPECT_FALSE(worker.Running());
	EXPECT_FALSE(worker.Poll());
}
