#include <EconomyTool/Ui/UiState.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <system_error>

namespace {
	using namespace EconomyTool::Ui;
	using Json = nlohmann::json;
	constexpr std::array Tabs{"economies", "scenarios", "run", "results", "growth_curves", "fitness", "generation", "playlists", "design_economy"};
	constexpr std::array BuyModes{"one", "next", "max"};

	std::optional<size_t> Id(const Json& value) {
		if(value.is_null()) return {};
		if(!value.is_number_integer() || (!value.is_number_unsigned() && value.get<std::int64_t>() < 0)
			|| value.get<std::uint64_t>() > std::numeric_limits<size_t>::max())
			throw std::invalid_argument("Invalid UI selection ID.");
		return value.get<size_t>();
	}

	void Validate(const UiState& state) {
		if(static_cast<size_t>(state.Tab) >= Tabs.size()) throw std::invalid_argument("Unknown UI tab.");
		if(!state.Economy && (state.Variation || state.Scenario))
			throw std::invalid_argument("UI variation and scenario require an economy.");
	}
}

namespace EconomyTool::Ui {
	UiState UiStateFile::Load() const {
		if(!std::filesystem::exists(m_Path)) return {};
		std::ifstream input(m_Path);
		if(!input) throw std::runtime_error("Cannot open UI state.");
		auto value = Json::parse(input);
		if(input.bad()) throw std::runtime_error("Cannot read UI state.");
		if(value.at("version") != 1) throw std::invalid_argument("Unsupported UI state format.");
		UiState state{Id(value.at("economy_id")), Id(value.at("variation_id")), Id(value.at("scenario_id"))};
		auto tab = value.at("tab").get<std::string>();
		auto found = std::find(Tabs.begin(), Tabs.end(), tab);
		if(found == Tabs.end()) throw std::invalid_argument("Unknown UI tab: " + tab);
		state.Tab = static_cast<Screen>(found - Tabs.begin());
		if(value.contains("buy_mode")) {
			auto mode = value.at("buy_mode").get<std::string>();
			auto known = std::find(BuyModes.begin(), BuyModes.end(), mode);
			if(known == BuyModes.end()) throw std::invalid_argument("Unknown buy mode: " + mode);
			state.Play.Buying = static_cast<BuyMode>(known - BuyModes.begin());
		}
		state.Play.ShowIncomePerSecond = value.value("show_income_per_second", false);
		Validate(state);
		return state;
	}

	void UiStateFile::Save(const UiState& state) const {
		Validate(state);
		auto id = [](std::optional<size_t> value) { return value ? Json(*value) : Json(nullptr); };
		auto text = Json{{"version", 1}, {"economy_id", id(state.Economy)}, {"variation_id", id(state.Variation)},
			{"scenario_id", id(state.Scenario)}, {"tab", Tabs.at(static_cast<size_t>(state.Tab))},
			{"buy_mode", BuyModes.at(static_cast<size_t>(state.Play.Buying))}, {"show_income_per_second", state.Play.ShowIncomePerSecond}}.dump(2) + "\n";
		std::filesystem::create_directories(m_Path.parent_path());
		auto temporary = m_Path;
		temporary += ".tmp";
		if(std::filesystem::exists(temporary)) throw std::runtime_error("UI state temporary file already exists.");
		try {
			std::ofstream output(temporary, std::ios::binary);
			if(!output) throw std::runtime_error("Cannot create UI state temporary file.");
			output.write(text.data(), static_cast<std::streamsize>(text.size()));
			output.flush();
			output.close();
			if(!output) throw std::runtime_error("Cannot write UI state.");
			if(!MoveFileExW(temporary.c_str(), m_Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot save UI state");
		} catch(...) {
			std::error_code ignored;
			std::filesystem::remove(temporary, ignored);
			throw;
		}
	}
}
