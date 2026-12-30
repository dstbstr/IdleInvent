#pragma once

#include <GE/Economy/Economy.h>
#include <GE/Economy/Wallet.h>

#include <expected>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace GE {
	// The initial slice supports exactly one generator and a single purchase at a time.
	struct SimulationStart {
		Wallet Resources;
		size_t GeneratorCount{};
		BaseTime PayoutElapsed{};
	};

	enum class SimulationGoal { TimeLimit, ResourceBalance, ResourceIncome };
	enum class SimulationStop { ObjectiveReached, TimeLimit, ActionLimit, EventLimit, Cancelled };

	// What a time-limit goal maximizes across its targets.
	enum class TimeLimitMeasure { Income, Balance };

	inline bool MeasuresBalance(SimulationGoal goal, TimeLimitMeasure measure) {
		return goal == SimulationGoal::ResourceBalance || (goal == SimulationGoal::TimeLimit && measure == TimeLimitMeasure::Balance);
	}

	enum class ClickMode { Unsupported, Manual, ThreePerSecond };

	struct SimulationOptions {
		SimulationGoal Goal{SimulationGoal::TimeLimit};
		std::string Resource;
		f64 Target{};
		BaseTime TimeLimit{ZeroTime};
		size_t MaxActions{10000};
		// Safety cap on purchases and payouts, so extremely fast generators cannot exhaust memory. Clicks do not count.
		size_t MaxEvents{5000000};
		// Event simulations track all targets; time-limit runs do not stop at target values.
		// With no targets, resource goals use Resource and Target instead.
		std::map<std::string, f64> Targets;
		std::map<std::string, f64> PrestigeResetBalances;
		std::vector<size_t> PrestigeResetCounts;
		ClickMode Clicking{ClickMode::Unsupported};
		TimeLimitMeasure Maximize{TimeLimitMeasure::Income};
	};

	struct SimulationAction {
		// Prestige uses generator count; click upgrades use generator count + 1.
		size_t GeneratorIndex{};
		BaseTime Elapsed{};
	};

	// Samples capture the selected resource at the start and after each event.
	struct SimulationSample {
		BaseTime Elapsed{};
		f64 ResourceBalance{};
		f64 ResourceIncome{};
	};

	struct SimulationResult {
		SimulationStop Stop{};
		SimulationStart FinalState;
		BaseTime Elapsed{};
		std::vector<SimulationAction> Actions;
		std::vector<SimulationSample> Samples;
	};

	// Purchases the only generator whenever affordable. Payouts at the time limit
	// count toward the objective; purchases at that boundary are not made.
	// The input state is not modified. A time-limit goal ends as ObjectiveReached;
	// an unmet resource goal ends as TimeLimit.
	std::expected<SimulationResult, std::string> RunDeterministicSimulation(const Economy& economy, SimulationStart start, const SimulationOptions& options);
}
