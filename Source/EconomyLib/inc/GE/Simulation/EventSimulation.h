#pragma once

#include <GE/Simulation/DeterministicSimulation.h>

#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace GE {
	struct GeneratorState {
		size_t Count{};
		BaseTime PayoutElapsed{};
	};

	struct SimulationState {
		Wallet Resources;
		std::vector<GeneratorState> Generators;
	};

	struct PurchaseCandidate {
		size_t GeneratorIndex{};
		// Empty when affordable eventually, but not within the remaining time.
		std::optional<BaseTime> Wait;
	};

	struct SimulationStrategy {
		virtual ~SimulationStrategy() = default;
		// Return a candidate's generator index, or nullopt to make no further purchases.
		virtual std::optional<size_t> Choose(std::span<const PurchaseCandidate> candidates) = 0;
	};

	// Greedy minimizes wait within the time limit; Random selects any eventually affordable candidate.
	enum class StrategyKind { Greedy, Random };

	struct ResourceSample {
		f64 Balance{};
		f64 Income{};
	};

	struct EventSimulationSample {
		BaseTime Elapsed{};
		f64 ResourceBalance{};
		f64 ResourceIncome{};
		std::map<std::string, ResourceSample> Resources;
	};

	struct EventSimulationResult {
		SimulationStop Stop{};
		SimulationState FinalState;
		BaseTime Elapsed{};
		std::vector<SimulationAction> Actions;
		std::vector<EventSimulationSample> Samples;
	};

	// A strategy chooses a generator index, and that choice is retained until purchased.
	// Candidates are affordable without further purchases; simultaneous payouts are
	// applied together before checking the objective or buying. Events count purchases
	// and payout instants. Payouts at the time limit count, but purchases do not.
	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState start, const SimulationOptions& options, SimulationStrategy& strategy);
	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState start, const SimulationOptions& options, StrategyKind strategy, std::uint64_t seed);
}
