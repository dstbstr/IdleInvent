#include <EconomyTool/Ui/ThresholdPlot.h>
#include <gtest/gtest.h>

#include <limits>

using namespace EconomyTool::Ui;

TEST(ThresholdPlotTest, SnapsGraphCountsToNearestFive) {
	EXPECT_EQ(SnapThresholdCount(0), 0);
	EXPECT_EQ(SnapThresholdCount(2.49), 0);
	EXPECT_EQ(SnapThresholdCount(2.5), 5);
	EXPECT_EQ(SnapThresholdCount(12.5), 15);
	EXPECT_EQ(SnapThresholdCount(13.9), 15);
	EXPECT_FALSE(SnapThresholdCount(-0.1));
	EXPECT_FALSE(SnapThresholdCount(std::numeric_limits<double>::infinity()));
	EXPECT_FALSE(SnapThresholdCount(std::numeric_limits<double>::quiet_NaN()));
	EXPECT_EQ(SnapThresholdCount(static_cast<double>(std::numeric_limits<s32>::max())), std::numeric_limits<s32>::max() - 2);
	EXPECT_FALSE(SnapThresholdCount(static_cast<double>(std::numeric_limits<s32>::max()) + 1));
}

TEST(ThresholdPlotTest, CurveAnchorMovesOnlySelectedCurve) {
	using namespace EconomyEditor;
	Editor editor(GE::Economy{.Generators = {{.Name = "Farm"}}});
	ASSERT_TRUE(editor.AddCost(0, "Food", "x + 1"));
	CurveId income{CurveKind::Income}, cost{CurveKind::Cost, "Food"};
	ASSERT_TRUE(editor.AddCurveThreshold(0, income, {.Index = 5, .Multiplier = 2}));
	ASSERT_TRUE(editor.AddCurveThreshold(0, cost, {.Index = 5, .Multiplier = 2}));
	ASSERT_TRUE(editor.AddCurveThreshold(0, cost, {.Index = 10, .Multiplier = 3}));
	editor.MarkSaved();
	Editor preview(editor.GetEconomy());
	ASSERT_TRUE(MoveCurveThresholdAnchor(preview, 0, cost, 0, 12, 312));
	EXPECT_EQ(FindCurve(preview.GetEconomy().Generators[0], cost)->Thresholds[0].Index, 12);
	EXPECT_DOUBLE_EQ(FindCurve(preview.GetEconomy().Generators[0], cost)->Thresholds[0].Multiplier, 8);
	EXPECT_EQ(FindCurve(editor.GetEconomy().Generators[0], cost)->Thresholds[0].Index, 5);
	EXPECT_EQ(FindCurve(preview.GetEconomy().Generators[0], income)->Thresholds[0].Index, 5);
	EXPECT_FALSE(MoveCurveThresholdAnchor(editor, 0, cost, 0, 10, 4));
	EXPECT_FALSE(editor.IsDirty());
}

TEST(ThresholdPlotTest, CurvePreviewUpdatesProductionAndCostValues) {
	using namespace EconomyEditor;
	Editor editor(GE::Economy{.Generators = {{.Name = "Farm", .Income = GE::Curve{"2"}}}});
	ASSERT_TRUE(editor.AddCost(0, "Food", "10"));
	CurveId interval{CurveKind::Interval}, cost{CurveKind::Cost, "Food"};
	ASSERT_TRUE(editor.AddCurveThreshold(0, interval, {.Index = 5}));
	ASSERT_TRUE(editor.AddCurveThreshold(0, cost, {.Index = 5}));
	editor.MarkSaved();
	Editor preview(editor.GetEconomy());
	ASSERT_TRUE(MoveCurveThresholdAnchor(preview, 0, interval, 0, 5, 2));
	ASSERT_TRUE(MoveCurveThresholdAnchor(preview, 0, cost, 0, 5, 30));
	Math::VarMap vars;
	auto& original = editor.GetEconomy().Generators[0];
	auto& plotted = preview.GetEconomy().Generators[0];
	GE::SetCount(vars, plotted, 5);
	EXPECT_DOUBLE_EQ(plotted.PayoutIntervalMultiplier.Evaluate(vars), 2);
	EXPECT_DOUBLE_EQ(plotted.GetIncomePerSecond(vars), 1);
	EXPECT_DOUBLE_EQ(plotted.Costs.at("Food").Evaluate(vars), 30);
	EXPECT_DOUBLE_EQ(original.GetIncomePerSecond(vars), 2);
	EXPECT_DOUBLE_EQ(original.Costs.at("Food").Evaluate(vars), 10);
	EXPECT_FALSE(editor.IsDirty());
}

TEST(ThresholdPlotTest, PreviewDoesNotChangeOriginalUntilCommitted) {
	EconomyEditor::Editor editor(GE::Economy{.Generators = {{.Name = "Farm"}}});
	ASSERT_TRUE(editor.SetIncomeCurve(0, "x + 1"));
	ASSERT_TRUE(editor.AddThreshold(0, GE::Threshold{.Index = 7, .IncomeMultiplier = 2}));
	editor.MarkSaved();
	EconomyEditor::Editor preview(editor.GetEconomy());
	ASSERT_TRUE(MoveThresholdAnchor(preview, 0, 0, *SnapThresholdCount(12), 78));
	EXPECT_EQ(preview.GetEconomy().Generators[0].Thresholds[0].Index, 10);
	EXPECT_NE(preview.GetEconomy().Generators[0].Thresholds[0].IncomeMultiplier, 2);
	EXPECT_EQ(editor.GetEconomy().Generators[0].Thresholds[0].Index, 7);
	EXPECT_DOUBLE_EQ(editor.GetEconomy().Generators[0].Thresholds[0].IncomeMultiplier, 2);
	EXPECT_FALSE(editor.IsDirty());
}

TEST(ThresholdPlotTest, MovesAnchorUsingIncomeAtDestinationAndPreservesSpeed) {
	EconomyEditor::Editor editor(GE::Economy{.Generators = {{.Name = "Farm"}}});
	ASSERT_TRUE(editor.SetIncomeCurve(0, "x + 1"));
	ASSERT_TRUE(editor.AddThreshold(0, GE::Threshold{.Index = 5, .IncomeMultiplier = 2, .SpeedMultiplier = 2}));
	ASSERT_TRUE(editor.AddThreshold(0, GE::Threshold{.Index = 10, .IncomeMultiplier = 3}));
	editor.MarkSaved();
	ASSERT_TRUE(MoveThresholdAnchor(editor, 0, 0, 12, 312));
	auto threshold = editor.GetEconomy().Generators[0].Thresholds[0];
	EXPECT_EQ(threshold.Index, 12);
	EXPECT_DOUBLE_EQ(threshold.IncomeMultiplier, 4);
	EXPECT_DOUBLE_EQ(threshold.SpeedMultiplier, 2);
	EXPECT_TRUE(editor.IsDirty());
}

TEST(ThresholdPlotTest, RejectsCollisionsAndInvalidMovesWithoutMutation) {
	EconomyEditor::Editor editor(GE::Economy{.Generators = {{.Name = "Farm"}}});
	ASSERT_TRUE(editor.AddThreshold(0, GE::Threshold{.Index = 5, .IncomeMultiplier = 2}));
	ASSERT_TRUE(editor.AddThreshold(0, GE::Threshold{.Index = 10}));
	editor.MarkSaved();
	auto& generator = editor.GetEconomy().Generators[0];
	EXPECT_FALSE(ThresholdCountAvailable(generator, 10));
	EXPECT_TRUE(ThresholdCountAvailable(generator, 5, 0));
	EXPECT_FALSE(MoveThresholdAnchor(editor, 0, 0, 10, 4));
	EXPECT_FALSE(MoveThresholdAnchor(editor, 0, 0, -1, 4));
	EXPECT_FALSE(MoveThresholdAnchor(editor, 0, 0, 6, 0));
	EXPECT_FALSE(MoveThresholdAnchor(editor, 0, 0, 6, std::numeric_limits<double>::infinity()));
	EXPECT_EQ(generator.Thresholds[0].Index, 5);
	EXPECT_DOUBLE_EQ(generator.Thresholds[0].IncomeMultiplier, 2);
	EXPECT_FALSE(editor.IsDirty());
}

TEST(ThresholdPlotTest, RejectsMoveWhenIncomeCannotDetermineMultiplier) {
	EconomyEditor::Editor editor(GE::Economy{.Generators = {{.Name = "Farm"}}});
	ASSERT_TRUE(editor.SetIncomeCurve(0, "0"));
	ASSERT_TRUE(editor.AddThreshold(0, GE::Threshold{.Index = 5}));
	editor.MarkSaved();
	EXPECT_FALSE(MoveThresholdAnchor(editor, 0, 0, 8, 1));
	EXPECT_EQ(editor.GetEconomy().Generators[0].Thresholds[0].Index, 5);
	EXPECT_FALSE(editor.IsDirty());
	ASSERT_TRUE(MoveThresholdAnchor(editor, 0, 0, 8, 0));
	EXPECT_EQ(editor.GetEconomy().Generators[0].Thresholds[0].Index, 8);
	EXPECT_DOUBLE_EQ(editor.GetEconomy().Generators[0].Thresholds[0].IncomeMultiplier, 1);
}
#include <EconomyTool/Ui/ThresholdProgress.h>

TEST(ThresholdProgressTest, MeasuresProgressSincePreviousMilestoneAndCombinesSameLevelBonuses) {
	std::vector<GE::CurveThreshold> thresholds{{25, 2.6}, {10, 2}, {50, 3}};
	auto next = EconomyTool::Ui::NextThresholdProgress(thresholds, 16);
	ASSERT_TRUE(next);
	EXPECT_EQ(next->Previous, 10);
	EXPECT_EQ(next->Next, 25);
	EXPECT_DOUBLE_EQ(next->Multiplier, 2.6);
	EXPECT_DOUBLE_EQ(next->Fraction, 6.0 / 15);
	EXPECT_EQ(EconomyTool::Ui::NextThresholdProgress(thresholds, 25)->Previous, 25);
	EXPECT_DOUBLE_EQ(EconomyTool::Ui::NextThresholdProgress(thresholds, 25)->Fraction, 0);
	EXPECT_FALSE(EconomyTool::Ui::NextThresholdProgress(thresholds, 50));
	thresholds.push_back({25, 2});
	EXPECT_DOUBLE_EQ(EconomyTool::Ui::NextThresholdProgress(thresholds, 16)->Multiplier, 5.2);
	EXPECT_EQ(EconomyTool::Ui::NextThresholdProgress(thresholds, 0)->Next, 10);
}

TEST(ThresholdProgressTest, SummarizesGlobalMilestoneAcrossGenerators) {
	std::vector<GE::Generator> generators(2);
	generators[0].Thresholds = {{5, 3, 1, false}, {10, 2, 1, true}, {25, 2, 1, true}};
	generators[1].Thresholds = {{10, 4, 1, true}, {25, 2, 1, true}};
	auto next = EconomyTool::Ui::NextGlobalMilestone(generators, 7);
	ASSERT_TRUE(next);
	EXPECT_EQ(next->Next, 10);
	EXPECT_DOUBLE_EQ(next->Fraction, 0.7);
	EXPECT_DOUBLE_EQ(next->MinIncome, 2);
	EXPECT_DOUBLE_EQ(next->MaxIncome, 4);
	EXPECT_DOUBLE_EQ(next->MaxSpeed, 1);
	EXPECT_DOUBLE_EQ(EconomyTool::Ui::NextGlobalMilestone(generators, 10)->Fraction, 0);
	EXPECT_FALSE(EconomyTool::Ui::NextGlobalMilestone(generators, 25));
}
