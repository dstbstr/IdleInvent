#include <EconomyTool/Ui/SimulationRun.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace EconomyTool::Ui {
	std::optional<double> PercentOfBest(const SimulationRun& run, std::span<const SimulationRun> runs) {
		if(run.Options.Goal != GE::SimulationGoal::TimeLimit) return std::nullopt;
		auto played = [](const SimulationRun& value) { return value.Human && !value.HillClimb; };
		auto amount = [&](const SimulationRun& value, const std::string& resource) -> std::optional<double> {
			if(played(value)) {
				auto found = value.Human->Score.find(resource);
				if(found != value.Human->Score.end()) return found->second;
			}
			if(value.Result.Samples.empty()) return std::nullopt;
			auto found = value.Result.Samples.back().Resources.find(resource);
			if(found == value.Result.Samples.back().Resources.end()) return std::nullopt;
			return value.Options.Maximize == GE::TimeLimitMeasure::Balance ? found->second.Balance : found->second.Income;
		};
		double total{};
		size_t count{};
		for(auto& [resource, target] : run.Options.Targets) {
			auto own = amount(run, resource);
			double best{};
			for(auto& other : runs)
				if(!played(other)) best = std::max(best, amount(other, resource).value_or(0));
			if(!own || best <= 0) return std::nullopt;
			total += *own / best;
			++count;
		}
		if(!count) return std::nullopt;
		return 100 * total / count;
	}

	bool SameScenarioSettings(const SimulationInputs& left, const SimulationInputs& right) {
		return left.Goal == right.Goal && left.Maximize == right.Maximize && left.TimeLimitSeconds == right.TimeLimitSeconds &&
			left.MaxActions == right.MaxActions && left.MaxEvents == right.MaxEvents &&
			left.Balances == right.Balances && left.Generators == right.Generators && left.Targets == right.Targets;
	}

	void ClearRunsIfSettingsChanged(const SimulationInputs& previous, const SimulationInputs& current, std::vector<SimulationRun>& runs) {
		if(!SameScenarioSettings(previous, current)) runs.clear();
	}

	std::string RunLabel(const SimulationRun& run, std::optional<size_t> id, size_t index) {
		auto number = id ? std::to_string(*id) : "unsaved " + std::to_string(index + 1);
		std::string strategy;
		if(run.Human) strategy = "Human";
		else switch(run.Inputs.Strategy) {
		case GE::StrategyKind::Greedy: strategy = "Greedy"; break;
		case GE::StrategyKind::Random: strategy = "Random"; break;
		case GE::StrategyKind::Lookahead: strategy = "Lookahead " + std::to_string(run.Inputs.LookaheadDepth); break;
		case GE::StrategyKind::Opportunist: strategy = "Opportunist"; break;
		case GE::StrategyKind::ExtendedOpportunist: strategy = "Extended Opportunist"; break;
		case GE::StrategyKind::Hybrid: strategy = "Hybrid " + std::to_string(run.Inputs.LookaheadDepth); break;
		case GE::StrategyKind::MilestoneHybrid: strategy = "Milestone Hybrid " + std::to_string(run.Inputs.LookaheadDepth); break;
		case GE::StrategyKind::PrestigeCycles: strategy = "Prestige Cycles " + std::to_string(run.Inputs.LookaheadDepth); break;
		case GE::StrategyKind::AStar:
			strategy = "A*";
			if(run.Result.AStar && run.Result.AStar->Neighbors)
				strategy += " " + std::to_string(run.Result.AStar->Neighbors) + "-choice";
			break;
		}
		if(run.HillClimb) strategy += run.HillClimb->Execution.Mode == GE::HillClimbMode::ForwardPass ? " + Forward pass" : " + Hill climb";
		if(run.HillClimb && run.HillClimb->Execution.MaxRestarts) strategy += " (restarts " + std::to_string(run.HillClimb->Restarts) + ")";
		return "Run " + number + ": " + strategy;
	}

	std::string ObjectivePlotLabel(const SimulationRun& run, std::optional<size_t> id, size_t index, const std::string& resource) {
		auto label = RunLabel(run, id, index);
		if(run.Options.Targets.size() > 1) label += ": " + resource;
		return label;
	}

	std::expected<std::pair<GE::SimulationState, GE::SimulationOptions>, std::string> PrepareSimulation(const GE::Economy& economy, const SimulationInputs& inputs) {
		if(inputs.Targets.empty()) return std::unexpected("Select at least one target resource.");
		if(inputs.MaxActions <= 0 || inputs.MaxEvents <= 0)
			return std::unexpected("Action and event limits must be positive.");
		if(inputs.Generators.size() != economy.Generators.size()) return std::unexpected("Starting state must include every generator.");
		if(inputs.MaxEvents > 1000000) return std::unexpected("The event limit cannot exceed 1,000,000 in the UI.");
		auto toTime = [](double seconds) -> std::expected<BaseTime, std::string> {
			auto milliseconds = seconds * static_cast<double>(OneSecond.count());
			if(!std::isfinite(milliseconds) || milliseconds < 0 || milliseconds >= static_cast<double>(std::numeric_limits<BaseTime::rep>::max()))
				return std::unexpected("Time must be finite, nonnegative, and within range.");
			return BaseTime{static_cast<BaseTime::rep>(milliseconds)};
		};
		auto time = toTime(inputs.TimeLimitSeconds);
		if(!time) return std::unexpected(time.error());
		GE::SimulationState start;
		for(const auto& generator : inputs.Generators) {
			if(generator.Count < 0) return std::unexpected("Generator counts must be nonnegative.");
			auto progress = toTime(generator.PayoutElapsedSeconds);
			if(!progress) return std::unexpected(progress.error());
			start.Generators.push_back({static_cast<size_t>(generator.Count), *progress});
		}
		for(const auto& [resource, value] : inputs.Balances) start.Resources.AddBalance(resource, value);
		GE::SimulationOptions options{.Goal = inputs.Goal, .TimeLimit = *time,
			.MaxActions = static_cast<size_t>(inputs.MaxActions), .MaxEvents = static_cast<size_t>(inputs.MaxEvents), .Targets = inputs.Targets};
		options.Maximize = inputs.Maximize;
		if(economy.Click) options.Clicking = GE::ClickMode::ThreePerSecond;
		if(economy.Prestige) {
			options.PrestigeResetBalances = inputs.Balances;
			for(auto& generator : start.Generators) options.PrestigeResetCounts.push_back(generator.Count);
			if(auto valid = GE::ValidatePrestige(economy); !valid) return std::unexpected(valid.error());
		}
		return std::pair{std::move(start), std::move(options)};
	}

	std::expected<SimulationRun, std::string> RunSimulation(GE::Economy economy, const SimulationInputs& inputs,
		std::stop_token stopToken, GE::SolverProfile* profile) {
		if((inputs.Strategy == GE::StrategyKind::Lookahead || inputs.Strategy == GE::StrategyKind::Hybrid || inputs.Strategy == GE::StrategyKind::MilestoneHybrid
			|| inputs.Strategy == GE::StrategyKind::PrestigeCycles)
			&& (inputs.LookaheadDepth < 1 || inputs.LookaheadDepth > static_cast<int>(GE::MaxLookaheadDepth)))
			return std::unexpected("Lookahead depth must be between 1 and 3.");
		auto prepared = PrepareSimulation(economy, inputs);
		if(!prepared) return std::unexpected(prepared.error());
		auto& [start, options] = *prepared;
		auto started = std::chrono::steady_clock::now();
		auto result = profile ? GE::RunProfiledEventSimulation(economy, std::move(start), options, inputs.Strategy,
			inputs.Seed, static_cast<size_t>(inputs.LookaheadDepth), stopToken, *profile)
			: GE::RunEventSimulation(economy, std::move(start), options, inputs.Strategy, inputs.Seed, static_cast<size_t>(inputs.LookaheadDepth), stopToken);
		auto processingTime = std::chrono::steady_clock::now() - started;
		if(!result) return std::unexpected(result.error());
		return SimulationRun{.Economy = std::move(economy), .Inputs = inputs, .Options = std::move(options), .Result = std::move(*result), .ProcessingTime = processingTime};
	}

	std::expected<SimulationRun, std::string> ReplayHuman(GE::Economy economy, const SimulationInputs& inputs, HumanRun human, std::stop_token stopToken) {
		class Replay : public GE::SimulationStrategy {
		public:
			explicit Replay(const std::vector<size_t>& purchases) : m_Purchases(purchases) {}
			std::expected<std::optional<size_t>, std::string> Choose(const GE::EventStrategyContext&, std::span<const GE::PurchaseCandidate> candidates) override {
				if(m_Position == m_Purchases.size()) return std::optional<size_t>{};
				auto index = m_Purchases[m_Position++];
				if(std::none_of(candidates.begin(), candidates.end(), [index](const auto& candidate) { return candidate.GeneratorIndex == index; })) {
					m_Position = m_Purchases.size();
					return std::optional<size_t>{};
				}
				return std::optional<size_t>{index};
			}
		private:
			const std::vector<size_t>& m_Purchases;
			size_t m_Position{};
		};
		auto prepared = PrepareSimulation(economy, inputs);
		if(!prepared) return std::unexpected(prepared.error());
		for(auto index : human.Purchases) if(!economy.ValidAction(index)) return std::unexpected("Human sequence contains an invalid action.");
		auto& [start, options] = *prepared;
		Replay replay(human.Purchases);
		auto started = std::chrono::steady_clock::now();
		auto result = GE::RunEventSimulation(economy, std::move(start), options, replay, stopToken);
		auto processingTime = std::chrono::steady_clock::now() - started;
		if(!result) return std::unexpected(result.error());
		return SimulationRun{.Economy = std::move(economy), .Inputs = inputs, .Options = std::move(options), .Result = std::move(*result), .ProcessingTime = processingTime, .Human = std::move(human)};
	}

	void BackgroundSimulation::StartHumanReplay(GE::Economy economy, SimulationInputs inputs, HumanRun human) {
		std::packaged_task<BackgroundSimulationResult(std::stop_token)> task(
			[economy = std::move(economy), inputs = std::move(inputs), human = std::move(human)](std::stop_token token) mutable -> BackgroundSimulationResult {
				auto run = ReplayHuman(std::move(economy), inputs, std::move(human), token);
				if(!run) return std::unexpected(run.error());
				if(run->Result.Stop == GE::SimulationStop::Cancelled || token.stop_requested()) return std::optional<SimulationRun>{};
				return std::optional<SimulationRun>{std::move(*run)};
			});
		StartTask(std::move(task));
	}

	void BackgroundSimulation::Start(GE::Economy economy, SimulationInputs inputs) {
		std::packaged_task<BackgroundSimulationResult(std::stop_token)> task(
			[economy = std::move(economy), inputs = std::move(inputs)](std::stop_token token) mutable -> BackgroundSimulationResult {
				auto run = RunSimulation(std::move(economy), inputs, token);
				if(!run) return std::unexpected(run.error());
				if(run->Result.Stop == GE::SimulationStop::Cancelled || token.stop_requested()) return std::optional<SimulationRun>{};
				return std::optional<SimulationRun>{std::move(*run)};
			});
		StartTask(std::move(task));
	}

	void BackgroundSimulation::StartHillClimb(SimulationRun run, GE::HillClimbExecution execution) {
		std::packaged_task<BackgroundSimulationResult(std::stop_token)> task(
			[this, run = std::move(run), execution](std::stop_token token) mutable -> BackgroundSimulationResult {
				auto prepared = PrepareSimulation(run.Economy, run.Inputs);
				if(!prepared) return std::unexpected(prepared.error());
				auto& [start, options] = *prepared;
				std::vector<size_t> sequence;
				if(run.Human && !run.HillClimb) sequence = run.Human->Purchases;
				else for(const auto& action : run.Result.Actions) sequence.push_back(action.GeneratorIndex);
				auto started = std::chrono::steady_clock::now();
				auto lastUpdate = started;
				auto report = [&](const GE::HillClimbProgress& progress) {
					auto now = std::chrono::steady_clock::now();
					if(progress.BaselineReady && progress.Evaluated != 0 && progress.Evaluated != progress.Total && now - lastUpdate < std::chrono::milliseconds{100}) return;
					std::lock_guard lock(m_ProgressMutex);
					m_Progress = progress;
					lastUpdate = now;
				};
				auto result = GE::RunHillClimb(run.Economy, std::move(start), options, sequence, token, report, execution);
				auto processingTime = std::chrono::steady_clock::now() - started;
				if(!result) return std::unexpected(result.error());
				if(!*result) return std::optional<SimulationRun>{};
				auto sourceActions = run.HillClimb ? run.HillClimb->SourceActions : std::optional{run.Result.Actions};
				auto sourceElapsed = run.HillClimb ? run.HillClimb->SourceElapsed : run.Result.Elapsed;
				run.Result = std::move((**result).Best);
				run.Options = std::move(options);
				run.ProcessingTime = processingTime;
				run.HillClimb = HillClimbStats{(**result).Evaluations, (**result).CompletedPasses, (**result).Converged, execution, std::move(sourceActions), sourceElapsed};
				run.HillClimb->Restarts = (**result).Restarts;
				run.Selected = true;
				return std::optional<SimulationRun>{std::move(run)};
			});
		StartTask(std::move(task));
	}

	void BackgroundSimulation::StartTask(std::packaged_task<BackgroundSimulationResult(std::stop_token)> task) {
		if(Running()) throw std::logic_error("A simulation is already running.");
		{
			std::lock_guard lock(m_ProgressMutex);
			m_Progress.reset();
		}
		auto result = task.get_future();
		std::jthread thread(std::move(task));
		m_Result = std::move(result);
		m_Thread = std::move(thread);
	}

	bool BackgroundSimulation::Running() const { return m_Result.valid(); }

	std::optional<GE::HillClimbProgress> BackgroundSimulation::Progress() const {
		std::lock_guard lock(m_ProgressMutex);
		return m_Progress;
	}

	void BackgroundSimulation::Cancel() {
		if(!Running()) return;
		m_Thread.request_stop();
	}

	std::optional<BackgroundSimulationResult> BackgroundSimulation::ShutDown() {
		Cancel();
		if(m_Thread.joinable()) m_Thread.join();
		if(Running()) return Poll();
		std::lock_guard lock(m_ProgressMutex);
		m_Progress.reset();
		return std::nullopt;
	}

	std::optional<BackgroundSimulationResult> BackgroundSimulation::Poll() {
		if(!Running() || m_Result.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return std::nullopt;
		if(m_Thread.joinable()) m_Thread.join();
		{
			std::lock_guard lock(m_ProgressMutex);
			m_Progress.reset();
		}
		try {
			return m_Result.get();
		} catch(const std::exception& error) {
			return std::unexpected(std::string("Simulation worker failed: ") + error.what());
		}
	}
}
