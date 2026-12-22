#pragma once

#include <EconomyTool/Ui/SaveOutcome.h>
#include <GE/Economy/Economy.h>

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace EconomyTool::Ui {
	struct EconomyEntry {
		std::string Name;
		std::string Error;
	};

	class EconomyFiles {
	public:
		explicit EconomyFiles(std::filesystem::path directory);
		std::map<size_t, EconomyEntry> List() const;
		std::map<size_t, EconomyEntry> ListVariations(size_t id) const;
		std::filesystem::path Directory(size_t id, std::optional<size_t> variation = {}) const;
		GE::Economy Load(size_t id, std::optional<size_t> variation = {}) const;
		SaveOutcome Save(size_t id, const GE::Economy& economy, bool overwrite, std::optional<size_t> variation = {}) const;

	private:
		std::filesystem::path Path(size_t id, std::optional<size_t> variation) const;
		std::filesystem::path m_Directory;
	};
}
