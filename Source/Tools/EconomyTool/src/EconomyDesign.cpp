#include <EconomyTool/EconomyDesign.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <format>
#include <limits>
#include <system_error>

namespace {
	using namespace EconomyTool;
	using Json = nlohmann::json;

	constexpr std::array ObjectiveNames{"reach_balance", "reach_income", "most_balance", "most_income"};

	std::expected<void, std::string> Validate(const EconomyDesign& design) {
		if(design.Name.find_first_not_of(" \t\r\n") == std::string::npos)
			return std::unexpected("Enter an economy name.");
		if(!std::isfinite(design.Goal) || design.Goal <= 0)
			return std::unexpected("Target balance must be positive and finite.");
		if(!std::isfinite(design.IncomeGoal) || design.IncomeGoal <= 0)
			return std::unexpected("Target income must be positive and finite.");
		if(std::ranges::find(BuiltInEconomyTemplates(), design.Template, &EconomyTemplate::Id) == BuiltInEconomyTemplates().end())
			return std::unexpected("Unknown economy template: " + design.Template);
		if(static_cast<size_t>(design.Objective) >= ObjectiveNames.size())
			return std::unexpected("Unknown objective.");
		if(design.PlayTimeMinutes < 1 || design.SearchTimeSeconds < 1 || design.Candidates < 1 || design.Candidates > 5)
			return std::unexpected("Times must be positive; keep between 1 and 5 candidates.");
		for(auto value : {design.Prestige, design.Milestones, design.Clicking, design.Waiting, design.ProgressionConsistency})
			if(!std::isfinite(value) || value < 0 || value > 100)
				return std::unexpected("Experience parameters must be within [0, 100].");
		if(!(design.PaceMinimum >= 0 && design.PaceMinimum <= design.PaceMaximum && design.PaceMaximum > 0
			&& std::isfinite(design.PaceMaximum) && design.PaceSeconds > 0 && std::isfinite(design.PaceSeconds)))
			return std::unexpected("Purchase pace needs an ordered, positive range and time unit.");
		if(!(design.PayoutSeconds >= 0.5 && design.PayoutSeconds <= 10))
			return std::unexpected("Payout speed must be within [0.5, 10] seconds.");
		if(design.TargetMatch && (!std::isfinite(*design.TargetMatch) || *design.TargetMatch <= 0 || *design.TargetMatch > 1))
			return std::unexpected("Target match must be within (0, 1].");
		if(!(design.Diversity >= 0 && design.Diversity <= 1))
			return std::unexpected("Diversity must be within [0, 1].");
		if(design.Generators < 0 || design.Generators > 10000)
			return std::unexpected("Generator count must be within [0, 10000].");
		if(design.Workers < 0) return std::unexpected("Workers must be nonnegative; zero selects automatically.");
		return {};
	}

	// Tiers span from the template's first cost to a fraction of the goal, and pay back more slowly than earlier ones.
	std::expected<void, std::string> SetGeneratorCount(GE::Economy& economy, int count, double goal) {
		auto first = economy.Generators.front();
		if(!first.Produces.empty()) return std::unexpected("Generator counts are only supported for single-resource templates.");
		auto resource = first.OutputResource;
		auto top = std::max(goal / 2500, 10 * std::pow(1.1, count - 1));
		economy.Generators.clear();
		for(int i = 0; i < count; ++i) {
			auto position = count > 1 ? static_cast<double>(i) / (count - 1) : 0.0;
			auto cost = 10 * std::pow(top / 10, position);
			auto generator = first;
			generator.Name = "Tier " + std::to_string(i + 1);
			generator.Income.SetExpression(std::format("{:.6f} * x", cost / (10 * std::pow(4.0, position))));
			generator.Costs.at(resource).SetExpression(std::format("{:.6f} * 1.15 ^ x", cost));
			economy.Generators.push_back(std::move(generator));
		}
		return {};
	}

	// Zero up to ten minutes, one from ten hours.
	double LongPlay(int minutes) {
		return std::clamp(std::log(std::max(1, minutes) / 10.0) / std::log(60.0), 0.0, 1.0);
	}

	// Powers of ten a run grows past its top tier's cost without stretching, fitted to simulated ten-hour designs.
	double NaturalGrowth(const GE::Economy& economy, double milestones) {
		if(economy.ProducesGenerators()) return 17;
		auto tiers = 7 + 5 * std::log2(std::clamp(static_cast<double>(economy.Generators.size()) / 5, 1.0, 4.0));
		return tiers + 10 * std::max(0.0, 1 - milestones / 0.75);
	}

	// How far timed designs with prestige grow past the built-in templates, in powers of ten per reset.
	struct GrowthStretch { double Bonus{}, Requirement{}; };

	// Anything the goal needs beyond natural growth comes from spreading out tier costs and from prestige.
	// Tier income grows only by the part prestige doesn't provide: if it kept up with costs, each reset would
	// also speed up the next one, until whole cycles lasted seconds.
	GrowthStretch StretchGrowth(GE::Economy& economy, double goal, double resets, double milestones) {
		constexpr double PurchasesPerStretch = 200;
		constexpr double PrestigeShare = 0.9;
		auto cost = [](GE::Generator& generator) -> GE::Curve& { return generator.Costs.begin()->second; };
		auto top = 0.0;
		for(auto& generator : economy.Generators) top = std::max(top, cost(generator).Evaluate({{"x", 0}}));
		auto extra = std::log10(goal) - std::log10(top) - NaturalGrowth(economy, milestones);
		if(!economy.Prestige || !(extra > 0)) return {};
		// Producers make generators rather than money, so only prestige can grow a chain's income.
		auto share = economy.ProducesGenerators() ? 1.0 : PrestigeShare;
		auto last = static_cast<double>(std::max(size_t{1}, economy.Generators.size() - 1));
		auto scaled = [](const std::string& expression, double power) {
			return power > 0 ? "(" + expression + ") * " + std::format("{:.6f}", std::pow(10, power)) : expression;
		};
		for(size_t i = 0; i < economy.Generators.size(); ++i) {
			auto& generator = economy.Generators[i];
			auto tier = extra * static_cast<double>(i) / last;
			generator.Income.SetExpression(scaled(generator.Income.GetExpression(), tier * (1 - share)));
			auto& curve = cost(generator);
			auto first = curve.Evaluate({{"x", 0}}), base = curve.Evaluate({{"x", 1}}) / first;
			// Steeper costs keep each cycle from needing hundreds more purchases than the last.
			if(base > 1 && std::abs(curve.Evaluate({{"x", 2}}) / (first * base * base) - 1) < 1e-6)
				curve.SetExpression(std::format("{:.6f} * {:.6f} ^ x", first * std::pow(10, tier), base * std::pow(10, extra / PurchasesPerStretch)));
			else curve.SetExpression(scaled(curve.GetExpression(), tier));
		}
		return {extra * share / resets, extra / resets};
	}
}

namespace EconomyTool {
	std::string_view DesignObjectiveName(DesignObjective objective) {
		return ObjectiveNames.at(static_cast<size_t>(objective));
	}

	DesignObjective ParseDesignObjective(std::string_view name) {
		auto found = std::ranges::find(ObjectiveNames, name);
		if(found == ObjectiveNames.end()) throw std::invalid_argument("Unknown design objective: " + std::string(name));
		return static_cast<DesignObjective>(found - ObjectiveNames.begin());
	}

	std::pair<double, double> DefaultPurchasePace(int playMinutes) {
		// Eases from 10-60 per minute at ten minutes to 1-10 at ten hours.
		auto length = LongPlay(playMinutes);
		return {std::round(10 * std::pow(0.1, length)), std::round(60 * std::pow(1.0 / 6, length))};
	}

	void EconomyDesign::SetPlayTime(int minutes) {
		if(PaceSeconds == 60 && std::pair{PaceMinimum, PaceMaximum} == DefaultPurchasePace(PlayTimeMinutes))
			std::tie(PaceMinimum, PaceMaximum) = DefaultPurchasePace(minutes);
		PlayTimeMinutes = minutes;
	}

	std::expected<EconomyDesignSetup, std::string> PrepareEconomyDesign(const EconomyDesign& design, const GE::Economy* startingPoint) {
		if(auto valid = Validate(design); !valid) return std::unexpected(valid.error());
		auto seed = startingPoint ? std::expected<GE::Economy, std::string>{*startingPoint}
			: std::ranges::find(BuiltInEconomyTemplates(), design.Template, &EconomyTemplate::Id)->CreateEconomy(design.Name);
		if(!seed) return std::unexpected(seed.error());
		if(seed->Generators.empty()) return std::unexpected("The starting economy needs generators.");
		auto timed = design.Objective == DesignObjective::MostBalance || design.Objective == DesignObjective::MostIncome;
		if(design.Generators > 0 && !startingPoint) {
			auto income = design.Objective == DesignObjective::ReachIncome || design.Objective == DesignObjective::MostIncome;
			auto goal = income ? design.IncomeGoal : design.Goal;
			// Stretching spreads these tiers further below, as it does for templates.
			if(timed && design.Prestige > 0) goal = std::min(goal, 1e9);
			if(auto expanded = SetGeneratorCount(*seed, design.Generators, goal); !expanded)
				return std::unexpected(expanded.error());
		}
		auto resource = seed->Generators.front().OutputResource;
		for(auto& generator : seed->Generators)
			if((generator.Produces.empty() && generator.OutputResource != resource) || generator.Costs.size() != 1 || !generator.Costs.contains(resource))
				return std::unexpected("Design currently supports single-resource economies only.");
		seed->Name = design.Name;
		auto prestige = design.Prestige / 100;
		auto milestones = design.Milestones / 100;
		auto clicking = design.Clicking / 100;
		auto waiting = design.Waiting / 100;
		if(prestige == 0) seed->Prestige.reset();
		else if(!seed->Prestige) seed->Prestige = GE::PrestigeRule{resource, "100 * 10 ^ p", GE::PrestigeType::Discrete,
			std::lerp(0.5, 3.0, prestige)};
		if(seed->Prestige && seed->Prestige->Resource != resource)
			return std::unexpected("Prestige must use the design's resource.");
		// Additive bonuses make later resets too small to be worth their requirements.
		if(seed->Prestige) seed->Prestige->Compounding = true;
		if(clicking == 0) seed->Click.reset();
		// Each upgrade spans about five generator-sized steps, so buying them doesn't crowd out clicking.
		else if(!seed->Click) seed->Click = GE::ClickRule{resource,
			std::to_string(std::lerp(0.5, 3.0, clicking)) + " * " + std::to_string(std::pow(std::lerp(1.03, 1.2, clicking), 5)) + " ^ x",
			resource, "75 * 2.5 ^ x"};
		if(seed->Click && (seed->Click->OutputResource != resource || seed->Click->CostResource != resource))
			return std::unexpected("Click income and costs must use the design's resource.");
		if(seed->Click) {
			seed->Click->IncomeThresholds.clear();
			seed->Click->CostThresholds.clear();
			if(milestones > 0) {
				auto counts = milestones < 0.5 ? std::vector{10, 50} : std::vector{5, 10, 25, 50, 100};
				for(auto count : counts) {
					seed->Click->IncomeThresholds.push_back({count, std::lerp(1.1, 3.0, milestones)});
					seed->Click->CostThresholds.push_back({count, std::lerp(1.0, 1.2, milestones)});
				}
			}
		}
		BaseTime payout{static_cast<BaseTime::rep>(std::llround(design.PayoutSeconds * OneSecond.count()))};
		std::optional<BaseTime> tick;
		if(design.SharedIncomeTick) tick = payout;
		// Changing how often generators pay must not change what they earn per second.
		for(auto& generator : seed->Generators) {
			auto before = seed->IncomeTick.value_or(generator.TimePerIncome);
			if(before != payout)
				generator.Income.SetExpression("(" + generator.Income.GetExpression() + ") * "
					+ std::format("{:.17g}", static_cast<double>(payout.count()) / static_cast<double>(before.count())));
			generator.TimePerIncome = payout;
		}
		seed->IncomeTick = tick;
		for(auto& generator : seed->Generators) {
			generator.Thresholds.clear();
			generator.Income.Thresholds.clear();
			generator.PayoutIntervalMultiplier.Thresholds.clear();
			for(auto& [name, cost] : generator.Costs) cost.Thresholds.clear();
			if(milestones > 0) {
				auto counts = milestones < 0.5 ? std::vector{10, 50} : std::vector{5, 10, 25, 50, 100};
				for(auto count : counts) {
					generator.Thresholds.push_back({count, std::lerp(1.1, 3.0, milestones), 1, false});
					// Matches the fixed all-generator bonus used by generation.
					// A shared tick shows part of the same bonus as faster payouts.
					if(milestones > 0.5) generator.Thresholds.push_back({count, tick ? 2.0 / 1.5 : 2.0, tick ? 1.5 : 1.0, true});
				}
			}
		}
		auto seconds = static_cast<double>(design.PlayTimeMinutes) * 60;
		auto resets = std::lerp(1.0, 5.0, prestige) * (1 + 2 * LongPlay(design.PlayTimeMinutes));
		auto growth = timed && !startingPoint ? StretchGrowth(*seed, design.Objective == DesignObjective::MostIncome ? design.IncomeGoal : design.Goal, resets, milestones)
			: GrowthStretch{};
		if(!startingPoint) {
			auto scale = 300 / seconds;
			for(auto& generator : seed->Generators)
				generator.Income.SetExpression("(" + generator.Income.GetExpression() + ") * " + std::format("{:.17f}", scale));
			if(seed->Click) seed->Click->Income = "(" + seed->Click->Income + ") * " + std::format("{:.17f}", scale);
		}
		// Longer games tolerate longer waits, so shortening a stall still improves the score.
		auto longWait = std::max(30.0, seconds / 200);
		auto payback = OpeningPayback(*seed);
		if(!startingPoint && payback > longWait / 2) {
			// Leaves room for the search to vary both sides of the limit.
			for(auto& [name, cost] : seed->Generators.front().Costs)
				cost.SetExpression("(" + cost.GetExpression() + ") * " + std::format("{:.17f}", longWait / 2 / payback));
			payback = longWait / 2;
		}
		if(auto ratio = ClickPaybackRatio(*seed); ratio > 0.8 && std::isfinite(ratio))
			seed->Click->Cost = "(" + seed->Click->Cost + ") * " + std::format("{:.17f}", 0.8 / ratio);
		EconomyDesignSetup setup;
		auto generatorCount = seed->Generators.size();
		auto objective = design.Objective;
		auto goal = timed ? GE::SimulationGoal::TimeLimit : objective == DesignObjective::ReachIncome
			? GE::SimulationGoal::ResourceIncome : GE::SimulationGoal::ResourceBalance;
		auto target = objective == DesignObjective::ReachIncome || objective == DesignObjective::MostIncome ? design.IncomeGoal : design.Goal;
		setup.Scenario = {design.Name, std::move(*seed), {.Goal = goal,
			.TimeLimitSeconds = timed ? seconds : seconds * 4, .MaxActions = 10000,
			.Balances = {{resource, 0}}, .Generators = std::vector<Ui::GeneratorInput>(generatorCount),
			.Targets = {{resource, target}}}};
		if(objective == DesignObjective::MostBalance) setup.Scenario.Inputs.Maximize = GE::TimeLimitMeasure::Balance;
		// A free first generator replaces the opening click when clicking is disabled.
		if(clicking == 0) setup.Scenario.Inputs.Generators.front().Count = 1;
		auto& targets = setup.Targets;
		targets.PurchaseWait.Weight = targets.StreakLength.Weight = 0;
		targets.CompletionTime = {seconds * 0.95, seconds * 1.05, 5, seconds * 0.25};
		targets.ForcedWait = {waiting * 80, waiting * 80 + 10, 2, std::max(20.0, seconds / 50)};
		targets.MaximumWait = {0, longWait, 3, std::max(30.0, seconds / 50)};
		targets.PurchaseRate = {design.PaceMinimum, design.PaceMaximum, 3, design.PaceMaximum / 2};
		targets.PurchaseRateSeconds = design.PaceSeconds;
		if(timed) targets.CompletionTime.Weight = targets.OptimizationGain.Weight = 0;
		// Numbers should start small and grow into the goal, rather than start wherever rescaling puts them.
		if(timed) targets.OpeningCost = {0, 3, 6, 3};
		// Most balance should end with a stretch of saving up.
		if(objective == DesignObjective::MostBalance) {
			targets.FinalWaitUnits = FinalWaitUnit::CompletionPercent;
			targets.FinalWait = {10, 25, 3, 15};
		}
		auto consistency = design.ProgressionConsistency / 100;
		auto tolerance = std::lerp(100.0, 10.0, consistency);
		targets.ProgressionPhase = {100 - tolerance, 100 + tolerance, 3 * consistency, 50};
		if(prestige > 0) {
			targets.PrestigeCount = {std::floor(resets), std::ceil(resets), 1 + prestige, 2 * (1 + LongPlay(design.PlayTimeMinutes))};
			// Longer games have more resets, and more room for uneven ones.
			targets.PrestigeCycle = {50, 150, prestige * (1 + 3 * LongPlay(design.PlayTimeMinutes)), 50};
		}
		if(clicking > 0) {
			targets.OpeningClickShare = {35, 100, 1, 25};
			auto share = clicking * 80;
			targets.LaterClickShare = {std::max(0.0, share - 10), std::min(100.0, share + 10), 0, 25};
			auto late = clicking * 50;
			targets.LateClickShare = {std::max(0.0, late - 10), std::min(100.0, late + 10), 6, 15};
		}
		auto& search = setup.Search;
		search.VaryIncome = search.VaryCosts = true;
		search.VaryIntervals = search.PreservePayoutIncome = true;
		search.MinimumIntervalSeconds = std::max(0.5, design.PayoutSeconds / 2);
		search.MaximumIntervalSeconds = std::min(10.0, design.PayoutSeconds * 2);
		search.VaryClickIncome = search.VaryClickCosts = search.VaryClickShapes = clicking > 0;
		search.RequireClickPayback = clicking > 0;
		// Starting economies that already open slower keep their own pace.
		if(payback <= longWait) search.MaximumOpeningPayback = longWait;
		search.VaryPrestigeRequirement = search.VaryPrestigeBonus = prestige > 0;
		search.MinimumPrestigeBonus = std::lerp(0.25, 1.5, prestige);
		search.MaximumPrestigeBonus = std::lerp(1.0, 4.0, prestige);
		if(growth.Bonus > 0) {
			// A small mismatch between bonus and requirement compounds over every reset, so the range stays narrow.
			auto stretch = [&](double bonus, double range) { return (1 + bonus) * std::pow(10, growth.Bonus * range) - 1; };
			search.MinimumPrestigeBonus = stretch(search.MinimumPrestigeBonus, 0.9);
			search.MaximumPrestigeBonus = stretch(search.MaximumPrestigeBonus, 1.1);
			auto requirement = std::pow(10, growth.Requirement);
			search.MinimumPrestigeGrowth *= requirement;
			search.MaximumPrestigeGrowth *= requirement;
		}
		// Only a balance target says how large the first prestige requirement can be.
		auto scale = objective == DesignObjective::ReachBalance ? design.Goal : std::numeric_limits<double>::infinity();
		search.MinimumFirstPrestige = std::min(100.0, scale / 100);
		search.MaximumFirstPrestige = std::max(search.MinimumFirstPrestige, std::min(scale / 2, 100000.0));
		search.Strategy = GE::StrategyKind::ExtendedOpportunist;
		search.DeferredOptimization = true;
		search.CalibrateTarget = timed;
		search.Keep = design.Candidates;
		search.MinimumDiversity = design.Diversity;
		search.Finalists = std::max(search.Finalists, design.Candidates);
		search.SearchSeconds = design.SearchTimeSeconds;
		search.Workers = design.Workers;
		search.TargetMatch = design.TargetMatch;
		search.MutationPercent = 75;
		// Larger passes keep more workers busy between barriers.
		search.Variations = 16;
		search.MaxPasses = search.StalledPasses = std::numeric_limits<int>::max();
		search.OptimizerPasses = 1;
		search.OptimizerRestarts = 0;
		search.OptimizerSeconds = std::min(15.0, search.SearchSeconds / 2);
		if(auto valid = ValidateGenerationSettings(search); !valid) return std::unexpected(valid.error());
		if(auto valid = Ui::PrepareSimulation(setup.Scenario.Economy, setup.Scenario.Inputs); !valid) return std::unexpected(valid.error());
		return setup;
	}

	void SaveEconomyDesign(const std::filesystem::path& directory, const EconomyDesign& design) {
		if(auto valid = Validate(design); !valid) throw std::invalid_argument(valid.error());
		auto path = directory / "design.json";
		auto temporary = directory / "design.json.tmp";
		auto text = Json{{"version", 1}, {"name", design.Name}, {"template", design.Template}, {"objective", DesignObjectiveName(design.Objective)},
			{"goal", design.Goal}, {"income_goal", design.IncomeGoal}, {"play_minutes", design.PlayTimeMinutes},
			{"search_seconds", design.SearchTimeSeconds}, {"candidates", design.Candidates}, {"prestige", design.Prestige},
			{"milestones", design.Milestones}, {"clicking", design.Clicking}, {"waiting", design.Waiting},
			{"progression_consistency", design.ProgressionConsistency},
			{"shared_income_tick", design.SharedIncomeTick},
			{"payout_seconds", design.PayoutSeconds},
			{"pace_minimum", design.PaceMinimum}, {"pace_maximum", design.PaceMaximum}, {"pace_seconds", design.PaceSeconds},
			{"workers", design.Workers},
			{"diversity", design.Diversity},
			{"target_match", design.TargetMatch ? Json(*design.TargetMatch) : Json(nullptr)}}.dump(2) + "\n";
		std::filesystem::create_directories(directory);
		if(std::filesystem::exists(temporary)) throw std::runtime_error("Design temporary file already exists.");
		try {
			std::ofstream output(temporary, std::ios::binary);
			if(!output) throw std::runtime_error("Cannot create design file.");
			output << text;
			output.close();
			if(!output) throw std::runtime_error("Cannot write design file.");
			if(!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot save design");
		} catch(...) {
			std::error_code ignored;
			std::filesystem::remove(temporary, ignored);
			throw;
		}
	}

	std::optional<EconomyDesign> LoadEconomyDesign(const std::filesystem::path& directory) {
		auto path = directory / "design.json";
		if(!std::filesystem::exists(path)) return {};
		std::ifstream input(path);
		if(!input) throw std::runtime_error("Cannot open design file.");
		auto value = Json::parse(input);
		if(input.bad()) throw std::runtime_error("Cannot read design file.");
		if(value.at("version") != 1) throw std::invalid_argument("Unsupported design format.");
		auto integer = [&](const char* key) {
			auto& number = value.at(key);
			if(!number.is_number_integer() || number < 1 || number > std::numeric_limits<int>::max())
				throw std::invalid_argument(std::string("Invalid design integer: ") + key);
			return number.get<int>();
		};
		EconomyDesign design;
		design.Name = value.at("name").get<std::string>();
		design.Template = value.value("template", design.Template);
		design.Objective = ParseDesignObjective(value.value("objective", std::string(DesignObjectiveName(design.Objective))));
		design.Goal = value.at("goal").get<double>();
		design.IncomeGoal = value.value("income_goal", design.IncomeGoal);
		design.PlayTimeMinutes = integer("play_minutes");
		design.SearchTimeSeconds = integer("search_seconds");
		design.Candidates = integer("candidates");
		design.Prestige = value.at("prestige").get<double>();
		design.Milestones = value.at("milestones").get<double>();
		design.Clicking = value.at("clicking").get<double>();
		design.Waiting = value.at("waiting").get<double>();
		design.ProgressionConsistency = value.value("progression_consistency", design.ProgressionConsistency);
		design.Diversity = value.value("diversity", design.Diversity);
		design.SharedIncomeTick = value.value("shared_income_tick", design.SharedIncomeTick);
		design.PayoutSeconds = value.value("payout_seconds", design.PayoutSeconds);
		design.PaceMinimum = value.value("pace_minimum", design.PaceMinimum);
		design.PaceMaximum = value.value("pace_maximum", design.PaceMaximum);
		design.PaceSeconds = value.value("pace_seconds", design.PaceSeconds);
		// Designs saved with only a tick length.
		if(auto tick = value.value("income_tick_seconds", 0.0); tick > 0) {
			design.SharedIncomeTick = true;
			design.PayoutSeconds = std::clamp(tick, 0.5, 10.0);
		}
		if(value.contains("workers")) {
			auto& workers = value.at("workers");
			if(!workers.is_number_integer() || workers < 0 || workers > std::numeric_limits<int>::max())
				throw std::invalid_argument("Invalid design integer: workers");
			design.Workers = workers.get<int>();
		}
		design.TargetMatch = value.at("target_match").is_null() ? std::nullopt : std::optional{value.at("target_match").get<double>()};
		if(auto valid = Validate(design); !valid) throw std::invalid_argument(valid.error());
		return design;
	}

	void SaveDesignEconomy(const std::filesystem::path& root, const EconomyDesign& design, const GE::Economy& economy,
		SavedDesignEconomy& saved, const GenerationCandidate* candidate) {
		if(auto valid = Validate(design); !valid) throw std::invalid_argument(valid.error());
		Ui::EconomyFiles files(root);
		if(!saved.EconomyId) {
			auto entries = files.List();
			size_t id = entries.empty() ? 1 : entries.rbegin()->first;
			if(!entries.empty()) {
				if(id == std::numeric_limits<size_t>::max()) throw std::overflow_error("No economy IDs remain.");
				++id;
			}
			while(std::filesystem::exists(files.Directory(id))) {
				if(id == std::numeric_limits<size_t>::max()) throw std::overflow_error("No economy IDs remain.");
				++id;
			}
			auto named = economy;
			named.Name = design.Name;
			auto outcome = files.Save(id, named, false);
			if(!outcome.Committed) throw std::runtime_error("Economy was not saved.");
			saved.EconomyId = id;
			if(!outcome.Warning.empty()) throw std::runtime_error(outcome.Warning);
		}
		SaveEconomyDesign(files.Directory(*saved.EconomyId), design);
		if(!candidate) return;
		Ui::ScenarioFiles scenarios(root);
		auto source = candidate->Source;
		source.Economy = files.Load(*saved.EconomyId);
		if(!saved.ScenarioId) saved.ScenarioId = scenarios.CreateScenario(*saved.EconomyId, {design.Name, source.Economy, source.Inputs});
		if(!saved.SourceRunId) saved.SourceRunId = scenarios.SaveRun(*saved.EconomyId, *saved.ScenarioId, source);
		if(candidate->Optimized && !saved.OptimizedRunId) {
			auto optimized = *candidate->Optimized;
			optimized.Economy = source.Economy;
			saved.OptimizedRunId = scenarios.SaveRun(*saved.EconomyId, *saved.ScenarioId, optimized);
		}
	}
}
