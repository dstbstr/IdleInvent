#pragma once

#include <GE/Curve.h>
#include <optional>
#include <span>

namespace EconomyTool::Ui {
	struct ThresholdProgress {
		int Previous{}, Next{};
		double Multiplier{1}, Fraction{};
	};

	inline std::optional<ThresholdProgress> NextThresholdProgress(std::span<const GE::CurveThreshold> thresholds, double owned) {
		std::optional<ThresholdProgress> result;
		int previous{};
		for(auto& threshold : thresholds) {
			if(threshold.Index <= owned) {
				if(threshold.Index > previous) previous = threshold.Index;
			} else if(!result || threshold.Index < result->Next) result = ThresholdProgress{0, threshold.Index, threshold.Multiplier};
			else if(threshold.Index == result->Next) result->Multiplier *= threshold.Multiplier;
		}
		if(result) {
			result->Previous = previous;
			result->Fraction = (owned - previous) / (result->Next - previous);
		}
		return result;
	}
}
