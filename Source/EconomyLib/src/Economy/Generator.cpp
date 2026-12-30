#include "GE/Economy/Generator.h"
#include "GE/Economy/Economy.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
	BaseTime CheckedInterval(double value) {
		if(!std::isfinite(value) || value < 1 || value >= static_cast<double>(std::numeric_limits<BaseTime::rep>::max()))
			throw std::invalid_argument("Effective payout interval must be finite and at least one millisecond.");
		return BaseTime{static_cast<BaseTime::rep>(value)};
	}

	// Checks milestones against one set of counts, so all-generator ones don't rescan every count.
	class Milestones {
	public:
		explicit Milestones(const Math::VarMap& vars) : m_Vars(vars) {}
		bool Reached(const GE::Threshold& threshold) {
			if(!threshold.AllGenerators) return threshold.Reached(m_Vars);
			if(threshold.Index <= m_Reached) return true;
			if(threshold.Index >= m_Missed) return false;
			auto minimum = std::numeric_limits<double>::infinity();
			for(auto& [name, count] : m_Vars) {
				if(!name.ends_with("_Count")) continue;
				if(count < threshold.Index) { m_Missed = threshold.Index; return false; }
				minimum = std::min(minimum, count);
			}
			if(!std::isfinite(minimum)) return threshold.Reached(m_Vars);
			m_Reached = minimum;
			return true;
		}
	private:
		const Math::VarMap& m_Vars;
		double m_Reached{-std::numeric_limits<double>::infinity()}, m_Missed{std::numeric_limits<double>::infinity()};
	};

	BaseTime Faster(BaseTime interval, const GE::Threshold& threshold, Milestones& milestones) {
		if(!std::isfinite(threshold.SpeedMultiplier) || threshold.SpeedMultiplier <= 0)
			throw std::invalid_argument("Speed multiplier must be finite and positive.");
		if(threshold.SpeedMultiplier == 1 || !milestones.Reached(threshold)) return interval;
		return CheckedInterval(static_cast<double>(interval.count()) / threshold.SpeedMultiplier);
	}
}

namespace GE {
	BaseTime Economy::TimePerPayout(const Generator& generator, const Math::VarMap& vars) const {
		if(!IncomeTick) return generator.GetTimePerPayout(vars);
		if(*IncomeTick <= ZeroTime) throw std::invalid_argument("The shared income tick must be positive.");
		// Each generator carries a copy of a global milestone, so apply each count only once.
		std::map<s32, const Threshold*> milestones;
		for(auto& owner : Generators)
			for(auto& threshold : owner.Thresholds) {
				if(!threshold.AllGenerators) continue;
				auto [found, added] = milestones.try_emplace(threshold.Index, &threshold);
				if(!added && threshold.SpeedMultiplier > found->second->SpeedMultiplier) found->second = &threshold;
			}
		auto interval = *IncomeTick;
		Milestones reached(vars);
		for(auto& [index, threshold] : milestones) interval = Faster(interval, *threshold, reached);
		return interval;
	}

	double Economy::IncomePerSecond(const Generator& generator, const Math::VarMap& vars) const {
		return generator.GetIncomePerPayout(vars) / static_cast<double>(TimePerPayout(generator, vars).count())
			* static_cast<double>(OneSecond.count());
	}

	std::expected<ClickValues, std::string> EvaluateClick(const Economy& economy, size_t upgrades, size_t prestigeLevel) {
		return ClickEvaluator(economy).Evaluate(upgrades, prestigeLevel);
	}

	std::expected<ClickValues, std::string> ClickEvaluator::Evaluate(size_t upgrades, size_t prestigeLevel) {
		++m_Stats.Requests;
		auto& economy = m_Economy;
		if(!economy.Click) return std::unexpected("Click mechanics are not enabled.");
		auto& click = *economy.Click;
		if(click.OutputResource.empty() || click.CostResource.empty()) return std::unexpected("Click output and cost resources are required.");
		for(auto& entry : m_Values)
			if(entry && entry->Upgrades == upgrades && entry->Prestige == prestigeLevel) {
				++m_Stats.Hits;
				return entry->Values;
			}
		++m_Stats.Evaluations;
		try {
			auto evaluate = [&](std::optional<Curve>& parsed, const std::string& expression, const std::vector<CurveThreshold>& thresholds) {
				if(!parsed) {
					Curve curve{expression};
					++m_Stats.Parses;
					for(auto& threshold : thresholds)
						if(threshold.Index < 0 || !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0)
							throw std::invalid_argument("Click thresholds require nonnegative counts and positive finite multipliers.");
					curve.Thresholds = thresholds;
					parsed = std::move(curve);
				}
				return parsed->Evaluate(static_cast<double>(upgrades));
			};
			auto income = evaluate(m_Income, click.Income, click.IncomeThresholds) * economy.PrestigeMultiplier(prestigeLevel);
			auto cost = evaluate(m_Cost, click.Cost, click.CostThresholds);
			if(!std::isfinite(income) || income <= 0 || !std::isfinite(cost) || cost < 0)
				return std::unexpected("Click income must be positive and upgrade cost must be nonnegative and finite.");
			ClickValues values{income, cost};
			m_Values[m_Next] = Entry{upgrades, prestigeLevel, values};
			m_Next = (m_Next + 1) % m_Values.size();
			return values;
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate click curves: ") + error.what());
		}
	}

	bool Threshold::Reached(const Math::VarMap& vars) const {
		if(!AllGenerators) return vars.at("x") >= Index;
		bool found = false;
		for(auto& [name, count] : vars) {
			if(!name.ends_with("_Count")) continue;
			found = true;
			if(count < Index) return false;
		}
		if(!found) throw std::invalid_argument("All-generator thresholds require named generator counts.");
		return true;
	}

	f64 Generator::GetIncomePerPayout(const Math::VarMap& vars) const {
		auto rate = Income.Evaluate(vars);
		Milestones milestones(vars);
		for (const auto& threshold : Thresholds) {
			if (milestones.Reached(threshold)) {
				rate *= threshold.IncomeMultiplier;
			}
		}
		return rate;
	}

	f64 Generator::GetIncomePerPayout(const Math::VarMap& vars, f64 owned) const {
		auto purchased = vars.at("x");
		if(owned == purchased) return GetIncomePerPayout(vars);
		auto production = vars;
		production["x"] = owned;
		auto rate = Income.Evaluate(production, purchased);
		Milestones milestones(vars);
		for(const auto& threshold : Thresholds)
			if(milestones.Reached(threshold)) rate *= threshold.IncomeMultiplier;
		return rate;
	}

	BaseTime Generator::GetTimePerPayout(const Math::VarMap& vars) const {
		auto multiplier = PayoutIntervalMultiplier.Evaluate(vars);
		if(!std::isfinite(multiplier) || multiplier <= 0)
			throw std::invalid_argument("Payout interval multiplier must be finite and positive.");
		auto rate = multiplier == 1 && TimePerIncome > ZeroTime
			? TimePerIncome : CheckedInterval(static_cast<double>(TimePerIncome.count()) * multiplier);
		Milestones milestones(vars);
		for (const auto& threshold : Thresholds)
			rate = Faster(rate, threshold, milestones);
		return rate;
	}

	PurchaseCost Generator::GetCosts(const Math::VarMap& vars) const {
		PurchaseCost result;

		for (const auto& [name, curve] : Costs) {
			result.AddBalance(name, curve.Evaluate(vars));
		}

		return result;
	}

	f64 Generator::GetIncomePerSecond(const Math::VarMap& vars) const {
		auto income = GetIncomePerPayout(vars);
		auto time = GetTimePerPayout(vars);
		if (time <= ZeroTime) return 0.0;
		return income / static_cast<f64>(time.count()) * static_cast<f64>(OneSecond.count());
	}

	void SetCount(Math::VarMap& vars, const Generator& gen, size_t count) {
		auto value = static_cast<f64>(count);
		vars["x"] = value;
		// Reuses one buffer because simulations call this for every candidate.
		thread_local std::string name;
		name.assign(gen.Name).append("_Count");
		vars[name] = value;
	}
}