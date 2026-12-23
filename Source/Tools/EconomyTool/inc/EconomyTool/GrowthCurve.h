#pragma once

#include <GE/Curve.h>

#include <expected>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace EconomyTool {
	enum class GrowthFamily { Constant, Logarithmic, FractionalPower, Linear, Polynomial, Exponential };

	struct GrowthCurve {
		GrowthFamily Family{GrowthFamily::Polynomial};
		double Scale{1};
		double Offset{0};
		int Degree{2};
		double Base{1.1};
		double Power{0.5};
		double Shift{0};
		std::optional<std::string> Expression;

		std::expected<GE::Curve, std::string> Generate() const;
	};

	struct GrowthCurvePair {
		GrowthCurve Left;
		GrowthCurve Right{.Family = GrowthFamily::Exponential};
	};

	struct PurchasePacing {
		int Horizon{100};
		double TurnaroundPercent{27.5};
		double InitialWait{10};
		double MinimumWait{0.5};
		double BaselineIncome{1};

		double TurnaroundOwned() const { return (Horizon - 1.0) * (TurnaroundPercent / 100); }
	};

	std::expected<GrowthCurvePair, std::string> ShuffleGrowthCurves(const PurchasePacing& pacing, std::mt19937_64& random,
		GrowthFamily left = GrowthFamily::Polynomial, GrowthFamily right = GrowthFamily::Exponential);

	struct PurchaseWait {
		double Purchase;
		double Seconds;
	};

	std::expected<std::vector<PurchaseWait>, std::string> SamplePurchaseTimes(const GrowthCurvePair& curves, int horizon, double baselineIncome);
}
