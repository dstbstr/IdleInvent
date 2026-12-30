#pragma once

#include <EconomyTool/EconomyTemplates.h>
#include <EconomyTool/Generation.h>

namespace EconomyTool {
	// Reach goals race to a target; Most goals maximize within the play time.
	enum class DesignObjective { ReachBalance, ReachIncome, MostBalance, MostIncome };

	struct EconomyDesign {
		std::string Name{"My Click Academy"};
		// Built-in template used when there is no starting economy.
		std::string Template{"click_academy"};
		DesignObjective Objective{DesignObjective::ReachBalance};
		double Goal{1000000000}, IncomeGoal{10000000};
		int PlayTimeMinutes{5}, SearchTimeSeconds{60}, Candidates{3};
		double Prestige{50}, Milestones{75}, Clicking{25}, Waiting{25};
		double ProgressionConsistency{50};
		bool SharedIncomeTick{false};
		// Target purchases per PaceSeconds throughout the run.
		double PaceMinimum{10}, PaceMaximum{60}, PaceSeconds{60};
		// Typical time between payouts; the search varies around it.
		double PayoutSeconds{2};
		std::optional<double> TargetMatch{0.85};
		// Minimum playthrough distance between candidates.
		double Diversity{0.1};
		int Workers{0};
		// Zero keeps the template's generators; otherwise it is stretched to this many tiers.
		int Generators{0};
		// A purchase pace still at its default follows the new play time.
		void SetPlayTime(int minutes);
		bool operator==(const EconomyDesign&) const = default;
	};

	struct EconomyDesignSetup {
		Ui::Scenario Scenario;
		FitnessTargets Targets;
		GenerationSettings Search;
	};

	// Purchases per minute; longer games expect a slower pace.
	std::pair<double, double> DefaultPurchasePace(int playMinutes);
	std::string_view DesignObjectiveName(DesignObjective objective);
	DesignObjective ParseDesignObjective(std::string_view name);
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
