#pragma once

#include <GE/Economy/Economy.h>

#include <expected>
#include <filesystem>
#include <string>

namespace EconomyHeadless {
	using FileResult = std::expected<void, std::string>;

	std::expected<std::filesystem::path, std::string> ResolvePath(const std::filesystem::path& path);
	std::expected<GE::Economy, std::string> ReadEconomy(const std::filesystem::path& path);
	FileResult WriteEconomy(const std::filesystem::path& path, const GE::Economy& economy, bool overwrite);
	std::expected<std::filesystem::path, std::string> DuplicatePath(const std::filesystem::path& source);
}
