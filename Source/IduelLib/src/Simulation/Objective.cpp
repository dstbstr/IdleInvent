#include "Iduel/Simulation/Objective.h"
#include "Iduel/Simulation/ParticipantState.h"
#include "Iduel/Simulation/Simulation.h"
#include "Iduel/Economy/EconomyState.h"

#include <algorithm>
#include <ranges>

namespace Iduel {
	ObjectiveMetric Metric{};
	std::optional<BaseTime> TimeLimit{};
	std::optional<f64> MetricLimit{};

	bool Objective::IsValid() const {
		return TimeLimit.has_value() || MetricLimit.has_value();
	}

	bool Objective::IsFinished(const std::vector<ParticipantState>& participants, const std::vector<EconomyState>& economies, BaseTime elapsed) const {
		if (TimeLimit.has_value() && elapsed >= TimeLimit.value()) return true;
		
		if(MetricLimit.has_value()) {
			if (WinMetric == ObjectiveMetric::Wealth) {
				for (const auto& participant : participants) {
					if (participant.Wallet.GetBalance(ResourceName) >= MetricLimit.value()) {
						return true;
					}
				}
			}
			else {
				for (const auto& economy : economies) {
					if (economy.GetIncomePerSecond() >= MetricLimit.value()) {
						return true;
					}
				}
			}
		}

		return false;
	}

	std::vector<size_t> Objective::GetWinners(const std::vector<ParticipantState>& participants, const std::vector<EconomyState>& economies, const std::vector<ParticipantBinding>& bindings) const {
		std::vector<size_t> winners;
		f64 best = 0.0;
		if(WinMetric == ObjectiveMetric::Wealth) {
			if(MetricLimit.has_value()) {
				std::vector<size_t> reachedTarget;
				auto target = *MetricLimit;
				for(size_t i = 0; i < participants.size(); i++) {
					if(participants[i].Wallet.GetBalance(ResourceName) >= target) {
						reachedTarget.push_back(i);
					}
				}
				if (!reachedTarget.empty()) {
					return reachedTarget;
				}
				// fall back to best wealth if no one reached the target
			}

			for (size_t i = 0; i < participants.size(); ++i) {
				auto wallet = participants[i].Wallet;
				
				auto balance = wallet.GetBalance(ResourceName);
				if (balance > best) {
					best = balance;
					winners.clear();
					winners.push_back(i);
				}
				else if (balance == best) {
					winners.push_back(i);
				}
			}
		} else {
			auto toParticipants = [&bindings](const std::vector<size_t>& econs) -> std::vector<size_t> {
				return bindings 
					| std::views::filter([&econs](const auto& binding) {return std::ranges::contains(econs, binding.ParticipantIndex); }) 
					| std::views::transform([](const auto& binding) { return binding.ParticipantIndex; })
					| std::ranges::to<std::vector>();
			};

			if(MetricLimit.has_value()) {
				std::vector<size_t> reachedTarget;
				for (size_t i = 0; i < economies.size(); i++) {
					if (economies[i].GetIncomePerSecond() >= *MetricLimit) {
						reachedTarget.push_back(i);
					}
				}
				if(!reachedTarget.empty()) {
					return toParticipants(reachedTarget);
				}
			}
			std::vector<size_t> bestEcons;
			for (size_t i = 0; i < economies.size(); ++i) {
				auto income = economies[i].GetIncomePerSecond();
				if (income > best) {
					best = income;
					bestEcons.clear();
					bestEcons.push_back(i);
				}
				else if (income == best) {
					bestEcons.push_back(i);
				}
			}

			winners = toParticipants(bestEcons);
		}
		return winners;
	}
}