#pragma once

#include <GE/Curve.h>
#include <GE/Economy/Generator.h>
#include <algorithm>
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

	struct GlobalMilestone {
		int Next{};
		double Fraction{};
		// Range across generators; a generator without this bonus counts as 1.
		double MinIncome{}, MaxIncome{}, MinSpeed{}, MaxSpeed{};
	};

	inline std::optional<GlobalMilestone> NextGlobalMilestone(std::span<const GE::Generator> generators, double minimumOwned) {
		int previous{}, next{};
		for(auto& generator : generators)
			for(auto& threshold : generator.Thresholds) {
				if(!threshold.AllGenerators || (threshold.IncomeMultiplier == 1 && threshold.SpeedMultiplier == 1)) continue;
				if(threshold.Index <= minimumOwned) previous = std::max(previous, static_cast<int>(threshold.Index));
				else if(!next || threshold.Index < next) next = threshold.Index;
			}
		if(!next) return {};
		GlobalMilestone result{next, (minimumOwned - previous) / (next - previous)};
		bool first = true;
		for(auto& generator : generators) {
			double income = 1, speed = 1;
			for(auto& threshold : generator.Thresholds)
				if(threshold.AllGenerators && threshold.Index == next) {
					income *= threshold.IncomeMultiplier;
					speed *= threshold.SpeedMultiplier;
				}
			result.MinIncome = first ? income : std::min(result.MinIncome, income);
			result.MaxIncome = first ? income : std::max(result.MaxIncome, income);
			result.MinSpeed = first ? speed : std::min(result.MinSpeed, speed);
			result.MaxSpeed = first ? speed : std::max(result.MaxSpeed, speed);
			first = false;
		}
		return result;
	}
}
