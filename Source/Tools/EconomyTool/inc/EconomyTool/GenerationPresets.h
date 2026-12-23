#pragma once

#include <EconomyTool/Generation.h>
#include <nlohmann/json_fwd.hpp>
#include <map>

namespace EconomyTool {
	nlohmann::json DescribeGenerationPreset(const GenerationSettings& settings);
	void ApplyGenerationPreset(GenerationSettings& settings, const nlohmann::json& values);

	class GenerationPresets {
	public:
		explicit GenerationPresets(std::filesystem::path path) : m_Path(std::move(path)) {}
		std::map<std::string, GenerationSettings> Load() const;
		void Save(const std::map<std::string, GenerationSettings>& presets) const;
	private:
		std::filesystem::path m_Path;
	};
}
