#pragma once

#include <cmath>
#include "GE/Economy/Generator.h"

#include <expected>
#include <array>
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
		bool Compounding{false};
		double Multiplier(size_t level) const {
			return Compounding ? std::pow(1 + BonusPerLevel, static_cast<double>(level)) : 1 + BonusPerLevel * static_cast<double>(level);
		}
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
		// When set, every generator pays on this one shared timer. Only global milestones speed it up;
		// per-generator intervals, interval curves and local speed milestones are ignored.
		std::optional<BaseTime> IncomeTick{};
		BaseTime TimePerPayout(const Generator& generator, const Math::VarMap& vars) const;
		double IncomePerSecond(const Generator& generator, const Math::VarMap& vars) const;
		bool ProducesGenerators() const {
			for(auto& generator : Generators) if(!generator.Produces.empty()) return true;
			return false;
		}
		// The earlier generator that this one produces, if any.
		std::optional<size_t> ProducedIndex(size_t index) const {
			auto& target = Generators[index].Produces;
			if(!target.empty())
				for(size_t i = 0; i < index; ++i) if(Generators[i].Name == target) return i;
			return std::nullopt;
		}
		double PrestigeMultiplier(size_t level) const { return Prestige ? Prestige->Multiplier(level) : 1; }
		bool ValidAction(size_t index) const {
			return index < Generators.size() || (index == Generators.size() && Prestige) || (index == Generators.size() + 1 && Click);
		}
	};

	struct ClickValues {
		double Income;
		double UpgradeCost;
	};
	struct ClickEvaluationStats {
		size_t Requests{}, Parses{}, Evaluations{}, Hits{};
		void Add(const ClickEvaluationStats& other) {
			Requests += other.Requests; Parses += other.Parses; Evaluations += other.Evaluations; Hits += other.Hits;
		}
	};

	// The referenced economy must remain unchanged for this evaluator's lifetime.
	class ClickEvaluator {
	public:
		explicit ClickEvaluator(const Economy& economy) : m_Economy(economy) {}
		std::expected<ClickValues, std::string> Evaluate(size_t upgrades, size_t prestigeLevel);
		const Economy& GetEconomy() const { return m_Economy; }
		const ClickEvaluationStats& Stats() const { return m_Stats; }
	private:
		struct Entry {
			size_t Upgrades{}, Prestige{};
			ClickValues Values;
		};
		const Economy& m_Economy;
		std::optional<Curve> m_Income, m_Cost;
		std::array<std::optional<Entry>, 2> m_Values;
		size_t m_Next{};
		ClickEvaluationStats m_Stats;
	};
	std::expected<ClickValues, std::string> EvaluateClick(const Economy& economy, size_t upgrades, size_t prestigeLevel);
}
