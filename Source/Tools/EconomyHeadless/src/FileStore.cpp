#include <EconomyHeadless/FileStore.h>
#include <GE/Economy/GeneratorMarshaller.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <fstream>
#include <limits>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace EconomyHeadless {
	std::expected<fs::path, std::string> ResolvePath(const fs::path& path) {
		if(path.empty()) return std::unexpected("Path must not be empty");
		std::error_code error;
		auto result = fs::weakly_canonical(path, error);
		if(error) return std::unexpected("Cannot resolve path: " + error.message());
		return result;
	}

	std::expected<GE::Economy, std::string> ReadEconomy(const fs::path& path) {
		std::ifstream stream(path, std::ios::binary);
		if(!stream) {
			auto text = path.u8string();
			return std::unexpected("Cannot open economy file: " + std::string(text.begin(), text.end()));
		}
		try {
			return GE::DeserializeGenerators(stream);
		} catch(const std::exception& error) {
			return std::unexpected("Cannot read economy file: " + std::string(error.what()));
		}
	}

	FileResult WriteEconomy(const fs::path& path, const GE::Economy& economy, bool overwrite) {
		std::ostringstream buffer;
		GE::SerializeGenerators(economy, buffer);
		if(!buffer) return std::unexpected("Cannot serialize economy");
		auto contents = buffer.str();
		if(contents.size() > std::numeric_limits<DWORD>::max()) return std::unexpected("Economy file is too large");

		auto temporary = path;
		temporary += L".tmp";
		auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if(file == INVALID_HANDLE_VALUE) return std::unexpected("Cannot create temporary file: " + std::system_category().message(GetLastError()));

		DWORD written = 0;
		bool success = WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr) != 0;
		auto code = success ? ERROR_SUCCESS : GetLastError();
		if(success && written != contents.size()) { success = false; code = ERROR_WRITE_FAULT; }
		if(success && !FlushFileBuffers(file)) { success = false; code = GetLastError(); }
		if(!CloseHandle(file) && success) { success = false; code = GetLastError(); }
		if(success) {
			auto flags = overwrite ? MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH : MOVEFILE_WRITE_THROUGH;
			if(!MoveFileExW(temporary.c_str(), path.c_str(), flags)) { success = false; code = GetLastError(); }
		}
		if(!success) {
			std::string message = "Cannot save economy: " + std::system_category().message(code);
			std::error_code cleanup;
			fs::remove(temporary, cleanup);
			if(cleanup) message += "; cannot remove temporary file: " + cleanup.message();
			return std::unexpected(message);
		}
		return {};
	}

	std::expected<fs::path, std::string> DuplicatePath(const fs::path& source) {
		auto base = source.stem().wstring() + L" Copy";
		for(size_t number = 0;; ++number) {
			auto suffix = number == 0 ? L"" : L" (" + std::to_wstring(number) + L")";
			auto candidate = source.parent_path() / (base + suffix + source.extension().wstring());
			std::error_code error;
			auto exists = fs::exists(candidate, error);
			if(error) return std::unexpected("Cannot inspect destination: " + error.message());
			if(!exists) return candidate;
			if(number == std::numeric_limits<size_t>::max()) return std::unexpected("No duplicate filename is available");
		}
	}
}
