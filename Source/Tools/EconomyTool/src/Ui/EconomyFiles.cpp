#include <EconomyTool/Ui/EconomyFiles.h>
#include <GE/Economy/GeneratorMarshaller.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace EconomyTool::Ui {
	EconomyFiles::EconomyFiles(fs::path directory) : m_Directory(std::move(directory)) {}

	fs::path EconomyFiles::Path(size_t id) const {
		return m_Directory / ("economy_" + std::to_string(id) + ".txt");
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

	GE::Economy EconomyFiles::Load(size_t id) const {
		auto path = Path(id);
		std::ifstream stream(path);
		if(!stream) throw std::runtime_error("Failed to open economy: " + path.string());
		return GE::DeserializeGenerators(stream);
	}

	void EconomyFiles::Save(size_t id, const GE::Economy& economy, bool overwrite) const {
		fs::create_directories(m_Directory);
		auto path = Path(id);
		auto temporary = path;
		temporary += ".tmp";
		if(fs::exists(temporary)) throw std::runtime_error("Temporary file already exists: " + temporary.string());
		if(!overwrite && fs::exists(path)) throw std::runtime_error("Economy already exists; refresh and try again: " + path.string());
		try {
			std::ofstream stream(temporary);
			if(!stream) throw std::runtime_error("Failed to open temporary file: " + temporary.string());
			GE::SerializeGenerators(economy, stream);
			stream.close();
			if(!stream) throw std::runtime_error("Failed to write temporary file: " + temporary.string());
			auto flags = overwrite ? MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH : MOVEFILE_WRITE_THROUGH;
			if(!MoveFileExW(temporary.c_str(), path.c_str(), flags)) {
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Failed to save " + path.string());
			}
		} catch(const std::exception& e) {
			std::error_code cleanupError;
			fs::remove(temporary, cleanupError);
			if(cleanupError) throw std::runtime_error(std::string(e.what()) + "; failed to remove " + temporary.string() + ": " + cleanupError.message());
			throw;
		}
	}
}
