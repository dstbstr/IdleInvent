#include "Iduel/Simulation/IStrategy.h"
#include "Iduel/Economy/Wallet.h"
#include "Iduel/Economy/EconomyState.h"
#include "Iduel/Simulation/ParticipantState.h"

namespace {
	using namespace Iduel;

	f64 GetIncomeRate(const Generator& gen, const Math::VarMap& vars) {
		if (vars.at("x") == 0.0) return 0.0;
		auto seconds = static_cast<f64>(gen.GetTimePerPayout(vars).count()) / static_cast<f64>(OneSecond.count());
		return gen.GetIncomePerPayout(vars) / seconds;
	}

	size_t GetAffordable(const Generator& gen, Math::VarMap vars, Wallet& wallet) {
		size_t count = 0;
		auto cost = gen.GetCosts(vars);
		while(wallet.CanAfford(cost)) {
			wallet.SubtractBalance(cost);
			count++;
			SetCount(vars, gen, count);
			cost = gen.GetCosts(vars);
		}

		return count;
	}

	std::optional<Purchase> SolveMaxIncome(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) {
		return std::nullopt;
	}

	std::optional<Purchase> SolveMaxWealth(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) {
		auto timeLimit = context.Goal.TimeLimit.value_or(ZeroTime);
		auto remainingTime = timeLimit - context.Elapsed;
		if(remainingTime <= ZeroTime) return std::nullopt;

		auto remainingSeconds = static_cast<f64>(remainingTime.count()) / static_cast<f64>(OneSecond.count());

		std::optional<Purchase> best;
		f64 bestGain = 0.0;
		auto vars = economy.BuildVars();

		for(size_t i = 0; i < economy.Generators.size(); i++) {
			const auto& gen = economy.Generators[i];
			auto owned = economy.GenCounts[i];
			SetCount(vars, gen, owned);
			auto costs = gen.GetCosts(vars);
			if (!participant.Wallet.CanAfford(costs)) continue;

			//auto additionalIncome = GetIncomeRate(gen, owned + 1) - GetIncomeRate(gen, owned);
			SetCount(vars, gen, owned + 1);
			auto additionalIncome = GetIncomeRate(gen, vars);
			SetCount(vars, gen, owned);
			additionalIncome -= GetIncomeRate(gen, vars);

			//auto gain = additionalIncome * remainingSeconds - cost;
			//if(gain > bestGain) {
			//	bestGain = gain;
			//	best = Purchase{ .GeneratorIndex = i, .Count = 1 };
			//}
		}

		return best;
	}

	std::optional<Purchase> SolveMinTime(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) {
		return std::nullopt;
	}
}

namespace Iduel {
	std::optional<Purchase> SingleLookaheadStrategy::ChoosePurchase(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) {
		if(context.Goal.MetricLimit.has_value()) {
			return SolveMinTime(economy, participant, context);
		}
		else if (context.Goal.TimeLimit.has_value()) {
			if (context.Goal.WinMetric == ObjectiveMetric::Income) {
				return SolveMaxIncome(economy, participant, context);
			}
			else if (context.Goal.WinMetric == ObjectiveMetric::Wealth) {
				return SolveMaxWealth(economy, participant, context);
			}
		} else {
			throw std::logic_error("SingleLookaheadStrategy::ChoosePurchase called with invalid Objective");
		}

		return std::nullopt;
	}

}