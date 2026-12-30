#pragma once

#include <EconomyTool/GrowthCurve.h>
#include <GE/Economy/Economy.h>

#include <span>

namespace EconomyTool {
	struct TemplateGenerator {
		std::string Name;
		std::string OutputResource;
		GrowthCurve Income{.Family = GrowthFamily::Linear};
		std::map<std::string, GrowthCurve> Costs;
		BaseTime PayoutInterval{OneSecond};
		std::string Produces;
		std::vector<GE::Threshold> Thresholds;
	};

	struct EconomyTemplate {
		std::string Id;
		std::string Name;
		std::string Description;
		std::vector<TemplateGenerator> Generators;
		std::optional<GE::ClickRule> Click;

		std::expected<GE::Economy, std::string> CreateEconomy(std::string name) const;
	};

	std::span<const EconomyTemplate> BuiltInEconomyTemplates();
}
