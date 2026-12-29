#pragma once

#include <EconomyTool/EconomyTemplates.h>
#include <EconomyTool/Generation.h>

namespace EconomyTool {
	struct EconomyDesign {
		std::string Name{"My Click Academy"};
		double Goal{1000000000};
		int PlayTimeMinutes{5}, SearchTimeSeconds{60}, Candidates{3};
		double Prestige{50}, Milestones{75}, Clicking{25}, Waiting{25};
		double ProgressionConsistency{50};
		bool SharedIncomeTick{false};
		// Typical time between payouts; the search varies around it.
		double PayoutSeconds{2};
		std::optional<double> TargetMatch{0.85};
		int Workers{0};
		bool operator==(const EconomyDesign&) const = default;
	};

	struct EconomyDesignSetup {
		Ui::Scenario Scenario;
		FitnessTargets Targets;
		GenerationSettings Search;
	};

	std::expected<EconomyDesignSetup, std::string> PrepareEconomyDesign(const EconomyDesign& design,
		const GE::Economy* startingPoint = nullptr);
	void SaveEconomyDesign(const std::filesystem::path& directory, const EconomyDesign& design);
	std::optional<EconomyDesign> LoadEconomyDesign(const std::filesystem::path& directory);

	struct SavedDesignEconomy {
		std::optional<size_t> EconomyId, ScenarioId, SourceRunId, OptimizedRunId;
	};
	void SaveDesignEconomy(const std::filesystem::path& root, const EconomyDesign& design, const GE::Economy& economy,
		SavedDesignEconomy& saved, const GenerationCandidate* candidate = nullptr);
}
