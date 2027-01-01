#include <EconomyTool/EconomyDesign.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <fstream>
#include <limits>

using namespace EconomyTool;

TEST(EconomyDesignTest, ProgressionConsistencyFavorsBalancedErasAndZeroDisablesPreference) {
	EconomyDesign design;
	design.Prestige = design.Milestones = design.Clicking = 0;
	auto normal = PrepareEconomyDesign(design);
	design.ProgressionConsistency = 100;
	auto strict = PrepareEconomyDesign(design);
	design.ProgressionConsistency = 0;
	auto off = PrepareEconomyDesign(design);
	ASSERT_TRUE(normal && strict && off);
	EXPECT_GT(normal->Targets.ProgressionPhase.Weight, 0);
	EXPECT_GT(strict->Targets.ProgressionPhase.Weight, normal->Targets.ProgressionPhase.Weight);
	EXPECT_GT(strict->Targets.ProgressionPhase.Minimum, normal->Targets.ProgressionPhase.Minimum);
	EXPECT_LT(strict->Targets.ProgressionPhase.Maximum, normal->Targets.ProgressionPhase.Maximum);
	EXPECT_EQ(off->Targets.ProgressionPhase.Weight, 0);
	strict->Targets.ForcedWait.Weight = 0;
	off->Targets.ForcedWait.Weight = 0;
	Ui::SimulationRun run{.Economy = strict->Scenario.Economy, .Inputs = strict->Scenario.Inputs};
	run.Result.Stop = GE::SimulationStop::ObjectiveReached;
	run.Result.Elapsed = OneSecond * 100;
	run.Result.Actions = {{1, 20 * OneSecond}, {2, 40 * OneSecond}, {3, 60 * OneSecond}, {4, 80 * OneSecond}};
	auto balanced = EvaluateFitness(run, strict->Targets);
	run.Result.Actions = {{1, 50 * OneSecond}, {2, 75 * OneSecond}, {3, 88 * OneSecond}, {4, 94 * OneSecond}};
	auto uneven = EvaluateFitness(run, strict->Targets);
	ASSERT_TRUE(balanced && uneven);
	EXPECT_GT(balanced->Score, uneven->Score);
	auto unweighted = EvaluateFitness(run, off->Targets);
	ASSERT_TRUE(unweighted);
	EXPECT_EQ(unweighted->Measurements[7].WeightFraction, 0);
	design.ProgressionConsistency = 101;
	EXPECT_FALSE(PrepareEconomyDesign(design));
}

TEST(EconomyDesignTest, LongTimedDesignsWithPrestigeSpreadTierCostsFasterThanIncome) {
	auto spread = [](const EconomyDesignSetup& setup) {
		auto& first = setup.Scenario.Economy.Generators.front();
		auto& last = setup.Scenario.Economy.Generators.back();
		return std::pair{std::log10(last.Costs.begin()->second.Evaluate({{"x", 0}}) / first.Costs.begin()->second.Evaluate({{"x", 0}})),
			std::log10(last.Income.Evaluate({{"x", 1}}) / first.Income.Evaluate({{"x", 1}}))};
	};
	EconomyDesign design;
	design.Objective = DesignObjective::MostBalance;
	design.PlayTimeMinutes = 600;
	design.Goal = 1000;
	auto small = PrepareEconomyDesign(design);
	design.Goal = 1e60;
	auto large = PrepareEconomyDesign(design);
	design.Prestige = 0;
	auto flat = PrepareEconomyDesign(design);
	ASSERT_TRUE(small && large && flat);
	auto [smallCost, smallIncome] = spread(*small);
	auto [largeCost, largeIncome] = spread(*large);
	EXPECT_GT(largeCost, smallCost + 20);
	EXPECT_GT(largeIncome, smallIncome);
	EXPECT_LT(largeIncome - smallIncome, (largeCost - smallCost) / 5);
	EXPECT_GT(large->Search.MinimumPrestigeBonus, small->Search.MaximumPrestigeBonus);
	EXPECT_GT(large->Search.MinimumPrestigeGrowth, small->Search.MinimumPrestigeGrowth);
	EXPECT_NEAR(spread(*flat).first, smallCost, 1e-6);
	EXPECT_GT(large->Targets.OpeningCost.Weight, 0);

	// Refining keeps an existing economy's own growth.
	design.Prestige = 50;
	auto refined = PrepareEconomyDesign(design, &small->Scenario.Economy);
	ASSERT_TRUE(refined) << refined.error();
	EXPECT_NEAR(spread(*refined).first, smallCost, 1e-6);

	design.Objective = DesignObjective::ReachBalance;
	auto reach = PrepareEconomyDesign(design);
	ASSERT_TRUE(reach);
	EXPECT_EQ(reach->Targets.OpeningCost.Weight, 0);
	EXPECT_NEAR(spread(*reach).first, smallCost, 1e-6);
}

TEST(EconomyDesignTest, FirstGeneratorPaysBackWithinTheLongestWait) {
	EconomyDesign design;
	design.Objective = DesignObjective::MostBalance;
	for(auto [minutes, wait] : {std::pair{5, 30.0}, {60, 30.0}, {600, 180.0}}) {
		design.SetPlayTime(minutes);
		auto setup = PrepareEconomyDesign(design);
		ASSERT_TRUE(setup) << setup.error();
		EXPECT_EQ(setup->Search.MaximumOpeningPayback, wait);
		EXPECT_LT(OpeningPayback(setup->Scenario.Economy), wait);
		EXPECT_LE(ClickPaybackRatio(setup->Scenario.Economy), 1);
	}

	// Refining a slower economy keeps its pace.
	auto slow = PrepareEconomyDesign(design)->Scenario.Economy;
	auto& cost = slow.Generators.front().Costs.begin()->second;
	cost.SetExpression("(" + cost.GetExpression() + ") * 5");
	auto refined = PrepareEconomyDesign(design, &slow);
	ASSERT_TRUE(refined) << refined.error();
	EXPECT_FALSE(refined->Search.MaximumOpeningPayback);
	EXPECT_NEAR(OpeningPayback(refined->Scenario.Economy), OpeningPayback(slow), 1e-6);
}

TEST(EconomyDesignTest, ManyTierDesignsVaryWithoutSwappingTiers) {
	EconomyDesign design;
	design.Objective = DesignObjective::MostBalance;
	design.Generators = 30;
	design.Prestige = design.Milestones = design.Clicking = 0;
	design.Candidates = 1;
	design.TargetMatch.reset();
	auto setup = PrepareEconomyDesign(design);
	ASSERT_TRUE(setup) << setup.error();
	setup->Search.MaxPasses = 1;
	setup->Search.Starts = 8;
	setup->Search.Variations = 4;
	// Counts only tier swaps, not slow openings.
	setup->Search.MaximumOpeningPayback.reset();
	setup->Search.OptimizerSeconds = 1;
	setup->Search.Workers = 2;
	auto result = GenerateEconomies(setup->Scenario, setup->Targets, setup->Search);
	ASSERT_TRUE(result) << result.error();
	EXPECT_FALSE(result->Candidates.empty());
	EXPECT_LT(result->Rejected, result->Evaluated / 2) << result->LastRejection;
}

TEST(EconomyDesignTest, FeatureOffCreatesPlayableIdleStartAndEmphasisAddsMilestones) {
	EconomyDesign design;
	design.Prestige = design.Milestones = design.Clicking = 0;
	auto idle = PrepareEconomyDesign(design);
	ASSERT_TRUE(idle) << idle.error();
	EXPECT_FALSE(idle->Scenario.Economy.Prestige);
	EXPECT_FALSE(idle->Scenario.Economy.Click);
	EXPECT_EQ(idle->Scenario.Inputs.Generators.front().Count, 1);
	for(auto& generator : idle->Scenario.Economy.Generators) EXPECT_TRUE(generator.Thresholds.empty());
	design.Milestones = 25;
	auto sparse = PrepareEconomyDesign(design);
	design.Milestones = 100;
	design.Clicking = 100;
	auto active = PrepareEconomyDesign(design);
	ASSERT_TRUE(sparse && active);
	EXPECT_LT(sparse->Scenario.Economy.Generators.front().Thresholds.size(), active->Scenario.Economy.Generators.front().Thresholds.size());
	EXPECT_LT(sparse->Scenario.Economy.Generators.front().Thresholds.front().IncomeMultiplier,
		active->Scenario.Economy.Generators.front().Thresholds.front().IncomeMultiplier);
	EXPECT_EQ(active->Scenario.Inputs.Generators.front().Count, 0);
	EXPECT_TRUE(active->Search.VaryClickIncome && active->Search.VaryClickCosts);
	EXPECT_FALSE(active->Scenario.Economy.Click->IncomeThresholds.empty());
	EXPECT_FALSE(active->Scenario.Economy.Click->CostThresholds.empty());
	EXPECT_GT(active->Targets.LaterClickShare.Minimum, 0);
	EXPECT_EQ(active->Targets.LaterClickShare.Weight, 0);
	EXPECT_GT(active->Targets.LateClickShare.Weight, 0);
	EXPECT_GT(active->Targets.MaximumWait.Weight, 0);
	EXPECT_TRUE(active->Search.RequireClickPayback);
	EXPECT_LE(ClickPaybackRatio(active->Scenario.Economy), 1);
}

TEST(EconomyDesignTest, RefinementPreservesCurvesAndDoesNotMutateStartingEconomy) {
	EconomyDesign design;
	auto initial = PrepareEconomyDesign(design);
	ASSERT_TRUE(initial);
	auto source = initial->Scenario.Economy;
	source.Generators.front().Income.SetExpression("3 * x");
	source.Click->Income = "7 * 1.12 ^ x";
	design.Name = "More clicking";
	design.Clicking = 90;
	auto refined = PrepareEconomyDesign(design, &source);
	ASSERT_TRUE(refined) << refined.error();
	EXPECT_EQ(refined->Scenario.Economy.Name, "More clicking");
	EXPECT_EQ(refined->Scenario.Economy.Generators.front().Income.GetExpression(), "3 * x");
	EXPECT_EQ(refined->Scenario.Economy.Click->Income, source.Click->Income);
	EXPECT_TRUE(refined->Scenario.Economy.Prestige->Compounding);
	EXPECT_EQ(source.Name, initial->Scenario.Economy.Name);
	EXPECT_GT(refined->Targets.LaterClickShare.Minimum, initial->Targets.LaterClickShare.Minimum);
	design.Clicking = design.Prestige = design.Milestones = 0;
	auto disabled = PrepareEconomyDesign(design, &source);
	ASSERT_TRUE(disabled);
	EXPECT_FALSE(disabled->Scenario.Economy.Click);
	EXPECT_FALSE(disabled->Scenario.Economy.Prestige);
	EXPECT_TRUE(source.Click && source.Prestige);
}

TEST(EconomyDesignTest, AcceptsLongIntegerDurationsAndRejectsInvalidInputsAndMultipleResources) {
	EconomyDesign design;
	design.PlayTimeMinutes = 365 * 24 * 60;
	design.SearchTimeSeconds = 2 * 86400;
	auto longGame = PrepareEconomyDesign(design);
	ASSERT_TRUE(longGame) << longGame.error();
	EXPECT_GT(longGame->Scenario.Economy.Generators.front().Income.Evaluate({{"x", 1}}), 0);
	EXPECT_EQ(longGame->Search.SearchSeconds, 2 * 86400);
	design.Workers = 2;
	auto tuned = PrepareEconomyDesign(design);
	ASSERT_TRUE(tuned);
	EXPECT_EQ(tuned->Search.Workers, 2);
	design.Workers = -1;
	EXPECT_FALSE(PrepareEconomyDesign(design));
	design.Workers = 0;
	design.Goal = std::numeric_limits<double>::infinity();
	EXPECT_FALSE(PrepareEconomyDesign(design));
	design.Goal = 1000;
	design.Name = " ";
	EXPECT_FALSE(PrepareEconomyDesign(design));
	design.Name = "Valid";
	design.SearchTimeSeconds = 0;
	EXPECT_FALSE(PrepareEconomyDesign(design));
	design.SearchTimeSeconds = 10;
	auto multi = longGame->Scenario.Economy;
	multi.Generators.back().OutputResource = "Other";
	EXPECT_FALSE(PrepareEconomyDesign(design, &multi));
}

TEST(EconomyDesignTest, DefaultExperienceProducesCompletedCandidatesWithinSearchBudget) {
	EconomyDesign design;
	design.Goal = 10000;
	design.Candidates = 1;
	design.TargetMatch.reset();
	auto setup = PrepareEconomyDesign(design);
	ASSERT_TRUE(setup) << setup.error();
	setup->Search.MaxPasses = 2;
	setup->Search.Starts = 2;
	setup->Search.Variations = 3;
	setup->Search.OptimizerSeconds = 5;
	setup->Search.Workers = 1;
	auto result = GenerateEconomies(setup->Scenario, setup->Targets, setup->Search);
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty()) << result->LastRejection;
	for(auto& candidate : result->Candidates) {
		EXPECT_EQ(candidate.Source.Result.Stop, GE::SimulationStop::ObjectiveReached);
		EXPECT_EQ(candidate.Optimized->Result.Stop, GE::SimulationStop::ObjectiveReached);
		EXPECT_TRUE(candidate.Source.Economy.Click && candidate.Source.Economy.Prestige);
		EXPECT_EQ(candidate.Source.Inputs.Strategy, GE::StrategyKind::ExtendedOpportunist);
	}
}

TEST(EconomyDesignTest, ChainTemplateProducesCalibratedCandidates) {
	EconomyDesign design;
	design.Template = "revolution_chain";
	design.Objective = DesignObjective::MostBalance;
	design.Goal = 1000000;
	design.Candidates = 1;
	design.TargetMatch.reset();
	auto setup = PrepareEconomyDesign(design);
	ASSERT_TRUE(setup) << setup.error();
	EXPECT_EQ(setup->Scenario.Economy.Generators[1].Produces, "Miners");
	setup->Search.MaxPasses = 2;
	setup->Search.Starts = 2;
	setup->Search.Variations = 3;
	setup->Search.OptimizerSeconds = 5;
	setup->Search.Workers = 1;
	auto result = GenerateEconomies(setup->Scenario, setup->Targets, setup->Search);
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty()) << result->LastRejection;
	auto& run = *result->Candidates.front().Optimized;
	// The tiny search budget leaves the optimizer room to improve after the last rescale.
	EXPECT_NEAR(run.Result.Samples.back().Resources.at("points").Balance, design.Goal, design.Goal * 0.1);
	design.Template = "missing";
	EXPECT_FALSE(PrepareEconomyDesign(design));
}

namespace {
	class DesignFilesTest : public ::testing::Test {
	protected:
		std::filesystem::path Root;
		void SetUp() override {
			Root = std::filesystem::temp_directory_path() / ("EconomyDesign_" +
				std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			std::filesystem::create_directories(Root);
		}
		void TearDown() override { std::filesystem::remove_all(Root); }
	};
}

TEST(EconomyDesignTest, DefaultPurchasePaceFollowsPlayTimeUntilEdited) {
	EconomyDesign design;
	design.SetPlayTime(600);
	EXPECT_EQ(design.PaceMinimum, 1);
	EXPECT_EQ(design.PaceMaximum, 10);
	design.SetPlayTime(5);
	EXPECT_EQ(design.PaceMinimum, 10);
	EXPECT_EQ(design.PaceMaximum, 60);
	design.PaceMinimum = 3;
	design.SetPlayTime(600);
	EXPECT_EQ(design.PaceMinimum, 3);
	EXPECT_EQ(design.PaceMaximum, 60);
}

TEST_F(DesignFilesTest, SettingsRoundTripAndFailedSavePreservesPreviousSettings) {
	EconomyDesign design;
	design.TargetMatch.reset();
	design.PlayTimeMinutes = 525600;
	design.ProgressionConsistency = 87;
	design.Objective = DesignObjective::MostBalance;
	design.Template = "revolution_chain";
	design.IncomeGoal = 1234;
	design.PaceMinimum = 2;
	design.PaceSeconds = 3600;
	design.Workers = 3;
	EXPECT_FALSE(LoadEconomyDesign(Root));
	SaveEconomyDesign(Root, design);
	EXPECT_EQ(LoadEconomyDesign(Root), design);
	std::ofstream(Root / "design.json.tmp") << "existing";
	auto edited = design;
	edited.Clicking = 100;
	EXPECT_THROW(SaveEconomyDesign(Root, edited), std::runtime_error);
	EXPECT_EQ(LoadEconomyDesign(Root), design);
	std::ofstream(Root / "design.json", std::ios::trunc) << "{}";
	EXPECT_THROW(LoadEconomyDesign(Root), std::exception);
}

TEST_F(DesignFilesTest, OlderDesignsDefaultProgressionConsistencyWithoutChangingOtherSettings) {
	EconomyDesign design;
	design.Clicking = 90;
	SaveEconomyDesign(Root, design);
	nlohmann::json value;
	{ std::ifstream input(Root / "design.json"); input >> value; }
	value.erase("progression_consistency");
	value.erase("workers");
	std::ofstream(Root / "design.json", std::ios::trunc) << value.dump();
	EXPECT_EQ(LoadEconomyDesign(Root), design);
	value["workers"] = 0.5;
	std::ofstream(Root / "design.json", std::ios::trunc) << value.dump();
	EXPECT_THROW(LoadEconomyDesign(Root), std::invalid_argument);
}

TEST_F(DesignFilesTest, SavesAndPromotesRealCandidatesWithoutOverwritingCollectionAndRetriesWithoutDuplicates) {
	EconomyDesign design;
	design.Goal = 1000;
	design.Prestige = design.Milestones = 0;
	design.Candidates = 2;
	auto setup = PrepareEconomyDesign(design);
	ASSERT_TRUE(setup) << setup.error();
	setup->Search.Workers = 1;
	setup->Search.MaxPasses = 2;
	setup->Search.Variations = 3;
	setup->Search.Starts = 2;
	auto result = GenerateEconomies(setup->Scenario, setup->Targets, setup->Search);
	ASSERT_TRUE(result) << result.error();
	ASSERT_FALSE(result->Candidates.empty()) << result->LastRejection;
	SavedDesignEconomy collection;
	SaveDesignEconomy(Root, design, setup->Scenario.Economy, collection);
	SavedGenerationCandidate saved;
	auto& candidate = result->Candidates.front();
	SaveGenerationCandidate(Root, *collection.EconomyId, design.Name, candidate, saved);
	ASSERT_TRUE(saved.VariationId && saved.ScenarioId);
	auto variations = Ui::EconomyFiles(Root).ListVariations(*collection.EconomyId);
	SavedDesignEconomy promoted;
	SaveDesignEconomy(Root, design, candidate.Source.Economy, promoted, &candidate);
	ASSERT_TRUE(promoted.EconomyId && promoted.ScenarioId && promoted.SourceRunId);
	EXPECT_NE(promoted.EconomyId, collection.EconomyId);
	EXPECT_EQ(Ui::EconomyFiles(Root).ListVariations(*collection.EconomyId).size(), variations.size());
	auto scenarios = Ui::ScenarioFiles(Root).ListScenarios(*promoted.EconomyId);
	auto runs = Ui::ScenarioFiles(Root).ListRuns(*promoted.EconomyId, *promoted.ScenarioId);
	SaveDesignEconomy(Root, design, candidate.Source.Economy, promoted, &candidate);
	EXPECT_EQ(Ui::ScenarioFiles(Root).ListScenarios(*promoted.EconomyId).size(), scenarios.size());
	EXPECT_EQ(Ui::ScenarioFiles(Root).ListRuns(*promoted.EconomyId, *promoted.ScenarioId).size(), runs.size());
	EXPECT_EQ(LoadEconomyDesign(Ui::EconomyFiles(Root).Directory(*promoted.EconomyId)), design);
	ASSERT_TRUE(runs.at(*promoted.SourceRunId).Value);
	EXPECT_EQ(runs.at(*promoted.SourceRunId).Value->Result.Stop, GE::SimulationStop::ObjectiveReached);
}

TEST(EconomyDesignTest, AddsGlobalMilestonesOnlyWhenMilestonesExceedHalf) {
	auto globals = [](double milestones) {
		EconomyDesign design;
		design.Milestones = milestones;
		auto setup = PrepareEconomyDesign(design);
		EXPECT_TRUE(setup);
		if(!setup) return std::ptrdiff_t{-1};
		return std::ranges::count_if(setup->Scenario.Economy.Generators.front().Thresholds, [](auto& threshold) { return threshold.AllGenerators; });
	};
	EXPECT_EQ(globals(50), 0);
	EXPECT_EQ(globals(51), 5);
}

TEST(EconomyDesignTest, SharedTickKeepsIncomeRatesAndTurnsGlobalBonusesIntoSpeed) {
	EconomyDesign design;
	auto separate = PrepareEconomyDesign(design);
	design.SharedIncomeTick = true;
	auto shared = PrepareEconomyDesign(design);
	ASSERT_TRUE(separate && shared);
	auto rate = [](const GE::Economy& economy, size_t count) {
		Math::VarMap vars;
		for(auto& generator : economy.Generators) vars[generator.Name + "_Count"] = static_cast<double>(count);
		vars["x"] = static_cast<double>(count);
		return economy.IncomePerSecond(economy.Generators.front(), vars);
	};
	auto& economy = shared->Scenario.Economy;
	ASSERT_EQ(economy.IncomeTick, OneSecond * 2);
	for(size_t count : {1, 5, 25}) EXPECT_NEAR(rate(economy, count), rate(separate->Scenario.Economy, count), rate(economy, count) * 0.01); // Millisecond rounding
	auto restored = PrepareEconomyDesign(EconomyDesign{}, &economy);
	ASSERT_TRUE(restored);
	EXPECT_FALSE(restored->Scenario.Economy.IncomeTick);
	EXPECT_NEAR(rate(restored->Scenario.Economy, 1), rate(separate->Scenario.Economy, 1), 1e-9);
	design.PayoutSeconds = 0.1;
	EXPECT_FALSE(PrepareEconomyDesign(design));
}

TEST(EconomyDesignTest, SearchVariesPayoutPacingWithoutChangingEarnings) {
	for(auto shared : {false, true}) {
		EconomyDesign design;
		design.Prestige = design.Clicking = 0;
		design.SharedIncomeTick = shared;
		design.PlayTimeMinutes = 1;
		design.TargetMatch.reset();
		auto setup = PrepareEconomyDesign(design);
		ASSERT_TRUE(setup) << setup.error();
		auto search = setup->Search;
		search.VaryIncome = search.VaryCosts = false;
		search.Starts = search.Variations = search.MaxPasses = 2;
		search.OptimizerSeconds = 0.5;
		search.MinimumDiversity = 0;
		auto result = GenerateEconomies(setup->Scenario, setup->Targets, search);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Candidates.empty());
		auto rate = [](const GE::Economy& economy) {
			Math::VarMap vars{{"x", 1}};
			for(auto& generator : economy.Generators) vars[generator.Name + "_Count"] = 1;
			return economy.IncomePerSecond(economy.Generators.back(), vars);
		};
		auto expected = rate(setup->Scenario.Economy);
		for(auto& candidate : result->Candidates) {
			EXPECT_NEAR(rate(candidate.Source.Economy), expected, expected * 1e-9);
			for(auto interval : candidate.PayoutIntervals) {
				EXPECT_GE(interval, OneSecond);
				EXPECT_LE(interval, OneSecond * 4);
			}
			EXPECT_EQ(candidate.TickSpeeds.size(), shared ? 5u : 0u);
			for(auto& threshold : candidate.Source.Economy.Generators.front().Thresholds) {
				if(!threshold.AllGenerators) continue;
				EXPECT_NEAR(threshold.IncomeMultiplier * threshold.SpeedMultiplier, 2, 1e-9);
				if(shared) {
					EXPECT_GE(threshold.SpeedMultiplier, 1.2);
					EXPECT_LE(threshold.SpeedMultiplier, 2);
				}
			}
		}
	}
}

TEST(EconomyDesignTest, ObjectivesSetGoalsAndTimeBoxesProduceCompletedCandidates) {
	for(auto objective : {DesignObjective::ReachIncome, DesignObjective::MostBalance, DesignObjective::MostIncome}) {
		EconomyDesign design;
		design.Objective = objective;
		design.Goal = 5000000;
		design.IncomeGoal = 1000;
		design.PlayTimeMinutes = 2;
		design.Candidates = 1;
		design.TargetMatch.reset();
		auto setup = PrepareEconomyDesign(design);
		ASSERT_TRUE(setup) << setup.error();
		auto timed = objective != DesignObjective::ReachIncome;
		auto& inputs = setup->Scenario.Inputs;
		EXPECT_EQ(inputs.Goal, timed ? GE::SimulationGoal::TimeLimit : GE::SimulationGoal::ResourceIncome);
		EXPECT_EQ(inputs.TimeLimitSeconds, timed ? 120 : 480);
		EXPECT_EQ(inputs.Maximize == GE::TimeLimitMeasure::Balance, objective == DesignObjective::MostBalance);
		EXPECT_EQ(setup->Targets.CompletionTime.Weight == 0, timed);
		EXPECT_EQ(setup->Targets.FinalWaitUnits == FinalWaitUnit::CompletionPercent && setup->Targets.FinalWait.Weight > 0,
			objective == DesignObjective::MostBalance);
		setup->Search.MaxPasses = 2;
		setup->Search.Starts = 2;
		setup->Search.Variations = 3;
		setup->Search.OptimizerSeconds = 2;
		setup->Search.Workers = 1;
		auto result = GenerateEconomies(setup->Scenario, setup->Targets, setup->Search);
		ASSERT_TRUE(result) << result.error();
		ASSERT_FALSE(result->Candidates.empty()) << result->LastRejection;
		EXPECT_EQ(result->Candidates.front().Source.Result.Stop, GE::SimulationStop::ObjectiveReached);
		if(timed) {
			auto& run = *result->Candidates.front().Optimized;
			auto& [resource, target] = *run.Inputs.Targets.begin();
			auto& amounts = run.Result.Samples.back().Resources.at(resource);
			auto amount = objective == DesignObjective::MostBalance ? amounts.Balance : amounts.Income;
			EXPECT_EQ(target, objective == DesignObjective::MostBalance ? 5000000 : 1000);
			EXPECT_NEAR(amount, target, target * 0.15);
		}
		EXPECT_EQ(ParseDesignObjective(DesignObjectiveName(objective)), objective);
	}
	EXPECT_THROW(ParseDesignObjective("unknown"), std::invalid_argument);
}

TEST(EconomyDesignTest, PaceScoresEachPartOfTheRunAndCountsBurstsOnce) {
	EconomyDesign design;
	design.Prestige = design.Milestones = design.Clicking = 0;
	auto setup = PrepareEconomyDesign(design);
	ASSERT_TRUE(setup) << setup.error();
	auto targets = setup->Targets;
	targets.ForcedWait.Weight = targets.StrategicWait.Weight = 0;
	Ui::SimulationRun run{.Economy = setup->Scenario.Economy, .Inputs = setup->Scenario.Inputs};
	run.Result.Stop = GE::SimulationStop::ObjectiveReached;
	run.Result.Elapsed = OneSecond * 120;
	for(int i = 1; i <= 20; ++i) run.Result.Actions.push_back({static_cast<size_t>(i % 2), OneSecond * (3 * i)});
	auto steady = EvaluateFitness(run, targets);
	ASSERT_TRUE(steady) << steady.error();
	EXPECT_EQ(*steady->Measurements[10].Penalty, 0);
	for(int i = 0; i < 20; ++i) run.Result.Actions[i] = {1, OneSecond * (i < 19 ? 1 : 60)};
	auto burst = EvaluateFitness(run, targets);
	ASSERT_TRUE(burst);
	EXPECT_EQ(*burst->Measurements[10].Value, 2);
	EXPECT_GT(*burst->Measurements[10].Penalty, 0);
}
