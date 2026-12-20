#pragma once

#include <EconomyEditor/Editor.h>

#include <optional>

namespace EconomyTool::Ui {
	std::optional<s32> SnapThresholdCount(double count);
	bool ThresholdCountAvailable(const GE::Generator& generator, s32 count, std::optional<size_t> except = std::nullopt);
	bool ThresholdCountAvailable(const GE::Curve& curve, s32 count, std::optional<size_t> except = std::nullopt);
	EconomyEditor::Result MoveThresholdAnchor(EconomyEditor::Editor& editor, size_t generator, size_t threshold, s32 count, double income);
	EconomyEditor::Result MoveCurveThresholdAnchor(EconomyEditor::Editor& editor, size_t generator, const EconomyEditor::CurveId& curve, size_t threshold, s32 count, double value);
}
