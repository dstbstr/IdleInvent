#include <EconomyTool/Ui/FormatAmount.h>
#include <gtest/gtest.h>

using EconomyTool::Ui::FormatAmount;

TEST(FormatAmountTest, DistinguishesEconomyScalesAndPromotesRoundedBoundaries) {
	EXPECT_EQ(FormatAmount(100), "100");
	EXPECT_EQ(FormatAmount(1234), "1.23K");
	EXPECT_EQ(FormatAmount(100000000), "100M");
	EXPECT_EQ(FormatAmount(1000000000), "1B");
	EXPECT_EQ(FormatAmount(2500000000000), "2.5T");
	EXPECT_EQ(FormatAmount(999999), "1M");
	EXPECT_EQ(FormatAmount(-1234567), "-1.23M");
	EXPECT_EQ(FormatAmount(-0.0), "0");
	EXPECT_EQ(FormatAmount(0.001), "0.001");
	EXPECT_EQ(FormatAmount(1e18), "1e+18");
}
