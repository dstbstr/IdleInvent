#include <EconomyHeadless/Analysis.h>
#include <EconomyHeadless/FileStore.h>
#include <EconomyTool/FitnessFiles.h>
#include <EconomyTool/GrowthCurve.h>
#include <EconomyTool/Ui/ScenarioFiles.h>

#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
	using Rpc::Json;
	using namespace EconomyTool;

	constexpr std::array Families{"constant", "logarithmic", "fractional_power", "linear", "polynomial", "exponential"};
	constexpr std::array Metrics{"purchase_wait", "streak_length", "completion_time", "optimization_gain"};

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
		std::array settings{targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain};
		for(size_t i = 0; i < settings.size(); ++i) {
			auto& target = settings[i];
			result[Metrics[i]] = {{"minimum", target.Minimum}, {"maximum", target.Maximum}, {"weight", target.Weight}, {"penalty_distance", target.PenaltyDistance}};
		}
		return result;
	}

	FitnessTargets Targets(const Json& value) {
		FitnessTargets result;
		std::array settings{&result.PurchaseWait, &result.StreakLength, &result.CompletionTime, &result.OptimizationGain};
		for(size_t i = 0; i < settings.size(); ++i) {
			auto& target = Object(value, Metrics[i]);
			for(auto key : {"minimum", "maximum", "weight", "penalty_distance"})
				if(!target.contains(key)) throw std::invalid_argument(std::string("Missing metric field: ") + key);
			*settings[i] = {Number(target, "minimum", 0), Number(target, "maximum", 0), Number(target, "weight", 0), Number(target, "penalty_distance", 0)};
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

	Json Evaluate(const Json& params) {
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
		Ui::ScenarioFiles store(Path(params, "root"));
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
			metrics[Metrics[i]] = {{"average", optional(metric.Value)}, {"minimum", i < 2 ? optional(metric.Minimum) : Json(nullptr)},
				{"maximum", i < 2 ? optional(metric.Maximum) : Json(nullptr)}, {"penalty", optional(metric.Penalty)},
				{"weight_fraction", metric.WeightFraction}, {"contribution", metric.Contribution}};
		}
		auto goal = runs[index].Options.Goal;
		return {{"score", scored->Score}, {"metrics", std::move(metrics)}, {"purchase_count", scored->Purchases},
			{"objective_type", goal == GE::SimulationGoal::TimeLimit ? "time_limit" : goal == GE::SimulationGoal::ResourceBalance ? "resource_balance" : "resource_income"},
			{"objective_reached", runs[index].Result.Stop == GE::SimulationStop::ObjectiveReached},
			{"comparison_run_id", comparison ? Json(ids[*comparison]) : Json(nullptr)}, {"unreadable_runs", std::move(unreadable)}};
	}

	Json Handle(std::string_view method, const Json& params) {
		if(!params.is_object()) throw std::invalid_argument("Parameters must be an object.");
		if(method.starts_with("growth.")) return Growth(method, params);
		if(method == "fitness.defaults") return Describe(FitnessTargets{});
		if(method == "fitness.evaluate") return Evaluate(params);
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
		for(auto method : {"growth.generate", "growth.shuffle", "growth.sample", "fitness.defaults", "fitness.evaluate", "fitness.profiles.list", "fitness.profiles.save"}) {
			if(!server.Register(method, [method](const Json& params) -> Rpc::Result {
				try {
					return Handle(method, params);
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
