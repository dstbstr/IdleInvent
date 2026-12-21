#pragma once

#include <EconomyTool/Fitness.h>
#include <filesystem>
#include <map>
#include <utility>

namespace EconomyTool {
	class FitnessFiles {
	public:
		explicit FitnessFiles(std::filesystem::path path) : m_Path(std::move(path)) {}
		std::map<std::string, FitnessTargets> Load() const;
		void Save(const std::map<std::string, FitnessTargets>& profiles) const;
	private:
		std::filesystem::path m_Path;
	};
}
