#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Fitness.h>
#include <GE/Simulation/ExperimentalStrategies.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <cstdlib>

using namespace EconomyTool;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
int main(int argc, char** argv) {
	if(argc != 4) return 1;
	int mask = std::stoi(argv[3]);
	Ui::EconomyFiles files(argv[1]);
	auto features = files.Load(9);
	Json rows = Json::array();
	FitnessTargets targets;
	targets.ForcedWait.Weight = targets.StrategicWait.Weight = 1;
	Ui::SimulationInputs inputs;
	inputs.Goal = GE::SimulationGoal::ResourceBalance;
	inputs.TimeLimitSeconds = 100000;
	inputs.MaxActions = 10000; inputs.MaxEvents = 1000000;
	inputs.Balances = {{"clicks", 0}}; inputs.Targets = {{"clicks", 1e9}};
	inputs.Generators.resize(5); inputs.Generators[0].Count = 1;
	auto allStarted = Clock::now();
	auto save = [&] {
		std::ofstream(argv[2]) << Json{{"feature_mask", mask}, {"rows", rows},
			{"wall_seconds", std::chrono::duration<double>(Clock::now() - allStarted).count()}}.dump(2);
	};
	for(int id = 0; id <= 12; ++id) {
		if(auto picked = std::getenv("PICK_ID"); picked && id != std::stoi(picked)) continue;
		auto economy = files.Load(8, id ? std::optional<size_t>(id) : std::nullopt);
		if(economy.Prestige || economy.Click) return 2;
		for(auto& g : economy.Generators)
			if(!g.Thresholds.empty() || !g.Income.Thresholds.empty() || !g.PayoutIntervalMultiplier.Thresholds.empty()) return 3;
		if(mask & 1) for(size_t i = 0; i < economy.Generators.size(); ++i)
			economy.Generators[i].Thresholds = features.Generators[i].Thresholds;
		if(mask & 2) economy.Prestige = features.Prestige;
		if(mask & 4) {
			economy.Click = features.Click;
			if(!(mask & 1)) {
				economy.Click->IncomeThresholds.clear();
				economy.Click->CostThresholds.clear();
			}
		}
		std::vector<std::pair<GE::StrategyKind, const char*>> strategies{{GE::StrategyKind::Greedy, "greedy"}, {GE::StrategyKind::Lookahead, "lookahead"},
			{GE::StrategyKind::Opportunist, "opportunist"}, {GE::StrategyKind::Hybrid, "hybrid"},
			{GE::StrategyKind::MilestoneHybrid, "milestone_hybrid"}};
		if(mask & 2) strategies.emplace_back(GE::StrategyKind::PrestigeCycles, "prestige_cycles");
		auto referenceKind = mask & 2 ? GE::StrategyKind::PrestigeCycles : GE::StrategyKind::MilestoneHybrid;
		for(auto [kind, name] : strategies) {
			if(auto picked = std::getenv("PICK_STRATEGY"); picked && std::string(picked) != name) continue;
			inputs.Strategy = kind;
			auto started = Clock::now();
			auto run = [&]() -> std::expected<Ui::SimulationRun, std::string> {
				auto policy = std::getenv("EXPERIMENT_POLICY");
				auto selected = policy ? std::string_view(policy) : "baseline";
				if(selected != "baseline" && selected != "prestige-threshold" && selected != "milestone" && selected != "milestone-prestige"
					&& selected != "bundle" && selected != "bundle-prestige" && selected != "extended-bundle" && selected != "extended-bundle-prestige")
					return std::unexpected("Unknown experimental policy.");
				if(selected == "baseline" || kind != GE::StrategyKind::Opportunist)
					return Ui::RunSimulation(economy, inputs);
				auto prepared = Ui::PrepareSimulation(economy, inputs);
				if(!prepared) return std::unexpected(prepared.error());
				auto result = [&] {
					if(selected == "prestige-threshold")
						return GE::Experimental::RunPrestigeThresholdOpportunist(economy, prepared->first, prepared->second);
					if(selected == "bundle" || selected == "bundle-prestige")
						return GE::Experimental::RunMilestoneBundleOpportunist(economy, prepared->first, prepared->second, selected == "bundle-prestige");
					if(selected == "extended-bundle" || selected == "extended-bundle-prestige")
						return GE::Experimental::RunExtendedBundleOpportunist(economy, prepared->first, prepared->second, selected == "extended-bundle-prestige");
					return GE::Experimental::RunMilestoneOpportunist(economy, prepared->first, prepared->second, selected == "milestone-prestige");
				}();
				if(!result) return std::unexpected(result.error());
				return Ui::SimulationRun{.Economy = economy, .Inputs = inputs, .Options = std::move(prepared->second), .Result = std::move(*result)};
			}();
			auto record = [&](const Ui::SimulationRun& value, const char* strategy, double elapsed) {
				Json row{{"variation", id}, {"strategy", strategy}, {"seconds", elapsed},
					{"elapsed_seconds", std::chrono::duration<double>(value.Result.Elapsed).count()},
					{"actions", value.Result.Actions.size()}, {"prestige_level", value.Result.FinalState.PrestigeLevel}};
				if(std::getenv("EXPERIMENT_TRACE")) {
					row["trace"] = Json::array();
					for(const auto& action : value.Result.Actions)
						row["trace"].push_back({{"index", action.GeneratorIndex},
							{"seconds", std::chrono::duration<double>(action.Elapsed).count()}});
				}
				auto score = EvaluateFitness(value, targets);
				if(!score) row["error"] = score.error();
				else {
					row["score"] = score->Score;
					row["measurements"] = Json::array();
					for(auto& m : score->Measurements) row["measurements"].push_back({
						{"value", m.Value ? Json(*m.Value) : Json(nullptr)},
						{"penalty", m.Penalty ? Json(*m.Penalty) : Json(nullptr)}});
					if(std::getenv("EXPERIMENT_TRACE")) {
						row["contributions"] = Json::array();
						for(auto& m : score->Measurements) row["contributions"].push_back(m.Contribution);
					}
					row["forced_seconds"] = score->ForcedSeconds ? Json(*score->ForcedSeconds) : Json(nullptr);
				}
				rows.push_back(row);
				save();
			};
			if(!run) {
				rows.push_back({{"variation", id}, {"strategy", name}, {"error", run.error()},
					{"seconds", std::chrono::duration<double>(Clock::now() - started).count()}});
				if(kind == referenceKind) rows.push_back({{"variation", id}, {"strategy", "reference"}, {"error", run.error()}});
				save(); continue;
			}
			record(*run, name, std::chrono::duration<double>(Clock::now() - started).count());
			auto optimizePolicy = kind == GE::StrategyKind::Opportunist && std::getenv("EXPERIMENT_OPTIMIZE");
			if(kind == referenceKind || optimizePolicy) {
				auto optimizedName = optimizePolicy ? "optimized" : "reference";
				if(!rows.back().contains("score")) {
					rows.push_back({{"variation", id}, {"strategy", optimizedName}, {"error", "Initial strategy did not produce a fitness score"}});
					save(); continue;
				}
				auto prepared = Ui::PrepareSimulation(economy, inputs);
				if(!prepared) {
					rows.push_back({{"variation", id}, {"strategy", optimizedName}, {"error", prepared.error()}});
					save(); continue;
				}
				std::vector<size_t> sequence;
				for(auto& a : run->Result.Actions) sequence.push_back(a.GeneratorIndex);
				GE::HillClimbExecution execution;
				execution.Workers = 31; execution.Mode = GE::HillClimbMode::ForwardPass; execution.MaxPasses = 1;
				if(optimizePolicy) {
					auto mode = std::getenv("EXPERIMENT_OPTIMIZER_MODE");
					auto selected = mode ? std::string_view(mode) : "forward-pass";
					if(selected == "hill-climb") execution.Mode = GE::HillClimbMode::BestNeighbor;
					else if(selected != "forward-pass") {
						rows.push_back({{"variation", id}, {"strategy", optimizedName}, {"error", "Unknown optimizer mode."}});
						save(); continue;
					}
					if(auto passes = std::getenv("EXPERIMENT_OPTIMIZER_PASSES"))
						execution.MaxPasses = std::stoull(passes);
				}
				auto optimizerStarted = Clock::now();
				auto optimized = GE::RunHillClimb(economy, prepared->first, prepared->second, sequence, {}, {}, execution);
				auto optimizerSeconds = std::chrono::duration<double>(Clock::now() - optimizerStarted).count();
				if(!optimized || !*optimized) {
					rows.push_back({{"variation", id}, {"strategy", optimizedName}, {"error", optimized ? "No optimized result" : optimized.error()},
						{"optimizer_seconds", optimizerSeconds}});
					save(); continue;
				}
				run->Result = std::move((**optimized).Best);
				if(optimizePolicy) {
					struct Replay : GE::SimulationStrategy {
						explicit Replay(const std::vector<GE::SimulationAction>& actions) : Actions(actions) {}
						std::expected<std::optional<size_t>, std::string> Choose(const GE::EventStrategyContext&, std::span<const GE::PurchaseCandidate>) override {
							if(Position == Actions.size()) return std::optional<size_t>{};
							return std::optional{Actions[Position++].GeneratorIndex};
						}
						const std::vector<GE::SimulationAction>& Actions;
						size_t Position{};
					} replay(run->Result.Actions);
					auto check = GE::RunEventSimulation(economy, prepared->first, prepared->second, replay);
					auto& expected = run->Result;
					bool matches = check && check->Stop == expected.Stop && check->Elapsed == expected.Elapsed
						&& check->FinalState.PrestigeLevel == expected.FinalState.PrestigeLevel
						&& check->FinalState.ClickUpgrades == expected.FinalState.ClickUpgrades
						&& check->FinalState.Resources.GetBalance("clicks") == expected.FinalState.Resources.GetBalance("clicks")
						&& check->Actions.size() == expected.Actions.size();
					if(matches) for(size_t i = 0; i < expected.Actions.size(); ++i)
						if(check->Actions[i].GeneratorIndex != expected.Actions[i].GeneratorIndex || check->Actions[i].Elapsed != expected.Actions[i].Elapsed) matches = false;
					if(!matches) {
						rows.push_back({{"variation", id}, {"strategy", optimizedName},
							{"error", check ? "Optimized action replay mismatch" : check.error()}, {"optimizer_seconds", optimizerSeconds}});
						save(); continue;
					}
				}
				record(*run, optimizedName, std::chrono::duration<double>(Clock::now() - started).count());
				rows.back()["optimizer_evaluations"] = (**optimized).Evaluations;
				rows.back()["optimizer_passes"] = (**optimized).CompletedPasses;
				rows.back()["optimizer_seconds"] = optimizerSeconds;
				if(optimizePolicy) rows.back()["optimizer_converged"] = (**optimized).Converged;
				if(optimizePolicy) rows.back()["replay_verified"] = true;
				save();
			}
		}
		save();
		std::cout << "Completed candidate " << id << std::endl;
	}
}
