#include "GE/Economy/GeneratorMarshaller.h"
#include "GE/Simulation/Simulation.h"

#include <gtest/gtest.h>
#include <sstream>

namespace GE {
	TEST(EconomyExtractionTest, ExistingEconomyFormatLoadsAndSaves) {
		std::stringstream input{
			"h:\"Example\"\n"
			"g:\"Maker\" \"coins\" \"2x\" 1000\n"
			"c:\"coins\" \"10\"\n"
			"t:2 3 1\n"
		};
		auto economy = DeserializeGenerators(input);
		ASSERT_EQ(economy.Name, "Example");
		ASSERT_EQ(economy.Generators.size(), 1);
		EXPECT_EQ(economy.Generators[0].OutputResource, "coins");
		EXPECT_EQ(economy.Generators[0].Costs.at("coins").GetExpression(), "10");
		ASSERT_EQ(economy.Generators[0].Thresholds.size(), 1);
		EXPECT_EQ(economy.Generators[0].Thresholds[0].IncomeMultiplier, 3.0);

		std::stringstream output;
		SerializeGenerators(economy, output);
		EXPECT_EQ(output.str(), input.str());
		auto reloaded = DeserializeGenerators(output);
		ASSERT_EQ(reloaded.Generators.size(), 1);
		EXPECT_EQ(reloaded.Generators[0].OutputResource, "coins");
		EXPECT_EQ(reloaded.Generators[0].Costs.at("coins").GetExpression(), "10");
		EXPECT_EQ(reloaded.Generators[0].Thresholds[0].IncomeMultiplier, 3.0);
	}

	TEST(EconomyExtractionTest, SimulationPaysOutAndFinishesAtTimeLimit) {
		std::vector<Generator> generators{{
			.Name = "Maker",
			.OutputResource = "coins",
			.Income = Curve{"2x"},
			.TimePerIncome = OneSecond
		}};
		NoPurchasesStrategy strategy;
		EconomyState economy{.GenCounts = {1}, .Generators = generators, .PayoutElapsed = {ZeroTime}};
		ParticipantState participant{.Strategy = &strategy};
		Objective objective{.WinMetric = ObjectiveMetric::Wealth, .TimeLimit = OneSecond, .ResourceName = "coins"};
		Simulation simulation{{economy}, {participant}, {{.ParticipantIndex = 0, .EconomyIndex = 0}}, objective};

		simulation.Tick(OneSecond);

		EXPECT_TRUE(simulation.IsFinished());
		EXPECT_EQ(simulation.GetParticipants()[0].Wallet.GetBalance("coins"), 2.0);
		EXPECT_EQ(simulation.GetWinners(), std::vector<size_t>{0});
	}

	TEST(EconomyExtractionTest, GreedyStrategyChoosesAffordablePurchases) {
		std::vector<Generator> generators{{
			.Name = "Maker",
			.Costs = {{"coins", Curve{"10 * 2 ^ x"}}}
		}};
		EconomyState economy{.GenCounts = {0}, .Generators = generators, .PayoutElapsed = {ZeroTime}};
		ParticipantState participant;
		participant.Wallet.AddBalance("coins", 35.0);
		GreedyStrategy strategy;

		auto purchase = strategy.ChoosePurchase(economy, participant, StrategyContext{});

		ASSERT_TRUE(purchase.has_value());
		EXPECT_EQ(purchase->GeneratorIndex, 0);
		EXPECT_EQ(purchase->Count, 2);
	}
}
