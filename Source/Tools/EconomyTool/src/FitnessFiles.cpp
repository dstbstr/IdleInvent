#include <EconomyTool/FitnessFiles.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <fstream>
#include <system_error>

namespace {
	using json = nlohmann::json;

	void Validate(const std::string& name, const EconomyTool::FitnessTargets& targets) {
		if(name.find_first_not_of(" \t\r\n") == std::string::npos) throw std::invalid_argument("Enter a profile name.");
		auto valid = EconomyTool::ValidateFitnessTargets(targets);
		if(!valid) throw std::invalid_argument(valid.error());
	}

	json Encode(const EconomyTool::FitnessTargets& targets) {
		json result = json::array();
		for(auto& target : {targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain, targets.FinalWait,
			targets.AcceleratingStretches, targets.MaximumWait, targets.ProgressionPhase, targets.PrestigeCount, targets.PrestigeCycle,
			targets.PurchaseRate, targets.ForcedWait, targets.StrategicWait, targets.OpeningClickShare, targets.LaterClickShare,
			targets.LateClickShare, targets.OpeningCost, targets.FinalTierUnlock}) {
			json value{{"minimum", target.Minimum}, {"maximum", target.Maximum}, {"weight", target.Weight}, {"penaltyDistance", target.PenaltyDistance}};
			if(target.Curve) value["curve"] = *target.Curve;
			result.push_back(std::move(value));
		}
		result[4]["unit"] = targets.FinalWaitUnits == EconomyTool::FinalWaitUnit::Seconds ? "seconds" : "completion_percent";
		result[9]["growth"] = targets.PrestigeCycleGrowth;
		result[7]["firstTier"] = targets.EraFirstTier;
		result[7]["eraCount"] = targets.EraCount;
		result[7]["growth"] = targets.EraGrowth;
		result[6]["unit"] = targets.MaximumWaitEraPercent ? "expected_era_percent" : "seconds";
		result[10]["unitSeconds"] = targets.PurchaseRateSeconds;
		return result;
	}

	EconomyTool::FitnessTargets Decode(const json& values) {
		if(!values.is_array() || (values.size() != 4 && values.size() != 5 && values.size() != 7 && values.size() != 8 && values.size() != 10 && values.size() != 13 && values.size() != 15 && values.size() != 16 && values.size() != 17 && values.size() != 18)) throw std::invalid_argument("Invalid fitness profile metrics.");
		EconomyTool::FitnessTargets targets;
		if(values.size() >= 8) {
			targets.EraFirstTier = values[7].value("firstTier", size_t{0});
			targets.EraCount = values[7].value("eraCount", size_t{0});
			targets.EraGrowth = values[7].value("growth", 1.0);
		}
		if(values.size() >= 7) {
			auto unit = values[6].value("unit", std::string{"seconds"});
			if(unit == "expected_era_percent") targets.MaximumWaitEraPercent = true;
			else if(unit != "seconds") throw std::invalid_argument("Unknown maximum wait unit: " + unit);
		}
		if(values.size() >= 10) targets.PrestigeCycleGrowth = values[9].value("growth", 1.0);
		if(values.size() >= 11) targets.PurchaseRateSeconds = values[10].value("unitSeconds", 60.0);
		size_t i = 0;
		for(auto* target : {&targets.PurchaseWait, &targets.StreakLength, &targets.CompletionTime, &targets.OptimizationGain, &targets.FinalWait,
			&targets.AcceleratingStretches, &targets.MaximumWait, &targets.ProgressionPhase, &targets.PrestigeCount, &targets.PrestigeCycle,
			&targets.PurchaseRate, &targets.ForcedWait, &targets.StrategicWait, &targets.OpeningClickShare, &targets.LaterClickShare,
			&targets.LateClickShare, &targets.OpeningCost, &targets.FinalTierUnlock}) {
			if(i == values.size()) break;
			auto& value = values.at(i++);
			*target = {value.at("minimum").get<double>(), value.at("maximum").get<double>(), value.at("weight").get<double>(), value.at("penaltyDistance").get<double>()};
			if(value.contains("curve")) target->Curve = value.at("curve").get<std::string>();
		}
		if(values.size() >= 5) {
			auto unit = values[4].value("unit", std::string{"seconds"});
			if(unit == "completion_percent") targets.FinalWaitUnits = EconomyTool::FinalWaitUnit::CompletionPercent;
			else if(unit != "seconds") throw std::invalid_argument("Unknown final wait unit: " + unit);
		}
		return targets;
	}
}

namespace EconomyTool {
	std::map<std::string, FitnessTargets> FitnessFiles::Load() const {
		if(!std::filesystem::exists(m_Path)) return {};
		std::ifstream input(m_Path);
		if(!input) throw std::runtime_error("Cannot open fitness profiles.");
		auto value = json::parse(input);
		if(input.bad()) throw std::runtime_error("Cannot read fitness profiles.");
		if(value.at("version") != 1 || !value.at("profiles").is_object()) throw std::invalid_argument("Unsupported fitness profiles format.");
		std::map<std::string, FitnessTargets> profiles;
		for(auto& [name, data] : value.at("profiles").items()) {
			auto targets = Decode(data);
			Validate(name, targets);
			profiles.emplace(name, targets);
		}
		return profiles;
	}

	void FitnessFiles::Save(const std::map<std::string, FitnessTargets>& profiles) const {
		json entries = json::object();
		for(auto& [name, targets] : profiles) { Validate(name, targets); entries[name] = Encode(targets); }
		auto text = json{{"version", 1}, {"profiles", entries}}.dump(2) + "\n";
		std::filesystem::create_directories(m_Path.parent_path());
		auto temporary = m_Path;
		temporary += ".tmp";
		if(std::filesystem::exists(temporary)) throw std::runtime_error("Fitness profiles temporary file already exists.");
		try {
			std::ofstream output(temporary, std::ios::binary);
			if(!output) throw std::runtime_error("Cannot create fitness profiles temporary file.");
			output.write(text.data(), static_cast<std::streamsize>(text.size()));
			output.flush();
			output.close();
			if(!output) throw std::runtime_error("Cannot write fitness profiles.");
			if(!MoveFileExW(temporary.c_str(), m_Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot save fitness profiles");
		} catch(const std::exception& error) {
			std::error_code cleanup;
			std::filesystem::remove(temporary, cleanup);
			if(cleanup) throw std::runtime_error(std::string(error.what()) + "; temporary file cleanup failed: " + cleanup.message());
			throw;
		}
	}
}
