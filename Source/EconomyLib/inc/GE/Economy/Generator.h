#pragma once

#include "GE/Curve.h"
#include "GE/Economy/Wallet.h"
#include "GameState/GameTime.h"
#include "Math/MathEval.h"

namespace GE {
	struct Threshold {
		s32 Index{0};
		f64 IncomeMultiplier{1.0};
		f64 SpeedMultiplier{1.0};
		bool AllGenerators{false};
		bool Reached(const Math::VarMap& vars) const;
	};

	struct Generator {
		std::string Name{};
		std::string OutputResource{};
		Curve Income{};
		std::map<std::string, Curve> Costs{};
		BaseTime TimePerIncome{OneSecond};
		Curve PayoutIntervalMultiplier{};
		std::vector<Threshold> Thresholds{};
		// When set, each payout adds units of this earlier generator instead of a resource.
		std::string Produces{};

		f64 GetIncomePerPayout(const Math::VarMap& vars) const;
		// Income uses the owned amount as x; milestones still use the purchased counts in vars.
		f64 GetIncomePerPayout(const Math::VarMap& vars, f64 owned) const;
		BaseTime GetTimePerPayout(const Math::VarMap& vars) const;
		f64 GetIncomePerSecond(const Math::VarMap& vars) const;
		PurchaseCost GetCosts(const Math::VarMap& vars) const;
	};

	void SetCount(Math::VarMap& vars, const Generator& gen, size_t count);
}