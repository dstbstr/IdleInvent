#include <EconomyTool/Ui/ScenarioFiles.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <charconv>
#include <cmath>
#include <fstream>
#include <format>
#include <iterator>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace EconomyTool::Ui {
	namespace {
		constexpr int FileVersion = 1;

		void RequireObject(const json& value, std::string_view name) {
			if(!value.is_object()) throw std::invalid_argument(std::string(name) + " must be a JSON object.");
		}

		void RequireArray(const json& value, std::string_view name) {
			if(!value.is_array()) throw std::invalid_argument(std::string(name) + " must be a JSON array.");
		}

		json SerializeCurve(const GE::Curve& curve) {
			json thresholds = json::array();
			for(const auto& threshold : curve.Thresholds)
				thresholds.push_back({{"index", threshold.Index}, {"multiplier", threshold.Multiplier}});
			return {{"expression", curve.GetExpression()}, {"thresholds", std::move(thresholds)}};
		}

		GE::Curve DeserializeCurve(const json& value) {
			RequireObject(value, "Curve");
			RequireArray(value.at("thresholds"), "Curve thresholds");
			GE::Curve curve(value.at("expression").get<std::string>());
			for(const auto& threshold : value.at("thresholds")) {
				RequireObject(threshold, "Curve threshold");
				curve.Thresholds.push_back({threshold.at("index").get<s32>(), threshold.at("multiplier").get<double>()});
			}
			return curve;
		}

		json SerializeEconomy(const GE::Economy& economy) {
			json generators = json::array();
			for(const auto& generator : economy.Generators) {
				json costs = json::object();
				for(const auto& [resource, curve] : generator.Costs) costs[resource] = SerializeCurve(curve);
				json thresholds = json::array();
				for(const auto& threshold : generator.Thresholds)
					thresholds.push_back({{"index", threshold.Index}, {"incomeMultiplier", threshold.IncomeMultiplier}, {"speedMultiplier", threshold.SpeedMultiplier}, {"allGenerators", threshold.AllGenerators}});
				generators.push_back({
					{"name", generator.Name}, {"outputResource", generator.OutputResource},
					{"income", SerializeCurve(generator.Income)}, {"costs", std::move(costs)},
					{"timePerIncome", generator.TimePerIncome.count()},
					{"payoutIntervalMultiplier", SerializeCurve(generator.PayoutIntervalMultiplier)},
					{"thresholds", std::move(thresholds)}});
				if(!generator.Produces.empty()) generators.back()["produces"] = generator.Produces;
			}
			json result{{"name", economy.Name}, {"generators", std::move(generators)}};
			if(economy.IncomeTick) result["incomeTick"] = economy.IncomeTick->count();
			if(economy.Prestige) result["prestige"] = {{"type", "discrete"}, {"resource", economy.Prestige->Resource},
				{"requirement", economy.Prestige->Requirement}, {"bonusPerLevel", economy.Prestige->BonusPerLevel}};
			if(economy.Prestige && economy.Prestige->Compounding) result["prestige"]["compounding"] = true;
			if(economy.Click) result["click"] = {{"outputResource", economy.Click->OutputResource}, {"income", economy.Click->Income},
				{"costResource", economy.Click->CostResource}, {"cost", economy.Click->Cost}};
			if(economy.Click) {
				for(auto [name, thresholds] : {std::pair{"incomeThresholds", &economy.Click->IncomeThresholds}, {"costThresholds", &economy.Click->CostThresholds}}) {
					result["click"][name] = json::array();
					for(auto& threshold : *thresholds)
						result["click"][name].push_back({{"index", threshold.Index}, {"multiplier", threshold.Multiplier}});
				}
			}
			return result;
		}

		GE::Economy DeserializeEconomy(const json& snapshot) {
			auto& value = snapshot.at("economy");
			auto& inputs = snapshot.at("inputs");
			RequireObject(value, "Economy snapshot");
			RequireArray(value.at("generators"), "Economy generators");
			GE::Economy economy{.Name = value.at("name").get<std::string>()};
			if(value.contains("prestige") && inputs.contains("prestige") && !inputs.at("prestige").is_null())
				throw std::invalid_argument("Scenario inputs cannot override economy prestige.");
			auto& source = value.contains("prestige") ? value : inputs;
			if(source.contains("prestige") && !source.at("prestige").is_null()) {
				auto& rule = source.at("prestige");
				if(rule.value("type", value.contains("prestige") ? "" : "discrete") != "discrete")
					throw std::invalid_argument("Unsupported prestige type.");
				economy.Prestige = GE::PrestigeRule{rule.at("resource").get<std::string>(), rule.at("requirement").get<std::string>()};
				economy.Prestige->BonusPerLevel = rule.value("bonusPerLevel", 1.0);
				economy.Prestige->Compounding = rule.value("compounding", false);
			}
			if(value.contains("click") && !value.at("click").is_null()) {
				auto& click = value.at("click");
				economy.Click = GE::ClickRule{click.at("outputResource").get<std::string>(), click.at("income").get<std::string>(),
					click.at("costResource").get<std::string>(), click.at("cost").get<std::string>()};
				for(auto [name, thresholds] : {std::pair{"incomeThresholds", &economy.Click->IncomeThresholds}, {"costThresholds", &economy.Click->CostThresholds}}) {
					if(!click.contains(name)) continue;
					RequireArray(click.at(name), "Click thresholds");
					for(auto& threshold : click.at(name))
						thresholds->push_back({threshold.at("index").get<s32>(), threshold.at("multiplier").get<double>()});
				}
			}
			if(value.contains("incomeTick")) economy.IncomeTick = BaseTime{value.at("incomeTick").get<BaseTime::rep>()};
			for(const auto& item : value.at("generators")) {
				RequireObject(item, "Generator snapshot");
				RequireObject(item.at("costs"), "Generator costs");
				RequireArray(item.at("thresholds"), "Generator thresholds");
				GE::Generator generator{
					.Name = item.at("name").get<std::string>(),
					.OutputResource = item.at("outputResource").get<std::string>(),
					.Income = DeserializeCurve(item.at("income")),
					.TimePerIncome = BaseTime{item.at("timePerIncome").get<BaseTime::rep>()},
					.PayoutIntervalMultiplier = DeserializeCurve(item.at("payoutIntervalMultiplier"))};
				generator.Produces = item.value("produces", "");
				for(auto it = item.at("costs").begin(); it != item.at("costs").end(); ++it)
					generator.Costs.emplace(it.key(), DeserializeCurve(it.value()));
				for(const auto& threshold : item.at("thresholds")) {
					RequireObject(threshold, "Generator threshold");
					generator.Thresholds.push_back({threshold.at("index").get<s32>(), threshold.at("incomeMultiplier").get<double>(), threshold.at("speedMultiplier").get<double>(), threshold.value("allGenerators", false)});
				}
				economy.Generators.push_back(std::move(generator));
			}
			return economy;
		}

		std::string StrategyName(GE::StrategyKind strategy) {
			switch(strategy) {
				case GE::StrategyKind::Greedy: return "greedy";
				case GE::StrategyKind::Random: return "random";
				case GE::StrategyKind::Lookahead: return "lookahead";
				case GE::StrategyKind::Opportunist: return "opportunist";
				case GE::StrategyKind::ExtendedOpportunist: return "extended_opportunist";
				case GE::StrategyKind::Hybrid: return "hybrid";
				case GE::StrategyKind::MilestoneHybrid: return "milestone_hybrid";
				case GE::StrategyKind::PrestigeCycles: return "prestige_cycles";
				case GE::StrategyKind::AStar: return "astar";
			}
			throw std::invalid_argument("Unknown simulation strategy.");
		}

		GE::StrategyKind ParseStrategy(const std::string& value) {
			if(value == "greedy") return GE::StrategyKind::Greedy;
			if(value == "random") return GE::StrategyKind::Random;
			if(value == "lookahead") return GE::StrategyKind::Lookahead;
			if(value == "opportunist") return GE::StrategyKind::Opportunist;
			if(value == "extended_opportunist") return GE::StrategyKind::ExtendedOpportunist;
			if(value == "hybrid") return GE::StrategyKind::Hybrid;
			if(value == "milestone_hybrid") return GE::StrategyKind::MilestoneHybrid;
			if(value == "prestige_cycles") return GE::StrategyKind::PrestigeCycles;
			if(value == "astar") return GE::StrategyKind::AStar;
			throw std::invalid_argument("Unknown simulation strategy: " + value);
		}

		std::string GoalName(GE::SimulationGoal goal) {
			switch(goal) {
				case GE::SimulationGoal::TimeLimit: return "timeLimit";
				case GE::SimulationGoal::ResourceBalance: return "resourceBalance";
				case GE::SimulationGoal::ResourceIncome: return "resourceIncome";
			}
			throw std::invalid_argument("Unknown simulation goal.");
		}

		GE::SimulationGoal ParseGoal(const std::string& value) {
			if(value == "timeLimit") return GE::SimulationGoal::TimeLimit;
			if(value == "resourceBalance") return GE::SimulationGoal::ResourceBalance;
			if(value == "resourceIncome") return GE::SimulationGoal::ResourceIncome;
			throw std::invalid_argument("Unknown simulation goal: " + value);
		}

		std::string MeasureName(GE::TimeLimitMeasure measure) {
			return measure == GE::TimeLimitMeasure::Balance ? "balance" : "income";
		}

		// Records saved before the measure existed maximized income.
		GE::TimeLimitMeasure ParseMeasure(const json& value) {
			auto name = value.value("maximize", "income");
			if(name == "income") return GE::TimeLimitMeasure::Income;
			if(name == "balance") return GE::TimeLimitMeasure::Balance;
			throw std::invalid_argument("Unknown time limit measure: " + name);
		}

		std::string StopName(GE::SimulationStop stop) {
			switch(stop) {
				case GE::SimulationStop::ObjectiveReached: return "objectiveReached";
				case GE::SimulationStop::TimeLimit: return "timeLimit";
				case GE::SimulationStop::ActionLimit: return "actionLimit";
				case GE::SimulationStop::EventLimit: return "eventLimit";
				case GE::SimulationStop::Cancelled: return "cancelled";
			}
			throw std::invalid_argument("Unknown simulation stop reason.");
		}

		GE::SimulationStop ParseStop(const std::string& value) {
			if(value == "objectiveReached") return GE::SimulationStop::ObjectiveReached;
			if(value == "timeLimit") return GE::SimulationStop::TimeLimit;
			if(value == "actionLimit") return GE::SimulationStop::ActionLimit;
			if(value == "eventLimit") return GE::SimulationStop::EventLimit;
			if(value == "cancelled") return GE::SimulationStop::Cancelled;
			throw std::invalid_argument("Unknown simulation stop reason: " + value);
		}

		json SerializeInputs(const SimulationInputs& inputs) {
			json generators = json::array();
			for(const auto& generator : inputs.Generators)
				generators.push_back({{"count", generator.Count}, {"payoutElapsedSeconds", generator.PayoutElapsedSeconds}});
			return {{"goal", GoalName(inputs.Goal)}, {"timeLimitSeconds", inputs.TimeLimitSeconds},
				{"strategy", StrategyName(inputs.Strategy)}, {"seed", inputs.Seed}, {"lookaheadDepth", inputs.LookaheadDepth},
				{"maxActions", inputs.MaxActions}, {"maxEvents", inputs.MaxEvents}, {"balances", inputs.Balances},
				{"generators", std::move(generators)}, {"targets", inputs.Targets}, {"maximize", MeasureName(inputs.Maximize)}};
		}

		SimulationInputs DeserializeInputs(const json& value) {
			RequireObject(value, "Scenario inputs");
			RequireObject(value.at("balances"), "Starting balances");
			RequireArray(value.at("generators"), "Starting generators");
			RequireObject(value.at("targets"), "Scenario targets");
			SimulationInputs inputs{
				.Goal = ParseGoal(value.at("goal").get<std::string>()),
				.TimeLimitSeconds = value.at("timeLimitSeconds").get<double>(),
				.Strategy = ParseStrategy(value.at("strategy").get<std::string>()),
				.Seed = value.at("seed").get<std::uint64_t>(),
				.LookaheadDepth = value.at("lookaheadDepth").get<int>(),
				.MaxActions = value.at("maxActions").get<int>(),
				.MaxEvents = value.at("maxEvents").get<int>(),
				.Balances = value.at("balances").get<std::map<std::string, double>>(),
				.Targets = value.at("targets").get<std::map<std::string, double>>(),
				.Maximize = ParseMeasure(value)};
			for(const auto& generator : value.at("generators")) {
				RequireObject(generator, "Starting generator input");
				inputs.Generators.push_back({generator.at("count").get<int>(), generator.at("payoutElapsedSeconds").get<double>()});
			}
			return inputs;
		}

		json SerializeHillClimb(const std::optional<HillClimbStats>& stats) {
			if(!stats) return nullptr;
			json source = nullptr;
			if(stats->SourceActions) {
				source = json::array();
				for(auto& action : *stats->SourceActions)
					source.push_back({{"generatorIndex", action.GeneratorIndex}, {"elapsedMilliseconds", action.Elapsed.count()}});
			}
			return {{"evaluations", stats->Evaluations}, {"completedPasses", stats->CompletedPasses}, {"converged", stats->Converged},
				{"workers", stats->Execution.Workers}, {"batchSize", stats->Execution.BatchSize},
				{"mode", stats->Execution.Mode == GE::HillClimbMode::ForwardPass ? "forward_pass" : "hill_climb"}, {"maxPasses", stats->Execution.MaxPasses},
				{"maxRestarts", stats->Execution.MaxRestarts}, {"seed", stats->Execution.Seed}, {"restarts", stats->Restarts},
				{"sourceActions", std::move(source)}, {"sourceElapsedMilliseconds", stats->SourceElapsed.count()}};
		}

		std::optional<HillClimbStats> DeserializeHillClimb(const json& value) {
			if(value.is_null()) return std::nullopt;
			HillClimbStats stats{
				value.at("evaluations").get<size_t>(), value.at("completedPasses").get<size_t>(), value.at("converged").get<bool>(),
				{value.at("workers").get<size_t>(), value.at("batchSize").get<size_t>()}};
			auto mode = value.value("mode", std::string("hill_climb"));
			if(mode == "forward_pass") stats.Execution.Mode = GE::HillClimbMode::ForwardPass;
			else if(mode != "hill_climb") throw std::invalid_argument("Unknown saved purchase optimizer mode.");
			stats.Execution.MaxPasses = value.value("maxPasses", size_t{0});
			stats.Execution.MaxRestarts = value.value("maxRestarts", size_t{0});
			stats.Execution.Seed = value.value("seed", std::uint64_t{0});
			stats.Restarts = value.value("restarts", size_t{0});
			if(value.contains("sourceActions") && !value.at("sourceActions").is_null()) {
				RequireArray(value.at("sourceActions"), "Optimization source actions");
				stats.SourceActions.emplace();
				stats.SourceElapsed = BaseTime{value.at("sourceElapsedMilliseconds").get<BaseTime::rep>()};
				auto previous = ZeroTime;
				for(auto& action : value.at("sourceActions")) {
					auto elapsed = BaseTime{action.at("elapsedMilliseconds").get<BaseTime::rep>()};
					if(elapsed < previous || elapsed > stats.SourceElapsed) throw std::invalid_argument("Invalid optimization source timestamp.");
					stats.SourceActions->push_back({action.at("generatorIndex").get<size_t>(), elapsed});
					previous = elapsed;
				}
				if(stats.SourceElapsed < ZeroTime) throw std::invalid_argument("Invalid optimization source duration.");
			}
			return stats;
		}

		json SerializeHuman(const std::optional<HumanRun>& human) {
			if(!human) return nullptr;
			json stop = human->Stop ? json(StopName(*human->Stop)) : json(nullptr);
			json playlist = human->Playlist ? json{{"name", human->Playlist->Name}, {"itemId", human->Playlist->ItemId}} : json(nullptr);
			json result{{"purchases", human->Purchases}, {"elapsedMilliseconds", human->Elapsed.count()}, {"stop", std::move(stop)},
				{"playlist", std::move(playlist)}};
			if(human->ClickCount) result["clickCount"] = *human->ClickCount;
			if(!human->Score.empty()) result["score"] = human->Score;
			return result;
		}

		std::optional<HumanRun> DeserializeHuman(const json& value) {
			if(value.is_null()) return std::nullopt;
			RequireObject(value, "Human run");
			RequireArray(value.at("purchases"), "Human purchases");
			HumanRun human{.Purchases = value.at("purchases").get<std::vector<size_t>>(),
				.Elapsed = BaseTime{value.at("elapsedMilliseconds").get<BaseTime::rep>()}};
			if(value.contains("clickCount")) {
				auto& count = value.at("clickCount");
				if(!count.is_number_integer() || (!count.is_number_unsigned() && count.get<std::int64_t>() < 0))
					throw std::invalid_argument("Human click count must be a nonnegative integer.");
				human.ClickCount = count.get<size_t>();
			}
			if(value.contains("score")) {
				human.Score = value.at("score").get<std::map<std::string, double>>();
				for(auto& [resource, amount] : human.Score)
					if(!std::isfinite(amount) || amount < 0) throw std::invalid_argument("Human score must be finite and nonnegative.");
			}
			if(!value.at("stop").is_null()) human.Stop = ParseStop(value.at("stop").get<std::string>());
			if(value.contains("playlist") && !value.at("playlist").is_null()) {
				auto& playlist = value.at("playlist");
				auto& id = playlist.at("itemId");
				if(!id.is_number_integer() || id < 1 || id > std::numeric_limits<size_t>::max())
					throw std::invalid_argument("Invalid playlist item ID.");
				human.Playlist = PlaylistSource{playlist.at("name").get<std::string>(), id.get<size_t>()};
			}
			return human;
		}

		json SerializeWallet(const GE::Wallet& wallet) {
			json result = json::object();
			for(auto it = wallet.cbegin(); it != wallet.cend(); ++it) result[it->first] = it->second;
			return result;
		}

		GE::Wallet DeserializeWallet(const json& value) {
			GE::Wallet wallet;
			for(auto it = value.begin(); it != value.end(); ++it) wallet.AddBalance(it.key(), it.value().get<double>());
			return wallet;
		}

		json SerializeRun(const SimulationRun& run) {
			json generatorStates = json::array();
			for(const auto& generator : run.Result.FinalState.Generators) {
				generatorStates.push_back({{"count", generator.Count}, {"payoutElapsedMilliseconds", generator.PayoutElapsed.count()}});
				if(generator.Produced > 0) generatorStates.back()["produced"] = generator.Produced;
			}
			json actions = json::array();
			for(const auto& action : run.Result.Actions)
				actions.push_back({{"generatorIndex", action.GeneratorIndex}, {"elapsedMilliseconds", action.Elapsed.count()}});
			json samples = json::array();
			for(const auto& sample : run.Result.Samples) {
				json resources = json::object();
				for(const auto& [name, resource] : sample.Resources)
					resources[name] = {{"balance", resource.Balance}, {"income", resource.Income}};
				samples.push_back({{"elapsedMilliseconds", sample.Elapsed.count()}, {"resourceBalance", sample.ResourceBalance},
					{"resourceIncome", sample.ResourceIncome}, {"resources", std::move(resources)}});
			}
			json astar = nullptr;
			if(run.Result.AStar) {
				auto& stats = *run.Result.AStar;
				astar = {{"expanded", stats.Expanded}, {"generated", stats.Generated}, {"stored", stats.Stored},
					{"peakFrontier", stats.PeakFrontier}, {"pruned", stats.Pruned}, {"duplicates", stats.Duplicates},
					{"initialLowerBoundMilliseconds", stats.InitialLowerBound.count()}, {"lowerBoundMilliseconds", stats.LowerBound.count()},
					{"searchSeconds", stats.SearchSeconds}, {"optimal", stats.Optimal}, {"stop", stats.Stop}, {"neighbors", stats.Neighbors}};
			}
			return {{"version", FileVersion}, {"economy", SerializeEconomy(run.Economy)}, {"inputs", SerializeInputs(run.Inputs)},
				{"options", {{"goal", GoalName(run.Options.Goal)}, {"resource", run.Options.Resource}, {"target", run.Options.Target},
					{"timeLimitMilliseconds", run.Options.TimeLimit.count()}, {"maxActions", run.Options.MaxActions},
					{"maxEvents", run.Options.MaxEvents}, {"targets", run.Options.Targets},
					{"clickMode", run.Options.Clicking == GE::ClickMode::ThreePerSecond ? "three_per_second" : "unsupported"},
					{"maximize", MeasureName(run.Options.Maximize)}}},
				{"result", {{"stop", StopName(run.Result.Stop)}, {"finalResources", SerializeWallet(run.Result.FinalState.Resources)},
					{"finalGenerators", std::move(generatorStates)}, {"prestigeLevel", run.Result.FinalState.PrestigeLevel},
					{"clickUpgrades", run.Result.FinalState.ClickUpgrades}, {"clickPhase", run.Result.FinalState.ClickPhase}, {"elapsedMilliseconds", run.Result.Elapsed.count()},
					{"events", run.Result.Events}, {"actions", std::move(actions)}, {"samples", std::move(samples)}, {"astar", std::move(astar)}}},
				{"processingTimeTicks", run.ProcessingTime.count()}, {"hillClimb", SerializeHillClimb(run.HillClimb)},
				{"human", SerializeHuman(run.Human)}, {"selected", run.Selected}};
		}

		SimulationRun DeserializeRun(const json& value) {
			if(value.at("version").get<int>() != FileVersion) throw std::invalid_argument("Unsupported saved run version.");
			const auto& options = value.at("options");
			GE::SimulationOptions decodedOptions{
				.Goal = ParseGoal(options.at("goal").get<std::string>()),
				.Resource = options.at("resource").get<std::string>(),
				.Target = options.at("target").get<double>(),
				.TimeLimit = BaseTime{options.at("timeLimitMilliseconds").get<BaseTime::rep>()},
				.MaxActions = options.at("maxActions").get<size_t>(),
				.MaxEvents = options.at("maxEvents").get<size_t>(),
				.Targets = options.at("targets").get<std::map<std::string, double>>()};
			decodedOptions.Maximize = ParseMeasure(options);
			const auto& result = value.at("result");
			GE::SimulationState finalState{.Resources = DeserializeWallet(result.at("finalResources"))};
			finalState.PrestigeLevel = result.value("prestigeLevel", size_t{0});
			finalState.ClickUpgrades = result.value("clickUpgrades", size_t{0});
			finalState.ClickPhase = result.value("clickPhase", 0u);
			for(const auto& generator : result.at("finalGenerators"))
				finalState.Generators.push_back({generator.at("count").get<size_t>(), BaseTime{generator.at("payoutElapsedMilliseconds").get<BaseTime::rep>()},
					generator.value("produced", 0.0)});
			GE::EventSimulationResult decodedResult{
				.Stop = ParseStop(result.at("stop").get<std::string>()),
				.FinalState = std::move(finalState),
				.Elapsed = BaseTime{result.at("elapsedMilliseconds").get<BaseTime::rep>()},
				.Events = result.at("events").get<size_t>()};
			if(result.contains("astar") && !result.at("astar").is_null()) {
				auto& stats = result.at("astar");
				decodedResult.AStar = GE::AStarStats{
					.Expanded = stats.at("expanded").get<size_t>(), .Generated = stats.at("generated").get<size_t>(),
					.Stored = stats.at("stored").get<size_t>(), .PeakFrontier = stats.at("peakFrontier").get<size_t>(),
					.Pruned = stats.at("pruned").get<size_t>(), .Duplicates = stats.at("duplicates").get<size_t>(),
					.InitialLowerBound = BaseTime{stats.at("initialLowerBoundMilliseconds").get<BaseTime::rep>()},
					.LowerBound = BaseTime{stats.at("lowerBoundMilliseconds").get<BaseTime::rep>()},
					.SearchSeconds = stats.at("searchSeconds").get<double>(), .Optimal = stats.at("optimal").get<bool>(),
					.Stop = stats.at("stop").get<std::string>(), .Neighbors = stats.value("neighbors", size_t{0})};
			}
			for(const auto& action : result.at("actions"))
				decodedResult.Actions.push_back({action.at("generatorIndex").get<size_t>(), BaseTime{action.at("elapsedMilliseconds").get<BaseTime::rep>()}});
			for(const auto& sample : result.at("samples")) {
				GE::EventSimulationSample decodedSample{
					.Elapsed = BaseTime{sample.at("elapsedMilliseconds").get<BaseTime::rep>()},
					.ResourceBalance = sample.at("resourceBalance").get<double>(),
					.ResourceIncome = sample.at("resourceIncome").get<double>()};
				for(auto it = sample.at("resources").begin(); it != sample.at("resources").end(); ++it)
					decodedSample.Resources.emplace(it.key(), GE::ResourceSample{it.value().at("balance").get<double>(), it.value().at("income").get<double>()});
				decodedResult.Samples.push_back(std::move(decodedSample));
			}
			if(decodedResult.Stop == GE::SimulationStop::Cancelled) throw std::invalid_argument("Cancelled runs cannot be saved.");
			auto inputs = DeserializeInputs(value.at("inputs"));
			auto economy = DeserializeEconomy(value);
			auto clickMode = options.value("clickMode", economy.Click ? "three_per_second" : "unsupported");
			if(clickMode == "three_per_second") decodedOptions.Clicking = GE::ClickMode::ThreePerSecond;
			else if(clickMode != "unsupported") throw std::invalid_argument("Unknown saved click mode.");
			if(economy.Prestige) {
				decodedOptions.PrestigeResetBalances = inputs.Balances;
				for(auto& generator : inputs.Generators) {
					if(generator.Count < 0) throw std::invalid_argument("Negative prestige reset count.");
					decodedOptions.PrestigeResetCounts.push_back(static_cast<size_t>(generator.Count));
				}
			}
			return SimulationRun{
				.Economy = std::move(economy), .Inputs = std::move(inputs),
				.Options = std::move(decodedOptions), .Result = std::move(decodedResult),
				.ProcessingTime = std::chrono::steady_clock::duration{value.at("processingTimeTicks").get<std::chrono::steady_clock::duration::rep>()},
				.HillClimb = DeserializeHillClimb(value.at("hillClimb")),
				.Human = value.contains("human") ? DeserializeHuman(value.at("human")) : std::nullopt,
				.Selected = value.at("selected").get<bool>()};
		}

		void ValidateScenario(const Scenario& scenario) {
			if(scenario.Inputs.Generators.size() != scenario.Economy.Generators.size())
				throw std::invalid_argument("Scenario starting generator count must match its economy.");
			if(scenario.Economy.Prestige) {
				auto prepared = PrepareSimulation(scenario.Economy, scenario.Inputs);
				if(!prepared) throw std::invalid_argument(prepared.error());
			}
		}

		Scenario DeserializeScenario(const json& value) {
			RequireObject(value, "Scenario record");
			if(value.at("version").get<int>() != FileVersion) throw std::invalid_argument("Unsupported saved scenario version.");
			Scenario scenario{value.at("name").get<std::string>(), DeserializeEconomy(value), DeserializeInputs(value.at("inputs"))};
			scenario.LegacyPrestigeSnapshot = scenario.Economy.Prestige && (!value.at("economy").contains("prestige") || value.value("legacyPrestigeSnapshot", false));
			ValidateScenario(scenario);
			return scenario;
		}

		json SerializeScenario(const Scenario& scenario) {
			ValidateScenario(scenario);
			json result{{"version", FileVersion}, {"name", scenario.Name}, {"economy", SerializeEconomy(scenario.Economy)}, {"inputs", SerializeInputs(scenario.Inputs)}};
			if(scenario.LegacyPrestigeSnapshot) result["legacyPrestigeSnapshot"] = true;
			return result;
		}

		std::string ToText(const json& value) { return value.dump(2) + "\n"; }

		json ReadJson(const fs::path& path) {
			std::ifstream stream(path, std::ios::binary);
			if(!stream) throw std::runtime_error("Failed to open saved record: " + path.string());
			std::string content((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
			stream.close();
			if(stream.bad()) throw std::runtime_error("Failed to read saved record: " + path.string());
			auto value = json::parse(content, nullptr, false);
			if(value.is_discarded()) throw std::invalid_argument("Malformed JSON record: " + path.string());
			return value;
		}

		void WriteAtomically(const fs::path& path, const std::string& content, bool replace) {
			auto temporary = path;
			temporary += ".tmp";
			if(fs::exists(temporary)) throw std::runtime_error("Temporary file already exists: " + temporary.string());
			try {
				std::ofstream stream(temporary, std::ios::binary);
				if(!stream) throw std::runtime_error("Failed to open temporary file: " + temporary.string());
				stream.write(content.data(), static_cast<std::streamsize>(content.size()));
				stream.flush();
				stream.close();
				if(!stream) throw std::runtime_error("Failed to write temporary file: " + temporary.string());
				auto flags = replace ? MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH : MOVEFILE_WRITE_THROUGH;
				if(!MoveFileExW(temporary.c_str(), path.c_str(), flags))
					throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Failed to save " + path.string());
			} catch(const std::exception& e) {
				std::error_code cleanupError;
				fs::remove(temporary, cleanupError);
				if(cleanupError) throw std::runtime_error(std::string(e.what()) + "; failed to remove " + temporary.string() + ": " + cleanupError.message());
				throw;
			}
		}

		bool ParseId(const std::string& name, size_t& id) {
			if(name.empty()) return false;
			auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), id);
			return error == std::errc{} && end == name.data() + name.size() && name == std::to_string(id);
		}

		template<typename TEntry, typename TDeserializer>
		std::map<size_t, TEntry> ListRecords(const fs::path& directory, const std::string& prefix, const std::string& extension, TDeserializer deserialize) {
			std::map<size_t, TEntry> entries;
			if(!fs::exists(directory)) return entries;
			for(const auto& file : fs::directory_iterator(directory)) {
				if(!file.is_regular_file() || file.path().extension() != extension) continue;
				auto stem = file.path().stem().string();
				if(!stem.starts_with(prefix)) continue;
				size_t id{};
				if(!ParseId(stem.substr(prefix.size()), id)) continue;
				auto& entry = entries[id];
				try {
					entry.Value = deserialize(ReadJson(file.path()));
				} catch(const std::exception& error) {
					entry.Error = error.what();
				}
			}
			return entries;
		}

		size_t NextId(const std::map<size_t, ScenarioEntry>& entries) {
			if(entries.empty()) return 1;
			if(entries.rbegin()->first == std::numeric_limits<size_t>::max()) throw std::overflow_error("No scenario IDs remain.");
			return entries.rbegin()->first + 1;
		}

		size_t NextRunId(const std::map<size_t, SavedRunEntry>& entries) {
			if(entries.empty()) return 1;
			if(entries.rbegin()->first == std::numeric_limits<size_t>::max()) throw std::overflow_error("No run IDs remain.");
			return entries.rbegin()->first + 1;
		}

		void ValidateRun(const Scenario& scenario, const SimulationRun& run) {
			if(SerializeEconomy(scenario.Economy) != SerializeEconomy(run.Economy))
				throw std::invalid_argument("Saved run economy does not match its scenario.");
			if(!SameScenarioSettings(scenario.Inputs, run.Inputs))
				throw std::invalid_argument("Saved run settings do not match its scenario.");
			if(run.Inputs.Generators.size() != run.Economy.Generators.size())
				throw std::invalid_argument("Saved run starting generator count does not match its economy.");
			if(run.Inputs.MaxActions <= 0 || run.Inputs.MaxEvents <= 0 || run.Options.MaxActions != static_cast<size_t>(run.Inputs.MaxActions) || run.Options.MaxEvents != static_cast<size_t>(run.Inputs.MaxEvents))
				throw std::invalid_argument("Saved run action or event limits do not match its inputs.");
			if(run.Options.Goal != run.Inputs.Goal || run.Options.Maximize != run.Inputs.Maximize || run.Options.Targets != run.Inputs.Targets || !run.Options.Resource.empty() || run.Options.Target != 0)
				throw std::invalid_argument("Saved run options do not match its inputs.");
			if(run.Options.Clicking != (run.Economy.Click ? GE::ClickMode::ThreePerSecond : GE::ClickMode::Unsupported))
				throw std::invalid_argument("Saved click mode does not match the economy.");
			if(run.Economy.Prestige) {
				auto prepared = PrepareSimulation(run.Economy, run.Inputs);
				if(!prepared) throw std::invalid_argument(prepared.error());
				if(prepared->second.PrestigeResetCounts != run.Options.PrestigeResetCounts
					|| prepared->second.PrestigeResetBalances != run.Options.PrestigeResetBalances)
					throw std::invalid_argument("Saved prestige reset state does not match inputs.");
			}
			auto milliseconds = run.Inputs.TimeLimitSeconds * static_cast<double>(OneSecond.count());
			if(!std::isfinite(milliseconds) || milliseconds < 0 || milliseconds >= static_cast<double>(std::numeric_limits<BaseTime::rep>::max()) ||
				run.Options.TimeLimit.count() != static_cast<BaseTime::rep>(milliseconds))
				throw std::invalid_argument("Saved run time limit does not match its inputs.");

			if(run.Human) {
				if(run.Human->Playlist && (!run.Human->Playlist->ItemId ||
					run.Human->Playlist->Name.find_first_not_of(" \t\r\n") == std::string::npos ||
					run.Human->Playlist->Name.find('\0') != std::string::npos))
					throw std::invalid_argument("Invalid playlist provenance.");
				if(run.Human->Elapsed < ZeroTime || run.Human->Elapsed > run.Options.TimeLimit || run.Human->Purchases.size() > run.Options.MaxActions || run.Human->Stop == GE::SimulationStop::Cancelled)
					throw std::invalid_argument("Invalid human run metadata.");
				for(auto index : run.Human->Purchases)
					if(!run.Economy.ValidAction(index)) throw std::invalid_argument("Human run references an unknown action.");
			}
			std::vector<size_t> expectedCounts;
			expectedCounts.reserve(run.Inputs.Generators.size());
			for(const auto& generator : run.Inputs.Generators) {
				if(generator.Count < 0) throw std::invalid_argument("Saved run has a negative starting generator count.");
				expectedCounts.push_back(static_cast<size_t>(generator.Count));
			}
			size_t prestigeLevel = 0;
			size_t clickUpgrades = 0;
			for(const auto& action : run.Result.Actions) {
				if(action.GeneratorIndex == expectedCounts.size() && run.Economy.Prestige) {
					++prestigeLevel;
					expectedCounts = run.Options.PrestigeResetCounts;
					clickUpgrades = 0;
					continue;
				}
				if(action.GeneratorIndex == expectedCounts.size() + 1 && run.Economy.Click) {
					if(clickUpgrades == std::numeric_limits<size_t>::max()) throw std::invalid_argument("Saved click upgrade count overflows.");
					++clickUpgrades;
					continue;
				}
				if(action.GeneratorIndex >= expectedCounts.size()) throw std::invalid_argument("Saved run action references an unknown generator.");
				if(expectedCounts[action.GeneratorIndex] == std::numeric_limits<size_t>::max()) throw std::invalid_argument("Saved run generator count overflows.");
				++expectedCounts[action.GeneratorIndex];
			}
			if(run.Result.FinalState.PrestigeLevel != prestigeLevel) throw std::invalid_argument("Saved prestige level does not match actions.");
			if(run.Result.FinalState.ClickUpgrades != clickUpgrades || run.Result.FinalState.ClickPhase >= 1000 ||
				(!run.Economy.Click && run.Result.FinalState.ClickPhase != 0))
				throw std::invalid_argument("Saved click state does not match actions.");
			if(run.Result.FinalState.Generators.size() != expectedCounts.size())
				throw std::invalid_argument("Saved run final generator count does not match its economy.");
			for(size_t i = 0; i < expectedCounts.size(); ++i)
				if(run.Result.FinalState.Generators[i].Count != expectedCounts[i])
					throw std::invalid_argument("Saved run final generator counts do not match its actions.");
			if(run.Result.Samples.empty()) throw std::invalid_argument("Saved run has no samples.");
			std::set<std::string> expectedResources;
			for(const auto& [resource, target] : run.Options.Targets) expectedResources.insert(resource);
			if(run.Economy.Click) {
				expectedResources.insert(run.Economy.Click->OutputResource);
				expectedResources.insert(run.Economy.Click->CostResource);
			}
			for(const auto& sample : run.Result.Samples) {
				std::set<std::string> actualResources;
				for(const auto& [resource, values] : sample.Resources) actualResources.insert(resource);
				if(actualResources != expectedResources) throw std::invalid_argument("Saved run sample resource keys do not match its targets.");
			}
		}

		void ValidateFeedback(const PlaytestFeedback& feedback) {
			for(auto rating : {feedback.Fun, feedback.PacingSatisfaction, feedback.Difficulty, feedback.PacingSpeed})
				if(rating && (!std::isfinite(*rating) || *rating < 0 || *rating > 1))
					throw std::invalid_argument("Playtest ratings must be finite numbers from 0 to 1.");
			if(!feedback.Fun && !feedback.PacingSatisfaction && !feedback.Difficulty && !feedback.PacingSpeed &&
				feedback.Notes.find_first_not_of(" \t\r\n") == std::string::npos)
				throw std::invalid_argument("Enter at least one rating or a note.");
			if(feedback.Participant.find('\0') != std::string::npos || feedback.Notes.find('\0') != std::string::npos)
				throw std::invalid_argument("Playtest text cannot contain null characters.");
		}

		PlaytestAssessment DeserializeFeedback(const json& value) {
			RequireObject(value, "Playtest assessment");
			auto legacy = value.at("version") == 1;
			if(legacy ? value.at("scalePoints") != 7 : value.at("version") != 2 || value.at("scale") != "unit_interval")
				throw std::invalid_argument("Unsupported playtest assessment version or scale.");
			auto rating = [&](const char* key) -> std::optional<double> {
				auto& item = value.at(key);
				if(item.is_null()) return {};
				if(legacy) {
					if(!item.is_number_integer() || item < 1 || item > 7)
						throw std::invalid_argument("Legacy playtest ratings must be integers from 1 to 7.");
					return (item.get<double>() - 1) / 6;
				}
				if(!item.is_number()) throw std::invalid_argument("Playtest ratings must be numbers.");
				return item.get<double>();
			};
			for(auto key : {"scenarioId", "runId"})
				if(!value.at(key).is_number_integer() || value.at(key) < 1 || value.at(key) > std::numeric_limits<size_t>::max())
					throw std::invalid_argument("Invalid playtest source ID.");
			PlaytestAssessment result{value.at("scenarioId").get<size_t>(), value.at("runId").get<size_t>(),
				value.at("recordedAt").get<std::string>(),
				{rating("fun"), rating("pacingSatisfaction"), rating("difficulty"), rating("pacingSpeed"),
					value.at("participant").get<std::string>(), value.at("notes").get<std::string>()},
				DeserializeRun(value.at("run"))};
			ValidateFeedback(result.Feedback);
			if(result.RecordedAt.empty()) throw std::invalid_argument("Playtest assessment has no timestamp.");
			if(!result.Run.Human || result.Run.HillClimb)
				throw std::invalid_argument("Playtest feedback requires a human playthrough, not an AI or optimized run.");
			ValidateRun(Scenario{"", result.Run.Economy, result.Run.Inputs}, result.Run);
			return result;
		}
	}

	ScenarioFiles::ScenarioFiles(fs::path root, std::optional<size_t> variation) : m_Root(std::move(root)), m_Variation(variation) {}

	fs::path ScenarioFiles::EconomyPath(size_t economyId) const {
		return EconomyFiles(m_Root).Directory(economyId, m_Variation);
	}
	fs::path ScenarioFiles::ScenarioPath(size_t economyId, size_t scenarioId) const { return EconomyPath(economyId) / std::to_string(scenarioId); }
	fs::path ScenarioFiles::RunDirectory(size_t economyId, size_t scenarioId) const { return ScenarioPath(economyId, scenarioId) / "runs"; }

	std::map<size_t, ScenarioEntry> ScenarioFiles::ListScenarios(size_t economyId) const {
		std::map<size_t, ScenarioEntry> entries;
		auto directory = EconomyPath(economyId);
		if(!fs::exists(directory)) return entries;
		for(const auto& item : fs::directory_iterator(directory)) {
			if(!item.is_directory()) continue;
			size_t id{};
			if(!ParseId(item.path().filename().string(), id)) continue;
			auto& entry = entries[id];
			try {
				auto path = item.path() / "scenario.json";
				entry.Value = DeserializeScenario(ReadJson(path));
			} catch(const std::exception& error) {
				entry.Error = error.what();
			}
		}
		return entries;
	}

	size_t ScenarioFiles::CreateScenario(size_t economyId, const Scenario& scenario) const {
		auto id = NextId(ListScenarios(economyId));
		auto document = SerializeScenario(scenario);
		auto data = ToText(document);
		DeserializeScenario(json::parse(data));
		fs::create_directories(EconomyPath(economyId));
		auto directory = ScenarioPath(economyId, id);
		if(!fs::create_directory(directory)) throw std::runtime_error("Scenario already exists: " + directory.string());
		try {
			WriteAtomically(directory / "scenario.json", data, false);
		} catch(const std::exception& error) {
			std::error_code cleanupError;
			fs::remove(directory, cleanupError);
			if(cleanupError) throw std::runtime_error(std::string(error.what()) + "; failed to remove " + directory.string() + ": " + cleanupError.message());
			throw;
		}
		return id;
	}

	SaveOutcome ScenarioFiles::SaveScenario(size_t economyId, size_t scenarioId, const Scenario& scenario) const {
		ValidateScenario(scenario);
		auto path = ScenarioPath(economyId, scenarioId) / "scenario.json";
		if(!fs::is_regular_file(path)) throw std::runtime_error("Scenario does not exist: " + path.string());
		auto existing = DeserializeScenario(ReadJson(path));
		auto data = ToText(SerializeScenario(scenario));
		DeserializeScenario(json::parse(data));
		bool invalidateRuns = !SameScenarioSettings(existing.Inputs, scenario.Inputs) || SerializeEconomy(existing.Economy) != SerializeEconomy(scenario.Economy);
		if(!invalidateRuns) {
			WriteAtomically(path, data, true);
			return {true, {}};
		}

		auto runs = RunDirectory(economyId, scenarioId);
		auto backup = ScenarioPath(economyId, scenarioId) / "runs.invalidated";
		if(fs::exists(backup)) throw std::runtime_error("Invalidated runs backup already exists: " + backup.string());
		bool staged = false;
		if(fs::exists(runs)) {
			if(!MoveFileExW(runs.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH))
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Failed to stage saved runs " + runs.string());
			staged = true;
		}
		try {
			WriteAtomically(path, data, true);
		} catch(const std::exception& error) {
			if(staged && !MoveFileExW(backup.c_str(), runs.c_str(), MOVEFILE_WRITE_THROUGH))
				throw std::runtime_error(std::string(error.what()) + "; failed to restore saved runs: " + std::system_category().message(static_cast<int>(GetLastError())));
			throw;
		}
		if(staged) {
			std::error_code cleanupError;
			fs::remove_all(backup, cleanupError);
			if(cleanupError) return {true, "Scenario was saved, but failed to delete invalidated runs " + backup.string() + ": " + cleanupError.message()};
		}
		return {true, {}};
	}

	void ScenarioFiles::DeleteScenario(size_t economyId, size_t scenarioId) const {
		auto path = ScenarioPath(economyId, scenarioId);
		std::error_code error;
		auto removed = fs::remove_all(path, error);
		if(error) throw std::filesystem::filesystem_error("Failed to delete scenario", path, error);
		if(removed == 0) throw std::runtime_error("Scenario does not exist: " + path.string());
	}

	std::map<size_t, SavedRunEntry> ScenarioFiles::ListRuns(size_t economyId, size_t scenarioId) const {
		auto entries = ListRecords<SavedRunEntry>(RunDirectory(economyId, scenarioId), "run_", ".json", DeserializeRun);
		auto scenarios = ListScenarios(economyId);
		auto owner = scenarios.find(scenarioId);
		for(auto& [id, entry] : entries) {
			if(!entry.Value) continue;
			try {
				if(owner == scenarios.end() || !owner->second.Value) throw std::invalid_argument("Owning scenario is missing or malformed.");
				ValidateRun(*owner->second.Value, *entry.Value);
			} catch(const std::exception& error) {
				entry.Value.reset();
				entry.Error = error.what();
			}
		}
		return entries;
	}

	size_t ScenarioFiles::SaveRun(size_t economyId, size_t scenarioId, const SimulationRun& run) const {
		if(run.Result.Stop == GE::SimulationStop::Cancelled) throw std::invalid_argument("Cancelled runs cannot be saved.");
		auto scenarios = ListScenarios(economyId);
		auto owner = scenarios.find(scenarioId);
		if(owner == scenarios.end() || !owner->second.Value) throw std::runtime_error("Owning scenario is missing or malformed.");
		ValidateRun(*owner->second.Value, run);
		auto id = NextRunId(ListRuns(economyId, scenarioId));
		auto data = ToText(SerializeRun(run));
		auto decoded = DeserializeRun(json::parse(data));
		ValidateRun(*owner->second.Value, decoded);
		auto directory = RunDirectory(economyId, scenarioId);
		fs::create_directories(directory);
		auto path = directory / ("run_" + std::to_string(id) + ".json");
		WriteAtomically(path, data, false);
		return id;
	}

	void ScenarioFiles::DeleteRun(size_t economyId, size_t scenarioId, size_t runId) const {
		auto path = RunDirectory(economyId, scenarioId) / ("run_" + std::to_string(runId) + ".json");
		std::error_code error;
		if(!fs::remove(path, error)) {
			if(error) throw fs::filesystem_error("Failed to delete saved run", path, error);
			throw std::runtime_error("Saved run does not exist: " + path.string());
		}
	}

	std::map<size_t, PlaytestAssessmentEntry> ScenarioFiles::ListFeedback(size_t economyId) const {
		return ListRecords<PlaytestAssessmentEntry>(EconomyPath(economyId) / "feedback", "feedback_", ".json", DeserializeFeedback);
	}

	size_t ScenarioFiles::SaveFeedback(size_t economyId, size_t scenarioId, size_t runId, const PlaytestFeedback& feedback) const {
		ValidateFeedback(feedback);
		auto runs = ListRuns(economyId, scenarioId);
		auto found = runs.find(runId);
		if(found == runs.end() || !found->second.Value) throw std::invalid_argument("The selected saved human run is missing or unreadable.");
		auto& run = *found->second.Value;
		if(!run.Human || run.HillClimb)
			throw std::invalid_argument("Playtest feedback requires a human playthrough, not an AI or optimized run.");
		auto entries = ListFeedback(economyId);
		if(!entries.empty() && entries.rbegin()->first == std::numeric_limits<size_t>::max())
			throw std::overflow_error("No playtest assessment IDs remain.");
		auto id = entries.empty() ? 1 : entries.rbegin()->first + 1;
		auto rating = [](std::optional<double> value) { return value ? json(*value) : json(nullptr); };
		auto recordedAt = std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now()));
		json record{{"version", 2}, {"scale", "unit_interval"}, {"scenarioId", scenarioId}, {"runId", runId},
			{"recordedAt", recordedAt}, {"participant", feedback.Participant}, {"notes", feedback.Notes},
			{"fun", rating(feedback.Fun)}, {"pacingSatisfaction", rating(feedback.PacingSatisfaction)},
			{"difficulty", rating(feedback.Difficulty)}, {"pacingSpeed", rating(feedback.PacingSpeed)}, {"run", SerializeRun(run)}};
		auto data = ToText(record);
		DeserializeFeedback(json::parse(data));
		auto directory = EconomyPath(economyId) / "feedback";
		fs::create_directories(directory);
		WriteAtomically(directory / ("feedback_" + std::to_string(id) + ".json"), data, false);
		return id;
	}
}
