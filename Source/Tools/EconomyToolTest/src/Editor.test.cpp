#include <EconomyEditor/Editor.h>

#include <gtest/gtest.h>

#include <limits>

using EconomyEditor::Editor;

TEST(EconomyEditorTest, GeneratorOperationsValidateAndTrackChanges) {
	Editor editor(GE::Economy{.Name = "Example"});
	EXPECT_FALSE(editor.IsDirty());
	ASSERT_TRUE(editor.SetEconomyName("Example"));
	EXPECT_FALSE(editor.IsDirty());
	auto farm = editor.AddGenerator("Farm");
	ASSERT_TRUE(farm);
	EXPECT_EQ(*farm, 0);
	EXPECT_TRUE(editor.IsDirty());
	editor.MarkSaved();
	EXPECT_FALSE(editor.AddGenerator("Farm"));
	EXPECT_FALSE(editor.AddGenerator(""));
	EXPECT_FALSE(editor.RenameGenerator(0, ""));
	EXPECT_FALSE(editor.RemoveGenerator(1));
	EXPECT_FALSE(editor.IsDirty());
	ASSERT_TRUE(editor.SetOutput(0, "Food"));
	ASSERT_TRUE(editor.RenameGenerator(0, "Field"));
	EXPECT_EQ(editor.GetEconomy().Generators[0].OutputResource, "Food");
	ASSERT_TRUE(editor.RemoveGenerator(0));
	EXPECT_TRUE(editor.GetEconomy().Generators.empty());
	editor.Reset(GE::Economy{.Name = "New"});
	EXPECT_FALSE(editor.IsDirty());
	EXPECT_EQ(editor.GetEconomy().Name, "New");
}

TEST(EconomyEditorTest, CurvesAndCostsRejectInvalidChangesWithoutMutation) {
	Editor editor(GE::Economy{.Generators = {{.Name = "Farm"}}});
	ASSERT_TRUE(editor.SetIncomeCurve(0, "Farm_Count + 1"));
	ASSERT_TRUE(editor.AddCost(0, "Food", "Farm_Count + 2"));
	editor.MarkSaved();
	EXPECT_FALSE(editor.SetIncomeCurve(0, "unknown + 1"));
	EXPECT_FALSE(editor.SetCostCurve(0, "Food", "1 +"));
	EXPECT_FALSE(editor.AddCost(0, "Food"));
	EXPECT_FALSE(editor.RenameCost(0, "Food", ""));
	EXPECT_FALSE(editor.RemoveCost(0, "Missing"));
	EXPECT_FALSE(editor.IsDirty());
	EXPECT_EQ(editor.GetEconomy().Generators[0].Income.GetExpression(), "Farm_Count + 1");
	EXPECT_EQ(editor.GetEconomy().Generators[0].Costs.at("Food").GetExpression(), "Farm_Count + 2");
	ASSERT_TRUE(editor.RenameCost(0, "Food", "Gold"));
	ASSERT_TRUE(editor.SetCostCurve(0, "Gold", "3"));
	ASSERT_TRUE(editor.RemoveCost(0, "Gold"));
	EXPECT_TRUE(editor.IsDirty());
}

TEST(EconomyEditorTest, ThresholdAndIntervalValidationIsAtomic) {
	Editor editor(GE::Economy{.Generators = {{.Name = "Farm"}}});
	ASSERT_TRUE(editor.AddThreshold(0));
	editor.MarkSaved();
	EXPECT_FALSE(editor.SetPayoutInterval(0, BaseTime{0}));
	EXPECT_FALSE(editor.SetThreshold(0, 0, GE::Threshold{.Index = -1}));
	EXPECT_FALSE(editor.SetThreshold(0, 0, GE::Threshold{.IncomeMultiplier = std::numeric_limits<double>::infinity()}));
	EXPECT_FALSE(editor.SetThreshold(0, 0, GE::Threshold{.SpeedMultiplier = 0}));
	EXPECT_FALSE(editor.RemoveThreshold(0, 1));
	EXPECT_FALSE(editor.IsDirty());
	EXPECT_EQ(editor.GetEconomy().Generators[0].Thresholds[0].Index, 0);
	ASSERT_TRUE(editor.SetPayoutInterval(0, BaseTime{500}));
	ASSERT_TRUE(editor.SetThreshold(0, 0, GE::Threshold{.Index = 5, .IncomeMultiplier = 2, .SpeedMultiplier = 3}));
	ASSERT_TRUE(editor.RemoveThreshold(0, 0));
	EXPECT_TRUE(editor.IsDirty());
}
