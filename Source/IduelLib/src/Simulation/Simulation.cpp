#include "Iduel/Simulation/Simulation.h"
#include "Iduel/Simulation/IStrategy.h"
#include "Iduel/Economy/Generator.h"

namespace Iduel {
    Simulation::Simulation(std::vector<EconomyState> economies, std::vector<ParticipantState> participants, std::vector<ParticipantBinding> bindings, Objective objective)
        : m_Economies(economies)
        , m_Participants(participants)
        , m_Bindings(bindings)
        , m_Context({objective, ZeroTime}) {

		if (!objective.IsValid()) {
			throw std::invalid_argument("Objective must have a stop condition");
		}

        if(m_Bindings.size() != m_Participants.size()) {
            throw std::invalid_argument("Each participant needs a binding");
        }

        std::vector<bool> seen(m_Participants.size(), false);
        for(const auto& binding : m_Bindings) {
			if (binding.EconomyIndex >= m_Economies.size()) throw std::invalid_argument("Binding economy index out of range");
			auto idx = binding.ParticipantIndex;
			if (idx >= m_Participants.size()) throw std::invalid_argument("Binding participant index out of range");
            if(seen[idx]) throw std::invalid_argument("Participant already bound");
            seen[idx] = true;
        }
    }

    void Simulation::Tick(BaseTime elapsed) {
        if (elapsed <= ZeroTime || m_Finished) return;
        m_Context.Elapsed += elapsed;

		std::vector<Wallet> payouts(m_Economies.size(), {});
        for(size_t eIndex = 0; eIndex < m_Economies.size(); ++eIndex) {
			auto& econ = m_Economies[eIndex];
			auto vars = econ.BuildVars();

            for(size_t i = 0; i < econ.GenCounts.size(); i++) {
                auto owned = econ.GenCounts[i];
                if(owned == 0) continue;

                auto& gen = econ.Generators[i];
				vars["x"] = static_cast<f64>(owned);
				auto requiredTime = gen.GetTimePerPayout(vars);
                auto payout = gen.GetIncomePerPayout(vars);
				econ.PayoutElapsed[i] += elapsed;

				while (econ.PayoutElapsed[i] >= requiredTime) {
					econ.PayoutElapsed[i] -= requiredTime;
					payouts[eIndex].AddBalance(gen.OutputResource, payout);
				}
            }
        }

        for(auto [pIndex, eIndex] : m_Bindings) {
			auto& wallet = m_Participants[pIndex].Wallet;
			wallet.AddBalance(payouts[eIndex]);
        }

		if(m_Context.Goal.IsFinished(m_Participants, m_Economies, m_Context.Elapsed)) {
			m_Finished = true;
			return;
		}

        for(auto [pIndex, eIndex] : m_Bindings) {
			auto& participant = m_Participants[pIndex];
			auto& econ = m_Economies[eIndex];
			auto vars = econ.BuildVars();

			if(auto result = participant.Strategy->ChoosePurchase(econ, participant, m_Context)) {
				auto genIdx = result->GeneratorIndex;
                auto& gen = econ.Generators[genIdx];
				auto& genCount = econ.GenCounts[genIdx];
				SetCount(vars, gen, genCount);
				
				auto oldTime = gen.GetTimePerPayout(vars);
				PurchaseCost cost{};
				for (size_t i = 0; i < result->Count; ++i) {
					SetCount(vars, gen, genCount + i);
					cost.AddBalance(gen.GetCosts(vars));
				}
				if(participant.Wallet.CanAfford(cost)) {
					participant.Wallet.SubtractBalance(cost);

					econ.GenCounts[genIdx] += result->Count;
					SetCount(vars, gen, econ.GenCounts[genIdx]);
					auto newTime = gen.GetTimePerPayout(vars);

                    if(newTime < oldTime) {
                        econ.PayoutElapsed[genIdx] = std::min(econ.PayoutElapsed[genIdx], newTime);
                    }
				}
            }
		}
    }

	const std::vector<size_t>& Simulation::GetWinners() const {
		if(m_Finished && m_Winners.empty()) {
			m_Winners = m_Context.Goal.GetWinners(m_Participants, m_Economies, m_Bindings);
		}

		return m_Winners;
	}
}