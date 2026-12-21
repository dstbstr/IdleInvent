#pragma once

#include <EconomyTool/Ui/SaveOutcome.h>
#include <GE/Economy/Economy.h>

#include <cstddef>
#include <filesystem>
#include <map>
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
		GE::Economy Load(size_t id) const;
		SaveOutcome Save(size_t id, const GE::Economy& economy, bool overwrite) const;

	private:
		std::filesystem::path Path(size_t id) const;
		std::filesystem::path m_Directory;
	};
}
