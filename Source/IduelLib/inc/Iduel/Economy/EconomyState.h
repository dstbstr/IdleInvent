#pragma once

#include "Iduel/Economy/Generator.h"
#include "GameState/GameTime.h"

#include <format>
#include <span>
#include <vector>

namespace Iduel {
	struct EconomyState {
		std::vector<size_t> GenCounts{};
		std::span<const Generator> Generators{};
		std::vector<BaseTime> PayoutElapsed{};

		f64 GetIncomePerSecond() const {
			f64 totalIncome = 0.0;
			auto vars = BuildVars();
			for (size_t i = 0; i < Generators.size(); i++) {
				auto owned = GenCounts[i];
				if (owned == 0) continue;
				vars["x"] = static_cast<f64>(owned);
				totalIncome += Generators[i].GetIncomePerSecond(vars);
			}
			return totalIncome;
		}

		Math::VarMap BuildVars() const {
			auto vars = Math::VarMap{};
			for (size_t i = 0; i < Generators.size(); i++) {
				auto key = std::format("{}_Count", Generators[i].Name);
				vars[key] = static_cast<f64>(GenCounts[i]);
			}
			return vars;
		}
	};
}