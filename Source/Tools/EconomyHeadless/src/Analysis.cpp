#include <EconomyHeadless/Analysis.h>
#include <EconomyHeadless/FileStore.h>
#include <EconomyTool/EconomyDesign.h>
#include <EconomyTool/FitnessFiles.h>
#include <EconomyTool/EconomyTemplates.h>
#include <EconomyTool/GrowthCurve.h>
#include <EconomyTool/Generation.h>
#include <EconomyTool/GenerationPresets.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <EconomyTool/Ui/PlaylistFiles.h>

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
	using Rpc::Json;
	using namespace EconomyTool;

	constexpr std::array Families{"constant", "logarithmic", "fractional_power", "linear", "polynomial", "exponential"};
	constexpr std::array Metrics{"purchase_wait", "streak_length", "completion_time", "optimization_gain", "final_wait",
		"accelerating_stretches", "maximum_wait", "progression_phase", "prestige_count", "prestige_cycle", "purchase_rate", "forced_wait", "strategic_wait",
		"opening_click_share", "later_click_share", "late_click_share", "opening_cost", "final_tier_unlock"};

	const Json& Object(const Json& params, const char* key) {
		auto& value = params.at(key);
		if(!value.is_object()) throw std::invalid_argument(std::string("Expected object parameter: ") + key);
		return value;
	}

	std::string Text(const Json& params, const char* key) {
		auto& value = params.at(key);
		if(!value.is_string()) throw std::invalid_argument(std::string("Expected string parameter: ") + key);
		return value.get<std::string>();
	}

	double Number(const Json& params, const char* key, double fallback) {
		if(!params.contains(key)) return fallback;
		auto& value = params.at(key);
		if(!value.is_number() || !std::isfinite(value.get<double>()))
			throw std::invalid_argument(std::string("Expected finite numeric parameter: ") + key);
		return value.get<double>();
	}

	int Integer(const Json& params, const char* key, int fallback) {
		if(!params.contains(key)) return fallback;
		auto& value = params.at(key);
		if(!value.is_number_integer() || value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
			throw std::invalid_argument(std::string("Expected integer parameter within range: ") + key);
		return value.get<int>();
	}

	std::uint64_t Unsigned(const Json& params, const char* key) {
		auto& value = params.at(key);
		if(!value.is_number_integer() || (!value.is_number_unsigned() && value.get<std::int64_t>() < 0))
			throw std::invalid_argument(std::string("Expected nonnegative integer parameter: ") + key);
		return value.get<std::uint64_t>();
	}

	std::optional<size_t> Variation(const Json& params) {
		if(!params.contains("variation_id")) return std::nullopt;
		return Unsigned(params, "variation_id");
	}

	std::filesystem::path Path(const Json& params, const char* key) {
		auto value = Text(params, key);
		if(value.empty() || value.find('\0') != std::string::npos) throw std::invalid_argument(std::string("Invalid path: ") + key);
		auto path = EconomyHeadless::ResolvePath(std::filesystem::path(std::u8string(value.begin(), value.end())));
		if(!path) throw std::invalid_argument(path.error());
		return *path;
	}

	GrowthFamily Family(const Json& params, const char* key, GrowthFamily fallback) {
		if(!params.contains(key)) return fallback;
		auto name = Text(params, key);
		for(size_t i = 0; i < Families.size(); ++i)
			if(name == Families[i]) return static_cast<GrowthFamily>(i);
		throw std::invalid_argument("Unknown growth family: " + name);
	}

	GrowthCurve Curve(const Json& value) {
		GrowthCurve result;
		result.Family = Family(value, "family", result.Family);
		result.Scale = Number(value, "scale", result.Scale);
		result.Offset = Number(value, "offset", result.Offset);
		result.Degree = Integer(value, "degree", result.Degree);
		result.Base = Number(value, "base", result.Base);
		result.Power = Number(value, "power", result.Power);
		result.Shift = Number(value, "shift", result.Shift);
		if(value.contains("expression")) result.Expression = Text(value, "expression");
		return result;
	}

	Json Describe(const GrowthCurve& curve) {
		auto generated = curve.Generate();
		if(!generated) throw std::invalid_argument(generated.error());
		return {{"family", Families.at(static_cast<size_t>(curve.Family))}, {"scale", curve.Scale}, {"offset", curve.Offset},
			{"degree", curve.Degree}, {"base", curve.Base}, {"power", curve.Power}, {"shift", curve.Shift}, {"expression", generated->GetExpression()}};
	}

	Json Describe(const FitnessTargets& targets) {
		Json result = Json::object();
		std::array settings{targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain, targets.FinalWait,
			targets.AcceleratingStretches, targets.MaximumWait, targets.ProgressionPhase, targets.PrestigeCount, targets.PrestigeCycle,
			targets.PurchaseRate, targets.ForcedWait, targets.StrategicWait, targets.OpeningClickShare, targets.LaterClickShare,
			targets.LateClickShare, targets.OpeningCost, targets.FinalTierUnlock};
		for(size_t i = 0; i < settings.size(); ++i) {
			auto& target = settings[i];
			result[Metrics[i]] = {{"minimum", target.Minimum}, {"maximum", target.Maximum}, {"weight", target.Weight}, {"penalty_distance", target.PenaltyDistance}};
			if(target.Curve) result[Metrics[i]]["curve"] = *target.Curve;
		}
		result["final_wait"]["unit"] = targets.FinalWaitUnits == FinalWaitUnit::Seconds ? "seconds" : "completion_percent";
		result["prestige_cycle"]["growth"] = targets.PrestigeCycleGrowth;
		result["progression_phase"]["first_tier"] = targets.EraFirstTier;
		result["progression_phase"]["era_count"] = targets.EraCount;
		result["progression_phase"]["growth"] = targets.EraGrowth;
		result["maximum_wait"]["unit"] = targets.MaximumWaitEraPercent ? "expected_era_percent" : "seconds";
		result["purchase_rate"]["unit_seconds"] = targets.PurchaseRateSeconds;
		return result;
	}

	FitnessTargets Targets(const Json& value) {
		FitnessTargets result;
		if(value.contains("progression_phase")) {
			auto& phase = Object(value, "progression_phase");
			if(phase.contains("first_tier")) result.EraFirstTier = Unsigned(phase, "first_tier");
			if(phase.contains("era_count")) result.EraCount = Unsigned(phase, "era_count");
			result.EraGrowth = Number(phase, "growth", 1);
		}
		if(value.contains("maximum_wait")) {
			auto unit = Object(value, "maximum_wait").value("unit", std::string{"seconds"});
			if(unit == "expected_era_percent") result.MaximumWaitEraPercent = true;
			else if(unit != "seconds") throw std::invalid_argument("Unknown maximum wait unit: " + unit);
		}
		std::array settings{&result.PurchaseWait, &result.StreakLength, &result.CompletionTime, &result.OptimizationGain, &result.FinalWait,
			&result.AcceleratingStretches, &result.MaximumWait, &result.ProgressionPhase, &result.PrestigeCount, &result.PrestigeCycle,
			&result.PurchaseRate, &result.ForcedWait, &result.StrategicWait, &result.OpeningClickShare, &result.LaterClickShare,
			&result.LateClickShare, &result.OpeningCost, &result.FinalTierUnlock};
		if(value.contains("prestige_cycle")) result.PrestigeCycleGrowth = Number(Object(value, "prestige_cycle"), "growth", 1);
		if(value.contains("purchase_rate")) result.PurchaseRateSeconds = Number(Object(value, "purchase_rate"), "unit_seconds", 60);
		for(size_t i = 0; i < settings.size(); ++i) {
			if(i >= 4 && !value.contains(Metrics[i])) continue;
			auto& target = Object(value, Metrics[i]);
			for(auto key : {"minimum", "maximum", "weight", "penalty_distance"})
				if(!target.contains(key)) throw std::invalid_argument(std::string("Missing metric field: ") + key);
			*settings[i] = {Number(target, "minimum", 0), Number(target, "maximum", 0), Number(target, "weight", 0), Number(target, "penalty_distance", 0)};
			if(target.contains("curve")) settings[i]->Curve = Text(target, "curve");
		}
		if(value.contains("final_wait") && Object(value, "final_wait").contains("unit")) {
			auto unit = Text(Object(value, "final_wait"), "unit");
			if(unit == "completion_percent") result.FinalWaitUnits = FinalWaitUnit::CompletionPercent;
			else if(unit != "seconds") throw std::invalid_argument("Unknown final wait unit: " + unit);
		}
		auto valid = ValidateFitnessTargets(result);
		if(!valid) throw std::invalid_argument(valid.error());
		return result;
	}

	Json Growth(std::string_view method, const Json& params) {
		if(method == "growth.generate") return Describe(Curve(Object(params, "curve")));
		if(method == "growth.shuffle") {
			PurchasePacing pacing;
			if(params.contains("pacing")) {
				auto& value = Object(params, "pacing");
				pacing.Horizon = Integer(value, "horizon", pacing.Horizon);
				pacing.TurnaroundPercent = Number(value, "turnaround_percent", pacing.TurnaroundPercent);
				pacing.InitialWait = Number(value, "initial_wait", pacing.InitialWait);
				pacing.MinimumWait = Number(value, "minimum_wait", pacing.MinimumWait);
				pacing.BaselineIncome = Number(value, "baseline_income", pacing.BaselineIncome);
			}
			auto seed = params.contains("seed") ? Unsigned(params, "seed") : std::uint64_t{0};
			std::mt19937_64 random(seed);
			auto pair = ShuffleGrowthCurves(pacing, random, Family(params, "left_family", GrowthFamily::Polynomial), Family(params, "right_family", GrowthFamily::Exponential));
			if(!pair) throw std::invalid_argument(pair.error());
			return {{"left", Describe(pair->Left)}, {"right", Describe(pair->Right)}, {"seed", seed}};
		}
		GrowthCurvePair pair{Curve(Object(params, "left")), Curve(Object(params, "right"))};
		auto samples = SamplePurchaseTimes(pair, Integer(params, "horizon", 100), Number(params, "baseline_income", 1));
		if(!samples) throw std::invalid_argument(samples.error());
		Json result = Json::array();
		for(auto& sample : *samples) result.push_back({{"purchase", sample.Purchase}, {"seconds", sample.Seconds}});
		return {{"samples", std::move(result)}};
	}

	FitnessTargets ResolveTargets(const Json& params) {
		FitnessTargets targets;
		if(params.contains("targets") && (params.contains("profiles_path") || params.contains("profile")))
			throw std::invalid_argument("Specify targets or a saved profile, not both.");
		if(params.contains("targets")) targets = Targets(Object(params, "targets"));
		else if(params.contains("profiles_path") || params.contains("profile")) {
			auto profiles = FitnessFiles(Path(params, "profiles_path")).Load();
			auto name = Text(params, "profile");
			auto found = profiles.find(name);
			if(found == profiles.end()) throw std::invalid_argument("Fitness profile not found: " + name);
			targets = found->second;
		}
		return targets;
	}

	Json Evaluate(const Json& params) {
		auto targets = ResolveTargets(params);
		Ui::ScenarioFiles store(Path(params, "root"), Variation(params));
		auto entries = store.ListRuns(Unsigned(params, "economy_id"), Unsigned(params, "scenario_id"));
		auto runId = Unsigned(params, "run_id");
		auto selected = entries.find(runId);
		if(selected == entries.end()) throw std::invalid_argument("Saved run not found.");
		if(!selected->second.Value) throw std::runtime_error("Cannot load saved run: " + selected->second.Error);
		std::vector<Ui::SimulationRun> runs;
		std::vector<size_t> ids;
		Json unreadable = Json::array();
		size_t index = 0;
		for(auto& [id, entry] : entries) {
			if(!entry.Value) { unreadable.push_back({{"run_id", id}, {"error", entry.Error}}); continue; }
			if(id == runId) index = runs.size();
			runs.push_back(std::move(*entry.Value));
			ids.push_back(id);
		}
		auto comparison = FindFitnessComparison(runs, index);
		if(!comparison) targets.OptimizationGain.Weight = 0;
		auto scored = EvaluateFitness(runs[index], targets, comparison ? &runs[*comparison] : nullptr);
		if(!scored) throw std::invalid_argument(scored.error());
		Json metrics = Json::object();
		auto optional = [](std::optional<double> value) { return value ? Json(*value) : Json(nullptr); };
		for(size_t i = 0; i < scored->Measurements.size(); ++i) {
			if(i == 3 && !comparison) continue;
			auto& metric = scored->Measurements[i];
			metrics[Metrics[i]] = {{"average", optional(metric.Value)}, {"minimum", i < 2 || i == 7 || i == 9 || i == 10 || i >= 13 ? optional(metric.Minimum) : Json(nullptr)},
				{"maximum", i < 2 || i == 7 || i == 9 || i == 10 || i >= 13 ? optional(metric.Maximum) : Json(nullptr)}, {"penalty", optional(metric.Penalty)},
				{"weight_fraction", metric.WeightFraction}, {"contribution", metric.Contribution}};
		}
		metrics["final_wait"]["unit"] = targets.FinalWaitUnits == FinalWaitUnit::Seconds ? "seconds" : "completion_percent";
		metrics["progression_phase"]["shares_percent"] = scored->ProgressionPhaseShares;
		metrics["progression_phase"]["unit"] = "percent_of_equal_share";
		if(targets.EraCount) {
			metrics["progression_phase"]["unit"] = "percent_of_expected_era";
			metrics["progression_phase"]["first_tier"] = targets.EraFirstTier;
			metrics["progression_phase"]["growth"] = targets.EraGrowth;
			metrics["progression_phase"]["expected_seconds"] = scored->EraExpectedSeconds;
			metrics["progression_phase"]["actual_seconds"] = scored->EraActualSeconds;
		}
		metrics["maximum_wait"]["unit"] = targets.MaximumWaitEraPercent ? "expected_era_percent" : "seconds";
		metrics["maximum_wait"]["era_percentages"] = scored->EraMaximumWaitPercent;
		metrics["prestige_cycle"]["shares_percent"] = scored->PrestigeCycleShares;
		metrics["prestige_cycle"]["unit"] = targets.PrestigeCycleGrowth == 1 ? "percent_of_equal_share" : "percent_of_target_share";
		metrics["prestige_cycle"]["growth"] = targets.PrestigeCycleGrowth;
		metrics["prestige_cycle"]["targets_percent"] = scored->PrestigeCycleTargets;
		metrics["purchase_rate"]["unit"] = targets.PurchaseRateSeconds == 60 ? "purchases_per_minute" : "purchases_per_unit";
		metrics["purchase_rate"]["unit_seconds"] = targets.PurchaseRateSeconds;
		metrics["forced_wait"]["total_seconds"] = optional(scored->ForcedSeconds);
		metrics["strategic_wait"]["total_seconds"] = optional(scored->StrategicSeconds);
		for(auto key : {"forced_wait", "strategic_wait"}) metrics[key]["unit"] = "longest_seconds";
		for(size_t phase = 0; phase < 2; ++phase) {
			metrics[Metrics[13 + phase]]["unit"] = "percent_of_resource_income";
			metrics[Metrics[13 + phase]]["phase_seconds"] = scored->ClickPhaseSeconds[phase];
		}
		metrics[Metrics[15]]["unit"] = "percent_of_resource_income";
		metrics[Metrics[16]]["unit"] = "power_of_ten";
		metrics[Metrics[17]]["unit"] = "completion_percent";
		auto goal = runs[index].Options.Goal;
		return {{"score", scored->Score}, {"metrics", std::move(metrics)}, {"purchase_count", scored->Purchases},
			{"objective_type", goal == GE::SimulationGoal::TimeLimit ? "time_limit" : goal == GE::SimulationGoal::ResourceBalance ? "resource_balance" : "resource_income"},
			{"maximize", runs[index].Options.Maximize == GE::TimeLimitMeasure::Balance ? "balance" : "income"},
			{"objective_reached", runs[index].Result.Stop == GE::SimulationStop::ObjectiveReached},
			{"comparison_run_id", comparison ? Json(ids[*comparison]) : Json(nullptr)}, {"unreadable_runs", std::move(unreadable)}};
	}

	Json Feedback(std::string_view method, const Json& params) {
		Ui::ScenarioFiles store(Path(params, "root"), Variation(params));
		auto economy = Unsigned(params, "economy_id");
		if(method == "feedback.save") {
			auto& fields = Object(params, "feedback");
			for(auto it = fields.begin(); it != fields.end(); ++it)
				if(it.key() != "fun" && it.key() != "pacing_satisfaction" && it.key() != "difficulty" &&
					it.key() != "pacing_speed" && it.key() != "participant" && it.key() != "notes")
					throw std::invalid_argument("Unknown feedback field: " + it.key());
			auto rating = [&](const char* key) -> std::optional<double> {
				if(!fields.contains(key) || fields.at(key).is_null()) return {};
				return Number(fields, key, 0);
			};
			Ui::PlaytestFeedback feedback{rating("fun"), rating("pacing_satisfaction"), rating("difficulty"), rating("pacing_speed"),
				fields.contains("participant") ? Text(fields, "participant") : "",
				fields.contains("notes") ? Text(fields, "notes") : ""};
			auto id = store.SaveFeedback(economy, Unsigned(params, "scenario_id"), Unsigned(params, "run_id"), feedback);
			Json result{{"assessment_id", id}, {"playlist_completed", false}, {"playlist_error", ""}};
			try {
				auto assessment = store.ListFeedback(economy).at(id).Value;
				if(assessment && assessment->Run.Human->Playlist) {
					auto& source = *assessment->Run.Human->Playlist;
					result["playlist_completed"] = Ui::PlaylistFiles(Path(params, "root")).Complete(source.ItemId, id);
				}
			} catch(const std::exception& error) { result["playlist_error"] = error.what(); }
			return result;
		}
		Json assessments = Json::array(), unreadable = Json::array();
		auto rating = [](std::optional<double> value) { return value ? Json(*value) : Json(nullptr); };
		for(auto& [id, entry] : store.ListFeedback(economy)) {
			if(!entry.Value) { unreadable.push_back({{"assessment_id", id}, {"error", entry.Error}}); continue; }
			auto& saved = *entry.Value;
			auto& feedback = saved.Feedback;
			auto& playlist = saved.Run.Human->Playlist;
			assessments.push_back({{"assessment_id", id}, {"scenario_id", saved.ScenarioId}, {"run_id", saved.RunId},
				{"recorded_at", saved.RecordedAt}, {"scale", "unit_interval"}, {"participant", feedback.Participant}, {"notes", feedback.Notes},
				{"fun", rating(feedback.Fun)}, {"pacing_satisfaction", rating(feedback.PacingSatisfaction)},
				{"difficulty", rating(feedback.Difficulty)}, {"pacing_speed", rating(feedback.PacingSpeed)},
				{"playlist", playlist ? Json{{"name", playlist->Name}, {"item_id", playlist->ItemId}} : Json(nullptr)},
				{"human_elapsed_seconds", std::chrono::duration<double>(saved.Run.Human->Elapsed).count()},
				{"human_purchase_count", std::ranges::count_if(saved.Run.Human->Purchases, [&](auto index) { return index != saved.Run.Economy.Generators.size(); })},
				{"human_click_count", saved.Run.Human->ClickCount ? Json(*saved.Run.Human->ClickCount) : Json(nullptr)},
				{"human_prestige_count", std::ranges::count(saved.Run.Human->Purchases, saved.Run.Economy.Generators.size())}});
		}
		return {{"assessments", std::move(assessments)}, {"unreadable_assessments", std::move(unreadable)}};
	}

	Json Playlists(std::string_view method, const Json& params) {
		Ui::PlaylistFiles store(Path(params, "root"));
		if(params.contains("name")) throw std::invalid_argument("Playlists are now a single queue; omit name.");
		if(method == "playlist.add") {
			auto& items = params.at("items");
			if(!items.is_array()) throw std::invalid_argument("Playlist items must be an array.");
			std::vector<Ui::PlaylistTarget> targets;
			for(auto& item : items) {
				if(!item.is_object()) throw std::invalid_argument("Playlist item must be an object.");
				for(auto it = item.begin(); it != item.end(); ++it)
					if(it.key() != "economy_id" && it.key() != "variation_id" && it.key() != "scenario_id")
						throw std::invalid_argument("Unknown playlist item field: " + it.key());
				auto variation = item.contains("variation_id") && !item.at("variation_id").is_null() ? Variation(item) : std::nullopt;
				targets.push_back({Unsigned(item, "economy_id"), variation, Unsigned(item, "scenario_id")});
			}
			store.Add(targets);
		} else if(method == "playlist.remove") store.Remove(Unsigned(params, "item_id"));
		else if(method == "playlist.shuffle")
			store.Shuffle(params.contains("seed") ? Unsigned(params, "seed") : std::random_device{}());
		else if(method == "playlist.complete")
			return {{"removed", store.Complete(Unsigned(params, "item_id"), Unsigned(params, "assessment_id"))}};
		Json items = Json::array();
		for(auto& item : store.Load()) {
				items.push_back({{"item_id", item.Id}, {"economy_id", item.Target.EconomyId},
					{"variation_id", item.Target.VariationId ? Json(*item.Target.VariationId) : Json(nullptr)},
					{"scenario_id", item.Target.ScenarioId}, {"started", item.Started}});
		}
		return {{"items", std::move(items)}};
	}

	void Strategy(const Json& params, Ui::SimulationInputs& inputs) {
		if(params.contains("strategy")) {
			auto strategy = Text(params, "strategy");
			if(strategy == "greedy") inputs.Strategy = GE::StrategyKind::Greedy;
			else if(strategy == "lookahead") inputs.Strategy = GE::StrategyKind::Lookahead;
			else if(strategy == "random") inputs.Strategy = GE::StrategyKind::Random;
			else if(strategy == "opportunist") inputs.Strategy = GE::StrategyKind::Opportunist;
			else if(strategy == "extended_opportunist") inputs.Strategy = GE::StrategyKind::ExtendedOpportunist;
			else if(strategy == "hybrid") inputs.Strategy = GE::StrategyKind::Hybrid;
			else if(strategy == "milestone_hybrid") inputs.Strategy = GE::StrategyKind::MilestoneHybrid;
			else if(strategy == "prestige_cycles") inputs.Strategy = GE::StrategyKind::PrestigeCycles;
			else if(strategy == "astar") inputs.Strategy = GE::StrategyKind::AStar;
			else throw std::invalid_argument("Unknown strategy: " + strategy);
		}
		if(params.contains("seed")) inputs.Seed = Unsigned(params, "seed");
		inputs.LookaheadDepth = Integer(params, "lookahead_depth", inputs.LookaheadDepth);
		if(inputs.LookaheadDepth < 1 || inputs.LookaheadDepth > static_cast<int>(GE::MaxLookaheadDepth))
			throw std::invalid_argument("Lookahead depth must be between 1 and 3.");
	}

	std::map<std::string, double> Resources(const Json& params, const char* key) {
		std::map<std::string, double> result;
		for(auto& [resource, value] : Object(params, key).items()) {
			if(!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() < 0)
				throw std::invalid_argument(std::string(key) + " must contain finite nonnegative amounts.");
			result[resource] = value.get<double>();
		}
		return result;
	}

	Json Scenario(std::string_view method, const Json& params) {
		auto root = Path(params, "root");
		auto economyId = Unsigned(params, "economy_id");
		auto variation = Variation(params);
		Ui::ScenarioFiles store(root, variation);
		if(method == "scenario.create") {
			auto name = Text(params, "name");
			if(name.find_first_not_of(" \t\r\n") == std::string::npos) throw std::invalid_argument("Enter a scenario name.");
			auto economy = Ui::EconomyFiles(root).Load(economyId, variation);
			auto& value = Object(params, "inputs");
			Ui::SimulationInputs inputs;
			auto goal = Text(value, "goal");
			if(goal == "time_limit") inputs.Goal = GE::SimulationGoal::TimeLimit;
			else if(goal == "resource_balance") inputs.Goal = GE::SimulationGoal::ResourceBalance;
			else if(goal == "resource_income") inputs.Goal = GE::SimulationGoal::ResourceIncome;
			else throw std::invalid_argument("Unknown scenario goal.");
			inputs.TimeLimitSeconds = Number(value, "time_limit_seconds", inputs.TimeLimitSeconds);
			if(value.contains("maximize")) {
				auto maximize = Text(value, "maximize");
				if(maximize == "balance") inputs.Maximize = GE::TimeLimitMeasure::Balance;
				else if(maximize != "income") throw std::invalid_argument("Unknown time limit measure.");
			}
			inputs.MaxActions = Integer(value, "max_actions", inputs.MaxActions);
			inputs.Targets = Resources(value, "targets");
			if(value.contains("balances")) inputs.Balances = Resources(value, "balances");
			if(value.contains("prestige")) throw std::invalid_argument("Prestige belongs to the economy. Use economy.set_prestige before creating the scenario.");
			auto& generators = value.at("generators");
			if(!generators.is_array()) throw std::invalid_argument("Starting generators must be an array in economy order.");
			for(auto& generator : generators) {
				if(!generator.is_object()) throw std::invalid_argument("Each starting generator must be an object.");
				inputs.Generators.push_back({Integer(generator, "count", 0), Number(generator, "payout_elapsed_seconds", 0)});
			}
			Strategy(value, inputs);
			auto prepared = Ui::PrepareSimulation(economy, inputs);
			if(!prepared) throw std::invalid_argument(prepared.error());
			return {{"scenario_id", store.CreateScenario(economyId, {std::move(name), std::move(economy), std::move(inputs)})}};
		}
		auto scenarioId = Unsigned(params, "scenario_id");
		auto scenarios = store.ListScenarios(economyId);
		auto found = scenarios.find(scenarioId);
		if(found == scenarios.end()) throw std::invalid_argument("Saved scenario not found.");
		if(!found->second.Value) throw std::runtime_error("Cannot load saved scenario: " + found->second.Error);
		auto& scenario = *found->second.Value;
		auto inputs = scenario.Inputs;
		Strategy(params, inputs);
		auto run = Ui::RunSimulation(scenario.Economy, inputs);
		if(!run) throw std::invalid_argument(run.error());
		auto id = store.SaveRun(economyId, scenarioId, *run);
		std::string stop;
		switch(run->Result.Stop) {
		case GE::SimulationStop::ObjectiveReached: stop = "objective_reached"; break;
		case GE::SimulationStop::TimeLimit: stop = "time_limit"; break;
		case GE::SimulationStop::ActionLimit: stop = "action_limit"; break;
		case GE::SimulationStop::EventLimit: stop = "event_limit"; break;
		case GE::SimulationStop::Cancelled: stop = "cancelled"; break;
		}
		Json response{{"run_id", id}, {"stop", stop}, {"elapsed_seconds", std::chrono::duration<double>(run->Result.Elapsed).count()},
			{"purchase_count", run->Result.Actions.size() - run->Result.FinalState.PrestigeLevel},
			{"action_count", run->Result.Actions.size()}, {"prestige_level", run->Result.FinalState.PrestigeLevel}};
		if(run->Result.AStar) {
			auto& stats = *run->Result.AStar;
			response["astar"] = {{"expanded", stats.Expanded}, {"generated", stats.Generated}, {"stored", stats.Stored},
				{"peak_frontier", stats.PeakFrontier}, {"pruned", stats.Pruned}, {"duplicates", stats.Duplicates},
				{"initial_lower_bound_seconds", std::chrono::duration<double>(stats.InitialLowerBound).count()},
				{"lower_bound_seconds", std::chrono::duration<double>(stats.LowerBound).count()},
				{"search_seconds", stats.SearchSeconds}, {"optimal", stats.Optimal}, {"stop", stats.Stop}, {"neighbors", stats.Neighbors}};
		}
		return response;
	}

	Json Library(std::string_view method, const Json& params) {
		auto root = Path(params, "root");
		Json items = Json::array();
		if(method == "economy.list") {
			for(auto& [id, entry] : Ui::EconomyFiles(root).List())
				items.push_back({{"economy_id", id}, {"name", entry.Name}, {"error", entry.Error}});
			return {{"economies", std::move(items)}};
		}
		Ui::ScenarioFiles store(root, Variation(params));
		auto economyId = Unsigned(params, "economy_id");
		if(method == "scenario.list") {
			for(auto& [id, entry] : store.ListScenarios(economyId))
				items.push_back({{"scenario_id", id}, {"name", entry.Value ? entry.Value->Name : ""}, {"error", entry.Error}});
			return {{"scenarios", std::move(items)}};
		}
		for(auto& [id, entry] : store.ListRuns(economyId, Unsigned(params, "scenario_id"))) {
			Json item{{"run_id", id}, {"error", entry.Error}};
			if(auto& run = entry.Value) item.update({{"elapsed_seconds", std::chrono::duration<double>(run->Result.Elapsed).count()},
				{"action_count", run->Result.Actions.size()}, {"optimized", run->HillClimb.has_value()}, {"human", run->Human.has_value()}});
			items.push_back(std::move(item));
		}
		return {{"runs", std::move(items)}};
	}

	GE::HillClimbMode OptimizerMode(const std::string& name) {
		if(auto mode = GE::FindHillClimbMode(name)) return mode->Mode;
		throw std::invalid_argument("Optimizer must be hill_climb, forward_pass or grouped_pass.");
	}

	Json Optimize(const Json& params) {
		Ui::ScenarioFiles store(Path(params, "root"), Variation(params));
		auto economyId = Unsigned(params, "economy_id");
		auto scenarioId = Unsigned(params, "scenario_id");
		auto entries = store.ListRuns(economyId, scenarioId);
		auto found = entries.find(Unsigned(params, "run_id"));
		if(found == entries.end()) throw std::invalid_argument("Saved run not found.");
		if(!found->second.Value) throw std::runtime_error("Cannot load saved run: " + found->second.Error);
		auto passes = Integer(params, "max_passes", 0);
		auto restarts = Integer(params, "restarts", 0);
		auto workers = Integer(params, "workers", 0);
		if(passes < 0 || restarts < 0 || workers < 0) throw std::invalid_argument("Optimizer counts must be nonnegative.");
		GE::HillClimbExecution execution;
		execution.Workers = workers ? static_cast<size_t>(workers) : std::max(2u, std::thread::hardware_concurrency()) - 1;
		execution.MaxPasses = static_cast<size_t>(passes);
		execution.MaxRestarts = static_cast<size_t>(restarts);
		execution.Mode = params.contains("optimizer") ? OptimizerMode(Text(params, "optimizer")) : GE::HillClimbMode::GroupedPass;
		auto seconds = Number(params, "seconds", 0);
		if(!std::isfinite(seconds) || seconds < 0 || seconds > 86400) throw std::invalid_argument("Optimizer seconds must be in [0, 86400]; zero has no limit.");
		auto started = std::chrono::steady_clock::now();
		Ui::BackgroundSimulation optimizer;
		optimizer.StartHillClimb(std::move(*found->second.Value), execution);
		auto completed = optimizer.Poll();
		for(; !completed; completed = optimizer.Poll()) {
			if(seconds > 0 && std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() >= seconds) optimizer.Cancel();
			std::this_thread::sleep_for(std::chrono::milliseconds{10});
		}
		if(!*completed) throw std::invalid_argument(completed->error());
		if(!**completed) throw std::runtime_error("Optimization produced no run.");
		auto& run = ***completed;
		return {{"run_id", store.SaveRun(economyId, scenarioId, run)},
			{"elapsed_seconds", std::chrono::duration<double>(run.Result.Elapsed).count()},
			{"source_elapsed_seconds", std::chrono::duration<double>(run.HillClimb->SourceElapsed).count()},
			{"evaluations", run.HillClimb->Evaluations}, {"completed_passes", run.HillClimb->CompletedPasses},
			{"converged", run.HillClimb->Converged}, {"processing_seconds", std::chrono::duration<double>(run.ProcessingTime).count()}};
	}

	struct GenerationRequest {
		std::filesystem::path Root;
		size_t EconomyId;
		Ui::Scenario Scenario;
		FitnessTargets Targets;
		GenerationSettings Settings;
		// Design requests create their candidate collection on save; without a root nothing is written.
		std::optional<EconomyDesign> Design;
		GE::Economy DesignEconomy;
	};

	void ApplySettings(const Json& value, GenerationSettings& settings);

	GenerationRequest ReadGenerationRequest(const Json& params) {
		auto root = Path(params, "root");
		auto economyId = Unsigned(params, "economy_id");
		Ui::ScenarioFiles store(root, Variation(params));
		auto scenarios = store.ListScenarios(economyId);
		auto found = scenarios.find(Unsigned(params, "scenario_id"));
		if(found == scenarios.end()) throw std::invalid_argument("Saved scenario not found.");
		if(!found->second.Value) throw std::runtime_error("Cannot load saved scenario: " + found->second.Error);
		GenerationSettings settings;
		if(params.contains("preset") || params.contains("presets_path")) {
			auto presets = GenerationPresets(Path(params, "presets_path")).Load();
			auto preset = presets.find(Text(params, "preset"));
			if(preset == presets.end()) throw std::invalid_argument("Search preset not found.");
			ApplyGenerationPreset(settings, DescribeGenerationPreset(preset->second));
		}
		if(params.contains("settings")) ApplySettings(Object(params, "settings"), settings);
		auto targets = ResolveTargets(params);
		if(auto valid = ValidateGenerationSettings(settings); !valid) throw std::invalid_argument(valid.error());
		if(auto valid = ValidateFitnessTargets(targets); !valid) throw std::invalid_argument(valid.error());
		return {std::move(root), economyId, std::move(*found->second.Value), std::move(targets), settings, {}, {}};
	}

	GenerationRequest ReadDesignRequest(const Json& params) {
		EconomyDesign design;
		design.SearchTimeSeconds = 30;
		if(params.contains("design")) {
			auto& value = Object(params, "design");
			constexpr std::array keys{"name", "template", "objective", "goal", "income_goal", "play_minutes", "search_seconds", "candidates", "prestige", "milestones",
				"clicking", "waiting", "progression_consistency", "shared_income_tick", "payout_seconds", "workers", "target_match",
				"pace_minimum", "pace_maximum", "pace_seconds", "diversity", "generators", "max_actions"};
			for(auto& [key, item] : value.items())
				if(std::ranges::find(keys, key) == keys.end()) throw std::invalid_argument("Unknown design setting: " + key);
			if(value.contains("name")) design.Name = Text(value, "name");
			if(value.contains("template")) design.Template = Text(value, "template");
			if(value.contains("objective")) design.Objective = ParseDesignObjective(Text(value, "objective"));
			design.Goal = Number(value, "goal", design.Goal);
			design.IncomeGoal = Number(value, "income_goal", design.IncomeGoal);
			design.SetPlayTime(Integer(value, "play_minutes", design.PlayTimeMinutes));
			design.SearchTimeSeconds = Integer(value, "search_seconds", design.SearchTimeSeconds);
			design.Candidates = Integer(value, "candidates", design.Candidates);
			design.Prestige = Number(value, "prestige", design.Prestige);
			design.Milestones = Number(value, "milestones", design.Milestones);
			design.Clicking = Number(value, "clicking", design.Clicking);
			design.Waiting = Number(value, "waiting", design.Waiting);
			design.ProgressionConsistency = Number(value, "progression_consistency", design.ProgressionConsistency);
			if(value.contains("shared_income_tick")) design.SharedIncomeTick = value.at("shared_income_tick").get<bool>();
			design.PayoutSeconds = Number(value, "payout_seconds", design.PayoutSeconds);
			design.PaceMinimum = Number(value, "pace_minimum", design.PaceMinimum);
			design.PaceMaximum = Number(value, "pace_maximum", design.PaceMaximum);
			design.PaceSeconds = Number(value, "pace_seconds", design.PaceSeconds);
			design.Workers = Integer(value, "workers", design.Workers);
			design.Generators = Integer(value, "generators", design.Generators);
			design.Diversity = Number(value, "diversity", design.Diversity);
			if(value.contains("target_match")) design.TargetMatch = value.at("target_match").is_null()
				? std::nullopt : std::optional{Number(value, "target_match", 0)};
		}
		std::filesystem::path root;
		if(params.contains("root")) root = Path(params, "root");
		std::optional<GE::Economy> startingPoint;
		if(params.contains("economy_id")) {
			if(root.empty()) throw std::invalid_argument("A starting economy needs root.");
			startingPoint = Ui::EconomyFiles(root).Load(Unsigned(params, "economy_id"), Variation(params));
		}
		auto setup = PrepareEconomyDesign(design, startingPoint ? &*startingPoint : nullptr);
		if(!setup) throw std::invalid_argument(setup.error());
		if(params.contains("targets")) {
			auto targets = Describe(setup->Targets);
			targets.merge_patch(Object(params, "targets"));
			setup->Targets = Targets(targets);
		}
		if(params.contains("design") && params.at("design").contains("max_actions"))
			setup->Scenario.Inputs.MaxActions = Integer(params.at("design"), "max_actions", setup->Scenario.Inputs.MaxActions);
		if(params.contains("settings")) ApplySettings(Object(params, "settings"), setup->Search);
		if(auto valid = ValidateGenerationSettings(setup->Search); !valid) throw std::invalid_argument(valid.error());
		bool save = !root.empty();
		if(params.contains("save")) {
			if(!params.at("save").is_boolean()) throw std::invalid_argument("Expected boolean save.");
			save = params.at("save").get<bool>();
			if(save && root.empty()) throw std::invalid_argument("Saving needs root.");
		}
		auto economy = setup->Scenario.Economy;
		return {save ? root : std::filesystem::path{}, 0, std::move(setup->Scenario), setup->Targets, setup->Search, design, std::move(economy)};
	}

	void ApplySettings(const Json& value, GenerationSettings& settings) {
		if(value.contains("distinct")) throw std::invalid_argument("distinct was removed; identical playthroughs are always deduplicated.");
		if(value.contains("seed")) settings.Seed = Unsigned(value, "seed");
		settings.Starts = Integer(value, "starts", settings.Starts);
		settings.Variations = Integer(value, "variations", settings.Variations);
		settings.Keep = Integer(value, "keep", settings.Keep);
		settings.Finalists = Integer(value, "finalists", settings.Finalists);
		settings.MutationPercent = Number(value, "mutation_percent", settings.MutationPercent);
		settings.MinimumDiversity = Number(value, "minimum_diversity", settings.MinimumDiversity);
		settings.SwarmBoundFactor = Number(value, "swarm_bound_factor", settings.SwarmBoundFactor);
		settings.MaxPasses = Integer(value, "max_passes", settings.MaxPasses);
		settings.StalledPasses = Integer(value, "stalled_passes", settings.StalledPasses);
		settings.OptimizerPasses = Integer(value, "optimizer_passes", settings.OptimizerPasses);
		settings.OptimizerRestarts = Integer(value, "optimizer_restarts", settings.OptimizerRestarts);
		settings.SearchSeconds = Number(value, "search_seconds", settings.SearchSeconds);
		if(value.contains("target_match") && !value.at("target_match").is_null())
			settings.TargetMatch = Number(value, "target_match", 0.85);
		settings.OptimizerSeconds = Number(value, "optimizer_seconds", settings.OptimizerSeconds);
		settings.Workers = Integer(value, "workers", settings.Workers);
		settings.MinimumIntervalSeconds = Number(value, "minimum_interval_seconds", settings.MinimumIntervalSeconds);
		settings.MaximumIntervalSeconds = Number(value, "maximum_interval_seconds", settings.MaximumIntervalSeconds);
		settings.MinimumThresholdMultiplier = Number(value, "minimum_threshold_multiplier", settings.MinimumThresholdMultiplier);
		settings.MaximumThresholdMultiplier = Number(value, "maximum_threshold_multiplier", settings.MaximumThresholdMultiplier);
		settings.ThresholdJitterPercent = Number(value, "threshold_jitter_percent", settings.ThresholdJitterPercent);
		settings.MinimumCostThresholdMultiplier = Number(value, "minimum_cost_threshold_multiplier", settings.MinimumCostThresholdMultiplier);
		settings.MaximumCostThresholdMultiplier = Number(value, "maximum_cost_threshold_multiplier", settings.MaximumCostThresholdMultiplier);
		settings.MinimumFirstPrestige = Number(value, "minimum_first_prestige", settings.MinimumFirstPrestige);
		settings.MaximumFirstPrestige = Number(value, "maximum_first_prestige", settings.MaximumFirstPrestige);
		settings.MinimumPrestigeGrowth = Number(value, "minimum_prestige_growth", settings.MinimumPrestigeGrowth);
		settings.MaximumPrestigeGrowth = Number(value, "maximum_prestige_growth", settings.MaximumPrestigeGrowth);
		settings.MinimumPrestigeBonus = Number(value, "minimum_prestige_bonus", settings.MinimumPrestigeBonus);
		settings.MaximumPrestigeBonus = Number(value, "maximum_prestige_bonus", settings.MaximumPrestigeBonus);
		for(auto [key, limit] : {std::pair{"maximum_opening_income", &settings.MaximumOpeningIncome}, {"maximum_opening_payback", &settings.MaximumOpeningPayback}}) {
			if(!value.contains(key)) continue;
			if(value.at(key).is_null()) limit->reset();
			else *limit = Number(value, key, 0);
		}
		if(value.contains("optimizer")) {
			settings.OptimizerMode = OptimizerMode(Text(value, "optimizer"));
		}
		for(auto [key, target] : {std::pair{"vary_income", &settings.VaryIncome}, {"vary_costs", &settings.VaryCosts}, {"vary_shapes", &settings.VaryShapes},
			{"share_income_family", &settings.ShareIncomeFamily}, {"share_cost_family", &settings.ShareCostFamily},
			{"vary_intervals", &settings.VaryIntervals}, {"vary_thresholds", &settings.VaryThresholds},
			{"vary_prestige_requirement", &settings.VaryPrestigeRequirement}, {"vary_prestige_bonus", &settings.VaryPrestigeBonus},
			{"vary_click_income", &settings.VaryClickIncome}, {"vary_click_costs", &settings.VaryClickCosts}, {"vary_click_shapes", &settings.VaryClickShapes},
			{"intelligent_finalists", &settings.IntelligentFinalists},
			{"deferred_optimization", &settings.DeferredOptimization},
			{"require_click_payback", &settings.RequireClickPayback},
			{"particle_swarm", &settings.ParticleSwarm},
			{"generate_cost_thresholds", &settings.GenerateCostThresholds}}) {
			if(!value.contains(key)) continue;
			if(!value.at(key).is_boolean()) throw std::invalid_argument(std::string("Expected boolean: ") + key);
			*target = value.at(key).get<bool>();
		}
		Ui::SimulationInputs inputs;
		inputs.Strategy = settings.Strategy;
		inputs.LookaheadDepth = settings.LookaheadDepth;
		Strategy(value, inputs);
		settings.Strategy = inputs.Strategy;
		settings.LookaheadDepth = inputs.LookaheadDepth;
	}


	Json Diagnostics(const GenerationDiagnostics& diagnostics) {
		auto stage = [](const GenerationStage& value) {
			return Json{{"started", value.Started}, {"completed", value.Completed}, {"failed", value.Failed},
				{"unfinished", value.Unfinished}, {"worker_seconds", value.WorkerSeconds}};
		};
		Json solver = Json::object();
		constexpr std::array names{"search", "plans", "rollout", "branch", "wait", "finish", "cycle", "replay", "reset"};
		for(size_t i = 0; i < names.size(); ++i) {
			auto& timing = diagnostics.Solver.Stages[i];
			solver[names[i]] = {{"calls", timing.Calls}, {"seconds", timing.Seconds}, {"self_seconds", timing.SelfSeconds}};
		}
		auto& click = diagnostics.Solver.Click;
		solver["click"] = {{"requests", click.Requests}, {"parses", click.Parses},
			{"evaluations", click.Evaluations}, {"hits", click.Hits}};
		return {{"solver", std::move(solver)}, {"wall_seconds", diagnostics.WallSeconds}, {"screening_wall_seconds", diagnostics.ScreeningWallSeconds},
			{"finalization_wall_seconds", diagnostics.FinalizationWallSeconds}, {"screening", stage(diagnostics.Screening)},
			{"benchmark", stage(diagnostics.Benchmark)}, {"optimization", stage(diagnostics.Optimization)},
			{"finalization", stage(diagnostics.Finalization)}, {"forwarded", diagnostics.Forwarded},
			{"finalization_queued", diagnostics.FinalizationQueued},
			{"duplicates", diagnostics.Duplicates}, {"filtered", diagnostics.Filtered}, {"too_similar", diagnostics.TooSimilar},
			{"awaiting_selection", diagnostics.Screening.Completed - diagnostics.Forwarded - diagnostics.Duplicates - diagnostics.Filtered - diagnostics.TooSimilar},
			{"finalists_not_started", diagnostics.FinalizationQueued - diagnostics.Finalization.Started}};
	}

	Json Summarize(const GenerationCandidate& candidate) {
		auto& run = candidate.Optimized ? *candidate.Optimized : candidate.Source;
		auto& economy = candidate.Source.Economy;
		Json metrics = Json::object();
		for(size_t i = 0; i < candidate.Fitness.Measurements.size(); ++i) {
			auto& metric = candidate.Fitness.Measurements[i];
			if(metric.WeightFraction <= 0) continue;
			metrics[Metrics[i]] = {{"value", metric.Value ? Json(*metric.Value) : Json(nullptr)},
				{"penalty", metric.Penalty ? Json(*metric.Penalty) : Json(nullptr)}};
		}
		auto clickUpgrades = std::ranges::count_if(run.Result.Actions,
			[&](auto& action) { return action.GeneratorIndex == economy.Generators.size() + 1; });
		Json generators = Json::array();
		for(size_t i = 0; i < economy.Generators.size(); ++i) {
			auto& generator = economy.Generators[i];
			Json costs = Json::object();
			for(auto& [resource, curve] : generator.Costs) costs[resource] = curve.GetExpression();
			generators.push_back({{"name", generator.Name}, {"income", generator.Income.GetExpression()}, {"costs", std::move(costs)},
				{"owned", run.Result.FinalState.Generators[i].Count}});
		}
		Json result{{"metrics", std::move(metrics)}, {"elapsed_seconds", std::chrono::duration<double>(run.Result.Elapsed).count()},
			{"action_count", run.Result.Actions.size()}, {"click_upgrades", clickUpgrades},
			{"prestige_level", run.Result.FinalState.PrestigeLevel}, {"generators", std::move(generators)}};
		if(economy.Click) result["click"] = {{"income", economy.Click->Income}, {"cost", economy.Click->Cost}};
		if(economy.IncomeTick) result["income_tick_seconds"] = std::chrono::duration<double>(*economy.IncomeTick).count();
		return result;
	}

	Json SaveGeneration(const GenerationRequest& request, const GenerationResult& generated) {
		auto economyId = request.EconomyId;
		SavedDesignEconomy parent;
		std::string collectionError;
		auto save = !request.Root.empty();
		if(save && request.Design && !generated.Candidates.empty()) {
			try {
				auto collection = *request.Design;
				collection.Name += " - Candidates";
				SaveDesignEconomy(request.Root, collection, request.DesignEconomy, parent);
				economyId = *parent.EconomyId;
				SaveEconomyDesign(Ui::EconomyFiles(request.Root).Directory(economyId), *request.Design);
			} catch(const std::exception& failure) { collectionError = failure.what(); }
		}
		Json candidates = Json::array();
		for(auto& candidate : generated.Candidates) {
			SavedGenerationCandidate saved;
			std::string error = collectionError;
			if(save && error.empty()) try {
				SaveGenerationCandidate(request.Root, economyId, request.Scenario.Name, candidate, saved);
				if(request.Design) SaveEconomyDesign(Ui::EconomyFiles(request.Root).Directory(economyId, saved.VariationId), *request.Design);
			} catch(const std::exception& failure) { error = failure.what(); }
			auto id = [](std::optional<size_t> value) { return value ? Json(*value) : Json(nullptr); };
			Json shapes = Json::array();
			for(auto& shape : candidate.Shapes)
				shapes.push_back(shape ? Json{{"family", Families.at(static_cast<size_t>(shape->Family))}, {"parameter", shape->Parameter}} : Json(nullptr));
			Json intervals = Json::array();
			for(auto interval : candidate.PayoutIntervals) intervals.push_back(std::chrono::duration<double>(interval).count());
			candidates.push_back({{"benchmark_seconds", candidate.Timing.BenchmarkSeconds},
				{"optimization_seconds", candidate.Timing.OptimizationSeconds}, {"evaluation_seconds", candidate.Timing.TotalSeconds},
				{"economy_id", id(saved.EconomyId)}, {"variation_id", id(saved.VariationId)}, {"scenario_id", id(saved.ScenarioId)},
				{"source_run_id", id(saved.SourceRunId)}, {"optimized_run_id", id(saved.OptimizedRunId)},
				{"score", candidate.Fitness.Score}, {"magnitudes", candidate.Magnitudes}, {"shapes", std::move(shapes)},
				{"payout_intervals_seconds", std::move(intervals)}, {"threshold_multipliers", candidate.ThresholdMultipliers}, {"save_error", error}});
			candidates.back().update(Summarize(candidate));
			if(auto& rule = candidate.Source.Economy.Prestige; rule)
				candidates.back()["prestige"] = {{"requirement", rule->Requirement}, {"bonus_per_level", rule->BonusPerLevel}, {"compounding", rule->Compounding}};
		}
		Json evaluations = Json::array();
		for(auto& sample : generated.Evaluations)
			evaluations.push_back({{"score", sample.Score}, {"benchmark_seconds", sample.Timing.BenchmarkSeconds},
				{"optimization_seconds", sample.Timing.OptimizationSeconds}, {"evaluation_seconds", sample.Timing.TotalSeconds}});
		return {{"evaluations", std::move(evaluations)}, {"deferred_optimization", generated.DeferredOptimization}, {"stop", generated.Stop}, {"passes", generated.Passes}, {"evaluated", generated.Evaluated}, {"workers", generated.Workers},
			{"optimizer_evaluations", generated.OptimizerEvaluations}, {"optimizer_completed_passes", generated.OptimizerCompletedPasses},
			{"rejected", generated.Rejected}, {"last_rejection", generated.LastRejection},
			{"diagnostics", Diagnostics(generated.Diagnostics)},
			{"baseline_score", generated.BaselineScore ? Json(*generated.BaselineScore) : Json(nullptr)}, {"candidates", std::move(candidates)}};
	}

	class GenerationJob {
	public:
		using Reader = GenerationRequest (*)(const Json&);

		Json Run(const Json& params, Reader read) {
			RequireIdle();
			auto request = read(params);
			auto result = GenerateEconomies(request.Scenario, request.Targets, request.Settings);
			if(!result) throw std::invalid_argument(result.error());
			return SaveGeneration(request, *result);
		}

		Json Start(const Json& params, Reader read) {
			RequireIdle();
			auto request = read(params);
			std::lock_guard lock(m_Mutex);
			m_Worker = std::jthread([this, request = std::move(request)](std::stop_token token) { Work(request, token); });
			++m_Id;
			m_Progress = {};
			m_Result = nullptr;
			m_Error.clear();
			m_State = State::Running;
			return {{"job_id", m_Id}};
		}

		Json Status(const Json& params, bool cancel) {
			auto id = Unsigned(params, "job_id");
			std::lock_guard lock(m_Mutex);
			if(id == 0 || id != m_Id) throw std::invalid_argument("Generation job not found.");
			if(cancel && m_State == State::Running) {
				m_State = State::Cancelling;
				m_Worker.request_stop();
			}
			constexpr std::array names{"running", "cancelling", "saving", "completed", "cancelled", "failed"};
			Json status{{"job_id", id}, {"state", names[static_cast<size_t>(m_State)]}, {"done", !Active()},
				{"progress", {{"passes", m_Progress.Passes}, {"evaluated", m_Progress.Evaluated}, {"rejected", m_Progress.Rejected},
					{"kept", m_Progress.Kept}, {"best_score", m_Progress.BestScore ? Json(*m_Progress.BestScore) : Json(nullptr)},
					{"workers", m_Progress.Workers}, {"last_rejection", m_Progress.LastRejection},
					{"diagnostics", Diagnostics(m_Progress.Diagnostics)}}}};
			if(!m_Result.is_null()) status["result"] = m_Result;
			if(m_State == State::Failed) status["error"] = m_Error;
			return status;
		}

	private:
		enum class State { Running, Cancelling, Saving, Completed, Cancelled, Failed };
		bool Active() const { return m_State == State::Running || m_State == State::Cancelling || m_State == State::Saving; }

		void RequireIdle() {
			std::lock_guard lock(m_Mutex);
			if(Active()) throw std::runtime_error("Generation is already running.");
		}

		void Work(const GenerationRequest& request, std::stop_token token) {
			try {
				auto result = GenerateEconomies(request.Scenario, request.Targets, request.Settings, token, [this](const GenerationProgress& progress) {
					std::lock_guard lock(m_Mutex);
					m_Progress = progress;
				});
				if(!result) throw std::runtime_error(result.error());
				{
					std::lock_guard lock(m_Mutex);
					if(m_State == State::Cancelling) result->Stop = "Cancelled";
					m_State = State::Saving;
					m_Progress = {result->Passes, result->Evaluated, result->Rejected, result->Candidates.size(),
						result->Candidates.empty() ? std::nullopt : std::optional{result->Candidates.front().Fitness.Score},
						result->LastRejection, result->Diagnostics, result->Workers};
				}
				auto saved = SaveGeneration(request, *result);
				std::lock_guard lock(m_Mutex);
				m_Result = std::move(saved);
				m_State = result->Stop == "Cancelled" ? State::Cancelled : State::Completed;
			} catch(const std::exception& error) {
				std::lock_guard lock(m_Mutex);
				m_Error = error.what();
				m_State = State::Failed;
			}
		}

		std::mutex m_Mutex;
		std::uint64_t m_Id{};
		State m_State{State::Completed};
		GenerationProgress m_Progress{};
		Json m_Result;
		std::string m_Error;
		std::jthread m_Worker;
	};

	Json Handle(std::string_view method, const Json& params, GenerationJob& generation) {
		if(!params.is_object()) throw std::invalid_argument("Parameters must be an object.");
		if(method == "economy.templates.list") {
			Json templates = Json::array();
			for(auto& item : BuiltInEconomyTemplates()) {
				Json generators = Json::array();
				for(auto& generator : item.Generators) {
					Json costs = Json::object();
					for(auto& [resource, curve] : generator.Costs) costs[resource] = Describe(curve);
					generators.push_back({{"name", generator.Name}, {"output_resource", generator.OutputResource}, {"produces", generator.Produces},
						{"income", Describe(generator.Income)}, {"costs", std::move(costs)}, {"payout_interval_ms", generator.PayoutInterval.count()}});
				}
				templates.push_back({{"id", item.Id}, {"name", item.Name}, {"description", item.Description}, {"generators", std::move(generators)}});
			}
			return {{"templates", std::move(templates)}};
		}
		if(method == "generation.run") return generation.Run(params, ReadGenerationRequest);
		if(method == "generation.start") return generation.Start(params, ReadGenerationRequest);
		if(method == "design.run") return generation.Run(params, ReadDesignRequest);
		if(method == "design.start") return generation.Start(params, ReadDesignRequest);
		if(method == "economy.list" || method == "scenario.list" || method == "run.list") return Library(method, params);
		if(method == "run.optimize") return Optimize(params);
		if(method == "generation.status" || method == "generation.cancel")
			return generation.Status(params, method == "generation.cancel");
		if(method == "economy.variations.list") {
			Json variations = Json::array();
			for(auto& [id, entry] : Ui::EconomyFiles(Path(params, "root")).ListVariations(Unsigned(params, "economy_id")))
				variations.push_back({{"variation_id", id}, {"name", entry.Name}, {"error", entry.Error}});
			return {{"variations", std::move(variations)}};
		}
		if(method == "scenario.create" || method == "simulation.run") return Scenario(method, params);
		if(method == "feedback.save" || method == "feedback.list") return Feedback(method, params);
		if(method.starts_with("playlist.")) return Playlists(method, params);
		if(method.starts_with("growth.")) return Growth(method, params);
		if(method == "fitness.defaults") return Describe(FitnessTargets{});
		if(method == "fitness.evaluate") return Evaluate(params);
		if(method == "generation.presets.list" || method == "generation.presets.save") {
			GenerationPresets store(Path(params, "path"));
			auto presets = store.Load();
			if(method == "generation.presets.list") {
				Json result = Json::object();
				for(auto& [name, settings] : presets) result[name] = DescribeGenerationPreset(settings);
				return {{"presets", std::move(result)}};
			}
			auto name = Text(params, "name");
			if(params.contains("overwrite") && !params.at("overwrite").is_boolean())
				throw std::invalid_argument("Expected boolean overwrite.");
			if(presets.contains(name) && !params.value("overwrite", false))
				throw std::invalid_argument("Search preset already exists; use overwrite to replace it.");
			GenerationSettings settings;
			ApplyGenerationPreset(settings, Object(params, "settings"));
			presets[name] = settings;
			store.Save(presets);
			return Json::object();
		}
		FitnessFiles store(Path(params, "path"));
		auto profiles = store.Load();
		if(method == "fitness.profiles.list") {
			Json result = Json::object();
			for(auto& [name, targets] : profiles) result[name] = Describe(targets);
			return {{"profiles", std::move(result)}};
		}
		auto name = Text(params, "name");
		bool overwrite = false;
		if(params.contains("overwrite")) {
			if(!params.at("overwrite").is_boolean()) throw std::invalid_argument("Expected boolean overwrite.");
			overwrite = params.at("overwrite").get<bool>();
		}
		if(profiles.contains(name) && !overwrite) throw std::invalid_argument("Profile already exists; use overwrite to replace it.");
		profiles[name] = Targets(Object(params, "targets"));
		store.Save(profiles);
		return Json::object();
	}
}

namespace EconomyHeadless {
	bool RegisterAnalysis(Rpc::Server& server) {
		auto generation = std::make_shared<GenerationJob>();
		for(auto method : {"growth.generate", "growth.shuffle", "growth.sample", "fitness.defaults", "fitness.evaluate", "fitness.profiles.list", "fitness.profiles.save", "scenario.create", "simulation.run",
			"generation.run", "generation.start", "generation.status", "generation.cancel", "generation.presets.list", "generation.presets.save", "economy.variations.list", "feedback.save", "feedback.list",
			"playlist.list", "playlist.add", "playlist.remove", "playlist.shuffle", "playlist.complete", "economy.templates.list",
			"design.run", "design.start", "economy.list", "scenario.list", "run.list", "run.optimize"}) {
			if(!server.Register(method, [method, generation](const Json& params) -> Rpc::Result {
				try {
					return Handle(method, params, *generation);
				} catch(const Json::exception& error) {
					return std::unexpected(Rpc::Error{.Code = -32602, .Message = error.what(), .Data = std::nullopt});
				} catch(const std::invalid_argument& error) {
					return std::unexpected(Rpc::Error{.Code = -32602, .Message = error.what(), .Data = std::nullopt});
				} catch(const std::exception& error) {
					return std::unexpected(Rpc::Error{.Code = -32000, .Message = error.what(), .Data = std::nullopt});
				}
			})) return false;
		}
		return true;
	}
}
