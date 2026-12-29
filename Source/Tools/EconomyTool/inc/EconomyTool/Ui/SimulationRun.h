#pragma once

#include <GE/Simulation/EventSimulation.h>

#include <chrono>
#include <future>
#include <map>
#include <mutex>
#include <thread>

namespace EconomyTool::Ui {
	struct GeneratorInput {
		int Count{0};
		double PayoutElapsedSeconds{0};
		bool operator==(const GeneratorInput&) const = default;
	};

	struct SimulationInputs {
		GE::SimulationGoal Goal{GE::SimulationGoal::TimeLimit};
		double TimeLimitSeconds{60};
		GE::StrategyKind Strategy{GE::StrategyKind::Greedy};
		std::uint64_t Seed{0};
		int LookaheadDepth{1};
		int MaxActions{1000};
		int MaxEvents{100000};
		std::map<std::string, double> Balances;
		std::vector<GeneratorInput> Generators;
		std::map<std::string, double> Targets;
		GE::TimeLimitMeasure Maximize{GE::TimeLimitMeasure::Income};
	};

	struct HillClimbStats {
		size_t Evaluations{};
		size_t CompletedPasses{};
		bool Converged{};
		GE::HillClimbExecution Execution;
		std::optional<std::vector<GE::SimulationAction>> SourceActions;
		BaseTime SourceElapsed{};
		size_t Restarts{};
	};

	struct PlaylistSource {
		std::string Name;
		size_t ItemId{};
		bool operator==(const PlaylistSource&) const = default;
	};

	struct HumanRun {
		std::vector<size_t> Purchases;
		BaseTime Elapsed{};
		std::optional<GE::SimulationStop> Stop;
		std::optional<PlaylistSource> Playlist;
		std::optional<size_t> ClickCount;
		// Target amounts actually reached in live play; the replay's timing differs.
		std::map<std::string, double> Score;
	};

	struct SimulationRun {
		GE::Economy Economy;
		SimulationInputs Inputs;
		GE::SimulationOptions Options;
		GE::EventSimulationResult Result;
		std::chrono::steady_clock::duration ProcessingTime{};
		std::optional<HillClimbStats> HillClimb;
		std::optional<HumanRun> Human;
		bool Selected{true};
	};

	// Time-limit runs only: the run's amounts as a percentage of the best AI or optimized run's.
	std::optional<double> PercentOfBest(const SimulationRun& run, std::span<const SimulationRun> runs);
	bool SameScenarioSettings(const SimulationInputs& left, const SimulationInputs& right);
	void ClearRunsIfSettingsChanged(const SimulationInputs& previous, const SimulationInputs& current, std::vector<SimulationRun>& runs);
	std::string RunLabel(const SimulationRun& run, std::optional<size_t> id, size_t index);
	std::string ObjectivePlotLabel(const SimulationRun& run, std::optional<size_t> id, size_t index, const std::string& resource);
	std::expected<std::pair<GE::SimulationState, GE::SimulationOptions>, std::string> PrepareSimulation(const GE::Economy& economy, const SimulationInputs& inputs);
	std::expected<SimulationRun, std::string> RunSimulation(GE::Economy economy, const SimulationInputs& inputs,
		std::stop_token stopToken = {}, GE::SolverProfile* profile = nullptr);
	std::expected<SimulationRun, std::string> ReplayHuman(GE::Economy economy, const SimulationInputs& inputs, HumanRun human, std::stop_token stopToken = {});

	using BackgroundSimulationResult = std::expected<std::optional<SimulationRun>, std::string>;

	class BackgroundSimulation {
	public:
		void Start(GE::Economy economy, SimulationInputs inputs);
		void StartHumanReplay(GE::Economy economy, SimulationInputs inputs, HumanRun human);
		void StartHillClimb(SimulationRun run, GE::HillClimbExecution execution = {});
		bool Running() const;
		std::optional<GE::HillClimbProgress> Progress() const;
		void Cancel();
		std::optional<BackgroundSimulationResult> ShutDown();
		std::optional<BackgroundSimulationResult> Poll();
	private:
		void StartTask(std::packaged_task<BackgroundSimulationResult(std::stop_token)> task);
		mutable std::mutex m_ProgressMutex;
		std::optional<GE::HillClimbProgress> m_Progress;
		std::future<BackgroundSimulationResult> m_Result;
		std::jthread m_Thread;
	};
}
