#pragma once

#include <GE/Simulation/DeterministicSimulation.h>

#include <cstdint>
#include <array>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <utility>
#include <string_view>

namespace GE {
	struct GeneratorState {
		size_t Count{};
		BaseTime PayoutElapsed{};
		// Units added by other generators. Costs and milestones count only purchases.
		double Produced{};
		double Owned() const { return static_cast<double>(Count) + Produced; }
	};

	struct SimulationState {
		Wallet Resources;
		std::vector<GeneratorState> Generators;
		size_t PrestigeLevel{};
		size_t ClickUpgrades{};
		unsigned ClickPhase{};
	};

	std::expected<double, std::string> PrestigeRequirement(const PrestigeRule& rule, size_t level);
	std::expected<void, std::string> ValidatePrestige(const Economy& economy);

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
		// A reference because copying a token for every purchase makes parallel replays contend on its shared count.
		const std::stop_token& StopToken;
	};

	struct SimulationStrategy {
		virtual ~SimulationStrategy() = default;
		virtual std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) = 0;
		// Strategies that already know their next choice can skip candidates and wait times they would ignore.
		virtual bool Considers(size_t) const { return true; }
		virtual bool NeedsWaits() const { return true; }
	};

	enum class StrategyKind { Greedy, Random, Lookahead, Opportunist, Hybrid, AStar, MilestoneHybrid, PrestigeCycles, ExtendedOpportunist };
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

	struct AStarExecution {
		double Seconds{5};
		size_t MaxNodes{100000};
		bool UseHeuristic{true};
		// 0: all tiers; 2: last/next; 3: previous/last/next. First purchase is unrestricted.
		size_t Neighbors{2};
	};

	struct AStarStats {
		size_t Expanded{}, Generated{}, Stored{}, PeakFrontier{}, Pruned{}, Duplicates{};
		BaseTime InitialLowerBound{}, LowerBound{};
		double SearchSeconds{};
		bool Optimal{};
		std::string Stop;
		size_t Neighbors{};
	};

	enum class SolverStage { Search, Plans, Rollout, Branch, Wait, Finish, Cycle, Replay, Reset, Count };
	struct SolverStageProfile {
		size_t Calls{};
		double Seconds{}, SelfSeconds{};
	};
	struct SolverProfile {
		std::array<SolverStageProfile, static_cast<size_t>(SolverStage::Count)> Stages{};
		ClickEvaluationStats Click;
		void Add(const SolverProfile& other) {
			Click.Add(other.Click);
			for(size_t i = 0; i < Stages.size(); ++i) {
				Stages[i].Calls += other.Stages[i].Calls;
				Stages[i].Seconds += other.Stages[i].Seconds;
				Stages[i].SelfSeconds += other.Stages[i].SelfSeconds;
			}
		}
	};

	struct EventSimulationResult {
		SimulationStop Stop{};
		SimulationState FinalState;
		BaseTime Elapsed{};
		size_t Events{};
		std::vector<SimulationAction> Actions;
		std::vector<EventSimulationSample> Samples;
		std::optional<AStarStats> AStar;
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
		size_t Restarts{};
	};

	struct HillClimbProgress {
		size_t CompletedPasses{};
		bool BaselineReady{};
		size_t Evaluated{};
		size_t Total{};
		size_t Improvements{};
		std::optional<size_t> BestChangePosition;
		size_t Restarts{};
	};
	using HillClimbProgressCallback = std::function<void(const HillClimbProgress&)>;

	enum class HillClimbMode { BestNeighbor, ForwardPass, GroupedPass };
	struct HillClimbModeInfo {
		HillClimbMode Mode;
		const char* Name;
		const char* Label;
	};
	// Names are saved in files and presets; labels are shown to people.
	inline constexpr HillClimbModeInfo HillClimbModes[]{
		{HillClimbMode::BestNeighbor, "hill_climb", "Hill climb"},
		{HillClimbMode::ForwardPass, "forward_pass", "Forward pass"},
		{HillClimbMode::GroupedPass, "grouped_pass", "Grouped pass"},
	};
	constexpr const HillClimbModeInfo* FindHillClimbMode(HillClimbMode mode) {
		for(auto& info : HillClimbModes) if(info.Mode == mode) return &info;
		return nullptr;
	}
	constexpr const HillClimbModeInfo* FindHillClimbMode(std::string_view name) {
		for(auto& info : HillClimbModes) if(name == info.Name) return &info;
		return nullptr;
	}

	struct HillClimbExecution {
		size_t Workers{1};
		size_t BatchSize{5};
		HillClimbMode Mode{HillClimbMode::BestNeighbor};
		size_t MaxPasses{0};
		size_t MaxRestarts{0};
		std::uint64_t Seed{0};
	};

	// Forward passes accept the best edit at each original purchase position, then
	// continue past it; inserted purchases are not revisited, and the tail is tested once.
	// Grouped passes also move forward, but treat purchases made at the same moment as counts per
	// item: they add, remove, or shift an item between neighboring moments, then try the best edit again
	// in larger steps. The order within a moment is not searched.
	// Progress is reported synchronously on the calling thread; improvements count
	// candidates strictly better than the current position's baseline (the initial baseline
	// in best-neighbor mode), including duplicate candidates.
	// Cancellation returns the best completed run, or no result before the baseline.
	std::expected<std::optional<HillClimbResult>, std::string> RunHillClimbPass(const Economy& economy, SimulationState start, const SimulationOptions& options, std::span<const size_t> sequence, std::stop_token stopToken = {}, const HillClimbProgressCallback& progress = {}, HillClimbExecution execution = {});
	// After local convergence, optionally perturb the best sequence with 2-4 seeded edits.
	// Retains the best completed run; MaxPasses (zero = unlimited) and cancellation span all attempts.
	// Converged means the final attempt converged and no restarts remain; not a global optimum.
	std::expected<std::optional<HillClimbSearchResult>, std::string> RunHillClimb(const Economy& economy, SimulationState start, const SimulationOptions& options, std::span<const size_t> sequence, std::stop_token stopToken = {}, const HillClimbProgressCallback& progress = {}, HillClimbExecution execution = {});

	// A strategy chooses an action index (generator index, or generator count for prestige).
	// That choice is retained until affordable; prestige counts as one action/event.
	// Curve inputs are generator counts; evaluated values are reused until an action.
	// Candidates are affordable without further purchases; simultaneous payouts are
	// applied together before checking the objective or acting. Events count actions
	// and payout instants. Payouts at the time limit count, but actions do not.
	// Cancelled runs have no partial results.
	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState start, const SimulationOptions& options, SimulationStrategy& strategy, std::stop_token stopToken = {});
	// Opportunist estimates wait plus marginal-income payback for one-resource balance goals.
	// Only Extended Opportunist can pursue goals other than a balance target.
	std::expected<void, std::string> ValidateOpportunist(const Economy& economy, const SimulationOptions& options, bool anyGoal = false);
	// Searches earliest-affordable purchase sequences, including stopping purchases.
	// Requires own-count curves, nondecreasing income, and fixed payout intervals.
	// Optimal refers to completion time within this model and the scenario's limits.
	// Time/node limits retain the best completed run; external cancellation discards it.
	// Restricted neighbors retain the unrestricted Opportunist incumbent and never claim optimality.
	std::expected<EventSimulationResult, std::string> RunAStar(const Economy& economy, SimulationState start, const SimulationOptions& options,
		AStarExecution execution = {}, std::stop_token stopToken = {});
	// Lookahead compares stopping with up to lookaheadDepth purchases. Time-limit
	// scores sum tracked income rates; resource goals prefer earlier completion,
	// then the sum of target-normalized progress (each capped at one). Zero targets
	// count as complete. Equally scored purchases are selected by seed and preferred to stopping.
	// Hybrid also considers an Opportunist continuation at every search depth,
	// including zero planned purchases, and requires an Opportunist-compatible goal.
	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState start, const SimulationOptions& options, StrategyKind strategy, std::uint64_t seed, size_t lookaheadDepth = 1, std::stop_token stopToken = {});
	// Opt-in task timings; inclusive seconds overlap, self seconds exclude nested profiled work.
	std::expected<EventSimulationResult, std::string> RunProfiledEventSimulation(const Economy& economy, SimulationState start,
		const SimulationOptions& options, StrategyKind strategy, std::uint64_t seed, size_t lookaheadDepth,
		std::stop_token stopToken, SolverProfile& profile);
}
