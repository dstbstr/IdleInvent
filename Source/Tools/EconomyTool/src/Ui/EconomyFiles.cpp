#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <GE/Economy/GeneratorMarshaller.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <charconv>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace EconomyTool::Ui {
	EconomyFiles::EconomyFiles(fs::path directory) : m_Directory(std::move(directory)) {}

	fs::path EconomyFiles::Directory(size_t id, std::optional<size_t> variation) const {
		auto directory = m_Directory / std::to_string(id);
		return variation ? directory / "variations" / std::to_string(*variation) : directory;
	}

	fs::path EconomyFiles::Path(size_t id, std::optional<size_t> variation) const {
		return variation ? Directory(id, variation) / "economy.txt" : m_Directory / ("economy_" + std::to_string(id) + ".txt");
	}

	std::map<size_t, EconomyEntry> EconomyFiles::List() const {
		fs::create_directories(m_Directory);
		std::map<size_t, EconomyEntry> entries;
		for(const auto& entry : fs::directory_iterator(m_Directory)) {
			if(!entry.is_regular_file() || entry.path().extension() != ".txt") continue;
			auto stem = entry.path().stem().string();
			if(!stem.starts_with("economy_")) continue;
			auto suffix = std::string_view(stem).substr(8);
			size_t id{};
			auto [end, error] = std::from_chars(suffix.data(), suffix.data() + suffix.size(), id);
			if(error != std::errc{} || end != suffix.data() + suffix.size() || stem != "economy_" + std::to_string(id)) continue;
			try {
				entries[id].Name = Load(id).Name;
			} catch(const std::exception& e) {
				entries[id].Error = e.what();
			}
		}
		return entries;
	}

	std::map<size_t, EconomyEntry> EconomyFiles::ListVariations(size_t id) const {
		std::map<size_t, EconomyEntry> entries;
		auto directory = Directory(id) / "variations";
		if(!fs::exists(directory)) return entries;
		for(const auto& entry : fs::directory_iterator(directory)) {
			if(!entry.is_directory()) continue;
			auto name = entry.path().filename().string();
			size_t variation{};
			auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), variation);
			if(error != std::errc{} || end != name.data() + name.size() || name != std::to_string(variation)) continue;
			try { entries[variation].Name = Load(id, variation).Name; }
			catch(const std::exception& e) { entries[variation].Error = e.what(); }
		}
		return entries;
	}

	GE::Economy EconomyFiles::Load(size_t id, std::optional<size_t> variation) const {
		auto path = Path(id, variation);
		std::ifstream stream(path, std::ios::binary);
		if(!stream) throw std::runtime_error("Failed to open economy: " + path.string());
		std::string content((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
		stream.close();
		if(stream.bad()) throw std::runtime_error("Failed to read economy: " + path.string());
		std::istringstream parser(content);
		return GE::DeserializeGenerators(parser);
	}

	SaveOutcome EconomyFiles::Save(size_t id, const GE::Economy& economy, bool overwrite, std::optional<size_t> variation) const {
		auto path = Path(id, variation);
		fs::create_directories(path.parent_path());
		auto temporary = path;
		temporary += ".tmp";
		if(fs::exists(temporary)) throw std::runtime_error("Temporary file already exists: " + temporary.string());
		bool existed = fs::exists(path);
		if(!overwrite && existed) throw std::runtime_error("Economy already exists; refresh and try again: " + path.string());

		std::ostringstream serialized;
		GE::SerializeGenerators(economy, serialized);
		bool changed = false;
		if(overwrite && existed) {
			try {
				std::ostringstream previous;
				GE::SerializeGenerators(Load(id, variation), previous);
				changed = previous.str() != serialized.str();
			} catch(const std::exception&) {
				changed = true;
			}
		}

		try {
			std::ofstream stream(temporary, std::ios::binary);
			if(!stream) throw std::runtime_error("Failed to open temporary file: " + temporary.string());
			auto contents = serialized.str();
			stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
			stream.close();
			if(!stream) throw std::runtime_error("Failed to write temporary file: " + temporary.string());

			auto scenarios = Directory(id, variation);
			auto backup = scenarios.parent_path() / (".invalidated_" + scenarios.filename().string());
			std::vector<fs::path> staged;
			bool createdBackup = false;
			if(changed && fs::exists(backup)) throw std::runtime_error("Invalidated scenarios backup already exists: " + backup.string());
			try {
				if(changed && fs::exists(scenarios)) {
					std::vector<fs::path> pending;
					for(const auto& entry : fs::directory_iterator(scenarios)) {
						if(!entry.is_directory()) continue;
						auto name = entry.path().filename().string();
						size_t scenarioId{};
						auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), scenarioId);
						if(error != std::errc{} || end != name.data() + name.size() || name != std::to_string(scenarioId)) continue;
						pending.push_back(entry.path());
					}
					for(const auto& scenario : pending) {
						fs::create_directories(backup);
						createdBackup = true;
						staged.push_back(scenario);
						if(!MoveFileExW(scenario.c_str(), (backup / scenario.filename()).c_str(), MOVEFILE_WRITE_THROUGH)) {
							staged.pop_back();
							throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Failed to stage saved scenario " + scenario.string());
						}
					}
				}
				auto flags = overwrite ? MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH : MOVEFILE_WRITE_THROUGH;
				if(!MoveFileExW(temporary.c_str(), path.c_str(), flags))
					throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Failed to save " + path.string());
			} catch(const std::exception& error) {
				for(const auto& original : staged)
					if(!MoveFileExW((backup / original.filename()).c_str(), original.c_str(), MOVEFILE_WRITE_THROUGH))
						throw std::runtime_error(std::string(error.what()) + "; failed to restore scenario: " + original.string());
				std::error_code cleanupError;
				if(createdBackup) fs::remove(backup, cleanupError);
				if(cleanupError) throw std::runtime_error(std::string(error.what()) + "; failed to remove scenario backup: " + cleanupError.message());
				throw;
			}
			if(!staged.empty()) {
				std::error_code cleanupError;
				fs::remove_all(backup, cleanupError);
				if(cleanupError) return {true, "Economy was saved, but failed to delete invalidated scenarios " + backup.string() + ": " + cleanupError.message()};
			}
			return {true, {}};
		} catch(const std::exception& e) {
			std::error_code cleanupError;
			fs::remove(temporary, cleanupError);
			if(cleanupError) throw std::runtime_error(std::string(e.what()) + "; failed to remove " + temporary.string() + ": " + cleanupError.message());
			throw;
		}
	}
}
