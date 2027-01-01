#pragma once

#include <EconomyTool/Ui/SimulationRun.h>

#include <array>
#include <expected>
#include <optional>
#include <span>
#include <string>

namespace EconomyTool {
	struct FitnessTarget {
		double Minimum;
		double Maximum;
		double Weight;
		double PenaltyDistance;
		std::optional<std::string> Curve{};
		bool operator==(const FitnessTarget&) const = default;
	};

	enum class FinalWaitUnit { Seconds, CompletionPercent };

	struct FitnessTargets {
		FitnessTarget PurchaseWait{0.5, 10, 2, 10};
		FitnessTarget StreakLength{1, 5, 1, 5};
		FitnessTarget CompletionTime{300, 1800, 1, 1800};
		FitnessTarget OptimizationGain{0, 100, 0, 100};
		FitnessTarget FinalWait{30, 30, 0, 30};
		FinalWaitUnit FinalWaitUnits{FinalWaitUnit::Seconds};
		FitnessTarget AcceleratingStretches{100, 100, 0, 100};
		FitnessTarget MaximumWait{0, 30, 0, 30};
		FitnessTarget ProgressionPhase{50, 150, 0, 50};
		// A nonzero count selects first-ever unlock eras, excluding opening and the terminal push.
		size_t EraFirstTier{};
		size_t EraCount{};
		double EraGrowth{1};
		bool MaximumWaitEraPercent{};
		FitnessTarget PrestigeCount{4, 4, 0, 1};
		FitnessTarget PrestigeCycle{50, 150, 0, 50};
		double PrestigeCycleGrowth{1};
		// Purchases per PurchaseRateSeconds in each tenth of the run.
		FitnessTarget PurchaseRate{10, 30, 0, 10};
		double PurchaseRateSeconds{60};
		FitnessTarget ForcedWait{0, 10, 0, 10};
		FitnessTarget StrategicWait{0, 30, 0, 30};
		FitnessTarget OpeningClickShare{50, 100, 0, 25};
		// Post-opening: after the first higher-tier purchase in each prestige cycle.
		FitnessTarget LaterClickShare{0, 10, 0, 25};
		FitnessTarget LateClickShare{0, 10, 0, 25}; // Final third of the whole run, regardless of tier.
		// Power of ten of the cheapest first generator, once a time-limit run is rescaled to end at its target.
		FitnessTarget OpeningCost{0, 3, 0, 3};
		FitnessTarget FinalTierUnlock{70, 85, 0, 25};
		bool operator==(const FitnessTargets&) const = default;
	};

	std::expected<void, std::string> ValidateFitnessTargets(const FitnessTargets& targets);
	std::expected<double, std::string> EvaluateFitnessCurve(const GE::Curve& curve, size_t purchase);

	struct FitnessMeasurement {
		std::optional<double> Value;
		std::optional<double> Penalty;
		std::optional<double> Minimum;
		std::optional<double> Maximum;
		double WeightFraction{0};
		double Contribution{0};
	};

	struct FitnessProfile {
		double Score;
		std::array<FitnessMeasurement, 18> Measurements;
		size_t Purchases;
		double LongestWait;
		size_t LongestStreak;
		std::vector<double> ProgressionPhaseShares;
		std::vector<double> EraExpectedSeconds;
		std::vector<double> EraActualSeconds;
		std::vector<double> EraMaximumWaitPercent;
		std::vector<double> PrestigeCycleShares;
		std::vector<double> PrestigeCycleTargets;
		std::optional<double> ForcedSeconds, StrategicSeconds;
		std::array<double, 2> ClickPhaseSeconds{};
	};

	bool IsOptimizationOf(const Ui::SimulationRun& optimized, const Ui::SimulationRun& source);
	std::optional<size_t> FindFitnessComparison(std::span<const Ui::SimulationRun> runs, size_t index);

	struct HumanTimeComparison {
		double HumanSeconds;
		double BestSeconds;
		double PacePercent;
	};
	std::optional<HumanTimeComparison> CompareHumanTime(const Ui::SimulationRun& run, std::span<const Ui::SimulationRun> benchmarks);

	std::expected<FitnessProfile, std::string> EvaluateFitness(const Ui::SimulationRun& run, const FitnessTargets& targets,
		const Ui::SimulationRun* comparison = nullptr);
}
