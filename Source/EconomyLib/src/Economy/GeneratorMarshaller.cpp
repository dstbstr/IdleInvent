#include "GE/Economy/GeneratorMarshaller.h"

#include <format>
#include <iostream>
#include <iomanip>
#include <string>
#include <sstream>
#include <stdexcept>

namespace {
	using namespace GE;
	void SerializeThreshold(const Threshold& threshold, std::ostream& os) {
		os << std::format("{}:{} {} {}\n", threshold.AllGenerators ? "a" : "t",
			threshold.Index,
			threshold.IncomeMultiplier,
			threshold.SpeedMultiplier);
	}
	void SerializeCurveThresholds(const char* kind, const std::string& resource, const Curve& curve, std::ostream& os) {
		for(const auto& threshold : curve.Thresholds)
			os << "m:" << std::quoted(kind) << ' ' << std::quoted(resource) << ' '
				<< threshold.Index << ' ' << std::format("{}", threshold.Multiplier) << '\n';
	}
	void SerializeGenerator(const Generator& generator, std::ostream& os) {
		os << "g:" << std::quoted(generator.Name) << ' '
			<< std::quoted(generator.OutputResource) << ' '
			<< std::quoted(generator.Income.GetExpression()) << ' '
			<< generator.TimePerIncome.count() << '\n';

		for(const auto& [name, curve]: generator.Costs) {
			os << "c:" << std::quoted(name) << ' ' << std::quoted(curve.GetExpression()) << '\n';
		}
		if(generator.PayoutIntervalMultiplier.GetExpression() != "1")
			os << "s:" << std::quoted(generator.PayoutIntervalMultiplier.GetExpression()) << '\n';
		if(!generator.Produces.empty()) os << "n:" << std::quoted(generator.Produces) << '\n';
		SerializeCurveThresholds("income", "", generator.Income, os);
		SerializeCurveThresholds("interval", "", generator.PayoutIntervalMultiplier, os);
		for(const auto& [name, curve] : generator.Costs) SerializeCurveThresholds("cost", name, curve, os);
	}
	void SerializeHeader(const Economy& economy, std::ostream& os) {
		os << "h:" << std::quoted(economy.Name) << '\n';
	}

	Threshold ParseThreshold(const std::string& line) {
		Threshold threshold{};
		threshold.AllGenerators = line.starts_with("a:");
		std::istringstream iss(line.substr(2));
		if(!(iss >> threshold.Index 
			>> threshold.IncomeMultiplier 
			>> threshold.SpeedMultiplier)) {
			throw std::invalid_argument("Failed to parse threshold line: " + line);
		}
		if (threshold.IncomeMultiplier <= 0.0 || threshold.SpeedMultiplier <= 0.0) {
			throw std::invalid_argument("Threshold multipliers must be positive");
		}
		if (!std::isfinite(threshold.IncomeMultiplier) || !std::isfinite(threshold.SpeedMultiplier)) {
			throw std::invalid_argument("Threshold multipliers must be finite");
		}
		return threshold;
	}

	std::pair<std::string, Curve> ParseCurve(const std::string& line) {
		std::string name, expr;
		std::istringstream iss(line.substr(2));
		if (!(iss >> std::quoted(name) >> std::quoted(expr))) {
			throw std::invalid_argument("Failed to parse curve line: " + line);
		}
		return {name, Curve(expr)};
	}

	void ParseCurveThreshold(Generator& generator, const std::string& line) {
		std::string kind, resource;
		CurveThreshold threshold;
		std::istringstream iss(line.substr(2));
		if(!(iss >> std::quoted(kind) >> std::quoted(resource) >> threshold.Index >> threshold.Multiplier) ||
			threshold.Index < 0 || !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0)
			throw std::invalid_argument("Invalid curve threshold: " + line);
		iss >> std::ws;
		if(!iss.eof()) throw std::invalid_argument("Invalid curve threshold: " + line);
		Curve* curve = nullptr;
		if(kind == "income" && resource.empty()) curve = &generator.Income;
		else if(kind == "interval" && resource.empty()) curve = &generator.PayoutIntervalMultiplier;
		else if(kind == "cost") {
			auto it = generator.Costs.find(resource);
			if(it != generator.Costs.end()) curve = &it->second;
		}
		if(!curve) throw std::invalid_argument("Unknown curve in threshold: " + line);
		curve->Thresholds.push_back(threshold);
	}

	Generator ParseGenerator(const std::string& line) {
		std::string name, outputResource, income, cost;
		BaseTime::rep duration{};
		std::istringstream iss(line.substr(2));

		if(!(iss >> std::quoted(name)
			>> std::quoted(outputResource)
			>> std::quoted(income)
			>> duration)) {
			throw std::invalid_argument("Failed to parse generator line: " + line);
		}
		if (duration <= 0) throw std::invalid_argument("Duration must be positive");

		return Generator{
			.Name = name,
			.OutputResource = outputResource,
			.Income = Curve{ income },
			.TimePerIncome = BaseTime(duration)
		};
	}

	Economy ParseEconomyHeader(const std::string& line) {
		std::string name;
		std::istringstream iss(line.substr(2));
		if (!(iss >> std::quoted(name))) {
			throw std::invalid_argument("Failed to parse economy header line: " + line);
		}
		return Economy{ .Name = name };
	}
}

namespace GE {
	void SerializeGenerators(const Economy& economy, std::ostream& os) {
		SerializeHeader(economy, os);
		if(economy.Prestige) {
			auto& rule = *economy.Prestige;
			if(rule.Type != PrestigeType::Discrete) throw std::invalid_argument("Unsupported prestige type.");
			os << "p:discrete " << std::quoted(rule.Resource) << ' ' << std::quoted(rule.Requirement) << std::format(" {}{}\n", rule.BonusPerLevel, rule.Compounding ? " compound" : "");
		}
		if(economy.IncomeTick) os << "i:" << economy.IncomeTick->count() << '\n';
		if(economy.Click) {
			auto& click = *economy.Click;
			os << "k:" << std::quoted(click.OutputResource) << ' ' << std::quoted(click.Income) << ' '
				<< std::quoted(click.CostResource) << ' ' << std::quoted(click.Cost) << '\n';
			for(auto [kind, thresholds] : {std::pair{"income", &click.IncomeThresholds}, {"cost", &click.CostThresholds}})
				for(auto& threshold : *thresholds)
					os << "q:" << kind << ' ' << threshold.Index << ' ' << std::format("{}", threshold.Multiplier) << '\n';
		}
		for(const auto& generator : economy.Generators) {
			SerializeGenerator(generator, os);
			for (const auto& threshold : generator.Thresholds) {
				SerializeThreshold(threshold, os);
			}
		}
	}

	Economy DeserializeGenerators(std::istream& is) {
		Economy result;
		std::string line;
		while(std::getline(is, line)) {
			if(line.find_first_not_of(" \t\r") == std::string::npos) continue;

			if(line.starts_with("h:")) {
				result = ParseEconomyHeader(line);
			} else if(line.starts_with("p:")) {
				std::istringstream iss(line.substr(2));
				std::string type;
				PrestigeRule rule;
				if(result.Prestige || !(iss >> type >> std::quoted(rule.Resource) >> std::quoted(rule.Requirement)) ||
					type != "discrete" || rule.Resource.empty() || rule.Requirement.empty())
					throw std::invalid_argument("Invalid or unsupported prestige rule: " + line);
				if(!(iss >> std::ws).eof() && (!(iss >> rule.BonusPerLevel) || !std::isfinite(rule.BonusPerLevel) || rule.BonusPerLevel <= 0))
					throw std::invalid_argument("Invalid prestige bonus: " + line);
				if(std::string mode; iss >> mode) {
					if(mode != "compound" || !(iss >> std::ws).eof()) throw std::invalid_argument("Invalid prestige bonus: " + line);
					rule.Compounding = true;
				}
				result.Prestige = std::move(rule);
			} else if(line.starts_with("i:")) {
				std::istringstream iss(line.substr(2));
				BaseTime::rep duration{};
				if(result.IncomeTick || !(iss >> duration) || duration <= 0 || !(iss >> std::ws).eof())
					throw std::invalid_argument("Invalid income tick: " + line);
				result.IncomeTick = BaseTime{duration};
			} else if(line.starts_with("k:")) {
				std::istringstream iss(line.substr(2));
				ClickRule rule;
				if(result.Click || !(iss >> std::quoted(rule.OutputResource) >> std::quoted(rule.Income)
					>> std::quoted(rule.CostResource) >> std::quoted(rule.Cost))
					|| rule.OutputResource.empty() || rule.Income.empty() || rule.CostResource.empty() || rule.Cost.empty()
					|| !(iss >> std::ws).eof())
					throw std::invalid_argument("Invalid click rule: " + line);
				result.Click = std::move(rule);
			} else if(line.starts_with("q:")) {
				std::istringstream iss(line.substr(2));
				std::string kind;
				CurveThreshold threshold;
				if(!result.Click || !(iss >> kind >> threshold.Index >> threshold.Multiplier) || threshold.Index < 0
					|| !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0 || !(iss >> std::ws).eof()
					|| (kind != "income" && kind != "cost"))
					throw std::invalid_argument("Invalid click threshold: " + line);
				(kind == "income" ? result.Click->IncomeThresholds : result.Click->CostThresholds).push_back(threshold);
			} else if(line.starts_with("g:")) {
				result.Generators.push_back(ParseGenerator(line));
			} else if(line.starts_with("t:") || line.starts_with("a:")) {
				if (result.Generators.empty()) throw std::invalid_argument("Threshold found before any generator");
				result.Generators.back().Thresholds.push_back(ParseThreshold(line));
			} else if(line.starts_with("c:")) {
				if (result.Generators.empty()) throw std::invalid_argument("Cost curve found before any generator");
				result.Generators.back().Costs.emplace(ParseCurve(line));
			} else if(line.starts_with("s:")) {
				if(result.Generators.empty()) throw std::invalid_argument("Interval curve found before any generator");
				std::string expression;
				std::istringstream iss(line.substr(2));
				if(!(iss >> std::quoted(expression))) throw std::invalid_argument("Invalid interval curve: " + line);
				iss >> std::ws;
				if(!iss.eof()) throw std::invalid_argument("Invalid interval curve: " + line);
				result.Generators.back().PayoutIntervalMultiplier.SetExpression(expression);
			} else if(line.starts_with("n:")) {
				if(result.Generators.empty()) throw std::invalid_argument("Produced generator found before any generator");
				std::istringstream iss(line.substr(2));
				auto& target = result.Generators.back().Produces;
				if(!target.empty() || !(iss >> std::quoted(target)) || target.empty() || !(iss >> std::ws).eof())
					throw std::invalid_argument("Invalid produced generator: " + line);
			} else if(line.starts_with("m:")) {
				if(result.Generators.empty()) throw std::invalid_argument("Curve threshold found before any generator");
				ParseCurveThreshold(result.Generators.back(), line);
			} else {
				throw std::invalid_argument("Unknown record type: " + line);
			}
		}

		if(is.bad() || (is.fail() && !is.eof())) {
			throw std::runtime_error("Failed to read from stream");
		}
		return result;
	}
}