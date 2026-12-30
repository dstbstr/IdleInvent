#include <EconomyTool/EconomyTemplates.h>

#include <array>
#include <set>

namespace EconomyTool {
	std::expected<GE::Economy, std::string> EconomyTemplate::CreateEconomy(std::string name) const {
		if(name.find_first_not_of(" \t\r\n") == std::string::npos) return std::unexpected("Enter an economy name.");
		if(Generators.empty()) return std::unexpected("Templates require at least one generator.");
		GE::Economy economy{.Name = std::move(name)};
		economy.Click = Click;
		std::set<std::string> names;
		for(auto& source : Generators) {
			if(source.Name.empty() || !names.insert(source.Name).second || source.OutputResource.empty() == source.Produces.empty() || source.PayoutInterval <= ZeroTime
				|| (!source.Produces.empty() && !names.contains(source.Produces)))
				return std::unexpected("Template generators require unique names, an output resource or earlier generator, and a positive payout interval.");
			auto income = source.Income.Generate();
			if(!income) return std::unexpected(source.Name + " income: " + income.error());
			GE::Generator generator{.Name = source.Name, .OutputResource = source.OutputResource,
				.Income = std::move(*income), .TimePerIncome = source.PayoutInterval,
				.Thresholds = source.Thresholds, .Produces = source.Produces};
			for(auto& [resource, curve] : source.Costs) {
				if(resource.empty()) return std::unexpected("Template cost resources must be nonempty.");
				auto cost = curve.Generate();
				if(!cost) return std::unexpected(source.Name + " cost: " + cost.error());
				generator.Costs.emplace(resource, std::move(*cost));
			}
			economy.Generators.push_back(std::move(generator));
		}
		return economy;
	}

	std::span<const EconomyTemplate> BuiltInEconomyTemplates() {
		// Doubles production every 10 purchases.
		static const std::vector<GE::Threshold> tens{{10, 2}, {20, 2}, {30, 2}, {40, 2}, {50, 2}};
		static const std::array templates{
			EconomyTemplate{.Id = "click_academy", .Name = "Click Academy",
				.Description = "Five education tiers sharing one resource, with linear income and exponential costs.",
				.Generators = {
					{"Students", "clicks", {.Family = GrowthFamily::Linear, .Scale = 1},
						{{"clicks", {.Family = GrowthFamily::Exponential, .Scale = 10, .Base = 1.15}}}},
					{"Classrooms", "clicks", {.Family = GrowthFamily::Linear, .Scale = 10},
						{{"clicks", {.Family = GrowthFamily::Exponential, .Scale = 100, .Base = 1.15}}}},
					{"Schools", "clicks", {.Family = GrowthFamily::Linear, .Scale = 100},
						{{"clicks", {.Family = GrowthFamily::Exponential, .Scale = 1500, .Base = 1.15}}}},
					{"Universities", "clicks", {.Family = GrowthFamily::Linear, .Scale = 1000},
						{{"clicks", {.Family = GrowthFamily::Exponential, .Scale = 25000, .Base = 1.15}}}},
					{"States", "clicks", {.Family = GrowthFamily::Linear, .Scale = 10000},
						{{"clicks", {.Family = GrowthFamily::Exponential, .Scale = 400000, .Base = 1.15}}}}
				}},
			EconomyTemplate{.Id = "revolution_chain", .Name = "Revolution Chain",
				.Description = "Miners earn points, and each higher tier builds more of the tier below it.",
				.Generators = {
					{"Miners", "points", {.Family = GrowthFamily::Linear, .Scale = 1},
						{{"points", {.Family = GrowthFamily::Exponential, .Scale = 10, .Base = 1.15}}}, OneSecond, "", tens},
					{"Drills", "", {.Family = GrowthFamily::Linear, .Scale = 0.1},
						{{"points", {.Family = GrowthFamily::Exponential, .Scale = 100, .Base = 1.3}}}, OneSecond, "Miners", tens},
					{"Factories", "", {.Family = GrowthFamily::Linear, .Scale = 0.05},
						{{"points", {.Family = GrowthFamily::Exponential, .Scale = 2000, .Base = 1.6}}}, OneSecond, "Drills", tens},
					{"Megacorps", "", {.Family = GrowthFamily::Linear, .Scale = 0.02},
						{{"points", {.Family = GrowthFamily::Exponential, .Scale = 50000, .Base = 2}}}, OneSecond, "Factories", tens}
				},
				.Click = GE::ClickRule{"points", "1 + x", "points", "25 * 1.5 ^ x"}}
		};
		return templates;
	}
}
