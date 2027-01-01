#include <EconomyTool/Generation.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <GE/Economy/GeneratorMarshaller.h>
#include <gtest/gtest.h>

#include <cmath>
#include <fstream>
#include <limits>
#include <set>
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
		return {.Seed = 42, .Starts = 2, .Variations = 3, .Keep = 3, .Finalists = 3, .VaryIncome = false,
			.MutationPercent = 30, .Strategy = GE::StrategyKind::Greedy, .LookaheadDepth = 1,
			.MaxPasses = 3, .StalledPasses = 3, .OptimizerPasses = 1, .SearchSeconds = 30, .OptimizerSeconds = 10, .Workers = 1,
			.DeferredOptimization = false, .MinimumDiversity = 0};
	}

	FitnessTargets Targets();

	TEST(GenerationTest, ParticleSwarmUsesBoundedMagnitudesAndFixedGenerationBudget) {
		auto settings = Settings();
		settings.ParticleSwarm = settings.VaryIncome = settings.DeferredOptimization = true;
		settings.Starts = 8;
		settings.MaxPasses = 6;
		settings.StalledPasses = 1;
		settings.OptimizerRestarts = 0;
		auto first = GenerateEconomies(Example(), Targets(), settings);
		auto second = GenerateEconomies(Example(), Targets(), settings);
		ASSERT_TRUE(first) << first.error();
		ASSERT_TRUE(second) << second.error();
		ASSERT_FALSE(first->Candidates.empty());
		EXPECT_EQ(first->Passes, 6u);
		EXPECT_EQ(first->Evaluated, 49u);
		EXPECT_EQ(first->Stop, "Pass limit");
		EXPECT_EQ(first->Rejected, second->Rejected);
		EXPECT_EQ(first->Candidates.front().Magnitudes, second->Candidates.front().Magnitudes);
		for(auto& candidate : first->Candidates) {
			for(auto value : candidate.Magnitudes) {
				EXPECT_GE(value, 0.1 - 1e-12);
				EXPECT_LE(value, 10 + 1e-12);
			}
			EXPECT_TRUE(candidate.Shapes.empty());
			EXPECT_TRUE(candidate.PayoutIntervals.empty());
		}
		settings.VaryIntervals = true;
		EXPECT_FALSE(ValidateGenerationSettings(settings));
		settings.VaryIntervals = false;
		settings.VaryPrestigeBonus = true;
		EXPECT_FALSE(ValidateGenerationSettings(settings));
		settings.VaryPrestigeBonus = false;
		settings.SwarmBoundFactor = 100;
		auto wide = GenerateEconomies(Example(), Targets(), settings);
		ASSERT_TRUE(wide) << wide.error();
		ASSERT_FALSE(wide->Candidates.empty());
		for(auto& candidate : wide->Candidates)
			for(auto value : candidate.Magnitudes) {
				EXPECT_GE(value, 0.01 - 1e-12);
				EXPECT_LE(value, 100 + 1e-12);
			}
		settings.SwarmBoundFactor = 1;
		EXPECT_FALSE(ValidateGenerationSettings(settings));
	}

	TEST(GenerationTest, DeferredSearchOptimizesOnlyRetainedCandidatesAndRescoresThem) {
		auto settings = Settings();
		settings.DeferredOptimization = true;
		settings.Strategy = GE::StrategyKind::ExtendedOpportunist;
		settings.MaxPasses = 3;
		settings.Keep = 2;
		settings.OptimizerRestarts = 0;
		auto targets = Targets();
		auto result = GenerateEconomies(Example(), targets, settings);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Candidates.empty());
		EXPECT_EQ(result->Diagnostics.Benchmark.Started, 0u);
		EXPECT_GE(result->Diagnostics.Optimization.Started, result->Candidates.size());
		EXPECT_LE(result->Diagnostics.Optimization.Started, static_cast<size_t>(settings.Keep));
		EXPECT_GT(result->Diagnostics.Forwarded, result->Diagnostics.Optimization.Started);
		for(auto& candidate : result->Candidates) {
			ASSERT_TRUE(candidate.Optimized);
			auto score = EvaluateFitness(*candidate.Optimized, targets, &candidate.Source);
			ASSERT_TRUE(score) << score.error();
			EXPECT_DOUBLE_EQ(candidate.Fitness.Score, score->Score);
			EXPECT_LE(candidate.Optimized->Result.Elapsed, candidate.Source.Result.Elapsed);
		}
		EXPECT_TRUE(std::is_sorted(result->Candidates.begin(), result->Candidates.end(),
			[](const auto& a, const auto& b) { return a.Fitness.Score > b.Fitness.Score; }));
	}

	TEST(GenerationTest, OpeningLimitsRejectCandidatesOverThem) {
		auto scenario = Example();
		EXPECT_DOUBLE_EQ(OpeningIncome(scenario.Economy), 1);
		EXPECT_DOUBLE_EQ(OpeningPayback(scenario.Economy), 5);
		auto settings = Settings();
		settings.VaryIncome = true;
		settings.Starts = settings.Variations = 6;
		settings.MaximumOpeningPayback = 5;
		auto quick = GenerateEconomies(scenario, Targets(), settings);
		ASSERT_TRUE(quick) << quick.error();
		EXPECT_GT(quick->Rejected, 0u);
		for(auto& candidate : quick->Candidates) EXPECT_LE(OpeningPayback(candidate.Source.Economy), 5);

		settings.MaximumOpeningPayback.reset();
		settings.MaximumOpeningIncome = 1;
		auto small = GenerateEconomies(scenario, Targets(), settings);
		ASSERT_TRUE(small) << small.error();
		EXPECT_GT(small->Rejected, 0u);
		for(auto& candidate : small->Candidates) EXPECT_LT(OpeningIncome(candidate.Source.Economy), 1);

		settings.MaximumOpeningIncome = 1e-9;
		auto impossible = GenerateEconomies(scenario, Targets(), settings);
		ASSERT_FALSE(impossible);
		EXPECT_NE(impossible.error().find("Opening income"), std::string::npos) << impossible.error();
		settings.MaximumOpeningIncome = 0;
		EXPECT_FALSE(ValidateGenerationSettings(settings));
	}

	TEST(GenerationTest, OpeningIncomeLimitAppliesAfterRescalingToTheTarget) {
		auto scenario = Example();
		scenario.Inputs.Goal = GE::SimulationGoal::TimeLimit;
		scenario.Inputs.Maximize = GE::TimeLimitMeasure::Balance;
		scenario.Inputs.TimeLimitSeconds = 60;
		scenario.Inputs.Targets = {{"clicks", 1e30}};
		auto settings = Settings();
		settings.Strategy = GE::StrategyKind::ExtendedOpportunist;
		settings.DeferredOptimization = settings.CalibrateTarget = true;
		settings.MaximumOpeningIncome = 10;
		auto targets = Targets();
		targets.CompletionTime.Weight = targets.OptimizationGain.Weight = 0;
		auto huge = GenerateEconomies(scenario, targets, settings);
		ASSERT_FALSE(huge);
		EXPECT_NE(huge.error().find("Opening income"), std::string::npos) << huge.error();
		scenario.Inputs.Targets = {{"clicks", 100}};
		auto small = GenerateEconomies(scenario, targets, settings);
		ASSERT_TRUE(small) << small.error();
		ASSERT_FALSE(small->Candidates.empty());
		for(auto& candidate : small->Candidates) EXPECT_LT(OpeningIncome(candidate.Source.Economy), 10);
	}

	TEST(GenerationTest, DeferredSearchCanRetainScreenedCandidatesWhenCancelledDuringFinalization) {
		auto settings = Settings();
		settings.DeferredOptimization = true;
		settings.Keep = 3;
		settings.MaxPasses = 1;
		std::stop_source stop;
		auto result = GenerateEconomies(Example(), Targets(), settings, stop.get_token(), [&](const auto& progress) {
			if(progress.Diagnostics.Finalization.Completed == 1) stop.request_stop();
		});
		ASSERT_TRUE(result);
		EXPECT_EQ(result->Stop, "Cancelled");
		ASSERT_GT(result->Candidates.size(), 1u);
		EXPECT_EQ(result->Diagnostics.Finalization.Completed, 1u);
		EXPECT_EQ(result->Diagnostics.FinalizationQueued, result->Candidates.size());
		for(auto& candidate : result->Candidates) EXPECT_FALSE(candidate.Optimized);
	}

	TEST(GenerationTest, DeferredFinalizationUsesSeparateBudgetAfterSearchExpires) {
		auto settings = Settings();
		settings.DeferredOptimization = true;
		settings.Keep = 1;
		settings.MaxPasses = 20;
		settings.SearchSeconds = 0.2;
		settings.OptimizerSeconds = 2;
		bool delayed = false;
		auto result = GenerateEconomies(Example(), Targets(), settings, {}, [&](const auto& progress) {
			if(progress.Passes == 1 && !delayed) {
				delayed = true;
				std::this_thread::sleep_for(std::chrono::milliseconds(250));
			}
		});
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, "Time budget");
		ASSERT_FALSE(result->Candidates.empty());
		EXPECT_TRUE(result->Candidates.front().Optimized);
		EXPECT_EQ(result->Diagnostics.Finalization.Started, 1u);
		EXPECT_EQ(result->Diagnostics.Optimization.Started, 1u);
	}

	TEST(GenerationTest, DeferredSearchKeepsCandidatesWhenTimeExpiresDuringTheFirstPass) {
		auto settings = Settings();
		settings.DeferredOptimization = true;
		settings.Keep = 1;
		settings.SearchSeconds = 0.5;
		bool delayed = false;
		auto result = GenerateEconomies(Example(), Targets(), settings, {}, [&](const auto& progress) {
			if(progress.Evaluated > 1 && !delayed) {
				delayed = true;
				std::this_thread::sleep_for(std::chrono::milliseconds(600));
			}
		});
		ASSERT_TRUE(result) << result.error();
		EXPECT_EQ(result->Stop, "Time budget");
		ASSERT_FALSE(result->Candidates.empty());
		EXPECT_TRUE(result->Candidates.front().Optimized);
	}

	FitnessTargets Targets() {
		return {.PurchaseWait = {1, 5, 2, 5}, .StreakLength = {1, 3, 1, 3}, .CompletionTime = {10, 20, 8, 20},
			.OptimizationGain = {0, 100, 1, 100}};
	}

	std::string Text(const GE::Economy& economy) { std::ostringstream text; GE::SerializeGenerators(economy, text); return text.str(); }

	std::string Playthrough(const GE::EventSimulationResult& result) {
		std::ostringstream text;
		text << static_cast<int>(result.Stop) << ':' << result.Elapsed.count();
		for(auto& action : result.Actions) text << ';' << action.GeneratorIndex << ':' << action.Elapsed.count();
		return text.str();
	}
}

TEST(GenerationTest, SelectionKeepsOnlySufficientlyDifferentPlaythroughs) {
	auto settings = Settings();
	settings.MinimumDiversity = 0.05;
	auto result = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty());
	for(size_t i = 0; i < result->Candidates.size(); ++i) {
		auto& left = result->Candidates[i];
		EXPECT_EQ(PlaythroughDistance(left.Profile, left.Profile), 0);
		for(size_t j = i + 1; j < result->Candidates.size(); ++j)
			EXPECT_GE(PlaythroughDistance(left.Profile, result->Candidates[j].Profile), settings.MinimumDiversity);
	}
	auto& stats = result->Diagnostics;
	EXPECT_EQ(stats.Screening.Completed, stats.Forwarded + stats.Duplicates + stats.TooSimilar + stats.Filtered);

	settings.MinimumDiversity = 1;
	auto single = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(single) << single.error();
	EXPECT_EQ(single->Candidates.size(), 1u);
	EXPECT_GT(single->Diagnostics.TooSimilar, 0u);

	settings.MinimumDiversity = 1.5;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
}

TEST(GenerationTest, PrestigeScopesPreserveUnselectedRulesAndRejectInvalidRanges) {
	auto scenario = Example();
	auto settings = Settings();
	settings.Strategy = GE::StrategyKind::PrestigeCycles;
	settings.VaryCosts = false;
	settings.VaryPrestigeBonus = true;
	EXPECT_FALSE(GenerateEconomies(scenario, Targets(), settings));
	scenario.Economy.Prestige = GE::PrestigeRule{"clicks", "5 + 50 * p"};
	settings.MinimumPrestigeBonus = settings.MaximumPrestigeBonus = 2;
	auto bonus = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(bonus && !bonus->Candidates.empty());
	auto& rule = *bonus->Candidates.front().Source.Economy.Prestige;
	EXPECT_EQ(rule.Requirement, "5 + 50 * p");
	EXPECT_EQ(rule.BonusPerLevel, 2);
	settings.VaryPrestigeBonus = false;
	settings.VaryPrestigeRequirement = true;
	settings.MinimumPrestigeGrowth = 1;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings.MinimumPrestigeGrowth = 2;
	auto requirement = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(requirement && !requirement->Candidates.empty());
	for(auto& candidate : requirement->Candidates) {
		auto& generated = *candidate.Source.Economy.Prestige;
		EXPECT_NE(generated.Requirement, rule.Requirement);
		EXPECT_EQ(generated.BonusPerLevel, 1);
	}
}

TEST(GenerationTest, ClickOnlyVariationChangesSelectedMagnitudesAndPreservesGeneratorsAndOtherClickCurve) {
	auto scenario = Example();
	scenario.Economy.Click = GE::ClickRule{"clicks", "2 * 1.1 ^ x", "clicks", "8 * 1.2 ^ x"};
	auto settings = Settings();
	settings.VaryCosts = false;
	settings.VaryClickIncome = true;
	settings.VaryShapes = true;
	auto result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty());
	auto& candidate = result->Candidates.front();
	ASSERT_EQ(candidate.Magnitudes.size(), 1u);
	EXPECT_NE(candidate.Source.Economy.Click->Income, scenario.Economy.Click->Income);
	EXPECT_EQ(candidate.Source.Economy.Click->Cost, scenario.Economy.Click->Cost);
	auto original = scenario.Economy;
	original.Click = candidate.Source.Economy.Click;
	EXPECT_EQ(Text(candidate.Source.Economy), Text(original));
	settings.VaryClickIncome = false;
	settings.VaryClickCosts = true;
	result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(result && !result->Candidates.empty());
	EXPECT_EQ(result->Candidates.front().Source.Economy.Click->Income, scenario.Economy.Click->Income);
	EXPECT_NE(result->Candidates.front().Source.Economy.Click->Cost, scenario.Economy.Click->Cost);
	scenario.Economy.Click.reset();
	EXPECT_FALSE(GenerateEconomies(scenario, Targets(), settings));
}

TEST(GenerationTest, ShapeVariationChangesClickCurveFamiliesAndKeepsCostsOutgrowingIncome) {
	auto scenario = Example();
	scenario.Economy.Click = GE::ClickRule{"clicks", "2 * 1.5 ^ x", "clicks", "8 * 2 ^ x"};
	auto settings = Settings();
	settings.VaryIncome = settings.VaryCosts = false;
	settings.VaryClickIncome = settings.VaryClickCosts = true;
	settings.VaryClickShapes = true;
	settings.Variations = 64;
	settings.Keep = settings.Finalists = 64;
	auto result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	auto reshaped = false;
	for(auto& candidate : result->Candidates) {
		ASSERT_EQ(candidate.Shapes.size(), 2u);
		if(!candidate.Shapes[0] && !candidate.Shapes[1]) continue;
		reshaped = true;
		auto& click = *candidate.Source.Economy.Click;
		GE::Curve income(click.Income), cost(click.Cost);
		auto ratio = [&](double x) { return cost.Evaluate({{"x", x}}) / income.Evaluate({{"x", x}}); };
		EXPECT_GT(income.Evaluate({{"x", 1}}), income.Evaluate({{"x", 0}}));
		EXPECT_GT(ratio(30), ratio(0));
	}
	EXPECT_TRUE(reshaped);
}

TEST(GenerationTest, EarlyMatchRequiresEnoughCandidatesAndAllTheirFinalScoresMeetingTarget) {
	auto settings = Settings();
	settings.TargetMatch = 0.0001;
	settings.Keep = 2;
	auto result = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_EQ(result->Candidates.size(), 2u);
	EXPECT_EQ(result->Stop, "Target match");
	EXPECT_GE(result->Candidates.back().Fitness.Score, *settings.TargetMatch);
	settings.Keep = 100;
	result = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(result);
	EXPECT_NE(result->Stop, "Target match");
	settings.Keep = 2;
	settings.TargetMatch = 1;
	result = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(result);
	EXPECT_NE(result->Stop, "Target match");
	settings.TargetMatch = std::numeric_limits<double>::quiet_NaN();
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings.TargetMatch.reset();
	settings.SearchSeconds = 2 * 86400;
	EXPECT_TRUE(ValidateGenerationSettings(settings));
}

TEST(GenerationTest, DeferredEarlyMatchOptimizesCandidatesBeforeStopping) {
	auto settings = Settings();
	settings.DeferredOptimization = true;
	settings.TargetMatch = 0.0001;
	settings.Keep = 2;
	auto result = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	EXPECT_EQ(result->Stop, "Target match");
	ASSERT_EQ(result->Candidates.size(), 2u);
	for(auto& candidate : result->Candidates) {
		EXPECT_TRUE(candidate.Optimized);
		EXPECT_GE(candidate.Fitness.Score, *settings.TargetMatch);
	}
}

TEST(GenerationTest, IntelligentFinalistsUseMilestoneBenchmarkWithAndWithoutThresholdsAndPrestigeBenchmarkWithPrestige) {
	for(auto mode : {0, 1, 2}) {
		auto scenario = Example();
		if(mode == 0) scenario.Economy.Generators.front().Costs.at("clicks").Thresholds.clear();
		if(mode == 1) scenario.Economy.Generators.front().Thresholds.push_back({5, 2, 1, false});
		if(mode == 2) scenario.Economy.Prestige = GE::PrestigeRule{"clicks", "5 * 10 ^ p"};
		auto settings = Settings();
		settings.Strategy = GE::StrategyKind::Opportunist;
		settings.IntelligentFinalists = true;
		settings.OptimizerSeconds = 0.000001;
		settings.MaxPasses = 1;
		settings.OptimizerRestarts = 0;
		auto result = GenerateEconomies(scenario, Targets(), settings);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Candidates.empty());
		auto& diagnostics = result->Diagnostics;
		EXPECT_EQ(diagnostics.Benchmark.Started, diagnostics.Finalization.Started);
		EXPECT_EQ(diagnostics.Benchmark.Completed, diagnostics.Benchmark.Started);
		EXPECT_GT(diagnostics.Solver.Stages[static_cast<size_t>(GE::SolverStage::Search)].Calls, 0u);
		EXPECT_GT(diagnostics.Solver.Stages[static_cast<size_t>(GE::SolverStage::Rollout)].Calls, 0u);
		double selfSeconds{};
		for(auto& stage : diagnostics.Solver.Stages) {
			EXPECT_GE(stage.Seconds, stage.SelfSeconds);
			selfSeconds += stage.SelfSeconds;
		}
		EXPECT_LE(selfSeconds, diagnostics.Benchmark.WorkerSeconds);
		EXPECT_EQ(diagnostics.Optimization.Started, diagnostics.Optimization.Completed
			+ diagnostics.Optimization.Failed + diagnostics.Optimization.Unfinished);
		for(auto& candidate : result->Candidates) {
			auto expected = mode == 2 ? GE::StrategyKind::PrestigeCycles : GE::StrategyKind::MilestoneHybrid;
			EXPECT_EQ(candidate.Source.Inputs.Strategy, expected);
			ASSERT_TRUE(candidate.Optimized);
			EXPECT_EQ(candidate.Optimized->Inputs.Strategy, expected);
			EXPECT_EQ(candidate.Source.Result.Stop, GE::SimulationStop::ObjectiveReached);
			EXPECT_LE(candidate.Optimized->Result.Elapsed, candidate.Source.Result.Elapsed);
		}
	}
}

TEST(GenerationTest, DiagnosticsAccountForScreeningAndFinalizationWithoutChangingWorkerResults) {
	for(auto workers : {1, 2}) {
		auto settings = Settings();
		settings.Workers = workers;
		GenerationProgress last;
		auto result = GenerateEconomies(Example(), Targets(), settings, {}, [&](const auto& progress) { last = progress; });
		ASSERT_TRUE(result) << result.error();
		auto& stats = result->Diagnostics;
		for(auto& stage : {stats.Screening, stats.Benchmark, stats.Optimization, stats.Finalization}) {
			EXPECT_EQ(stage.Started, stage.Completed + stage.Failed + stage.Unfinished);
			EXPECT_GE(stage.WorkerSeconds, 0);
		}
		EXPECT_EQ(stats.Screening.Started, result->Evaluated);
		EXPECT_EQ(stats.Screening.Completed, stats.Forwarded + stats.Duplicates + stats.Filtered);
		EXPECT_EQ(stats.Finalization.Started, stats.Forwarded);
		EXPECT_GT(stats.Finalization.Completed, 0u);
		EXPECT_EQ(result->Evaluations.size() + (result->BaselineScore ? 1u : 0u), stats.Finalization.Completed);
		for(auto& candidate : result->Candidates) {
			EXPECT_GT(candidate.Timing.TotalSeconds, 0);
			EXPECT_GE(candidate.Timing.TotalSeconds, candidate.Timing.BenchmarkSeconds + candidate.Timing.OptimizationSeconds);
		}
		EXPECT_EQ(stats.Benchmark.Started, 0u);
		EXPECT_EQ(stats.Optimization.Started, stats.Finalization.Started);
		EXPECT_EQ(last.Diagnostics.Screening.Started, stats.Screening.Started);
		EXPECT_EQ(last.Workers, result->Workers);
		EXPECT_GT(stats.WallSeconds, 0);
		EXPECT_GT(stats.ScreeningWallSeconds, 0);
		EXPECT_GT(stats.FinalizationWallSeconds, 0);
		EXPECT_LE(stats.ScreeningWallSeconds + stats.FinalizationWallSeconds, stats.WallSeconds);
	}
}

TEST(GenerationTest, CancelledSearchDoesNotInventStartedEvaluations) {
	auto settings = Settings();
	std::stop_source stop;
	stop.request_stop();
	auto result = GenerateEconomies(Example(), Targets(), settings, stop.get_token());
	ASSERT_TRUE(result);
	EXPECT_EQ(result->Stop, "Cancelled");
	EXPECT_EQ(result->Diagnostics.Screening.Started, 0u);
	EXPECT_EQ(result->Diagnostics.Finalization.Started, 0u);
}

TEST(GenerationTest, CancelledAfterScreeningReportsForwardedButUnstartedFinalists) {
	auto settings = Settings();
	std::stop_source stop;
	auto result = GenerateEconomies(Example(), Targets(), settings, stop.get_token(), [&](const auto& progress) {
		if(progress.Evaluated > 1) stop.request_stop();
	});
	ASSERT_TRUE(result);
	EXPECT_EQ(result->Stop, "Cancelled");
	auto& stats = result->Diagnostics;
	EXPECT_GT(stats.Forwarded, stats.Finalization.Started);
	EXPECT_EQ(stats.Screening.Completed, stats.Forwarded + stats.Duplicates + stats.Filtered);
}

TEST(GenerationTest, GeneratesIncreasingIndividualAndGlobalThresholdsAndRoundTripsTheirEffects) {
	auto scenario = Example();
	auto original = Text(scenario.Economy);
	auto settings = Settings();
	settings.VaryThresholds = true;
	settings.VaryIncome = settings.VaryCosts = false;
	settings.MaxPasses = 2;
	settings.ThresholdJitterPercent = 0;
	auto result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty());
	auto& candidate = result->Candidates.front();
	EXPECT_TRUE(candidate.Magnitudes.empty());
	ASSERT_EQ(candidate.ThresholdMultipliers.size(), 15u);
	for(size_t i = 0; i < 15; i += 3) {
		EXPECT_DOUBLE_EQ(candidate.ThresholdMultipliers[i], 2);
		EXPECT_DOUBLE_EQ(candidate.ThresholdMultipliers[i + 1], i == 6 ? 2 : 2.75);
		EXPECT_DOUBLE_EQ(candidate.ThresholdMultipliers[i + 2], i == 6 ? 2 : 5);
	}
	auto text = Text(candidate.Source.Economy);
	std::istringstream stream(text);
	auto loaded = GE::DeserializeGenerators(stream);
	EXPECT_EQ(Text(loaded), text);
	auto& gen = loaded.Generators[0];
	EXPECT_EQ(gen.Income.GetExpression(), scenario.Economy.Generators[0].Income.GetExpression());
	ASSERT_EQ(gen.Thresholds.size(), 6u);
	Math::VarMap vars{{"x", 5}, {"Students_Count", 5}, {"Classes_Count", 4}};
	EXPECT_DOUBLE_EQ(gen.GetIncomePerPayout(vars), 25 * 2);
	vars["Classes_Count"] = 5;
	EXPECT_DOUBLE_EQ(gen.GetIncomePerPayout(vars), 25 * 2 * 2);
	vars = {{"x", 25}, {"Students_Count", 25}, {"Classes_Count", 25}};
	EXPECT_DOUBLE_EQ(gen.GetIncomePerPayout(vars), 625.0 * 2 * 2.75 * 5 * 2 * 2 * 2);
	auto& costs = gen.Costs.at("clicks");
	EXPECT_EQ(costs.GetExpression(), scenario.Economy.Generators[0].Costs.at("clicks").GetExpression());
	ASSERT_EQ(costs.Thresholds.size(), 4u);
	EXPECT_EQ(costs.Thresholds[0].Index, 3);
	for(auto [owned, multiplier] : {std::pair{4, 1.0}, {5, 2.0}, {10, 5.5}, {25, 27.5}})
		EXPECT_DOUBLE_EQ(costs.Evaluate({{"x", owned}}),
			scenario.Economy.Generators[0].Costs.at("clicks").Evaluate({{"x", owned}}) * multiplier);
	EXPECT_EQ(Text(scenario.Economy), original);
	auto regenerated = GenerateEconomies({.Name = "Regenerated", .Economy = loaded, .Inputs = scenario.Inputs}, Targets(), settings);
	ASSERT_TRUE(regenerated) << regenerated.error();
	ASSERT_FALSE(regenerated->Candidates.empty());
	EXPECT_EQ(regenerated->Candidates.front().ThresholdMultipliers, candidate.ThresholdMultipliers);
	settings.ThresholdJitterPercent = 15;
	auto jittered = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(jittered) << jittered.error();
	for(auto& item : jittered->Candidates) for(size_t i = 0; i < item.ThresholdMultipliers.size(); i += 3) {
		EXPECT_GE(item.ThresholdMultipliers[i], 2);
		EXPECT_LE(item.ThresholdMultipliers[i], item.ThresholdMultipliers[i + 1]);
		EXPECT_LE(item.ThresholdMultipliers[i + 1], item.ThresholdMultipliers[i + 2]);
		EXPECT_LE(item.ThresholdMultipliers[i + 2], 5);
		if(i == 6) EXPECT_DOUBLE_EQ(item.ThresholdMultipliers[i + 2], 2);
	}
	ASSERT_FALSE(jittered->Candidates.empty());
	auto& sampled = jittered->Candidates.front().ThresholdMultipliers;
	EXPECT_NE(std::vector<double>(sampled.begin(), sampled.begin() + 3),
		std::vector<double>(sampled.begin() + 9, sampled.begin() + 12));
	settings.GenerateCostThresholds = false;
	auto incomeOnly = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(incomeOnly);
	ASSERT_FALSE(incomeOnly->Candidates.empty());
	EXPECT_EQ(incomeOnly->Candidates.front().ThresholdMultipliers.size(), 9u);
	EXPECT_EQ(incomeOnly->Candidates.front().Source.Economy.Generators[0].Costs.at("clicks").Thresholds.size(), 1u);
	settings.GenerateCostThresholds = true;
	settings.MinimumCostThresholdMultiplier = 6;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings.MinimumCostThresholdMultiplier = 2;
	settings.Strategy = GE::StrategyKind::AStar;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
	settings.Strategy = GE::StrategyKind::Greedy;
	settings.MinimumThresholdMultiplier = 51;
	EXPECT_FALSE(ValidateGenerationSettings(settings));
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
		EXPECT_TRUE(candidate.PayoutIntervals.empty());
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
			EXPECT_NE(Playthrough(result->Candidates[i].Optimized->Result), Playthrough(result->Candidates[j].Optimized->Result));
		}
	}
}

TEST(GenerationTest, IdenticalScreenedPlaythroughsDoNotFillFinalistOrOutputSlots) {
	auto scenario = Example();
	scenario.Economy.Generators[0].Costs.at("clicks") = GE::Curve{"1000000 * 1.15 ^ x"};
	scenario.Economy.Generators[1].Costs.at("clicks") = GE::Curve{"10000000 * 1.15 ^ x"};
	for(auto workers : {1, 4}) {
		auto settings = Settings();
		settings.Starts = settings.Finalists = settings.Keep = 6;
		settings.Variations = 8;
		settings.Strategy = GE::StrategyKind::Opportunist;
		settings.Workers = workers;
		auto targets = Targets();
		targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.OptimizationGain.Weight = 0;
		auto result = GenerateEconomies(scenario, targets, settings);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Candidates.size(), 1u);
		EXPECT_TRUE(result->Candidates.front().Source.Result.Actions.empty());
		ASSERT_TRUE(result->Candidates.front().Optimized);
		EXPECT_EQ(result->Candidates.front().Optimized->HillClimb->Execution.Workers, result->Workers);
		EXPECT_EQ(result->OptimizerCompletedPasses, 1 + result->Passes);
		EXPECT_EQ(result->Evaluated, 1 + result->Passes * 48);
		EXPECT_EQ(result->Rejected, 0u);
	}
}

TEST(GenerationTest, DifferentScreenedPlaythroughsThatOptimizeIdenticallyAreCollapsed) {
	auto scenario = Example();
	scenario.Economy.Generators.resize(1);
	scenario.Economy.Generators[0].Income = GE::Curve{"1"};
	scenario.Economy.Generators[0].Costs.at("clicks") = GE::Curve{"2 * 2 ^ x"};
	scenario.Inputs.Generators.resize(1);
	scenario.Inputs.Targets = {{"clicks", 20}};
	auto settings = Settings();
	settings.Starts = settings.Finalists = settings.Keep = 6;
	settings.Variations = 8;
	settings.OptimizerPasses = 20;
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.OptimizationGain.Weight = 0;
	auto result = GenerateEconomies(scenario, targets, settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_EQ(result->Candidates.size(), 1u);
	auto& candidate = result->Candidates.front();
	EXPECT_FALSE(candidate.Source.Result.Actions.empty());
	ASSERT_TRUE(candidate.Optimized);
	EXPECT_TRUE(candidate.Optimized->Result.Actions.empty());
	EXPECT_EQ(candidate.Optimized->Result.Elapsed, 20 * OneSecond);
	EXPECT_GT(result->OptimizerCompletedPasses, 1 + result->Passes);
	EXPECT_GT(candidate.Optimized->HillClimb->Restarts, 0u);
	EXPECT_LE(candidate.Optimized->HillClimb->CompletedPasses, static_cast<size_t>(settings.OptimizerPasses));
	EXPECT_EQ(candidate.Optimized->HillClimb->Execution.Seed, settings.Seed);
	EXPECT_EQ(candidate.Optimized->HillClimb->Execution.MaxRestarts, static_cast<size_t>(settings.OptimizerRestarts));
}

TEST(GenerationTest, EqualFitnessDoesNotCollapseDifferentPlaythroughs) {
	auto settings = Settings();
	settings.Starts = settings.Finalists = settings.Keep = 6;
	settings.Variations = 8;
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.OptimizationGain.Weight = 0;
	targets.CompletionTime = {0, 120, 1, 120};
	auto result = GenerateEconomies(Example(), targets, settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_EQ(result->Candidates.size(), 6u);
	for(size_t i = 0; i < result->Candidates.size(); ++i) {
		EXPECT_DOUBLE_EQ(result->Candidates[i].Fitness.Score, 1);
		for(size_t j = i + 1; j < result->Candidates.size(); ++j)
			EXPECT_NE(Playthrough(result->Candidates[i].Optimized->Result), Playthrough(result->Candidates[j].Optimized->Result));
	}
}

TEST(GenerationTest, ReproducesPassLimitedSearchWithSeedAndCanVaryIncome) {
	auto settings = Settings();
	settings.VaryIncome = true;
	auto targets = Targets();
	targets.PurchaseWait.Curve = "1 + x / 2";
	targets.StreakLength.Curve = "1 + x / 10";
	auto first = GenerateEconomies(Example(), targets, settings);
	auto second = GenerateEconomies(Example(), targets, settings);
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
		ASSERT_TRUE(a.Optimized);
		auto rescored = EvaluateFitness(*a.Optimized, targets, &a.Source);
		ASSERT_TRUE(rescored) << rescored.error();
		EXPECT_DOUBLE_EQ(rescored->Score, a.Fitness.Score);
	}
}

TEST(GenerationTest, IndependentMutationScopesPreserveUnselectedCurvesAndIntervals) {
	for(int scope = 1; scope < 8; ++scope) {
		SCOPED_TRACE(scope);
		auto settings = Settings();
		settings.VaryIncome = (scope & 1) != 0;
		settings.VaryCosts = (scope & 2) != 0;
		settings.VaryIntervals = (scope & 4) != 0;
		settings.VaryShapes = true;
		settings.Variations = 32;
		settings.MaxPasses = 2;
		settings.Keep = GenerationSettings{}.Keep;
		auto scenario = Example();
		auto result = GenerateEconomies(scenario, Targets(), settings);
		ASSERT_TRUE(result) << result.error();
		ASSERT_EQ(result->Candidates.size(), 1u);
		auto& candidate = result->Candidates.front();
		size_t dimensions = (settings.VaryIncome ? 2u : 0u) + (settings.VaryCosts ? 2u : 0u);
		EXPECT_EQ(candidate.Magnitudes.size(), dimensions);
		EXPECT_EQ(candidate.Shapes.size(), dimensions);
		EXPECT_EQ(candidate.PayoutIntervals.size(), settings.VaryIntervals ? 2u : 0u);
		for(size_t i = 0; i < 2; ++i) {
			auto& before = scenario.Economy.Generators[i];
			auto& after = candidate.Source.Economy.Generators[i];
			if(!settings.VaryIncome) EXPECT_EQ(after.Income.GetExpression(), before.Income.GetExpression());
			if(!settings.VaryCosts) EXPECT_EQ(after.Costs.at("clicks").GetExpression(), before.Costs.at("clicks").GetExpression());
			if(!settings.VaryIntervals) EXPECT_EQ(after.TimePerIncome, before.TimePerIncome);
		}
	}
	auto settings = Settings();
	settings.VaryCosts = false;
	EXPECT_FALSE(GenerateEconomies(Example(), Targets(), settings));
}

TEST(GenerationTest, RetainsDifferentPlaythroughsEvenWithNearIdenticalParameters) {
	auto settings = Settings();
	settings.VaryCosts = false;
	settings.VaryIntervals = true;
	settings.MutationPercent = 0.1;
	settings.Starts = settings.Finalists = settings.Keep = 6;
	settings.Variations = 8;
	auto result = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_GT(result->Candidates.size(), 1u);
	for(size_t i = 0; i < result->Candidates.size(); ++i) {
		for(size_t j = i + 1; j < result->Candidates.size(); ++j) {
			auto& a = result->Candidates[i];
			auto& b = result->Candidates[j];
			EXPECT_NE(Playthrough(a.Optimized->Result), Playthrough(b.Optimized->Result));
			for(size_t k = 0; k < a.PayoutIntervals.size(); ++k)
				EXPECT_LT(std::abs(std::log(static_cast<double>(a.PayoutIntervals[k].count()) / b.PayoutIntervals[k].count())), std::log(1.02));
		}
	}
}

TEST(GenerationTest, ShapeSearchPreservesAnchorsThresholdsAndScopeAndExploresFamilies) {
	for(auto income : {false, true}) {
		auto scenario = Example();
		scenario.Economy.Generators[0].Income.Thresholds = {{3, 2}};
		auto original = Text(scenario.Economy);
		auto settings = Settings();
		settings.VaryIncome = income;
		settings.VaryShapes = true;
		settings.MaxPasses = 1;
		settings.Variations = 32;
		settings.Finalists = settings.Keep = 64;
		auto result = GenerateEconomies(scenario, Targets(), settings);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Candidates.empty());
		EXPECT_EQ(Text(scenario.Economy), original);
		std::set<GrowthFamily> families;
		for(auto& candidate : result->Candidates) {
			ASSERT_EQ(candidate.Shapes.size(), income ? 4u : 2u);
			size_t index = 0;
			auto check = [&](const GE::Curve& before, const GE::Curve& after, bool isIncome) {
				auto shape = candidate.Shapes[index];
				if(shape) {
					families.insert(shape->Family);
					if(shape->Family == GrowthFamily::Polynomial) {
						EXPECT_GE(shape->Parameter, 2);
						EXPECT_LE(shape->Parameter, 4);
						EXPECT_EQ(shape->Parameter, std::floor(shape->Parameter));
					} else if(shape->Family == GrowthFamily::FractionalPower) {
						EXPECT_GE(shape->Parameter, 0.25);
						EXPECT_LE(shape->Parameter, 0.95);
					} else if(shape->Family == GrowthFamily::Exponential) {
						EXPECT_GE(shape->Parameter, 1.01);
						EXPECT_LE(shape->Parameter, 1.3);
					}
				}
				auto anchor = isIncome ? 1.0 : 0.0;
				EXPECT_NEAR(after.Evaluate({{"x", anchor}}), before.Evaluate({{"x", anchor}}) * candidate.Magnitudes[index], 1e-8);
				ASSERT_EQ(after.Thresholds.size(), before.Thresholds.size());
				for(size_t i = 0; i < before.Thresholds.size(); ++i) {
					EXPECT_EQ(after.Thresholds[i].Index, before.Thresholds[i].Index);
					EXPECT_EQ(after.Thresholds[i].Multiplier, before.Thresholds[i].Multiplier);
				}
				for(double x : {0.0, 1.0, 3.0, 10.0}) {
					auto value = after.Evaluate({{"x", x}});
					EXPECT_TRUE(std::isfinite(value));
					EXPECT_GE(value, 0);
					if(isIncome && shape && x == 0) EXPECT_NEAR(value, 0, 1e-10);
				}
				++index;
			};
			for(size_t i = 0; i < scenario.Economy.Generators.size(); ++i) {
				auto& before = scenario.Economy.Generators[i];
				auto& after = candidate.Source.Economy.Generators[i];
				EXPECT_EQ(after.Name, before.Name);
				EXPECT_EQ(after.OutputResource, before.OutputResource);
				EXPECT_EQ(after.TimePerIncome, before.TimePerIncome);
				EXPECT_EQ(after.PayoutIntervalMultiplier.GetExpression(), before.PayoutIntervalMultiplier.GetExpression());
				if(income) check(before.Income, after.Income, true);
				else EXPECT_EQ(after.Income.GetExpression(), before.Income.GetExpression());
				check(before.Costs.at("clicks"), after.Costs.at("clicks"), false);
			}
			ASSERT_TRUE(candidate.Optimized);
			auto score = EvaluateFitness(*candidate.Optimized, Targets(), &candidate.Source);
			ASSERT_TRUE(score) << score.error();
			EXPECT_DOUBLE_EQ(score->Score, candidate.Fitness.Score);
		}
		if(income) EXPECT_GT(families.size(), 1u);
		else EXPECT_EQ(families, (std::set{GrowthFamily::Exponential}));
	}
}

TEST(GenerationTest, ShapeSearchRejectsUnsupportedAnchorsAndDependentExpressions) {
	auto settings = Settings();
	settings.VaryShapes = true;
	for(auto expression : {"x", "0", "-1", "5 + Students"}) {
		auto scenario = Example();
		scenario.Economy.Generators[0].Costs.at("clicks").SetExpression(expression);
		auto result = GenerateEconomies(scenario, Targets(), settings);
		ASSERT_FALSE(result) << expression;
		EXPECT_NE(result.error().find("Cannot vary curve shapes"), std::string::npos) << result.error();
	}
	auto scenario = Example();
	scenario.Economy.Generators[0].Income.SetExpression("0");
	settings.VaryIncome = true;
	auto result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(result);
	EXPECT_NE(result.error().find("positive finite income"), std::string::npos);
}

TEST(GenerationTest, ShapeSearchSharesFamiliesIndependentlyWithoutSharingParameters) {
	auto scenario = Example();
	scenario.Economy.Generators[1].Income.SetExpression("10 * x");
	scenario.Economy.Generators[1].Costs.at("clicks").SetExpression("50 * (1 + x)");
	auto original = Text(scenario.Economy);
	for(auto shareIncome : {false, true}) {
		for(auto shareCosts : {false, true}) {
			auto settings = Settings();
			settings.VaryIncome = settings.VaryShapes = true;
			settings.ShareIncomeFamily = shareIncome;
			settings.ShareCostFamily = shareCosts;
			settings.Variations = 32;
			settings.Finalists = settings.Keep = 64;
			auto result = GenerateEconomies(scenario, Targets(), settings);
			ASSERT_TRUE(result) << result.error();
			ASSERT_GT(result->Candidates.size(), 1u);
			std::set<GrowthFamily> incomeFamilies, costFamilies;
			bool differentIncome = false, differentCosts = false;
			bool independentIncomeParameters = false, independentCostParameters = false;
			auto family = [](const auto& shape) { return shape ? std::optional{shape->Family} : std::nullopt; };
			for(auto& candidate : result->Candidates) {
				ASSERT_EQ(candidate.Shapes.size(), 4u);
				auto& incomeA = candidate.Shapes[0];
				auto& costA = candidate.Shapes[1];
				auto& incomeB = candidate.Shapes[2];
				auto& costB = candidate.Shapes[3];
				if(shareIncome) {
					ASSERT_TRUE(incomeA && incomeB);
					EXPECT_EQ(incomeA->Family, incomeB->Family);
					incomeFamilies.insert(incomeA->Family);
					independentIncomeParameters |= incomeA->Parameter != incomeB->Parameter;
				} else differentIncome |= family(incomeA) != family(incomeB);
				if(shareCosts) {
					ASSERT_TRUE(costA && costB);
					EXPECT_EQ(costA->Family, costB->Family);
					costFamilies.insert(costA->Family);
					independentCostParameters |= costA->Parameter != costB->Parameter;
				} else differentCosts |= family(costA) != family(costB);
			}
			if(shareIncome) {
				EXPECT_GT(incomeFamilies.size(), 1u);
				EXPECT_TRUE(independentIncomeParameters);
			} else EXPECT_TRUE(differentIncome);
			if(shareCosts) {
				EXPECT_GT(costFamilies.size(), 1u);
				EXPECT_TRUE(independentCostParameters);
			} else EXPECT_TRUE(differentCosts);
		}
	}
	EXPECT_EQ(Text(scenario.Economy), original);
}

TEST(GenerationTest, ShapeSearchInheritsParametersAndReproducesAcrossWorkerCounts) {
	auto settings = Settings();
	settings.VaryShapes = settings.VaryIncome = true;
	settings.Variations = 8;
	auto serial = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(serial) << serial.error();
	settings.Workers = 4;
	auto parallel = GenerateEconomies(Example(), Targets(), settings);
	ASSERT_TRUE(parallel) << parallel.error();
	EXPECT_EQ(parallel->Evaluated, serial->Evaluated);
	EXPECT_EQ(parallel->Rejected, serial->Rejected);
	EXPECT_EQ(parallel->OptimizerEvaluations, serial->OptimizerEvaluations);
	ASSERT_EQ(parallel->Candidates.size(), serial->Candidates.size());
	ASSERT_FALSE(serial->Candidates.empty());
	for(size_t i = 0; i < serial->Candidates.size(); ++i) {
		auto& a = serial->Candidates[i];
		auto& b = parallel->Candidates[i];
		EXPECT_EQ(a.Shapes, b.Shapes);
		EXPECT_EQ(a.Magnitudes, b.Magnitudes);
		EXPECT_EQ(Text(a.Source.Economy), Text(b.Source.Economy));
		EXPECT_DOUBLE_EQ(a.Fitness.Score, b.Fitness.Score);
		EXPECT_EQ(Playthrough(a.Optimized->Result), Playthrough(b.Optimized->Result));
	}
}

TEST(GenerationTest, ShapeDiversityIsNotCollapsedByNearlyEqualMagnitudes) {
	auto settings = Settings();
	settings.VaryShapes = true;
	settings.MutationPercent = 1e-10;
	settings.MaxPasses = 1;
	settings.Variations = 64;
	settings.Finalists = settings.Keep = 8;
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.OptimizationGain.Weight = 0;
	targets.CompletionTime = {0, 120, 1, 120};
	auto result = GenerateEconomies(Example(), targets, settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_GT(result->Candidates.size(), 1u);
	for(size_t i = 0; i < result->Candidates.size(); ++i) {
		auto& a = result->Candidates[i];
		for(auto magnitude : a.Magnitudes) EXPECT_NEAR(magnitude, 1, 1e-10);
		for(size_t j = i + 1; j < result->Candidates.size(); ++j) {
			auto& b = result->Candidates[j];
			EXPECT_NE(a.Shapes, b.Shapes);
			EXPECT_NE(Playthrough(a.Optimized->Result), Playthrough(b.Optimized->Result));
		}
	}
}

TEST(GenerationTest, RejectsTierInversionsFromPayoutIntervalsAndThresholds) {
	auto settings = Settings();
	auto scenario = Example();
	auto& earlier = scenario.Economy.Generators[0];
	auto& later = scenario.Economy.Generators[1];
	later.PayoutIntervalMultiplier.SetExpression("10");
	auto tied = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(tied);
	EXPECT_NE(tied.error().find("Tier order: buying Classes must add more income/sec than buying Students at 0 owned"), std::string::npos);

	later.PayoutIntervalMultiplier.SetExpression("1");
	earlier.Income.Thresholds = {{7, 100}};
	auto inverted = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(inverted);
	EXPECT_NE(inverted.error().find("at 6 owned"), std::string::npos);

	earlier.Income.Thresholds.clear();
	earlier.Costs.at("clicks").SetExpression("1000 * 1.15 ^ x");
	auto priceInversion = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(priceInversion);
	EXPECT_NE(priceInversion.error().find("Tier order: Classes must cost more than Students at 0 owned"), std::string::npos);
}

TEST(GenerationTest, DoesNotCompareGeneratorsWithDifferentOutputOrCostResources) {
	for(auto differentOutput : {false, true}) {
		auto scenario = Example();
		auto& later = scenario.Economy.Generators[1];
		later.Income.SetExpression("0.1 * x");
		if(differentOutput) later.OutputResource = "books";
		else later.Costs.emplace("books", GE::Curve{"50 * 1.15 ^ x"});
		auto result = GenerateEconomies(scenario, Targets(), Settings());
		ASSERT_TRUE(result) << result.error();
		EXPECT_FALSE(result->Candidates.empty());
	}
}

TEST(GenerationTest, EveryCostMustOutgrowIncomeEvenInAnotherResource) {
	auto scenario = Example();
	auto& costs = scenario.Economy.Generators[0].Costs;
	costs.emplace("books", GE::Curve{"1 + x ^ 4"});
	auto settings = Settings();
	auto sameFamily = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(sameFamily);
	EXPECT_NE(sameFamily.error().find("Students books cost must grow faster"), std::string::npos);

	costs.at("books").SetExpression("1 + sin(x)");
	auto unknown = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(unknown);
	EXPECT_NE(unknown.error().find("Cannot identify the books cost growth family"), std::string::npos);

	settings.VaryShapes = true;
	settings.Variations = 32;
	auto reshaped = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(reshaped) << reshaped.error();
	ASSERT_FALSE(reshaped->Candidates.empty());
	for(auto& candidate : reshaped->Candidates) {
		ASSERT_EQ(candidate.Shapes.size(), 3u);
		for(auto& shape : candidate.Shapes) {
			ASSERT_TRUE(shape);
			EXPECT_EQ(shape->Family, GrowthFamily::Exponential);
		}
	}
}

TEST(GenerationTest, IntervalMutationPreservesPayoutsAndCurvesWithinMillisecondBounds) {
	auto scenario = Example();
	scenario.Economy.Generators[0].PayoutIntervalMultiplier.SetExpression("1 + x / 10");
	scenario.Economy.Generators[0].Thresholds = {{2, 3, 2}};
	auto original = Text(scenario.Economy);
	auto settings = Settings();
	auto baseline = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(baseline) << baseline.error();
	ASSERT_TRUE(baseline->BaselineScore);
	settings.VaryIntervals = true;
	settings.MinimumIntervalSeconds = 0.2501;
	settings.MaximumIntervalSeconds = 0.2519;
	auto result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_TRUE(result) << result.error();
	EXPECT_EQ(result->BaselineScore, baseline->BaselineScore);
	EXPECT_EQ(Text(scenario.Economy), original);
	ASSERT_FALSE(result->Candidates.empty());
	for(auto& candidate : result->Candidates) {
		ASSERT_EQ(candidate.PayoutIntervals.size(), scenario.Economy.Generators.size());
		for(size_t i = 0; i < candidate.PayoutIntervals.size(); ++i) {
			auto& before = scenario.Economy.Generators[i];
			auto& after = candidate.Source.Economy.Generators[i];
			EXPECT_EQ(candidate.PayoutIntervals[i], BaseTime{251});
			EXPECT_EQ(after.TimePerIncome, BaseTime{251});
			EXPECT_EQ(after.Income.GetExpression(), before.Income.GetExpression());
			EXPECT_EQ(after.PayoutIntervalMultiplier.GetExpression(), before.PayoutIntervalMultiplier.GetExpression());
			ASSERT_EQ(after.Thresholds.size(), before.Thresholds.size());
			for(size_t t = 0; t < before.Thresholds.size(); ++t) {
				EXPECT_EQ(after.Thresholds[t].Index, before.Thresholds[t].Index);
				EXPECT_EQ(after.Thresholds[t].IncomeMultiplier, before.Thresholds[t].IncomeMultiplier);
				EXPECT_EQ(after.Thresholds[t].SpeedMultiplier, before.Thresholds[t].SpeedMultiplier);
			}
			auto vars = Math::VarMap{{"x", 1}};
			EXPECT_DOUBLE_EQ(after.GetIncomePerPayout(vars), before.GetIncomePerPayout(vars));
			EXPECT_GT(after.GetIncomePerSecond(vars), before.GetIncomePerSecond(vars));
		}
		ASSERT_TRUE(candidate.Optimized);
		auto score = EvaluateFitness(*candidate.Optimized, Targets(), &candidate.Source);
		ASSERT_TRUE(score) << score.error();
		EXPECT_DOUBLE_EQ(score->Score, candidate.Fitness.Score);
	}
}

TEST(GenerationTest, IntervalMutationReproducesAcrossWorkersWithAndWithoutShapes) {
	for(auto shapes : {false, true}) {
		auto settings = Settings();
		settings.VaryIntervals = true;
		settings.VaryShapes = settings.VaryIncome = shapes;
		settings.Variations = 8;
		settings.MinimumIntervalSeconds = 0.4;
		settings.MaximumIntervalSeconds = 2;
		auto serial = GenerateEconomies(Example(), Targets(), settings);
		ASSERT_TRUE(serial) << serial.error();
		settings.Workers = 4;
		auto parallel = GenerateEconomies(Example(), Targets(), settings);
		ASSERT_TRUE(parallel) << parallel.error();
		EXPECT_EQ(parallel->Evaluated, serial->Evaluated);
		EXPECT_EQ(parallel->Rejected, serial->Rejected);
		EXPECT_EQ(parallel->OptimizerEvaluations, serial->OptimizerEvaluations);
		ASSERT_EQ(parallel->Candidates.size(), serial->Candidates.size());
		ASSERT_FALSE(serial->Candidates.empty());
		for(size_t i = 0; i < serial->Candidates.size(); ++i) {
			auto& a = serial->Candidates[i];
			auto& b = parallel->Candidates[i];
			EXPECT_EQ(a.PayoutIntervals, b.PayoutIntervals);
			EXPECT_EQ(a.Shapes, b.Shapes);
			EXPECT_EQ(a.Magnitudes, b.Magnitudes);
			EXPECT_EQ(Text(a.Source.Economy), Text(b.Source.Economy));
			EXPECT_DOUBLE_EQ(a.Fitness.Score, b.Fitness.Score);
			EXPECT_EQ(Playthrough(a.Optimized->Result), Playthrough(b.Optimized->Result));
			for(auto interval : a.PayoutIntervals) {
				EXPECT_GE(interval, BaseTime{400});
				EXPECT_LE(interval, BaseTime{2000});
			}
		}
	}
}

TEST(GenerationTest, IntervalMutationSupportsEconomiesWithoutSelectedCurves) {
	auto scenario = Example();
	scenario.Economy.Generators.resize(1);
	scenario.Economy.Generators[0].Costs.clear();
	scenario.Economy.Generators[0].Income.SetExpression("1");
	scenario.Inputs.Generators.resize(1);
	scenario.Inputs.Targets = {{"clicks", 5}};
	auto settings = Settings();
	settings.Strategy = GE::StrategyKind::Opportunist;
	settings.VaryIntervals = true;
	settings.MinimumIntervalSeconds = settings.MaximumIntervalSeconds = 0.4;
	auto targets = Targets();
	targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.OptimizationGain.Weight = 0;
	auto result = GenerateEconomies(scenario, targets, settings);
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty());
	for(auto& candidate : result->Candidates) {
		EXPECT_TRUE(candidate.Magnitudes.empty());
		EXPECT_EQ(candidate.PayoutIntervals, std::vector<BaseTime>{BaseTime{400}});
		EXPECT_EQ(candidate.Source.Result.Stop, GE::SimulationStop::ObjectiveReached);
	}
	settings.MaximumIntervalSeconds = 2;
	auto varied = GenerateEconomies(scenario, targets, settings);
	ASSERT_TRUE(varied) << varied.error();
	ASSERT_GT(varied->Candidates.size(), 1u);
	for(size_t i = 1; i < varied->Candidates.size(); ++i) {
		EXPECT_TRUE(varied->Candidates[i].Magnitudes.empty());
		EXPECT_NE(varied->Candidates[i].PayoutIntervals, varied->Candidates.front().PayoutIntervals);
		EXPECT_NE(Playthrough(varied->Candidates[i].Optimized->Result), Playthrough(varied->Candidates.front().Optimized->Result));
	}
}

TEST(GenerationTest, IntervalMutationRejectsInvalidEnabledBounds) {
	auto settings = Settings();
	settings.VaryIntervals = true;
	for(auto bounds : {std::pair{0.0, 10.0}, {0.0009, 10.0}, {1.0, 0.5}, {0.1, 86401.0},
		{0.2501, 0.2509}, {std::numeric_limits<double>::quiet_NaN(), 10.0}, {0.1, std::numeric_limits<double>::infinity()}}) {
		settings.MinimumIntervalSeconds = bounds.first;
		settings.MaximumIntervalSeconds = bounds.second;
		auto result = GenerateEconomies(Example(), Targets(), settings);
		ASSERT_FALSE(result);
		EXPECT_NE(result.error().find("Payout interval bounds"), std::string::npos) << result.error();
	}
	for(auto interval : {0.001, 1.001, 1.003, 86400.0}) {
		settings.MinimumIntervalSeconds = settings.MaximumIntervalSeconds = interval;
		EXPECT_TRUE(ValidateGenerationSettings(settings)) << interval;
	}
	settings.VaryIntervals = false;
	settings.MinimumIntervalSeconds = -1;
	EXPECT_TRUE(ValidateGenerationSettings(settings));
}

TEST(GenerationTest, ParallelWorkersPreserveSeededResultsAndShareOptimizerBudget) {
	for(auto strategy : {GE::StrategyKind::Greedy, GE::StrategyKind::Random, GE::StrategyKind::Lookahead, GE::StrategyKind::Opportunist}) {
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
			EXPECT_GE(parallel->OptimizerCompletedPasses, 1 + serial->Passes);
			EXPECT_LE(parallel->OptimizerCompletedPasses, 1 + serial->Passes * 3);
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
				auto allocated = b.Optimized->HillClimb->Execution.Workers;
				bool shared = false;
				for(size_t finalists = 1; finalists <= 3; ++finalists)
					shared |= allocated == parallel->Workers / std::min(parallel->Workers, finalists);
				EXPECT_TRUE(shared);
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

TEST(GenerationTest, OpportunistRejectsUnsupportedScenariosBeforeSearch) {
	auto settings = Settings();
	settings.Strategy = GE::StrategyKind::Opportunist;
	auto scenario = Example();
	scenario.Economy.Generators[1].OutputResource = "wood";
	auto result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(result);
	EXPECT_NE(result.error().find("Opportunist requires"), std::string::npos);
	scenario = Example();
	scenario.Inputs.Goal = GE::SimulationGoal::TimeLimit;
	result = GenerateEconomies(scenario, Targets(), settings);
	ASSERT_FALSE(result);
	EXPECT_NE(result.error().find("Opportunist requires"), std::string::npos);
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
	auto matched = GenerateEconomies(Example(), perfect, settings);
	ASSERT_TRUE(matched) << matched.error();
	EXPECT_EQ(matched->Stop, "Target match");
	perfect.CompletionTime = {100000, 100001, 1, 120};
	auto stalled = GenerateEconomies(Example(), perfect, settings);
	ASSERT_TRUE(stalled) << stalled.error();
	EXPECT_EQ(stalled->Stop, "No improvement");
	EXPECT_LT(stalled->Passes, 20u);
}

TEST(GenerationTest, SavesPlayableVariationsAndRetriesPartialSavesWithoutDuplicatingRecords) {
	auto root = std::filesystem::temp_directory_path() / ("GenerationFiles_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directory(root);
	auto settings = Settings();
	settings.VaryShapes = settings.VaryIncome = settings.VaryIntervals = true;
	auto result = GenerateEconomies(Example(), Targets(), settings);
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
	EXPECT_EQ(economies.Load(1, saved.VariationId).Name, "Generation test - Income+Cost+Interval 1");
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
	EXPECT_EQ(Text(source.Economy), Text(economies.Load(1, saved.VariationId)));
	for(size_t i = 0; i < source.Economy.Generators.size(); ++i) {
		EXPECT_EQ(source.Economy.Generators[i].TimePerIncome, result->Candidates.front().PayoutIntervals[i]);
		EXPECT_EQ(optimized.Economy.Generators[i].TimePerIncome, result->Candidates.front().PayoutIntervals[i]);
		EXPECT_EQ(source.Economy.Generators[i].Income.GetExpression(), result->Candidates.front().Source.Economy.Generators[i].Income.GetExpression());
		EXPECT_EQ(source.Economy.Generators[i].Costs.at("clicks").GetExpression(), result->Candidates.front().Source.Economy.Generators[i].Costs.at("clicks").GetExpression());
	}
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

TEST(GenerationTest, FinalWaitAloneCanScreenOptimizeAndRescoreInBothUnits) {
	for(auto unit : {FinalWaitUnit::Seconds, FinalWaitUnit::CompletionPercent}) {
		auto targets = Targets();
		targets.PurchaseWait.Weight = targets.StreakLength.Weight = targets.CompletionTime.Weight = targets.OptimizationGain.Weight = 0;
		targets.FinalWait = {5, 5, 2, 5};
		targets.FinalWaitUnits = unit;
		auto result = GenerateEconomies(Example(), targets, Settings());
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Candidates.empty());
		for(auto& candidate : result->Candidates) {
			ASSERT_TRUE(candidate.Optimized);
			auto rescored = EvaluateFitness(*candidate.Optimized, targets, &candidate.Source);
			ASSERT_TRUE(rescored) << rescored.error();
			EXPECT_DOUBLE_EQ(rescored->Score, candidate.Fitness.Score);
			EXPECT_DOUBLE_EQ(candidate.Fitness.Measurements[4].WeightFraction, 1);
		}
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
