#include <EconomyTool/Ui/ManualSession.h>
#include <EconomyTool/Ui/SimulationRun.h>
#include <gtest/gtest.h>

using namespace EconomyTool::Ui;

namespace {
	GE::Economy Farm() {
		return {.Generators = {{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"},
			.Costs = {{"food", GE::Curve{"2 + x"}}}, .TimePerIncome = OneSecond}}};
	}

	GE::SimulationOptions Options() { return {.TimeLimit = OneSecond * 10}; }
	GE::SimulationState Start() { return {.Generators = {{1, ZeroTime}}}; }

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
