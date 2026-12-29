#pragma once

#include <EconomyTool/Ui/SimulationRun.h>

#include <array>
#include <vector>

namespace EconomyTool {
	inline constexpr size_t PlaythroughBins = 10, PlaythroughPhases = 3;

	// How a playthrough unfolds, with time normalized to its own duration.
	struct PlaythroughProfile {
		std::array<double, PlaythroughBins> Pacing{}, Income{}, Waits{};
		std::array<std::vector<double>, PlaythroughPhases> Mix;
		double Seconds{};
	};

	enum class DiversityComponent { Pacing, Mix, Duration, Income, Waits, Count };
	using DiversityComponents = std::array<double, static_cast<size_t>(DiversityComponent::Count)>;

	PlaythroughProfile SummarizePlaythrough(const Ui::SimulationRun& run);
	// Each component is within [0, 1].
	DiversityComponents ComparePlaythroughs(const PlaythroughProfile& left, const PlaythroughProfile& right);
	// Unweighted mean of the components.
	double PlaythroughDistance(const PlaythroughProfile& left, const PlaythroughProfile& right);
}
