#pragma once

#include "GE/Economy/Generator.h"

#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace GE {
	enum class PrestigeType { Discrete };

	struct PrestigeRule {
		std::string Resource;
		std::string Requirement{"1000000 * 4 ^ p"};
		PrestigeType Type{PrestigeType::Discrete};
		double BonusPerLevel{1};
		double Multiplier(size_t level) const { return 1 + BonusPerLevel * static_cast<double>(level); }
		bool operator==(const PrestigeRule&) const = default;
	};

	struct ClickRule {
		std::string OutputResource;
		std::string Income{"1 + x"};
		std::string CostResource;
		std::string Cost{"10 * 1.15 ^ x"};
		std::vector<CurveThreshold> IncomeThresholds, CostThresholds;
		bool operator==(const ClickRule&) const = default;
	};

	struct Economy {
		std::string Name{};
		std::vector<Generator> Generators{};
		std::optional<PrestigeRule> Prestige{};
		std::optional<ClickRule> Click{};
		double PrestigeMultiplier(size_t level) const { return Prestige ? Prestige->Multiplier(level) : 1; }
		bool ValidAction(size_t index) const {
			return index < Generators.size() || (index == Generators.size() && Prestige) || (index == Generators.size() + 1 && Click);
		}
	};

	struct ClickValues {
		double Income;
		double UpgradeCost;
	};
	std::expected<ClickValues, std::string> EvaluateClick(const Economy& economy, size_t upgrades, size_t prestigeLevel);
}
