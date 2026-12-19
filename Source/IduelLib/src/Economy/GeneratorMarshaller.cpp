#include "Iduel/Economy/GeneratorMarshaller.h"

#include <format>
#include <iostream>
#include <iomanip>
#include <string>
#include <sstream>
#include <stdexcept>

namespace {
	using namespace Iduel;
	void SerializeThreshold(const Threshold& threshold, std::ostream& os) {
		os << std::format("t:{} {} {}\n",
			threshold.Index,
			threshold.IncomeMultiplier,
			threshold.SpeedMultiplier);
	}
	void SerializeGenerator(const Generator& generator, std::ostream& os) {
		os << "g:" << std::quoted(generator.Name) << ' '
			<< std::quoted(generator.OutputResource) << ' '
			<< std::quoted(generator.Income.GetExpression()) << ' '
			<< generator.TimePerIncome.count() << '\n';

		for(const auto& [name, curve]: generator.Costs) {
			os << "c:" << std::quoted(name) << ' ' << std::quoted(curve.GetExpression()) << '\n';
		}
	}
	void SerializeHeader(const GeneratorFile& file, std::ostream& os) {
		os << "h:" << std::quoted(file.Name) << '\n';
	}

	Threshold ParseThreshold(const std::string& line) {
		Threshold threshold{};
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

	GeneratorFile ParseFileHeader(const std::string& line) {
		std::string name;
		std::istringstream iss(line.substr(2));
		if (!(iss >> std::quoted(name))) {
			throw std::invalid_argument("Failed to parse file header line: " + line);
		}
		return GeneratorFile{ .Name = name };
	}
}

namespace Iduel {
	void SerializeGenerators(const GeneratorFile& file, std::ostream& os) {
		SerializeHeader(file, os);
		for(const auto& generator : file.Generators) {
			SerializeGenerator(generator, os);
			for (const auto& threshold : generator.Thresholds) {
				SerializeThreshold(threshold, os);
			}
		}
	}

	GeneratorFile DeserializeGenerators(std::istream& is) {
		GeneratorFile result;
		std::string line;
		while(std::getline(is, line)) {
			if(line.find_first_not_of(" \t\r") == std::string::npos) continue;

			if(line.starts_with("h:")) {
				result = ParseFileHeader(line);
			} else if(line.starts_with("g:")) {
				result.Generators.push_back(ParseGenerator(line));
			} else if(line.starts_with("t:")) {
				if (result.Generators.empty()) throw std::invalid_argument("Threshold found before any generator");
				result.Generators.back().Thresholds.push_back(ParseThreshold(line));
			} else if(line.starts_with("c:")) {
				if (result.Generators.empty()) throw std::invalid_argument("Cost curve found before any generator");
				result.Generators.back().Costs.emplace(ParseCurve(line));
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