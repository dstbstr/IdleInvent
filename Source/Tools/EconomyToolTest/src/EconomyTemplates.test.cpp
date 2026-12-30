#include <EconomyTool/EconomyTemplates.h>
#include <gtest/gtest.h>

using namespace EconomyTool;

TEST(EconomyTemplatesTest, ClickAcademyCreatesIndependentNamedSeedsWithoutMechanics) {
	auto templates = BuiltInEconomyTemplates();
	ASSERT_EQ(templates.size(), 2u);
	auto& academy = templates.front();
	EXPECT_EQ(academy.Id, "click_academy");
	auto economy = academy.CreateEconomy("My Academy");
	ASSERT_TRUE(economy) << economy.error();
	EXPECT_EQ(economy->Name, "My Academy");
	ASSERT_EQ(economy->Generators.size(), 5u);
	EXPECT_EQ(economy->Generators.front().Name, "Students");
	EXPECT_EQ(economy->Generators.back().Name, "States");
	EXPECT_FALSE(economy->Click);
	EXPECT_FALSE(economy->Prestige);
	for(size_t i = 0; i < academy.Generators.size(); ++i) {
		auto& seed = academy.Generators[i];
		auto& generator = economy->Generators[i];
		EXPECT_EQ(seed.Income.Family, GrowthFamily::Linear);
		EXPECT_EQ(seed.Costs.at("clicks").Family, GrowthFamily::Exponential);
		EXPECT_EQ(generator.OutputResource, "clicks");
		EXPECT_TRUE(generator.Thresholds.empty());
		EXPECT_TRUE(generator.Costs.at("clicks").Thresholds.empty());
		EXPECT_DOUBLE_EQ(generator.Income.Evaluate({{"x", 0}}), 0);
		EXPECT_DOUBLE_EQ(generator.Income.Evaluate({{"x", 2}}), 2 * seed.Income.Scale);
		EXPECT_NEAR(generator.Costs.at("clicks").Evaluate({{"x", 2}}), seed.Costs.at("clicks").Scale * 1.15 * 1.15, 1e-8);
	}
	economy->Generators.front().Name = "Changed";
	auto second = academy.CreateEconomy("Another Academy");
	ASSERT_TRUE(second);
	EXPECT_EQ(second->Generators.front().Name, "Students");
	EXPECT_EQ(second->Name, "Another Academy");
	EXPECT_FALSE(academy.CreateEconomy(" \t"));
}

TEST(EconomyTemplatesTest, RevolutionChainBuildsEarlierGeneratorsAndCanStartByClicking) {
	auto economy = BuiltInEconomyTemplates()[1].CreateEconomy("Chain");
	ASSERT_TRUE(economy) << economy.error();
	ASSERT_EQ(economy->Generators.size(), 4u);
	EXPECT_EQ(economy->Generators[1].Produces, "Miners");
	EXPECT_EQ(economy->Generators[3].Produces, "Factories");
	EXPECT_TRUE(economy->Click);
}
