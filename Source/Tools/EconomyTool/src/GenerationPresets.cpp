#include <EconomyTool/GenerationPresets.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <system_error>

namespace {
	using namespace EconomyTool;
	using json = nlohmann::json;
	constexpr std::array<std::pair<const char*, int GenerationSettings::*>, 10> Counts{{
		{"starts", &GenerationSettings::Starts}, {"variations", &GenerationSettings::Variations},
		{"keep", &GenerationSettings::Keep}, {"finalists", &GenerationSettings::Finalists},
		{"lookahead_depth", &GenerationSettings::LookaheadDepth}, {"max_passes", &GenerationSettings::MaxPasses},
		{"stalled_passes", &GenerationSettings::StalledPasses}, {"optimizer_passes", &GenerationSettings::OptimizerPasses},
		{"workers", &GenerationSettings::Workers}, {"optimizer_restarts", &GenerationSettings::OptimizerRestarts}}};
	constexpr std::array<std::pair<const char*, double GenerationSettings::*>, 5> Amounts{{
		{"swarm_bound_factor", &GenerationSettings::SwarmBoundFactor},
		{"minimum_diversity", &GenerationSettings::MinimumDiversity},
		{"mutation_percent", &GenerationSettings::MutationPercent},
		{"search_seconds", &GenerationSettings::SearchSeconds}, {"optimizer_seconds", &GenerationSettings::OptimizerSeconds}}};
	constexpr std::array<std::pair<const char*, GE::StrategyKind>, 9> Strategies{{
		{"greedy", GE::StrategyKind::Greedy}, {"lookahead", GE::StrategyKind::Lookahead},
		{"random", GE::StrategyKind::Random}, {"opportunist", GE::StrategyKind::Opportunist}, {"hybrid", GE::StrategyKind::Hybrid},
		{"astar", GE::StrategyKind::AStar}, {"milestone_hybrid", GE::StrategyKind::MilestoneHybrid},
		{"prestige_cycles", GE::StrategyKind::PrestigeCycles}, {"extended_opportunist", GE::StrategyKind::ExtendedOpportunist}}};

	void Validate(const std::string& name) {
		if(name.find_first_not_of(" \t\r\n") == std::string::npos) throw std::invalid_argument("Enter a search preset name.");
	}
}

namespace EconomyTool {
	nlohmann::json DescribeGenerationPreset(const GenerationSettings& settings) {
		// Presets contain search controls only; the seed and mutation scope belong to each experiment.
		auto search = settings;
		search.VaryCosts = true;
		search.VaryIntervals = false;
		search.VaryThresholds = false;
		search.VaryPrestigeRequirement = search.VaryPrestigeBonus = false;
		search.VaryShapes = search.VaryClickShapes = false;
		if(auto valid = ValidateGenerationSettings(search); !valid) throw std::invalid_argument(valid.error());
		json result = json::object();
		for(auto [key, field] : Counts) result[key] = settings.*field;
		for(auto [key, field] : Amounts) result[key] = settings.*field;
		for(auto [name, strategy] : Strategies)
			if(settings.Strategy == strategy) result["strategy"] = name;
		result["optimizer"] = GE::FindHillClimbMode(settings.OptimizerMode)->Name;
		result["intelligent_finalists"] = settings.IntelligentFinalists;
		result["deferred_optimization"] = settings.DeferredOptimization;
		result["particle_swarm"] = settings.ParticleSwarm;
		return result;
	}

	void ApplyGenerationPreset(GenerationSettings& settings, const nlohmann::json& values) {
		if(!values.is_object()) throw std::invalid_argument("Expected search preset settings object.");
		auto known = DescribeGenerationPreset(GenerationSettings{});
		for(auto& [key, value] : values.items())
			if(!known.contains(key)) throw std::invalid_argument("Unknown search preset setting: " + key);
		auto updated = settings;
		if(values.contains("particle_swarm")) {
			if(!values.at("particle_swarm").is_boolean()) throw std::invalid_argument("Expected boolean particle_swarm.");
			updated.ParticleSwarm = values.at("particle_swarm").get<bool>();
		}
		if(values.contains("intelligent_finalists")) {
			if(!values.at("intelligent_finalists").is_boolean()) throw std::invalid_argument("Expected boolean intelligent_finalists.");
			updated.IntelligentFinalists = values.at("intelligent_finalists").get<bool>();
		}
		if(values.contains("deferred_optimization")) {
			if(!values.at("deferred_optimization").is_boolean()) throw std::invalid_argument("Expected boolean deferred_optimization.");
			updated.DeferredOptimization = values.at("deferred_optimization").get<bool>();
		}
		for(auto [key, field] : Counts) {
			if(!values.contains(key)) continue;
			auto& value = values.at(key);
			if(!value.is_number_integer() || value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
				throw std::invalid_argument(std::string("Expected integer within range: ") + key);
			updated.*field = value.get<int>();
		}
		for(auto [key, field] : Amounts) {
			if(!values.contains(key)) continue;
			auto& value = values.at(key);
			if(!value.is_number() || !std::isfinite(value.get<double>()))
				throw std::invalid_argument(std::string("Expected finite number: ") + key);
			updated.*field = value.get<double>();
		}
		if(values.contains("strategy")) {
			auto name = values.at("strategy").get<std::string>();
			auto found = std::find_if(Strategies.begin(), Strategies.end(), [&](auto entry) { return name == entry.first; });
			if(found == Strategies.end()) throw std::invalid_argument("Unknown screening strategy: " + name);
			updated.Strategy = found->second;
		}
		if(values.contains("optimizer")) {
			auto name = values.at("optimizer").get<std::string>();
			if(auto mode = GE::FindHillClimbMode(name)) updated.OptimizerMode = mode->Mode;
			else throw std::invalid_argument("Unknown purchase optimizer: " + name);
		}
		DescribeGenerationPreset(updated);
		settings = updated;
	}

	std::map<std::string, GenerationSettings> GenerationPresets::Load() const {
		if(!std::filesystem::exists(m_Path)) return {};
		std::ifstream input(m_Path);
		if(!input) throw std::runtime_error("Cannot open search presets.");
		auto value = json::parse(input);
		if(input.bad()) throw std::runtime_error("Cannot read search presets.");
		if(value.at("version") != 1 || !value.at("presets").is_object()) throw std::invalid_argument("Unsupported search presets format.");
		std::map<std::string, GenerationSettings> presets;
		for(auto& [name, data] : value.at("presets").items()) {
			Validate(name);
			GenerationSettings settings;
			settings.DeferredOptimization = false;
			settings.Strategy = GE::StrategyKind::Greedy;
			ApplyGenerationPreset(settings, data);
			presets.emplace(name, settings);
		}
		return presets;
	}

	void GenerationPresets::Save(const std::map<std::string, GenerationSettings>& presets) const {
		json entries = json::object();
		for(auto& [name, settings] : presets) { Validate(name); entries[name] = DescribeGenerationPreset(settings); }
		auto text = json{{"version", 1}, {"presets", entries}}.dump(2) + "\n";
		std::filesystem::create_directories(m_Path.parent_path());
		auto temporary = m_Path;
		temporary += ".tmp";
		if(std::filesystem::exists(temporary)) throw std::runtime_error("Search presets temporary file already exists.");
		try {
			std::ofstream output(temporary, std::ios::binary);
			if(!output) throw std::runtime_error("Cannot create search presets temporary file.");
			output.write(text.data(), static_cast<std::streamsize>(text.size()));
			output.flush();
			output.close();
			if(!output) throw std::runtime_error("Cannot write search presets.");
			if(!MoveFileExW(temporary.c_str(), m_Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot save search presets");
		} catch(...) {
			std::error_code ignored;
			std::filesystem::remove(temporary, ignored);
			throw;
		}
	}
}
