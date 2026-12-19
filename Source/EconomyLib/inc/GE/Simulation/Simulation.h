#pragma once

#include "GE/Economy/EconomyState.h"
#include "GE/Simulation/ParticipantState.h"
#include "GE/Simulation/Objective.h"
#include "GE/Simulation/IStrategy.h"

namespace GE {
    struct ParticipantBinding {
        size_t ParticipantIndex{};
        size_t EconomyIndex{};
    };

    class Simulation {
    public:
        Simulation(std::vector<EconomyState> economies, std::vector<ParticipantState> participants, std::vector<ParticipantBinding> bindings, Objective objective);

        void Tick(BaseTime elapsed);

		const std::vector<ParticipantState>& GetParticipants() const { return m_Participants; }
		Objective GetObjective() const { return m_Context.Goal; }
        bool IsFinished() const { return m_Finished; }
		const std::vector<size_t>& GetWinners() const;

    private:
        bool m_Finished{false};
        std::vector<EconomyState> m_Economies{};
		std::vector<ParticipantState> m_Participants{};
		std::vector<ParticipantBinding> m_Bindings{};
        mutable std::vector<size_t> m_Winners{};
        StrategyContext m_Context;
    };
}