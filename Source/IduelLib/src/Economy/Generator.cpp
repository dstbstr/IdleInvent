#include "Iduel/Economy/Generator.h"

namespace Iduel {
	f64 Generator::GetIncomePerPayout(const Math::VarMap& vars) const {
		auto rate = Income.Evaluate(vars);
		auto owned = vars.at("x");
		for (const auto& threshold : Thresholds) {
			if (owned >= threshold.Index) {
				rate *= threshold.IncomeMultiplier;
			}
		}
		return rate;
	}

	BaseTime Generator::GetTimePerPayout(const Math::VarMap& vars) const {
		auto rate = TimePerIncome;
		auto owned = vars.at("x");
		for (const auto& threshold : Thresholds) {
			if (owned >= threshold.Index) {
				rate /= threshold.SpeedMultiplier;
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