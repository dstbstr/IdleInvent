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

	TEST_F(MarshallerTest, GeneratorMarshaller_GeneratorWithThresholds_RoundTrips) {
		Generator original{
			.Thresholds = {{
				.Index = 0,
				.IncomeMultiplier{ 1.0 },
				.SpeedMultiplier{ 2.0 }
			}, {
				.Index = 1,
				.IncomeMultiplier{ 3.0 },
				.SpeedMultiplier{ 4.0 }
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