#pragma once

#include <EconomyTool/Ui/ManualSession.h>
#include <EconomyTool/Ui/Screens/Screens.h>

#include <filesystem>
#include <utility>

namespace EconomyTool::Ui {
	struct UiState {
		std::optional<size_t> Economy, Variation, Scenario;
		Screen Tab{Screen::Economies};
		PlaySettings Play;
		bool operator==(const UiState&) const = default;
	};

	class UiStateFile {
	public:
		explicit UiStateFile(std::filesystem::path path) : m_Path(std::move(path)) {}
		UiState Load() const;
		void Save(const UiState& state) const;
	private:
		std::filesystem::path m_Path;
	};
}
