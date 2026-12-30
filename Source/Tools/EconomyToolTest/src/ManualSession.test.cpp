#include <EconomyTool/Ui/ManualSession.h>
#include <EconomyTool/Ui/SimulationRun.h>
#include <gtest/gtest.h>
#include <cmath>

using namespace EconomyTool::Ui;

namespace {
	GE::Economy Farm() {
		return {.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"},
			.Costs = {{"food", GE::Curve{"2 + x"}}}, .TimePerIncome = OneSecond}}};
	}

	GE::SimulationOptions Options() { return {.TimeLimit = OneSecond * 10}; }
	GE::SimulationState Start() { return {.Generators = {{1, ZeroTime}}}; }

	TEST(ManualSessionTest, BuyModesPlanAndPurchaseBatches) {
		auto economy = Farm();
		economy.Generators.front().Thresholds = {{4, 2.0}};
		GE::SimulationState start{.Generators = {{0, ZeroTime}}};
		start.Resources.AddBalance("food", 10); // Costs 2, 3, 4, 5, ...
		auto session = ManualSession::Create(economy, start, Options());
		ASSERT_TRUE(session) << session.error();
		auto max = session->Plan(0, BuyMode::Max);
		ASSERT_TRUE(max) << max.error();
		EXPECT_EQ(max->Count, 3);
		EXPECT_EQ(max->Costs.at("food"), 9);
		auto next = session->Plan(0, BuyMode::Next);
		ASSERT_TRUE(next);
		EXPECT_EQ(next->Count, 4);
		EXPECT_EQ(next->Costs.at("food"), 14);
		EXPECT_FALSE(next->Affordable);
		ASSERT_TRUE(session->Buy(0, BuyMode::Next));
		EXPECT_EQ(session->State().Generators[0].Count, 0);
		ASSERT_TRUE(session->Buy(0, BuyMode::Max));
		EXPECT_EQ(session->State().Generators[0].Count, 3);
		EXPECT_EQ(session->Actions().size(), 3);
		auto none = session->Plan(0, BuyMode::Max);
		ASSERT_TRUE(none);
		EXPECT_EQ(none->Count, 1);
		EXPECT_FALSE(none->Affordable);
	}

	TEST(ManualSessionTest, ClickAndUpgradeWorkInExplicitManualMode) {
		auto economy = Farm();
		economy.Click = GE::ClickRule{"food", "1 + x", "food", "2"};
		GE::SimulationState start{.Generators = {{0, ZeroTime}}};
		GE::SimulationOptions options{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 10,
			.Targets = {{"food", 4}}, .Clicking = GE::ClickMode::Manual};
		auto session = ManualSession::Create(economy, start, options);
		ASSERT_TRUE(session) << session.error();
		ASSERT_TRUE(session->Click().value());
		EXPECT_EQ(session->ClickCount(), 1);
		EXPECT_FALSE(session->UpgradeClick().value());
		ASSERT_TRUE(session->Click().value());
		ASSERT_TRUE(session->UpgradeClick().value());
		EXPECT_EQ(session->State().ClickUpgrades, 1);
		ASSERT_TRUE(session->Click().value());
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 2);
		ASSERT_TRUE(session->Click().value());
		EXPECT_EQ(session->Stop(), GE::SimulationStop::ObjectiveReached);
		EXPECT_EQ(session->ClickCount(), 4);
		EXPECT_FALSE(session->Click());
	}

	TEST(ManualSessionTest, ManualClicksDoNotAccumulateAutomaticallyAndPrestigeResetsUpgrades) {
		auto economy = Farm();
		economy.Click = GE::ClickRule{"food", "1 + x", "food", "1"};
		economy.Prestige = GE::PrestigeRule{"food", "2 * 10 ^ p"};
		GE::SimulationState start{.Generators = {{0, ZeroTime}}};
		GE::SimulationOptions options{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimit = OneSecond * 10,
			.Targets = {{"food", 10}}, .PrestigeResetCounts = {0}, .Clicking = GE::ClickMode::Manual};
		auto session = ManualSession::Create(economy, start, options);
		ASSERT_TRUE(session) << session.error();
		ASSERT_TRUE(session->Advance(OneSecond));
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 0);
		ASSERT_TRUE(session->Click().value());
		ASSERT_TRUE(session->UpgradeClick().value());
		ASSERT_TRUE(session->Click().value());
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 2);
		ASSERT_TRUE(session->Prestige().value());
		EXPECT_EQ(session->State().ClickUpgrades, 0);
		EXPECT_EQ(session->ClickCount(), 2);
		ASSERT_TRUE(session->Click().value());
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 2);
		EXPECT_EQ(session->ClickCount(), 3);
	}

	TEST(ManualSessionTest, ClickPayoutMatchesDisplayedCurveAfterUpgradesAndPrestige) {
		auto economy = Farm();
		economy.Click = GE::ClickRule{"food", "1.08 ^ x", "food", "8 * 1.17 ^ x"};
		economy.Click->IncomeThresholds = {{56, 2.6}};
		economy.Click->CostThresholds = {{55, 1.2}};
		economy.Prestige = GE::PrestigeRule{"food", "100 * 10 ^ p"};
		GE::SimulationState start{.Generators = {{0, ZeroTime}}, .PrestigeLevel = 3, .ClickUpgrades = 55};
		start.Resources.AddBalance("food", 100000);
		GE::SimulationOptions options{.TimeLimit = 10 * OneSecond, .PrestigeResetCounts = {0}};
		auto session = ManualSession::Create(economy, start, options);
		ASSERT_TRUE(session) << session.error();
		auto shown = GE::EvaluateClick(economy, session->State().ClickUpgrades, session->State().PrestigeLevel);
		ASSERT_TRUE(shown) << shown.error();
		EXPECT_NEAR(shown->Income, 4 * std::pow(1.08, 55), 1e-8);
		auto before = session->State().Resources.GetBalance("food");
		ASSERT_TRUE(session->Click().value());
		EXPECT_NEAR(session->State().Resources.GetBalance("food") - before, shown->Income, 1e-8);
		ASSERT_TRUE(session->UpgradeClick().value());
		auto upgraded = GE::EvaluateClick(economy, session->State().ClickUpgrades, session->State().PrestigeLevel);
		ASSERT_TRUE(upgraded) << upgraded.error();
		before = session->State().Resources.GetBalance("food");
		ASSERT_TRUE(session->Click().value());
		EXPECT_NEAR(session->State().Resources.GetBalance("food") - before, upgraded->Income, 1e-8);
		EXPECT_GT(upgraded->Income, shown->Income);
		EXPECT_NEAR(upgraded->Income, 4 * std::pow(1.08, 56) * 2.6, 1e-8);
		EXPECT_NEAR(shown->UpgradeCost, 8 * std::pow(1.17, 55) * 1.2, 1e-8);
	}

	TEST(ManualSessionTest, ClickUpgradeReplayUsesAutomatedClickClock) {
		auto economy = Farm();
		economy.Click = GE::ClickRule{"food", "1 + x", "food", "1"};
		SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 10,
			.Generators = {{.Count = 0}}, .Targets = {{"food", 5}}};
		HumanRun human{.Purchases = {2}, .Elapsed = BaseTime{4000}, .ClickCount = 8};
		auto run = ReplayHuman(economy, inputs, human);
		ASSERT_TRUE(run) << run.error();
		auto prepared = PrepareSimulation(economy, inputs);
		ASSERT_TRUE(prepared) << prepared.error();
		auto replay = ReplaySession::Create(economy, prepared->first, prepared->second, run->Result);
		ASSERT_TRUE(replay) << replay.error();
		auto advanced = replay->Advance(run->Result.Elapsed);
		ASSERT_TRUE(advanced) << advanced.error();
		EXPECT_EQ(replay->Session().State().ClickUpgrades, 1u);
		EXPECT_EQ(replay->Session().State().ClickPhase, run->Result.FinalState.ClickPhase);
		EXPECT_DOUBLE_EQ(replay->Session().State().Resources.GetBalance("food"), run->Result.FinalState.Resources.GetBalance("food"));
	}

	TEST(ManualSessionTest, PrestigeCycleSolverTraceReplaysAcrossResetAndPayoutBoundaries) {
		auto economy = Farm();
		economy.Generators[0].Costs["food"] = GE::Curve{"1000000"};
		economy.Prestige = GE::PrestigeRule{"food", "2 * 4 ^ p"};
		SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 110,
			.Strategy = GE::StrategyKind::PrestigeCycles, .Generators = {{.Count = 1, .PayoutElapsedSeconds = 0.5}},
			.Targets = {{"food", 100}}};
		auto run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		auto prepared = PrepareSimulation(economy, inputs);
		ASSERT_TRUE(prepared);
		auto replay = ReplaySession::Create(economy, prepared->first, prepared->second, run->Result);
		ASSERT_TRUE(replay);
		for(auto time : {BaseTime{1499}, BaseTime{1500}, BaseTime{5500}, BaseTime{39500}}) {
			auto advanced = replay->Advance(time);
			ASSERT_TRUE(advanced) << advanced.error();
		}
		EXPECT_EQ(replay->Session().State().PrestigeLevel, 2u);
		EXPECT_EQ(replay->Session().Elapsed(), run->Result.Elapsed);
		EXPECT_EQ(replay->Session().State().Resources.GetBalance("food"), run->Result.FinalState.Resources.GetBalance("food"));
		economy.Generators[0].Costs["food"] = GE::Curve{"10 * 2 ^ x"};
		economy.Generators[0].Thresholds = {{5, 3, 1, true}};
		inputs.TimeLimitSeconds = 20000;
		inputs.Targets["food"] = 10000;
		economy.Prestige->Requirement = "100 * 10 ^ p";
		auto purchases = RunSimulation(economy, inputs);
		ASSERT_TRUE(purchases) << purchases.error();
		EXPECT_GT(purchases->Result.FinalState.PrestigeLevel, 0u);
		EXPECT_GT(purchases->Result.Actions.size(), purchases->Result.FinalState.PrestigeLevel);
		prepared = PrepareSimulation(economy, inputs);
		ASSERT_TRUE(prepared);
		auto purchasingReplay = ReplaySession::Create(economy, prepared->first, prepared->second, purchases->Result);
		ASSERT_TRUE(purchasingReplay);
		auto advanced = purchasingReplay->Advance(purchases->Result.Elapsed);
		ASSERT_TRUE(advanced) << advanced.error();
		EXPECT_EQ(purchasingReplay->Session().State().PrestigeLevel, purchases->Result.FinalState.PrestigeLevel);
		EXPECT_EQ(purchasingReplay->Session().State().Generators[0].Count, purchases->Result.FinalState.Generators[0].Count);
		EXPECT_DOUBLE_EQ(purchasingReplay->Session().State().Resources.GetBalance("food"), purchases->Result.FinalState.Resources.GetBalance("food"));
	}

	TEST(ManualSessionTest, PrestigeResetsStatePreservesTimeAndReplaysWithAdditiveLevels) {
		auto economy = Farm();
		economy.Prestige = GE::PrestigeRule{"food", "4 * 2 ^ p"};
		SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 30,
			.Strategy = GE::StrategyKind::MilestoneHybrid, .Balances = {{"food", 1}}, .Generators = {{.Count = 1}},
			.Targets = {{"food", 100}}};
		auto prepared = PrepareSimulation(economy, inputs);
		ASSERT_TRUE(prepared);
		auto manual = ManualSession::Create(economy, prepared->first, prepared->second);
		ASSERT_TRUE(manual);
		ASSERT_TRUE(manual->Advance(2 * OneSecond));
		ASSERT_TRUE(manual->Purchase(0).value());
		EXPECT_EQ(manual->State().Generators[0].Count, 2u);
		ASSERT_TRUE(manual->Advance(BaseTime{4500}));
		EXPECT_DOUBLE_EQ(manual->State().Resources.GetBalance("food"), 4);
		ASSERT_TRUE(manual->Prestige().value());
		EXPECT_EQ(manual->Elapsed(), BaseTime{4500});
		EXPECT_EQ(manual->State().PrestigeLevel, 1u);
		EXPECT_EQ(manual->State().Generators[0].Count, 1u);
		EXPECT_EQ(manual->State().Generators[0].PayoutElapsed, ZeroTime);
		EXPECT_DOUBLE_EQ(manual->State().Resources.GetBalance("food"), 1);
		EXPECT_DOUBLE_EQ(manual->IncomeRates()->at("food"), 2);
		EXPECT_DOUBLE_EQ(manual->PurchaseIncomeGain(0)->at("food"), 2);
		EXPECT_FALSE(manual->Prestige().value());
		ASSERT_TRUE(manual->Advance(BaseTime{8500}));
		ASSERT_TRUE(manual->Prestige().value());
		EXPECT_EQ(manual->State().PrestigeLevel, 2u);
		EXPECT_DOUBLE_EQ(manual->IncomeRates()->at("food"), 3);
		auto human = ReplayHuman(economy, inputs, {manual->Actions(), manual->Elapsed(), manual->Stop()});
		ASSERT_TRUE(human) << human.error();
		EXPECT_EQ(human->Result.FinalState.PrestigeLevel, 2u);
		auto replay = ReplaySession::Create(economy, prepared->first, prepared->second, human->Result);
		ASSERT_TRUE(replay);
		auto advanced = replay->Advance(human->Result.Elapsed);
		ASSERT_TRUE(advanced) << advanced.error();
		EXPECT_EQ(replay->Session().State().PrestigeLevel, 2u);
		EXPECT_EQ(replay->Session().State().Resources.GetBalance("food"), human->Result.FinalState.Resources.GetBalance("food"));
		auto fresh = ManualSession::Create(economy, prepared->first, prepared->second);
		ASSERT_TRUE(fresh);
		EXPECT_EQ(fresh->State().PrestigeLevel, 0u);
	}

	TEST(ManualSessionTest, AllGeneratorBonusesActivateTogetherAndReplayMatches) {
		auto economy = Farm();
		economy.Generators.push_back(economy.Generators.front());
		economy.Generators.back().Name = "Mine";
		for(auto& gen : economy.Generators) gen.Thresholds = {{5, 2, 1, false}, {5, 3, 1, true}};
		SimulationInputs inputs{.TimeLimitSeconds = 10, .Balances = {{"food", 100}},
			.Generators = {{.Count = 5}, {.Count = 4}}, .Targets = {{"food", 1000}}};
		auto prepared = PrepareSimulation(economy, inputs);
		ASSERT_TRUE(prepared);
		auto manual = ManualSession::Create(economy, prepared->first, prepared->second);
		ASSERT_TRUE(manual);
		EXPECT_DOUBLE_EQ(manual->IncomeRates()->at("food"), 14);
		EXPECT_DOUBLE_EQ(manual->PurchaseIncomeGain(1)->at("food"), 46);
		ASSERT_TRUE(manual->Purchase(1));
		EXPECT_DOUBLE_EQ(manual->IncomeRates()->at("food"), 60);
		auto run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		auto replay = ReplaySession::Create(economy, prepared->first, prepared->second, run->Result);
		ASSERT_TRUE(replay);
		ASSERT_TRUE(replay->Advance(run->Result.Elapsed));
		EXPECT_DOUBLE_EQ(replay->Session().State().Resources.GetBalance("food"), run->Result.FinalState.Resources.GetBalance("food"));
		inputs.Strategy = GE::StrategyKind::AStar;
		inputs.Goal = GE::SimulationGoal::ResourceBalance;
		EXPECT_FALSE(RunSimulation(economy, inputs));
	}

	TEST(ManualSessionTest, ReplaysRecordedRunAtItsPurchaseTimes) {
		SimulationInputs inputs{.TimeLimitSeconds = 10, .MaxActions = 3,
			.Balances = {{"food", 3}}, .Generators = {{.Count = 1}}, .Targets = {{"food", 100}}};
		auto run = RunSimulation(Farm(), inputs);
		ASSERT_TRUE(run) << run.error();
		ASSERT_EQ(run->Result.Actions.size(), 3);
		auto prepared = PrepareSimulation(run->Economy, inputs);
		ASSERT_TRUE(prepared) << prepared.error();
		auto replay = ReplaySession::Create(run->Economy, prepared->first, prepared->second, run->Result);
		ASSERT_TRUE(replay) << replay.error();
		ASSERT_TRUE(replay->Advance(ZeroTime));
		EXPECT_EQ(replay->CompletedPurchases(), 1);
		EXPECT_EQ(replay->Session().State().Generators[0].Count, 2);
		ASSERT_TRUE(replay->Advance(BaseTime{999}));
		EXPECT_EQ(replay->CompletedPurchases(), 1);
		ASSERT_TRUE(replay->Advance(OneSecond * 20));
		EXPECT_EQ(replay->CompletedPurchases(), run->Result.Actions.size());
		EXPECT_EQ(replay->Session().Elapsed(), run->Result.Elapsed);
		EXPECT_EQ(replay->Session().Stop(), run->Result.Stop);
		EXPECT_EQ(replay->Session().State().Generators[0].Count, run->Result.FinalState.Generators[0].Count);
		EXPECT_DOUBLE_EQ(replay->Session().State().Resources.GetBalance("food"), run->Result.FinalState.Resources.GetBalance("food"));
		ASSERT_TRUE(replay->Advance(OneSecond * 21));
	}

	TEST(ManualSessionTest, ReplayMatchesSimulationAcrossFrameBoundaries) {
		GE::Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{"3 + x"}}}, .TimePerIncome = BaseTime{700}},
			{.Name = "Mine", .OutputResource = "stone", .Income = GE::Curve{"2 * x"}, .Costs = {{"food", GE::Curve{"2 + x"}}}, .TimePerIncome = BaseTime{1100}}
		}};
		for(auto strategy : {GE::StrategyKind::Greedy, GE::StrategyKind::Random, GE::StrategyKind::Lookahead}) {
			SimulationInputs inputs{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 20, .Strategy = strategy,
				.Balances = {{"food", 5}}, .Generators = {{.Count = 1}, {.Count = 0}}, .Targets = {{"stone", 12}}};
			auto run = RunSimulation(economy, inputs);
			ASSERT_TRUE(run) << run.error();
			auto prepared = PrepareSimulation(economy, inputs);
			ASSERT_TRUE(prepared) << prepared.error();
			auto replay = ReplaySession::Create(economy, prepared->first, prepared->second, run->Result);
			ASSERT_TRUE(replay) << replay.error();
			for(BaseTime elapsed = ZeroTime; elapsed <= run->Result.Elapsed + BaseTime{137}; elapsed += BaseTime{137}) {
				auto advanced = replay->Advance(elapsed);
				ASSERT_TRUE(advanced) << advanced.error();
			}
			EXPECT_EQ(replay->Session().Stop(), run->Result.Stop);
			EXPECT_EQ(replay->Session().Elapsed(), run->Result.Elapsed);
			for(size_t i = 0; i < economy.Generators.size(); ++i)
				EXPECT_EQ(replay->Session().State().Generators[i].Count, run->Result.FinalState.Generators[i].Count);
			for(auto it = run->Result.FinalState.Resources.cbegin(); it != run->Result.FinalState.Resources.cend(); ++it)
				EXPECT_DOUBLE_EQ(replay->Session().State().Resources.GetBalance(it->first), it->second);
		}
	}

	TEST(ManualSessionTest, ReplayHandlesSimultaneousPurchasesAndNoPurchases) {
		auto economy = Farm();
		economy.Generators[0].Costs.clear();
		SimulationInputs inputs{.TimeLimitSeconds = 10, .MaxActions = 3,
			.Generators = {{.Count = 1}}, .Targets = {{"food", 1}}};
		auto run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		ASSERT_EQ(run->Result.Actions.size(), 3);
		auto prepared = PrepareSimulation(economy, inputs);
		ASSERT_TRUE(prepared) << prepared.error();
		auto replay = ReplaySession::Create(economy, prepared->first, prepared->second, run->Result);
		ASSERT_TRUE(replay) << replay.error();
		ASSERT_TRUE(replay->Advance(ZeroTime));
		EXPECT_EQ(replay->CompletedPurchases(), 3);
		EXPECT_EQ(replay->Session().Stop(), GE::SimulationStop::ActionLimit);
		economy.Generators[0].Costs = {{"crystal", GE::Curve{"1"}}};
		run = RunSimulation(economy, inputs);
		ASSERT_TRUE(run) << run.error();
		ASSERT_TRUE(run->Result.Actions.empty());
		replay = ReplaySession::Create(economy, prepared->first, prepared->second, run->Result);
		ASSERT_TRUE(replay) << replay.error();
		ASSERT_TRUE(replay->Advance(OneSecond * 10));
		EXPECT_EQ(replay->Session().Stop(), GE::SimulationStop::ObjectiveReached);
		EXPECT_DOUBLE_EQ(replay->Session().State().Resources.GetBalance("food"), run->Result.FinalState.Resources.GetBalance("food"));
	}

	TEST(ManualSessionTest, ReplayRejectsMalformedOrUnaffordablePurchases) {
		GE::EventSimulationResult result{.Stop = GE::SimulationStop::TimeLimit, .Elapsed = OneSecond * 10,
			.Actions = {{0, ZeroTime}}};
		auto replay = ReplaySession::Create(Farm(), Start(), Options(), result);
		ASSERT_TRUE(replay) << replay.error();
		EXPECT_FALSE(replay->Advance(ZeroTime));
		result.Actions[0].GeneratorIndex = 99;
		EXPECT_FALSE(ReplaySession::Create(Farm(), Start(), Options(), result));
		result.Actions = {{0, OneSecond * 2}, {0, OneSecond}};
		EXPECT_FALSE(ReplaySession::Create(Farm(), Start(), Options(), result));
	}

	TEST(ManualSessionTest, IncomeRatesReflectProductionThresholdsAndPurchases) {
		GE::Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .TimePerIncome = OneSecond * 2,
				.Thresholds = {{.Index = 2, .IncomeMultiplier = 3}}},
			{.Name = "Mill", .OutputResource = "food", .Income = GE::Curve{"Farm_Count * x"}, .TimePerIncome = OneSecond},
			{.Name = "Mine", .OutputResource = "stone", .Income = GE::Curve{"x"}, .TimePerIncome = OneSecond}
		}};
		GE::SimulationState start{.Generators = {{1, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		start.Resources.AddBalance("wood", 0);
		auto options = Options();
		options.Targets = {{"crystal", 5}, {"food", 10}};
		auto session = ManualSession::Create(economy, start, options);
		ASSERT_TRUE(session) << session.error();
		auto rates = session->IncomeRates();
		ASSERT_TRUE(rates) << rates.error();
		EXPECT_DOUBLE_EQ(rates->at("food"), 1.5);
		EXPECT_DOUBLE_EQ(rates->at("stone"), 0);
		EXPECT_DOUBLE_EQ(rates->at("wood"), 0);
		EXPECT_DOUBLE_EQ(rates->at("crystal"), 0);
		ASSERT_EQ(session->Purchase(0), true);
		rates = session->IncomeRates();
		ASSERT_TRUE(rates) << rates.error();
		EXPECT_DOUBLE_EQ(rates->at("food"), 5);
	}

	TEST(ManualSessionTest, PurchaseIncomeGainUsesMarginalProductionAndDoesNotMutateSession) {
		auto economy = Farm();
		economy.Generators[0].Income.SetExpression("3.25 * x ^ 2");
		economy.Generators[0].TimePerIncome = OneSecond * 2;
		auto session = ManualSession::Create(economy, Start(), Options());
		ASSERT_TRUE(session) << session.error();
		auto gain = session->PurchaseIncomeGain(0);
		ASSERT_TRUE(gain) << gain.error();
		EXPECT_DOUBLE_EQ(gain->at("food"), 4.875);
		EXPECT_DOUBLE_EQ(session->PurchasePayoutGain(0)->at("food"), 9.75);
		EXPECT_EQ(session->State().Generators[0].Count, 1u);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 0);
		EXPECT_EQ(session->Elapsed(), ZeroTime);
		EXPECT_TRUE(session->Actions().empty());
		EXPECT_FALSE(session->Stop());
		EXPECT_FALSE(session->PurchaseIncomeGain(1));
		ASSERT_TRUE(session->Advance(OneSecond * 2));
		ASSERT_EQ(session->Purchase(0), true);
		gain = session->PurchaseIncomeGain(0);
		ASSERT_TRUE(gain) << gain.error();
		EXPECT_DOUBLE_EQ(gain->at("food"), 8.125);
	}

	TEST(ManualSessionTest, PurchaseIncomeGainIncludesIntervalsThresholdsAndCrossResourceEffects) {
		GE::Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .TimePerIncome = OneSecond * 4,
				.PayoutIntervalMultiplier = GE::Curve{"1 / x"}, .Thresholds = {{.Index = 2, .IncomeMultiplier = 3, .SpeedMultiplier = 2}}},
			{.Name = "Mill", .OutputResource = "flour", .Income = GE::Curve{"Farm_Count * x"}, .TimePerIncome = OneSecond},
			{.Name = "Mine", .OutputResource = "stone", .Income = GE::Curve{"3.25 * x"}, .TimePerIncome = OneSecond * 2}
		}};
		economy.Generators[0].Income.Thresholds = {{2, 2}};
		economy.Generators[1].PayoutIntervalMultiplier.SetExpression("Farm_Count");
		GE::SimulationState start{.Generators = {{1, ZeroTime}, {1, ZeroTime}, {0, ZeroTime}}};
		auto session = ManualSession::Create(economy, start, Options());
		ASSERT_TRUE(session) << session.error();
		auto gain = session->PurchaseIncomeGain(0);
		ASSERT_TRUE(gain) << gain.error();
		EXPECT_DOUBLE_EQ(gain->at("food"), 11.75);
		EXPECT_DOUBLE_EQ(gain->at("flour"), 0);
		EXPECT_DOUBLE_EQ(gain->at("stone"), 0);
		gain = session->PurchaseIncomeGain(2);
		ASSERT_TRUE(gain) << gain.error();
		EXPECT_DOUBLE_EQ(gain->at("stone"), 1.625);
		economy.Generators[1].PayoutIntervalMultiplier.SetExpression("1");
		economy.Generators[1].Income.SetExpression("x / Farm_Count");
		session = ManualSession::Create(economy, start, Options());
		ASSERT_TRUE(session) << session.error();
		gain = session->PurchaseIncomeGain(0);
		ASSERT_TRUE(gain) << gain.error();
		EXPECT_DOUBLE_EQ(gain->at("flour"), -0.5);
	}

	TEST(ManualSessionTest, PurchaseIncomeGainReportsInvalidHypotheticalProduction) {
		auto economy = Farm();
		economy.Generators[0].Income.SetExpression("x / (2 - x)");
		auto session = ManualSession::Create(economy, Start(), Options());
		ASSERT_TRUE(session) << session.error();
		auto gain = session->PurchaseIncomeGain(0);
		ASSERT_FALSE(gain);
		EXPECT_NE(gain.error().find("Division by zero"), std::string::npos);
		EXPECT_EQ(session->State().Generators[0].Count, 1u);
		EXPECT_TRUE(session->IncomeRates());
	}

	TEST(ManualSessionTest, InitialStatePayoutsAndPurchases) {
		auto session = ManualSession::Create(Farm(), Start(), Options());
		ASSERT_TRUE(session) << session.error();
		EXPECT_EQ(session->Elapsed(), ZeroTime);
		EXPECT_FALSE(session->Stop());
		EXPECT_EQ(session->State().Generators[0].Count, 1);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 0);
		ASSERT_TRUE(session->Costs(0));
		EXPECT_EQ(session->Costs(0)->at("food"), 3);
		auto denied = session->Purchase(0);
		ASSERT_TRUE(denied) << denied.error();
		EXPECT_FALSE(*denied);
		EXPECT_TRUE(session->Actions().empty());
		ASSERT_TRUE(session->Advance(BaseTime{999}));
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 0);
		ASSERT_TRUE(session->Advance(OneSecond * 3));
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 3);
		auto bought = session->Purchase(0);
		ASSERT_TRUE(bought) << bought.error();
		EXPECT_TRUE(*bought);
		EXPECT_EQ(session->Elapsed(), OneSecond * 3);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 0);
		EXPECT_EQ(session->State().Generators[0].Count, 2);
		EXPECT_EQ(session->Actions(), std::vector<size_t>{0});
		ASSERT_TRUE(session->Costs(0));
		EXPECT_EQ(session->Costs(0)->at("food"), 4);
		ASSERT_TRUE(session->Advance(OneSecond * 4));
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 2);
		EXPECT_FALSE(session->Advance(OneSecond * 3));
		EXPECT_FALSE(session->Purchase(1));
		EXPECT_FALSE(session->Costs(1));
	}

	TEST(ManualSessionTest, GoalAndPayoutBoundaryTakePriority) {
		auto options = Options();
		options.Goal = GE::SimulationGoal::ResourceBalance;
		options.Resource = "food";
		options.Target = 2;
		options.MaxEvents = 2;
		auto session = ManualSession::Create(Farm(), Start(), options);
		ASSERT_TRUE(session) << session.error();
		ASSERT_TRUE(session->Advance(OneSecond * 5));
		EXPECT_EQ(session->Elapsed(), OneSecond * 2);
		EXPECT_EQ(session->Stop(), GE::SimulationStop::ObjectiveReached);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 2);
		EXPECT_FALSE(session->Purchase(0));
		EXPECT_FALSE(session->Advance(OneSecond * 4));
		ASSERT_TRUE(session->Advance(OneSecond * 6));
		options.Target = 0;
		auto initiallyDone = ManualSession::Create(Farm(), Start(), options);
		ASSERT_TRUE(initiallyDone);
		EXPECT_EQ(initiallyDone->Stop(), GE::SimulationStop::ObjectiveReached);
	}

	TEST(ManualSessionTest, TimeAndEventLimitsAtExactBoundaries) {
		auto options = Options();
		options.TimeLimit = OneSecond * 2;
		options.MaxEvents = 2;
		auto session = ManualSession::Create(Farm(), Start(), options);
		ASSERT_TRUE(session);
		ASSERT_TRUE(session->Advance(OneSecond));
		EXPECT_FALSE(session->Stop());
		ASSERT_TRUE(session->Advance(OneSecond * 20));
		EXPECT_EQ(session->Elapsed(), OneSecond * 2);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 2);
		EXPECT_EQ(session->Stop(), GE::SimulationStop::ObjectiveReached);
		options.TimeLimit = OneSecond * 4;
		options.MaxEvents = 1;
		auto eventLimited = ManualSession::Create(Farm(), Start(), options);
		ASSERT_TRUE(eventLimited);
		ASSERT_TRUE(eventLimited->Advance(OneSecond));
		EXPECT_EQ(eventLimited->Stop(), GE::SimulationStop::EventLimit);
		EXPECT_EQ(eventLimited->State().Resources.GetBalance("food"), 1);
		options.Goal = GE::SimulationGoal::ResourceBalance;
		options.Resource = "food";
		options.Target = 10;
		options.MaxEvents = 10;
		options.TimeLimit = OneSecond;
		auto timeout = ManualSession::Create(Farm(), Start(), options);
		ASSERT_TRUE(timeout);
		ASSERT_TRUE(timeout->Advance(OneSecond));
		EXPECT_EQ(timeout->Stop(), GE::SimulationStop::TimeLimit);
	}

	TEST(ManualSessionTest, FreePurchasesAndActionAndEventLimits) {
		auto economy = Farm();
		economy.Generators[0].Costs.clear();
		auto options = Options();
		options.MaxActions = 2;
		auto session = ManualSession::Create(economy, Start(), options);
		ASSERT_TRUE(session);
		ASSERT_TRUE(session->Costs(0));
		EXPECT_TRUE(session->Costs(0)->empty());
		ASSERT_EQ(session->Purchase(0), true);
		EXPECT_FALSE(session->Stop());
		ASSERT_EQ(session->Purchase(0), true);
		EXPECT_EQ(session->Stop(), GE::SimulationStop::ActionLimit);
		EXPECT_EQ(session->Elapsed(), ZeroTime);
		EXPECT_EQ(session->Actions().size(), 2);
		options.MaxActions = 4;
		options.MaxEvents = 1;
		auto eventLimited = ManualSession::Create(economy, Start(), options);
		ASSERT_TRUE(eventLimited);
		ASSERT_EQ(eventLimited->Purchase(0), true);
		EXPECT_EQ(eventLimited->Stop(), GE::SimulationStop::EventLimit);
	}

	TEST(ManualSessionTest, CrossGeneratorCostsAndIncomeGoal) {
		GE::Economy economy{.Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .Costs = {}},
			{.Name = "Mill", .OutputResource = "wood", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{"Farm_Count + x"}}, {"wood", GE::Curve{"0"}}}}
		}};
		GE::SimulationState start{.Generators = {{1, ZeroTime}, {0, ZeroTime}}};
		start.Resources.AddBalance("food", 10);
		auto options = Options();
		options.Goal = GE::SimulationGoal::ResourceIncome;
		options.Resource = "wood";
		options.Target = 1;
		auto session = ManualSession::Create(economy, start, options);
		ASSERT_TRUE(session) << session.error();
		ASSERT_EQ(session->Purchase(0), true);
		ASSERT_TRUE(session->Costs(1));
		EXPECT_EQ(session->Costs(1)->at("food"), 2);
		EXPECT_EQ(session->Costs(1)->at("wood"), 0);
		ASSERT_EQ(session->Purchase(1), true);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 8);
		EXPECT_EQ(session->Stop(), GE::SimulationStop::ObjectiveReached);
		ASSERT_TRUE(session->Costs(1));
		EXPECT_EQ(session->Costs(1)->at("food"), 3);
	}

	TEST(ManualSessionTest, InvalidInputsAndFailedPurchaseAreTransactional) {
		auto options = Options();
		options.MaxEvents = 0;
		EXPECT_FALSE(ManualSession::Create(Farm(), Start(), options));
		EXPECT_FALSE(ManualSession::Create(Farm(), {}, Options()));
		auto economy = Farm();
		economy.Generators[0].Costs = {{"food", GE::Curve{"1 / (1 - x)"}}};
		GE::SimulationState start{.Generators = {{0, ZeroTime}}};
		start.Resources.AddBalance("food", 5);
		auto session = ManualSession::Create(economy, start, Options());
		ASSERT_TRUE(session) << session.error();
		EXPECT_FALSE(session->Purchase(0));
		EXPECT_EQ(session->State().Generators[0].Count, 0);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 5);
		EXPECT_TRUE(session->Actions().empty());
		EXPECT_EQ(session->Elapsed(), ZeroTime);
	}

	TEST(ManualSessionTest, PurchaseCanTriggerImmediatePayoutUnlessActionLimitStopsIt) {
		auto economy = Farm();
		economy.Generators[0].Costs.clear();
		economy.Generators[0].Thresholds.push_back({.Index = 2, .SpeedMultiplier = 2});
		auto session = ManualSession::Create(economy, Start(), Options());
		ASSERT_TRUE(session);
		ASSERT_TRUE(session->Advance(BaseTime{500}));
		ASSERT_EQ(session->Purchase(0), true);
		EXPECT_EQ(session->Elapsed(), BaseTime{500});
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 2);
		EXPECT_EQ(session->State().Generators[0].PayoutElapsed, ZeroTime);
		auto options = Options();
		options.MaxActions = 1;
		auto limited = ManualSession::Create(economy, Start(), options);
		ASSERT_TRUE(limited);
		ASSERT_TRUE(limited->Advance(BaseTime{500}));
		ASSERT_EQ(limited->Purchase(0), true);
		EXPECT_EQ(limited->Stop(), GE::SimulationStop::ActionLimit);
		EXPECT_EQ(limited->State().Resources.GetBalance("food"), 0);
		EXPECT_EQ(limited->State().Generators[0].PayoutElapsed, BaseTime{500});
	}

	TEST(ManualSessionTest, EventBudgetIsSharedByPurchasesAndPayouts) {
		auto economy = Farm();
		economy.Generators[0].Costs.clear();
		auto options = Options();
		options.MaxEvents = 3;
		auto session = ManualSession::Create(economy, Start(), options);
		ASSERT_TRUE(session);
		ASSERT_TRUE(session->Advance(OneSecond));
		ASSERT_EQ(session->Purchase(0), true);
		EXPECT_FALSE(session->Stop());
		ASSERT_TRUE(session->Advance(OneSecond * 2));
		EXPECT_EQ(session->Stop(), GE::SimulationStop::EventLimit);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 3);
		EXPECT_EQ(session->Actions(), std::vector<size_t>{0});
	}

	TEST(ManualSessionTest, InitiallyDuePayoutAndSimultaneousPayouts) {
		auto economy = Farm();
		economy.Generators.push_back({.Name = "Mill", .OutputResource = "food", .Income = GE::Curve{"x"}, .TimePerIncome = OneSecond});
		GE::SimulationState start{.Generators = {{1, OneSecond}, {2, OneSecond}}};
		auto options = Options();
		options.MaxEvents = 1;
		auto session = ManualSession::Create(economy, start, options);
		ASSERT_TRUE(session) << session.error();
		EXPECT_EQ(session->Elapsed(), ZeroTime);
		EXPECT_EQ(session->State().Resources.GetBalance("food"), 3);
		EXPECT_EQ(session->Stop(), GE::SimulationStop::EventLimit);
	}
}

TEST(ManualSessionChainTest, ProducedUnitsRaiseIncomeAndPreviewShowsProducedGenerators) {
	GE::Economy economy{.Name = "Chain", .Generators = {
		{.Name = "Miners", .OutputResource = "points", .Income = GE::Curve{"x"}, .Costs = {{"points", GE::Curve{"10 + x"}}}},
		{.Name = "Drills", .Income = GE::Curve{"2 * x"}, .Costs = {{"points", GE::Curve{"1000"}}}, .Produces = "Miners"}}};
	GE::SimulationState start{.Generators = {{1, ZeroTime}, {1, ZeroTime}}};
	auto session = EconomyTool::Ui::ManualSession::Create(economy, start, {.Goal = GE::SimulationGoal::TimeLimit,
		.TimeLimit = OneSecond * 10, .Targets = {{"points", 100}}});
	ASSERT_TRUE(session) << session.error();
	ASSERT_TRUE(session->Advance(OneSecond * 2));
	EXPECT_DOUBLE_EQ(session->State().Generators[0].Owned(), 5);
	EXPECT_DOUBLE_EQ(session->IncomeRates()->at("points"), 5);
	EXPECT_DOUBLE_EQ(session->Costs(0)->at("points"), 11);
	EXPECT_DOUBLE_EQ(session->PurchaseIncomeGain(1, 1)->at("Miners"), 2);
}
