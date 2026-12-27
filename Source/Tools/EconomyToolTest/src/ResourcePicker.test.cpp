#include <EconomyTool/Ui/ResourcePicker.h>
#include <gtest/gtest.h>

using namespace EconomyTool::Ui;

TEST(ResourcePickerTest, CollectsUniqueOutputsAndCostOnlyResources) {
	GE::Economy economy{.Name = "Example", .Generators = {
		{.Name = "Farm", .OutputResource = "food", .Costs = {{"wood", GE::Curve{"1"}}}},
		{.Name = "Forest", .OutputResource = "wood", .Costs = {{"food", GE::Curve{"1"}}, {"stone", GE::Curve{"1"}}}},
		{.Name = "Empty"}
	}};
	EXPECT_EQ(EconomyResources(economy), (std::set<std::string>{"food", "stone", "wood"}));
	economy.Click = GE::ClickRule{"gems", "1 + x", "tokens", "1"};
	EXPECT_EQ(EconomyResources(economy), (std::set<std::string>{"food", "gems", "stone", "tokens", "wood"}));
}
