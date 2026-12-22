#include <EconomyTool/Generation.h>
#include <EconomyTool/Ui/EconomyFiles.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <random>
#include <stdexcept>

namespace {
	using namespace EconomyTool;
	using Clock = std::chrono::steady_clock;

	class Deadline {
	public:
		Deadline(double seconds, std::stop_token parent) : m_Expires(Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds))) {
			m_Parent.emplace(parent, [this] { m_Stop.request_stop(); });
			m_Thread = std::jthread([this](std::stop_token token) {
				std::mutex mutex;
				std::condition_variable_any wake;
				std::unique_lock lock(mutex);
				wake.wait_until(lock, token, m_Expires, [] { return false; });
				if(!token.stop_requested()) m_Stop.request_stop();
			});
		}
		std::stop_token Token() {
			if(Clock::now() >= m_Expires) m_Stop.request_stop();
			return m_Stop.get_token();
		}
	private:
		Clock::time_point m_Expires;
		std::stop_source m_Stop;
		std::optional<std::stop_callback<std::function<void()>>> m_Parent;
		std::jthread m_Thread;
	};

	void Scale(GE::Curve& curve, double magnitude) {
		if(magnitude == 1) return;
		char buffer[1024];
		auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), magnitude, std::chars_format::fixed);
		if(error != std::errc{}) throw std::invalid_argument("Cannot represent curve magnitude.");
		curve.SetExpression("(" + curve.GetExpression() + ") * " + std::string(buffer, end));
	}

	GE::Economy Apply(const GE::Economy& original, const std::vector<double>& magnitudes, bool income) {
		auto economy = original;
		size_t index = 0;
		for(auto& generator : economy.Generators) {
			if(income) Scale(generator.Income, magnitudes[index++]);
			for(auto& [resource, curve] : generator.Costs) Scale(curve, magnitudes[index++]);
		}
		return economy;
	}

	bool Similar(const GenerationCandidate& left, const GenerationCandidate& right, bool distinct) {
		double difference = 0;
		for(size_t i = 0; i < left.Magnitudes.size(); ++i)
			difference = std::max(difference, std::abs(std::log(left.Magnitudes[i]) - std::log(right.Magnitudes[i])));
		return difference < (distinct ? std::log(1.02) : 1e-12);
	}

	template<typename TWork>
	void RunBatch(size_t count, size_t workers, TWork work) {
		if(count == 0) return;
		if(workers == 1) {
			for(size_t i = 0; i < count; ++i) work(i);
			return;
		}
		std::atomic<size_t> next{0};
		std::mutex mutex;
		std::exception_ptr failure;
		std::vector<std::jthread> threads;
		threads.reserve(std::min(count, workers));
		for(size_t i = 0; i < std::min(count, workers); ++i) {
			threads.emplace_back([&] {
				try {
					for(auto index = next.fetch_add(1); index < count; index = next.fetch_add(1)) work(index);
				} catch(...) {
					std::lock_guard lock(mutex);
					if(!failure) failure = std::current_exception();
					next.store(count);
				}
			});
		}
		for(auto& thread : threads) thread.join();
		if(failure) std::rethrow_exception(failure);
	}

	std::expected<GenerationCandidate, std::string> Finalize(Ui::SimulationRun source, std::vector<double> magnitudes,
		const FitnessTargets& targets, const GenerationSettings& settings, size_t workers, std::stop_token token) {
		auto prepared = Ui::PrepareSimulation(source.Economy, source.Inputs);
		if(!prepared) return std::unexpected(prepared.error());
		auto optimized = source;
		optimized.HillClimb = Ui::HillClimbStats{.Execution = {.Workers = workers, .Mode = settings.OptimizerMode, .MaxPasses = static_cast<size_t>(settings.OptimizerPasses)},
			.SourceActions = source.Result.Actions, .SourceElapsed = source.Result.Elapsed};
		Deadline deadline(settings.OptimizerSeconds, token);
		auto started = Clock::now();
		for(int pass = 0; pass < settings.OptimizerPasses && !deadline.Token().stop_requested(); ++pass) {
			std::vector<size_t> sequence;
			for(auto& action : optimized.Result.Actions) sequence.push_back(action.GeneratorIndex);
			auto result = GE::RunHillClimbPass(source.Economy, prepared->first, prepared->second, sequence, deadline.Token(), {}, optimized.HillClimb->Execution);
			if(!result) return std::unexpected(result.error());
			if(!*result) break;
			auto& completed = **result;
			optimized.Result = std::move(completed.Best);
			optimized.HillClimb->Evaluations += completed.Evaluations;
			if(completed.Complete) ++optimized.HillClimb->CompletedPasses;
			optimized.HillClimb->Converged = completed.Complete && !completed.Improved;
			if(optimized.HillClimb->Converged) break;
		}
		optimized.ProcessingTime = Clock::now() - started;
		auto effective = targets;
		if(source.Options.Goal == GE::SimulationGoal::TimeLimit) effective.OptimizationGain.Weight = 0;
		auto score = EvaluateFitness(optimized, effective, source.Options.Goal == GE::SimulationGoal::TimeLimit ? nullptr : &source);
		if(!score) return std::unexpected(score.error());
		return GenerationCandidate{std::move(magnitudes), std::move(source), std::move(optimized), *score};
	}
}

namespace EconomyTool {
	std::expected<void, std::string> ValidateGenerationSettings(const GenerationSettings& settings) {
		if(settings.Starts < 1 || settings.Variations < 1 || settings.Keep < 1 || settings.Finalists < 1 || settings.OptimizerPasses < 1
			|| settings.MaxPasses < 1 || settings.StalledPasses < 1)
			return std::unexpected("Search counts and pass limits must be positive.");
		if(settings.Workers < 0) return std::unexpected("Worker budget must be nonnegative; zero selects automatically.");
		if(settings.OptimizerMode != GE::HillClimbMode::BestNeighbor && settings.OptimizerMode != GE::HillClimbMode::ForwardPass)
			return std::unexpected("Unknown purchase optimizer mode.");
		if(!std::isfinite(settings.MutationPercent) || settings.MutationPercent <= 0
			|| !std::isfinite(settings.SearchSeconds) || settings.SearchSeconds <= 0 || settings.SearchSeconds > 86400
			|| !std::isfinite(settings.OptimizerSeconds) || settings.OptimizerSeconds <= 0 || settings.OptimizerSeconds > 86400)
			return std::unexpected("Mutation size must be positive and finite; time budgets must be in (0, 86400] seconds.");
		if(settings.Strategy != GE::StrategyKind::Greedy && settings.Strategy != GE::StrategyKind::Random && settings.Strategy != GE::StrategyKind::Lookahead)
			return std::unexpected("Unknown screening strategy.");
		if(settings.LookaheadDepth < 1 || settings.LookaheadDepth > static_cast<int>(GE::MaxLookaheadDepth))
			return std::unexpected("Lookahead depth must be between 1 and 3.");
		return {};
	}

	std::expected<GenerationResult, std::string> GenerateEconomies(const Ui::Scenario& scenario, const FitnessTargets& targets,
		const GenerationSettings& settings, std::stop_token token, const GenerationProgressCallback& progress) {
		if(auto valid = ValidateGenerationSettings(settings); !valid) return std::unexpected(valid.error());
		if(auto valid = ValidateFitnessTargets(targets); !valid) return std::unexpected(valid.error());
		auto screeningTargets = targets;
		screeningTargets.OptimizationGain.Weight = 0;
		if(auto valid = ValidateFitnessTargets(screeningTargets); !valid)
			return std::unexpected("Screening needs a positive wait, streak, or completion weight.");
		if(auto prepared = Ui::PrepareSimulation(scenario.Economy, scenario.Inputs); !prepared) return std::unexpected(prepared.error());
		size_t dimensions = 0;
		for(auto& generator : scenario.Economy.Generators) dimensions += generator.Costs.size() + (settings.VaryIncome ? 1u : 0u);
		if(dimensions == 0) return std::unexpected("The selected economy has no curves to vary.");
		Deadline deadline(settings.SearchSeconds, token);
		auto inputs = scenario.Inputs;
		inputs.Strategy = settings.Strategy;
		inputs.LookaheadDepth = settings.LookaheadDepth;
		inputs.Seed = settings.Seed;
		GenerationResult output;
		auto hardware = std::max(1u, std::thread::hardware_concurrency());
		output.Workers = settings.Workers == 0 ? std::max(1u, hardware - 1) : std::min(static_cast<size_t>(settings.Workers), static_cast<size_t>(hardware));
		auto reject = [&](const std::string& reason) { ++output.Rejected; output.LastRejection = reason; };
		auto recordOptimization = [&](const GenerationCandidate& candidate) {
			if(candidate.Optimized && candidate.Optimized->HillClimb) {
				output.OptimizerEvaluations += candidate.Optimized->HillClimb->Evaluations;
				output.OptimizerCompletedPasses += candidate.Optimized->HillClimb->CompletedPasses;
			}
		};
		auto report = [&] {
			if(progress) progress({output.Passes, output.Evaluated, output.Rejected, output.Candidates.size(),
				output.Candidates.empty() ? std::nullopt : std::optional{output.Candidates.front().Fitness.Score}});
		};
		struct Screening {
			std::optional<Ui::SimulationRun> Run;
			double Score{};
			std::string Error;
			bool Evaluated{false};
		};
		auto screen = [&](const std::vector<double>& magnitudes) {
			Screening result;
			if(deadline.Token().stop_requested()) return result;
			result.Evaluated = true;
			try {
				auto run = Ui::RunSimulation(Apply(scenario.Economy, magnitudes, settings.VaryIncome), inputs, deadline.Token());
				if(!run) { if(!deadline.Token().stop_requested()) result.Error = run.error(); return result; }
				if(deadline.Token().stop_requested()) return result;
				auto fitness = EvaluateFitness(*run, screeningTargets);
				if(!fitness) { result.Error = fitness.error(); return result; }
				result.Score = fitness->Score;
				result.Run = std::move(*run);
			} catch(const std::logic_error& error) { result.Error = error.what(); }
			return result;
		};
		auto record = [&](const Screening& screened) {
			if(screened.Evaluated) ++output.Evaluated;
			if(!screened.Error.empty()) reject(screened.Error);
		};
		std::vector<double> original(dimensions, 1);
		std::vector<std::vector<double>> parents(static_cast<size_t>(settings.Starts), original);
		std::vector<double> scores(static_cast<size_t>(settings.Starts), -1);
		auto baseline = screen(original);
		record(baseline);
		if(baseline.Run) {
			auto finalized = Finalize(std::move(*baseline.Run), original, targets, settings, output.Workers, deadline.Token());
			if(finalized) { output.BaselineScore = finalized->Fitness.Score; recordOptimization(*finalized); }
			else if(!deadline.Token().stop_requested()) reject(finalized.error());
		}
		std::mt19937_64 random(settings.Seed);
		auto step = std::log1p(settings.MutationPercent / 100);
		std::uniform_real_distribution<double> change(-step, step);
		std::uniform_int_distribution<size_t> dimension(0, dimensions - 1);
		struct Proposal { size_t Start; std::vector<double> Magnitudes; Screening Screened; };
		size_t stalled = 0;
		for(int pass = 0; pass < settings.MaxPasses && !deadline.Token().stop_requested(); ++pass) {
			std::vector<Proposal> finalists, batch;
			auto evaluate = [&] {
				RunBatch(batch.size(), output.Workers, [&](size_t i) { batch[i].Screened = screen(batch[i].Magnitudes); });
				for(auto& proposal : batch) {
					record(proposal.Screened);
					if(proposal.Screened.Run) {
						finalists.push_back(std::move(proposal));
						std::stable_sort(finalists.begin(), finalists.end(), [](auto& left, auto& right) { return left.Screened.Score > right.Screened.Score; });
						if(finalists.size() > static_cast<size_t>(settings.Finalists)) finalists.pop_back();
					}
					report();
				}
				batch.clear();
			};
			for(size_t start = 0; start < parents.size() && !deadline.Token().stop_requested(); ++start) {
				for(int variant = 0; variant < settings.Variations && !deadline.Token().stop_requested(); ++variant) {
					auto magnitudes = parents[start];
					if(pass == 0) for(auto& magnitude : magnitudes) magnitude *= std::exp(change(random) * 3);
					else magnitudes[dimension(random)] *= std::exp(change(random));
					if(std::any_of(magnitudes.begin(), magnitudes.end(), [](double value) { return !std::isfinite(value) || value <= 0; })) {
						reject("Curve magnitude overflow or underflow."); continue;
					}
					batch.push_back({start, std::move(magnitudes), {}});
					if(batch.size() == output.Workers) evaluate();
				}
			}
			evaluate();
			auto concurrent = std::min(output.Workers, finalists.size());
			auto optimizerWorkers = output.Workers / std::max(size_t{1}, concurrent);
			std::vector<std::optional<std::expected<GenerationCandidate, std::string>>> results(finalists.size());
			RunBatch(finalists.size(), output.Workers, [&](size_t i) {
				if(deadline.Token().stop_requested()) return;
				auto& proposal = finalists[i];
				results[i] = Finalize(std::move(*proposal.Screened.Run), std::move(proposal.Magnitudes), targets, settings, optimizerWorkers, deadline.Token());
			});
			bool improved = false;
			for(size_t i = 0; i < finalists.size(); ++i) {
				if(!results[i]) continue;
				auto& proposal = finalists[i];
				auto& candidate = *results[i];
				if(!candidate) { if(!deadline.Token().stop_requested()) reject(candidate.error()); continue; }
				recordOptimization(*candidate);
				if(candidate->Fitness.Score > scores[proposal.Start]) {
					scores[proposal.Start] = candidate->Fitness.Score;
					parents[proposal.Start] = candidate->Magnitudes;
					improved = true;
				}
				auto& kept = output.Candidates;
				auto duplicate = std::find_if(kept.begin(), kept.end(), [&](auto& existing) { return Similar(existing, *candidate, settings.Distinct); });
				if(duplicate != kept.end() && duplicate->Fitness.Score >= candidate->Fitness.Score) continue;
				std::erase_if(kept, [&](auto& existing) { return Similar(existing, *candidate, settings.Distinct); });
				kept.push_back(std::move(*candidate));
				std::stable_sort(kept.begin(), kept.end(), [](auto& left, auto& right) { return left.Fitness.Score > right.Fitness.Score; });
				if(kept.size() > static_cast<size_t>(settings.Keep)) kept.pop_back();
			}
			++output.Passes;
			stalled = improved ? 0 : stalled + 1;
			report();
			if(stalled >= static_cast<size_t>(settings.StalledPasses)) { output.Stop = "No improvement"; break; }
		}
		if(token.stop_requested()) output.Stop = "Cancelled";
		else if(deadline.Token().stop_requested()) output.Stop = "Time budget";
		else if(output.Stop.empty()) output.Stop = "Pass limit";
		if(output.Candidates.empty() && output.Stop != "Cancelled" && output.Stop != "Time budget")
			return std::unexpected("No valid candidates. " + output.LastRejection);
		return output;
	}

	void SaveGenerationCandidate(const std::filesystem::path& root, size_t economyId, const std::string& scenarioName,
		const GenerationCandidate& candidate, SavedGenerationCandidate& saved) {
		Ui::EconomyFiles economies(root);
		auto parent = economies.Load(economyId);
		if(saved.EconomyId && *saved.EconomyId != economyId) throw std::invalid_argument("Candidate belongs to another economy.");
		if(!saved.VariationId) {
			auto entries = economies.ListVariations(economyId);
			size_t id = entries.empty() ? 1 : entries.rbegin()->first;
			if(!entries.empty()) {
				if(id == std::numeric_limits<size_t>::max()) throw std::overflow_error("No variation IDs remain.");
				++id;
			}
			while(std::filesystem::exists(economies.Directory(economyId, id))) {
				if(id == std::numeric_limits<size_t>::max()) throw std::overflow_error("No variation IDs remain.");
				++id;
			}
			auto economy = candidate.Source.Economy;
			economy.Name = parent.Name + " - variation " + std::to_string(id);
			auto outcome = economies.Save(economyId, economy, false, id);
			if(!outcome.Committed) throw std::runtime_error("Candidate variation was not saved.");
			saved.EconomyId = economyId;
			saved.VariationId = id;
			if(!outcome.Warning.empty()) throw std::runtime_error(outcome.Warning);
		}
		Ui::ScenarioFiles scenarios(root, saved.VariationId);
		auto source = candidate.Source;
		source.Economy = economies.Load(economyId, saved.VariationId);
		if(!saved.ScenarioId) saved.ScenarioId = scenarios.CreateScenario(*saved.EconomyId, {scenarioName, source.Economy, source.Inputs});
		if(!saved.SourceRunId) saved.SourceRunId = scenarios.SaveRun(*saved.EconomyId, *saved.ScenarioId, source);
		if(candidate.Optimized && !saved.OptimizedRunId) {
			auto optimized = *candidate.Optimized;
			optimized.Economy = source.Economy;
			saved.OptimizedRunId = scenarios.SaveRun(*saved.EconomyId, *saved.ScenarioId, optimized);
		}
	}

	void BackgroundGeneration::Start(Ui::Scenario scenario, FitnessTargets targets, GenerationSettings settings) {
		if(Running()) throw std::logic_error("Generation is already running.");
		std::packaged_task<std::expected<GenerationResult, std::string>(std::stop_token)> task(
			[this, scenario = std::move(scenario), targets, settings](std::stop_token token) {
				return GenerateEconomies(scenario, targets, settings, token, [this](const GenerationProgress& progress) {
					std::lock_guard lock(m_Mutex);
					m_Progress = progress;
				});
			});
		{ std::lock_guard lock(m_Mutex); m_Progress.reset(); }
		auto result = task.get_future();
		std::jthread thread(std::move(task));
		m_Result = std::move(result);
		m_Thread = std::move(thread);
	}

	bool BackgroundGeneration::Running() const { return m_Result.valid(); }
	void BackgroundGeneration::Cancel() { m_Thread.request_stop(); }
	std::optional<GenerationProgress> BackgroundGeneration::Progress() const { std::lock_guard lock(m_Mutex); return m_Progress; }
	std::optional<std::expected<GenerationResult, std::string>> BackgroundGeneration::Poll() {
		if(!Running() || m_Result.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return std::nullopt;
		if(m_Thread.joinable()) m_Thread.join();
		try { return m_Result.get(); }
		catch(const std::exception& error) { return std::unexpected(std::string("Generation failed: ") + error.what()); }
	}
	std::optional<std::expected<GenerationResult, std::string>> BackgroundGeneration::ShutDown() {
		Cancel();
		if(m_Thread.joinable()) m_Thread.join();
		return Poll();
	}
}
