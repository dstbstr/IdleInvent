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
}

namespace GE {
	std::expected<ClickValues, std::string> EvaluateClick(const Economy& economy, size_t upgrades, size_t prestigeLevel) {
		if(!economy.Click) return std::unexpected("Click mechanics are not enabled.");
		auto& click = *economy.Click;
		if(click.OutputResource.empty() || click.CostResource.empty()) return std::unexpected("Click output and cost resources are required.");
		try {
			Math::VarMap vars{{"x", static_cast<double>(upgrades)}};
			auto evaluate = [&](const std::string& expression, const std::vector<CurveThreshold>& thresholds) {
				Curve curve{expression};
				for(auto& threshold : thresholds)
					if(threshold.Index < 0 || !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0)
						throw std::invalid_argument("Click thresholds require nonnegative counts and positive finite multipliers.");
				curve.Thresholds = thresholds;
				return curve.Evaluate(vars);
			};
			auto income = evaluate(click.Income, click.IncomeThresholds) * economy.PrestigeMultiplier(prestigeLevel);
			auto cost = evaluate(click.Cost, click.CostThresholds);
			if(!std::isfinite(income) || income <= 0 || !std::isfinite(cost) || cost < 0)
				return std::unexpected("Click income must be positive and upgrade cost must be nonnegative and finite.");
			return ClickValues{income, cost};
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
		for (const auto& threshold : Thresholds) {
			if (threshold.Reached(vars)) {
				rate *= threshold.IncomeMultiplier;
			}
		}
		return rate;
	}

	BaseTime Generator::GetTimePerPayout(const Math::VarMap& vars) const {
		auto multiplier = PayoutIntervalMultiplier.Evaluate(vars);
		if(!std::isfinite(multiplier) || multiplier <= 0)
			throw std::invalid_argument("Payout interval multiplier must be finite and positive.");
		auto rate = multiplier == 1 && TimePerIncome > ZeroTime
			? TimePerIncome : CheckedInterval(static_cast<double>(TimePerIncome.count()) * multiplier);
		for (const auto& threshold : Thresholds) {
			if(!std::isfinite(threshold.SpeedMultiplier) || threshold.SpeedMultiplier <= 0)
				throw std::invalid_argument("Speed multiplier must be finite and positive.");
			if (threshold.Reached(vars)) {
				if(threshold.SpeedMultiplier < 1 || threshold.SpeedMultiplier >= static_cast<double>(std::numeric_limits<BaseTime::rep>::max()))
					throw std::invalid_argument("Legacy speed multiplier cannot be represented as an integer divisor.");
				// The legacy duration /= multiplier converted the multiplier to BaseTime::rep first.
				rate /= static_cast<BaseTime::rep>(threshold.SpeedMultiplier);
				if(rate <= ZeroTime) throw std::invalid_argument("Effective payout interval must be at least one millisecond.");
			}
		}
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
		vars[std::format("{}_Count", gen.Name)] = value;
	}
}