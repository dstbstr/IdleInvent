#pragma once

#include "GameState/GameTime.h"
#include "Platform/NumTypes.h"

#include <optional>
#include <string>
#include <vector>

namespace GE {
	struct ParticipantState;
	struct EconomyState;
	struct ParticipantBinding;

	enum struct ObjectiveMetric {Wealth, Income};

	struct Objective {
		ObjectiveMetric WinMetric{};
		std::optional<BaseTime> TimeLimit{};
		std::optional<f64> MetricLimit{};
		std::string ResourceName{};

		bool IsValid() const;
		bool IsFinished(const std::vector<ParticipantState>& participants, const std::vector<EconomyState>& economies, BaseTime elapsed) const;
		std::vector<size_t> GetWinners(const std::vector<ParticipantState>& participants, const std::vector<EconomyState>& economies, const std::vector<ParticipantBinding>& bindings) const;
	};
}