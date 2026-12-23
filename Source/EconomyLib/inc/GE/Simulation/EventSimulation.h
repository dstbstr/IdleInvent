#pragma once

#include <GE/Simulation/DeterministicSimulation.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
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

	struct EventStrategyContext {
		const Economy& EconomyData;
		const SimulationState& State;
		const SimulationOptions& Options;
		BaseTime Elapsed;
		size_t Actions;
		size_t Events;
		std::stop_token StopToken;
	};

	struct SimulationStrategy {
		virtual ~SimulationStrategy() = default;
		virtual std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) = 0;
	};

	enum class StrategyKind { Greedy, Random, Lookahead, Opportunist };
	inline constexpr size_t MaxLookaheadDepth = 3;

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
		size_t Events{};
		std::vector<SimulationAction> Actions;
		std::vector<EventSimulationSample> Samples;
	};

	struct HillClimbResult {
		EventSimulationResult Best;
		size_t Evaluations{};
		bool Complete{};
		bool Improved{};
	};

	struct HillClimbSearchResult {
		EventSimulationResult Best;
		size_t Evaluations{};
		size_t CompletedPasses{};
		bool Converged{};
	};

	struct HillClimbProgress {
		size_t CompletedPasses{};
		bool BaselineReady{};
		size_t Evaluated{};
		size_t Total{};
		size_t Improvements{};
		std::optional<size_t> BestChangePosition;
	};
	using HillClimbProgressCallback = std::function<void(const HillClimbProgress&)>;

	enum class HillClimbMode { BestNeighbor, ForwardPass };

	struct HillClimbExecution {
		size_t Workers{1};
		size_t BatchSize{5};
		HillClimbMode Mode{HillClimbMode::BestNeighbor};
		size_t MaxPasses{0};
	};

	// Forward passes accept the best edit at each original purchase position, then
	// continue past it; inserted purchases are not revisited, and the tail is tested once.
	// Progress is reported synchronously on the calling thread; improvements count
	// candidates strictly better than the current position's baseline (the initial baseline
	// in best-neighbor mode), including duplicate candidates.
	// Cancellation returns the best completed run, or no result before the baseline.
	std::expected<std::optional<HillClimbResult>, std::string> RunHillClimbPass(const Economy& economy, SimulationState start, const SimulationOptions& options, std::span<const size_t> sequence, std::stop_token stopToken = {}, const HillClimbProgressCallback& progress = {}, HillClimbExecution execution = {});
	// Repeats passes until convergence, cancellation, or MaxPasses (zero means unlimited).
	std::expected<std::optional<HillClimbSearchResult>, std::string> RunHillClimb(const Economy& economy, SimulationState start, const SimulationOptions& options, std::span<const size_t> sequence, std::stop_token stopToken = {}, const HillClimbProgressCallback& progress = {}, HillClimbExecution execution = {});

	// A strategy chooses a generator index, and that choice is retained until purchased.
	// Curve inputs are generator counts; evaluated values are reused until a purchase.
	// Candidates are affordable without further purchases; simultaneous payouts are
	// applied together before checking the objective or buying. Events count purchases
	// and payout instants. Payouts at the time limit count, but purchases do not.
	// Cancelled runs have no partial results.
	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState start, const SimulationOptions& options, SimulationStrategy& strategy, std::stop_token stopToken = {});
	// Opportunist estimates wait plus marginal-income payback for one-resource balance goals.
	std::expected<void, std::string> ValidateOpportunist(const Economy& economy, const SimulationOptions& options);
	// Lookahead compares stopping with up to lookaheadDepth purchases. Time-limit
	// scores sum tracked income rates; resource goals prefer earlier completion,
	// then the sum of target-normalized progress (each capped at one). Zero targets
	// count as complete. Equally scored purchases are selected by seed and preferred to stopping.
	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState start, const SimulationOptions& options, StrategyKind strategy, std::uint64_t seed, size_t lookaheadDepth = 1, std::stop_token stopToken = {});
}
