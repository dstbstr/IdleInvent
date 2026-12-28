#include <EconomyTool/EconomyDesign.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

using namespace EconomyTool;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
bool g_ExperimentalPipeline = false;

struct Budget {
	std::stop_source Source;
	std::jthread Timer;
	explicit Budget(double seconds) : Timer([this, seconds](std::stop_token token) {
		auto until = Clock::now() + std::chrono::duration<double>(seconds);
		while(!token.stop_requested() && Clock::now() < until)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		if(!token.stop_requested()) Source.request_stop();
	}) {}
};

Json RunSummary(const Ui::SimulationRun& run, const FitnessTargets& targets) {
	Json out{{"elapsed", std::chrono::duration<double>(run.Result.Elapsed).count()},
		{"actions", run.Result.Actions.size()}, {"prestige", run.Result.FinalState.PrestigeLevel},
		{"objective_reached", run.Result.Stop == GE::SimulationStop::ObjectiveReached}};
	out["trace"] = Json::array();
	for(auto& action : run.Result.Actions)
		out["trace"].push_back({{"index", action.GeneratorIndex},
			{"seconds", std::chrono::duration<double>(action.Elapsed).count()}});
	auto fitness = EvaluateFitness(run, targets);
	if(fitness) out["fitness"] = fitness->Score;
	else out["fitness_error"] = fitness.error();
	if(run.HillClimb) out["optimizer"] = {{"evaluations", run.HillClimb->Evaluations},
		{"passes", run.HillClimb->CompletedPasses}, {"converged", run.HillClimb->Converged}};
	return out;
}

int main(int argc, char** argv) {
	if(argc != 5) { std::cerr << "usage: runner output-folder seed-or-candidate seconds current|extended|reference\n"; return 1; }
	std::filesystem::path folder(argv[1]);
	auto seed = std::stoull(argv[2]);
	double seconds = std::stod(argv[3]);
	bool extended = std::string(argv[4]) == "extended";
	bool reference = std::string(argv[4]) == "reference";
	if(!extended && !reference && std::string(argv[4]) != "current") return 2;
	g_ExperimentalPipeline = extended;
	std::filesystem::create_directories(folder);
	EconomyDesign design;
	design.SearchTimeSeconds = static_cast<int>(seconds);
	design.TargetMatch.reset();
	design.Prestige = design.Milestones = design.Clicking = design.Waiting = 50;
	auto setup = PrepareEconomyDesign(design);
	if(!setup) { std::cerr << setup.error(); return 3; }
	if(reference) {
		Ui::EconomyFiles files(folder / "economies");
		auto economy = files.Load(seed);
		auto inputs = setup->Scenario.Inputs;
		inputs.Strategy = economy.Prestige ? GE::StrategyKind::PrestigeCycles : GE::StrategyKind::MilestoneHybrid;
		Json referenceResult{{"candidate", seed}, {"benchmark_limit_seconds", seconds}, {"optimizer_limit_seconds", 15}};
		auto store = [&] { std::ofstream(folder / ("reference-" + std::to_string(seed) + ".json")) << referenceResult.dump(2); };
		auto t = Clock::now();
		Budget benchmarkBudget(seconds);
		auto benchmark = Ui::RunSimulation(economy, inputs, benchmarkBudget.Source.get_token());
		referenceResult["benchmark_seconds"] = std::chrono::duration<double>(Clock::now() - t).count();
		referenceResult["benchmark_interrupted"] = benchmarkBudget.Source.stop_requested();
		if(!benchmark) { referenceResult["error"] = benchmark.error(); store(); return 0; }
		referenceResult["benchmark"] = RunSummary(*benchmark, setup->Targets);
		if(benchmarkBudget.Source.stop_requested() || benchmark->Result.Stop != GE::SimulationStop::ObjectiveReached) {
			referenceResult["error"] = "Benchmark did not complete within the limit"; store(); return 0;
		}
		auto prepared = Ui::PrepareSimulation(economy, inputs);
		if(!prepared) { referenceResult["error"] = prepared.error(); store(); return 0; }
		std::vector<size_t> sequence;
		for(auto& action : benchmark->Result.Actions) sequence.push_back(action.GeneratorIndex);
		GE::HillClimbExecution execution{.Workers = 31, .Mode = setup->Search.OptimizerMode, .MaxPasses = 1, .MaxRestarts = 0, .Seed = 0};
		t = Clock::now();
		Budget optimizerBudget(15);
		auto optimized = GE::RunHillClimb(economy, prepared->first, prepared->second, sequence, optimizerBudget.Source.get_token(), {}, execution);
		referenceResult["optimizer_seconds"] = std::chrono::duration<double>(Clock::now() - t).count();
		referenceResult["optimizer_interrupted"] = optimizerBudget.Source.stop_requested();
		if(!optimized || !*optimized) { referenceResult["error"] = optimized ? "No optimized result" : optimized.error(); store(); return 0; }
		auto run = *benchmark;
		run.Result = std::move((**optimized).Best);
		struct Replay : GE::SimulationStrategy {
			explicit Replay(const std::vector<GE::SimulationAction>& actions) : Actions(actions) {}
			std::expected<std::optional<size_t>, std::string> Choose(const GE::EventStrategyContext&, std::span<const GE::PurchaseCandidate>) override {
				if(Position == Actions.size()) return std::optional<size_t>{};
				return std::optional{Actions[Position++].GeneratorIndex};
			}
			const std::vector<GE::SimulationAction>& Actions;
			size_t Position{};
		} replay(run.Result.Actions);
		auto replayed = GE::RunEventSimulation(economy, prepared->first, prepared->second, replay);
		bool matches = replayed && replayed->Stop == run.Result.Stop && replayed->Elapsed == run.Result.Elapsed
			&& replayed->FinalState.PrestigeLevel == run.Result.FinalState.PrestigeLevel
			&& replayed->FinalState.ClickUpgrades == run.Result.FinalState.ClickUpgrades
			&& replayed->FinalState.Resources.GetBalance("clicks") == run.Result.FinalState.Resources.GetBalance("clicks")
			&& replayed->Actions.size() == run.Result.Actions.size();
		if(matches) for(size_t i = 0; i < run.Result.Actions.size(); ++i)
			if(replayed->Actions[i].GeneratorIndex != run.Result.Actions[i].GeneratorIndex
				|| replayed->Actions[i].Elapsed != run.Result.Actions[i].Elapsed) matches = false;
		referenceResult["replay_verified"] = matches;
		if(!matches) { referenceResult["error"] = replayed ? "Replay mismatch" : replayed.error(); store(); return 0; }
		run.HillClimb = Ui::HillClimbStats{.Evaluations = (**optimized).Evaluations,
			.CompletedPasses = (**optimized).CompletedPasses, .Converged = (**optimized).Converged,
			.Execution = execution, .SourceActions = benchmark->Result.Actions, .SourceElapsed = benchmark->Result.Elapsed,
			.Restarts = (**optimized).Restarts};
		referenceResult["optimized"] = RunSummary(run, setup->Targets);
		store();
		return 0;
	}
	setup->Search.Seed = seed;
	setup->Search.SearchSeconds = extended ? seconds * 2 / 3 : seconds;
	Json output{{"pipeline", argv[4]}, {"seed", seed}, {"budget_seconds", seconds},
		{"search_budget_seconds", setup->Search.SearchSeconds}, {"cases", Json::array()}};
	auto save = [&] { std::ofstream(folder / "result.json") << output.dump(2); };
	auto started = Clock::now();
	auto generated = GenerateEconomies(setup->Scenario, setup->Targets, setup->Search);
	if(!generated) { output["error"] = generated.error(); save(); return 4; }
	auto& result = *generated;
	output["search_wall"] = std::chrono::duration<double>(Clock::now() - started).count();
	output["passes"] = result.Passes;
	output["evaluated"] = result.Evaluated;
	output["rejected"] = result.Rejected;
	output["stop"] = result.Stop;
	output["workers"] = result.Workers;
	output["search_benchmark_task_seconds"] = result.Diagnostics.Benchmark.WorkerSeconds;
	output["search_optimization_task_seconds"] = result.Diagnostics.Optimization.WorkerSeconds;
	output["search_finalists"] = result.Diagnostics.Forwarded;
	output["last_rejection"] = result.LastRejection;
	save();
	Ui::EconomyFiles files(folder / "economies");
	for(size_t i = 0; i < result.Candidates.size(); ++i) {
		auto& c = result.Candidates[i];
		auto outcome = files.Save(i, c.Source.Economy, false);
		if(!outcome.Committed) { output["error"] = "Could not save candidate"; save(); return 5; }
		Json record{{"id", i}, {"search_fitness", c.Fitness.Score}, {"source", RunSummary(c.Source, setup->Targets)}};
		if(c.Optimized) record["optimized"] = RunSummary(*c.Optimized, setup->Targets);
		if(extended) {
			auto remaining = seconds - std::chrono::duration<double>(Clock::now() - started).count();
			auto allocation = std::max(0.0, remaining / (result.Candidates.size() - i));
			record["final_budget"] = allocation;
			if(allocation > 0) {
				auto prepared = Ui::PrepareSimulation(c.Source.Economy, c.Source.Inputs);
				if(!prepared) { record["final_error"] = prepared.error(); }
				else {
					std::vector<size_t> sequence;
					for(auto& a : c.Source.Result.Actions) sequence.push_back(a.GeneratorIndex);
					GE::HillClimbExecution execution{.Workers = result.Workers, .Mode = setup->Search.OptimizerMode,
						.MaxPasses = 1, .MaxRestarts = 0, .Seed = seed};
					auto t = Clock::now();
					Budget budget(allocation);
					auto optimized = GE::RunHillClimb(c.Source.Economy, prepared->first, prepared->second, sequence, budget.Source.get_token(), {}, execution);
					record["final_seconds"] = std::chrono::duration<double>(Clock::now() - t).count();
					record["final_interrupted"] = budget.Source.stop_requested();
					if(!optimized) record["final_error"] = optimized.error();
					else if(!*optimized) record["final_error"] = "No optimized result";
					else {
						auto run = c.Source;
						run.Result = std::move((**optimized).Best);
						run.HillClimb = Ui::HillClimbStats{.Evaluations = (**optimized).Evaluations,
							.CompletedPasses = (**optimized).CompletedPasses, .Converged = (**optimized).Converged,
							.Execution = execution, .SourceActions = c.Source.Result.Actions, .SourceElapsed = c.Source.Result.Elapsed,
							.Restarts = (**optimized).Restarts};
						record["optimized"] = RunSummary(run, setup->Targets);
					}
				}
			}
		}
		output["cases"].push_back(record);
		save();
	}
	output["total_wall"] = std::chrono::duration<double>(Clock::now() - started).count();
	save();
	std::cout << output.dump(2) << '\n';
}
