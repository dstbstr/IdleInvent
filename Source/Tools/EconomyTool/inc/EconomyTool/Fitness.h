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
		bool operator==(const FitnessTarget&) const = default;
	};

	struct FitnessTargets {
		FitnessTarget PurchaseWait{0.5, 10, 2, 10};
		FitnessTarget StreakLength{1, 5, 1, 5};
		FitnessTarget CompletionTime{300, 1800, 1, 1800};
		FitnessTarget OptimizationGain{0, 100, 0, 100};
		bool operator==(const FitnessTargets&) const = default;
	};

	std::expected<void, std::string> ValidateFitnessTargets(const FitnessTargets& targets);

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
		std::array<FitnessMeasurement, 4> Measurements;
		size_t Purchases;
		double LongestWait;
		size_t LongestStreak;
	};

	bool IsOptimizationOf(const Ui::SimulationRun& optimized, const Ui::SimulationRun& source);
	std::optional<size_t> FindFitnessComparison(std::span<const Ui::SimulationRun> runs, size_t index);

	std::expected<FitnessProfile, std::string> EvaluateFitness(const Ui::SimulationRun& run, const FitnessTargets& targets,
		const Ui::SimulationRun* comparison = nullptr);
}
