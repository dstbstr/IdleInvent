#include "GE/Economy/GeneratorMarshaller.h"

#include <cmath>
#include <sstream>

namespace {
	using namespace GE;
	void AssertEqual(const Threshold& lhs, const Threshold& rhs) {
		ASSERT_EQ(lhs.Index, rhs.Index);
		ASSERT_EQ(lhs.IncomeMultiplier, rhs.IncomeMultiplier);
		ASSERT_EQ(lhs.SpeedMultiplier, rhs.SpeedMultiplier);
	}

	void AssertEqual(const Generator& lhs, const Generator& rhs) {
		ASSERT_EQ(lhs.Income.GetExpression(), rhs.Income.GetExpression());
		ASSERT_EQ(lhs.Name, rhs.Name);
		ASSERT_EQ(lhs.OutputResource, rhs.OutputResource);
		ASSERT_EQ(lhs.TimePerIncome, rhs.TimePerIncome);
		ASSERT_EQ(lhs.Thresholds.size(), rhs.Thresholds.size());
		for (size_t i = 0; i < lhs.Thresholds.size(); i++) {
			AssertEqual(lhs.Thresholds[i], rhs.Thresholds[i]);
		}
		ASSERT_EQ(lhs.Costs.size(), rhs.Costs.size());
		for(const auto [name, curve] : lhs.Costs) {
			ASSERT_TRUE(rhs.Costs.contains(name));
			ASSERT_EQ(curve.GetExpression(), rhs.Costs.at(name).GetExpression());
		}
	}
}

namespace GE {
	struct MarshallerTest : public ::testing::Test {
		std::stringstream stream {};
	};	

	TEST_F(MarshallerTest, GeneratorMarshaller_SimpleGenerator_RoundTrips) {
		Generator original{
			.Name = "Test Generator",
			.OutputResource = "Gumballs",
			.Income = Curve{"2x"},
			.Costs = {
				{"Gumballs", Curve{"3x"}}
			}
		};
		auto economy = Economy{
			.Name = "My Economy",
			.Generators = { original }
		};
		SerializeGenerators(economy, stream);
		auto result = DeserializeGenerators(stream);
		ASSERT_EQ(result.Name, economy.Name);
		ASSERT_EQ(result.Generators.size(), 1);
		const auto& actual = result.Generators[0];
		AssertEqual(actual, original);
	}

	TEST_F(MarshallerTest, GeneratorMarshaller_PreservesExistingStreamFormat) {
		Economy economy{
			.Name = "Display Name",
			.Generators = {{
				.Name = "Generator",
				.OutputResource = "Gumballs",
				.Income = Curve{"2x"},
				.TimePerIncome = BaseTime{250}
			}}
		};

		SerializeGenerators(economy, stream);

		ASSERT_EQ(stream.str(), "h:\"Display Name\"\n"
			"g:\"Generator\" \"Gumballs\" \"2x\" 250\n");
	}

	TEST_F(MarshallerTest, ClickRuleRoundTripsAndRejectsDuplicateOrIncompleteRecords) {
		Economy economy{.Name = "Click economy", .Click = ClickRule{"clicks", "2 + x", "gold", "10 * 2 ^ x",
			{{10, 2}, {25, 2.6}}, {{10, 1.2}}}};
		SerializeGenerators(economy, stream);
		auto restored = DeserializeGenerators(stream);
		EXPECT_EQ(restored.Click, economy.Click);
		std::stringstream duplicate{"h:\"Test\"\nk:\"a\" \"1\" \"a\" \"2\"\nk:\"b\" \"1\" \"b\" \"2\"\n"};
		EXPECT_THROW(DeserializeGenerators(duplicate), std::invalid_argument);
		std::stringstream incomplete{"h:\"Test\"\nk:\"a\" \"1\" \"a\"\n"};
		EXPECT_THROW(DeserializeGenerators(incomplete), std::invalid_argument);
	}

	TEST_F(MarshallerTest, ClickCurvesUseUpgradeCountAndPrestigeMultiplier) {
		Economy economy{.Prestige = PrestigeRule{"clicks", "100 * 10 ^ p"},
			.Click = ClickRule{"clicks", "1 + 2 * x", "clicks", "10 * 2 ^ x"}};
		auto base = EvaluateClick(economy, 0, 0);
		ASSERT_TRUE(base) << base.error();
		EXPECT_DOUBLE_EQ(base->Income, 1);
		EXPECT_DOUBLE_EQ(base->UpgradeCost, 10);
		auto improved = EvaluateClick(economy, 2, 1);
		ASSERT_TRUE(improved) << improved.error();
		EXPECT_DOUBLE_EQ(improved->Income, 10);
		EXPECT_DOUBLE_EQ(improved->UpgradeCost, 40);
		economy.Click->Income = "-1";
		EXPECT_FALSE(EvaluateClick(economy, 0, 0));
		economy.Click->Income = "unknown";
		EXPECT_FALSE(EvaluateClick(economy, 0, 0));
	}

	TEST_F(MarshallerTest, CompoundingPrestigeMultipliesPerLevelAndRoundTrips) {
		Economy economy{.Name = "Compounding", .Prestige = PrestigeRule{"clicks", "100 * 10 ^ p"}};
		economy.Prestige->BonusPerLevel = 2;
		economy.Prestige->Compounding = true;
		EXPECT_DOUBLE_EQ(economy.Prestige->Multiplier(0), 1);
		EXPECT_DOUBLE_EQ(economy.Prestige->Multiplier(3), 27);
		SerializeGenerators(economy, stream);
		auto restored = DeserializeGenerators(stream);
		EXPECT_EQ(restored.Prestige, economy.Prestige);
		std::stringstream unknown{"h:\"Test\"\np:discrete \"clicks\" \"100\" 2 linear\n"};
		EXPECT_THROW(DeserializeGenerators(unknown), std::invalid_argument);
	}

	TEST_F(MarshallerTest, GeneratorMarshaller_GeneratorWithThresholds_RoundTrips) {
		Generator original{
			.Thresholds = {{
				.Index = 0,
				.IncomeMultiplier = 1.0,
				.SpeedMultiplier = 2.0
			}, {
				.Index = 1,
				.IncomeMultiplier = 3.0,
				.SpeedMultiplier = 4.0,
				.AllGenerators = true
			}}
		};
		auto file = Economy{
			.Name = "TestFile",
			.Generators = { original }
		};
		SerializeGenerators(file, stream);
		auto result = DeserializeGenerators(stream);
		ASSERT_EQ(result.Generators.size(), 1);
		const auto& actual = result.Generators[0];
		AssertEqual(actual, original);
		ASSERT_EQ(actual.Thresholds.size(), 2u);
		EXPECT_FALSE(actual.Thresholds[0].AllGenerators);
		EXPECT_TRUE(actual.Thresholds[1].AllGenerators);
	}

	TEST_F(MarshallerTest, GeneratorMarshaller_MultipleGenerators_RoundTrips) {
		Generator gen1{
			.Name = "Gen1",
			.Income = Curve{ "2x" }
		};
		Generator gen2{
			.Name = "Gen2",
			.Costs = {{"Gumballs", Curve{ "3x" }}}
		};
		auto file = Economy{
			.Name = "TestFile",
			.Generators = {gen1, gen2}
		};
		SerializeGenerators(file, stream);
		auto result = DeserializeGenerators(stream);
		ASSERT_EQ(result.Generators.size(), file.Generators.size());
		for (size_t i = 0; i < file.Generators.size(); i++) {
			AssertEqual(file.Generators[i], result.Generators[i]);
		}
	}

	TEST_F(MarshallerTest, GeneratorMarshaller_EmptyList_RoundTrips) {
		Economy original{.Name = "EmptyFile"};
		SerializeGenerators(original, stream);
		auto result = DeserializeGenerators(stream);
		ASSERT_TRUE(result.Generators.empty());
	}

	TEST_F(MarshallerTest, GeneratorMarshaller_WithSpaces_RoundTrips) {
		Generator original{
			.Name = "Test Generator",
			.Income = Curve{ "2x + 3" },
			.Costs = {{"Gumballs", Curve{ "4x - 5" }}}
		};
		auto file = Economy{
			.Name = "TestFile",
			.Generators = { original }
		};
		SerializeGenerators(file, stream);
		auto result = DeserializeGenerators(stream);
		ASSERT_EQ(result.Generators.size(), 1);
		const auto& actual = result.Generators[0];
		AssertEqual(actual, original);
	}

	TEST_F(MarshallerTest, GeneratorMarshaller_WithMultipleCosts_RoundTrips) {
		Generator original{
			.Name = "Test Generator",
			.Income = Curve{ "2x" },
			.Costs = {
				{ "Gumballs", Curve{ "3x" } },
				{ "Candies", Curve{ "4x" } }
			}
		};
		auto file = Economy{
			.Name = "TestFile",
			.Generators = { original }
		};
		SerializeGenerators(file, stream);
		auto result = DeserializeGenerators(stream);
		ASSERT_EQ(result.Generators.size(), 1);
		const auto& actual = result.Generators[0];
		AssertEqual(actual, original);
	}

	TEST_F(MarshallerTest, CurveMilestonesAndIntervalRoundTrip) {
		Generator generator{.Name = "Maker", .Costs = {{"coins", Curve{"10"}}}};
		generator.Income.Thresholds = {{.Index = 100, .Multiplier = std::nextafter(1.0, 2.0)}};
		generator.PayoutIntervalMultiplier.SetExpression("1.3");
		generator.PayoutIntervalMultiplier.Thresholds = {{.Index = 200, .Multiplier = 2}};
		generator.Costs.at("coins").Thresholds = {{.Index = 100, .Multiplier = 300}, {.Index = 200, .Multiplier = 3000}};
		SerializeGenerators(Economy{.Generators = {generator}}, stream);
		auto result = DeserializeGenerators(stream);
		auto& actual = result.Generators.at(0);
		EXPECT_EQ(actual.PayoutIntervalMultiplier.GetExpression(), "1.3");
		ASSERT_EQ(actual.Income.Thresholds.size(), 1);
		EXPECT_DOUBLE_EQ(actual.Income.Thresholds[0].Multiplier, generator.Income.Thresholds[0].Multiplier);
		ASSERT_EQ(actual.PayoutIntervalMultiplier.Thresholds.size(), 1);
		EXPECT_EQ(actual.PayoutIntervalMultiplier.Thresholds[0].Index, 200);
		ASSERT_EQ(actual.Costs.at("coins").Thresholds.size(), 2);
		Math::VarMap vars;
		SetCount(vars, actual, 200);
		EXPECT_DOUBLE_EQ(actual.Costs.at("coins").Evaluate(vars), 9000000);
		EXPECT_EQ(actual.GetTimePerPayout(vars), BaseTime{2600});
	}

	TEST_F(MarshallerTest, InvalidCurveMilestonesAreRejected) {
		for(auto record : {"m:\"income\" \"\" -1 2", "m:\"income\" \"\" 1 0", "m:\"cost\" \"missing\" 1 2", "m:\"interval\" \"\" 1 2 extra"}) {
			std::stringstream input(std::string("g:\"Maker\" \"coins\" \"1\" 1000\n") + record + "\n");
			EXPECT_THROW(DeserializeGenerators(input), std::invalid_argument);
		}
	}

	TEST_F(MarshallerTest, SpeedMilestonesDivideByFractionalMultipliers) {
		std::stringstream input("g:\"Maker\" \"coins\" \"1\" 1001\nt:1 1 2.5\nt:2 1 3\n");
		auto economy = DeserializeGenerators(input);
		auto& generator = economy.Generators.at(0);
		Math::VarMap vars;
		SetCount(vars, generator, 2);
		EXPECT_EQ(generator.GetTimePerPayout(vars), BaseTime{133});
	}

	TEST_F(MarshallerTest, SharedIncomeTickRoundTrips) {
		SerializeGenerators(Economy{.Name = "Shared", .IncomeTick = BaseTime{2500}}, stream);
		EXPECT_EQ(DeserializeGenerators(stream).IncomeTick, BaseTime{2500});
		std::stringstream invalid("h:\"Shared\"\ni:0\n");
		EXPECT_THROW(DeserializeGenerators(invalid), std::invalid_argument);
	}

	TEST_F(MarshallerTest, GeneratorMarshaller_WithFloatingPoint_RoundTrips) {
		Generator original{
			.Thresholds = {{
				.Index = 0,
				.IncomeMultiplier = std::nextafter(1.0, 2.0),
				.SpeedMultiplier = std::nextafter(1.1, 2.0)
			}}
		};
		auto file = Economy{
			.Name = "TestFile",
			.Generators = { original }
		};
		SerializeGenerators(file, stream);
		auto result = DeserializeGenerators(stream);
		ASSERT_EQ(result.Generators.size(), 1);
		const auto& actual = result.Generators[0];
		AssertEqual(actual, original);
	}
}