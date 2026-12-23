#include <EconomyTool/GrowthCurve.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>

namespace {
	std::string Number(double value) {
		// The expression tokenizer does not support scientific notation.
		char buffer[1024];
		auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed);
		if(error != std::errc{}) throw std::invalid_argument("Cannot represent growth curve parameter.");
		return std::string(buffer, end);
	}
}

namespace EconomyTool {
	std::expected<GE::Curve, std::string> GrowthCurve::Generate() const {
		try {
			if(Expression) return GE::Curve(*Expression);
			if(!std::isfinite(Scale) || Scale <= 0) return std::unexpected("Scale must be finite and positive.");
			if(!std::isfinite(Offset) || Offset < 0) return std::unexpected("Offset must be finite and nonnegative.");
			if(!std::isfinite(Shift) || Shift < 0) return std::unexpected("Shift must be finite and nonnegative.");
			auto x = std::format("(x + {})", Number(Shift));
			std::string expression;
			switch(Family) {
			case GrowthFamily::Constant:
				expression = std::format("{} + {}", Number(Scale), Number(Offset));
				break;
			case GrowthFamily::Logarithmic:
				if(Shift <= 0 || Scale * std::log(Shift) + Offset < 0)
					return std::unexpected("Logarithmic curves need a positive shift and nonnegative starting value.");
				expression = std::format("{} * log({}) + {}", Number(Scale), x, Number(Offset));
				break;
			case GrowthFamily::FractionalPower:
				if(!std::isfinite(Power) || Power <= 0 || Power >= 1) return std::unexpected("Fractional power must be between zero and one.");
				expression = std::format("{} * {} ^ {} + {}", Number(Scale), x, Number(Power), Number(Offset));
				break;
			case GrowthFamily::Linear:
				expression = std::format("{} * {} + {}", Number(Scale), x, Number(Offset));
				break;
			case GrowthFamily::Polynomial:
				if(Degree < 1) return std::unexpected("Polynomial degree must be at least one.");
				expression = std::format("{} * {} ^ {} + {}", Number(Scale), x, Degree, Number(Offset));
				break;
			case GrowthFamily::Exponential:
				if(!std::isfinite(Base) || Base <= 1) return std::unexpected("Exponential base must be finite and greater than one.");
				expression = std::format("{} * {} ^ {} + {}", Number(Scale), Number(Base), x, Number(Offset));
				break;
			default: return std::unexpected("Unknown growth family.");
			}
			return GE::Curve(expression);
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot generate growth curve: ") + error.what());
		}
	}

	std::expected<GrowthCurvePair, std::string> ShuffleGrowthCurves(const PurchasePacing& pacing, std::mt19937_64& random,
		GrowthFamily left, GrowthFamily right) {
		if(pacing.Horizon < 3) return std::unexpected("Turnaround generation needs at least three purchases.");
		if(!std::isfinite(pacing.TurnaroundPercent) || pacing.TurnaroundPercent <= 0 || pacing.TurnaroundPercent >= 100)
			return std::unexpected("Turnaround must be strictly between 0% and 100%.");
		if(!std::isfinite(pacing.InitialWait) || !std::isfinite(pacing.MinimumWait) || pacing.MinimumWait <= 0 || pacing.InitialWait <= pacing.MinimumWait)
			return std::unexpected("Initial wait must be greater than a positive minimum wait.");
		if(!std::isfinite(pacing.BaselineIncome) || pacing.BaselineIncome < 0)
			return std::unexpected("Baseline income must be finite and nonnegative.");
		if(left <= GrowthFamily::Constant || right > GrowthFamily::Exponential || left >= right)
			return std::unexpected("Turnaround shuffle needs rising income and a faster-growing cost family. Other pairs can still be compared manually.");

		GrowthCurvePair result{.Left = {.Family = left}, .Right = {.Family = right}};
		for(auto* curve : {&result.Left, &result.Right}) {
			curve->Degree = std::uniform_int_distribution<int>(2, 3)(random);
			curve->Power = std::uniform_real_distribution<double>(0.4, 0.8)(random);
		}
		auto exponent = [](const GrowthCurve& curve) {
			if(curve.Family == GrowthFamily::FractionalPower) return curve.Power;
			if(curve.Family == GrowthFamily::Linear) return 1.0;
			return static_cast<double>(curve.Degree);
		};
		auto p = exponent(result.Left);
		auto q = exponent(result.Right);
		auto turnaround = pacing.TurnaroundOwned();
		auto incomeFloor = std::uniform_real_distribution<double>(0.02, 0.08)(random);
		auto magnitude = std::max(1.0, pacing.BaselineIncome / incomeFloor) * std::uniform_real_distribution<double>(1, 10)(random);
		auto logarithmic = left == GrowthFamily::Logarithmic;
		auto exponential = right == GrowthFamily::Exponential;
		auto logOffset = std::max(1.0, 1 / q);

		// Equal logarithmic derivatives put the minimum of cost / total income at the turnaround.
		auto shape = [&](double shift) {
			auto initial = logarithmic ? logOffset + std::log1p(shift) : 1 + incomeFloor;
			auto atTurn = logarithmic ? initial + std::log1p(turnaround / shift) : incomeFloor + std::pow(1 + turnaround / shift, p);
			auto rate = logarithmic ? 1 / ((turnaround + shift) * atTurn)
				: p * std::pow(1 + turnaround / shift, p - 1) / (shift * atTurn);
			auto costShift = q / rate - turnaround;
			auto logRatio = std::log(atTurn / initial) + (exponential ? -rate * turnaround : q * std::log(costShift / (turnaround + costShift)));
			return std::array{rate, costShift, logRatio};
		};
		auto desired = std::log(pacing.InitialWait) - std::log(pacing.MinimumWait);
		auto low = std::log(turnaround) - 100;
		auto high = std::log(turnaround) + 40;
		if(!(shape(std::exp(low))[2] >= desired && shape(std::exp(high))[2] <= desired))
			return std::unexpected("These wait targets cannot be represented with the selected families. Try a smaller initial/minimum wait ratio.");
		for(int i = 0; i < 100; ++i) {
			auto mid = (low + high) / 2;
			if(shape(std::exp(mid))[2] > desired) low = mid;
			else high = mid;
		}
		auto shift = std::exp((low + high) / 2);
		auto [rate, costShift, logRatio] = shape(shift);
		result.Left.Shift = shift;
		result.Left.Scale = logarithmic ? magnitude : magnitude / std::pow(shift, p);
		result.Left.Offset = magnitude * (logarithmic ? logOffset + std::log1p(1 / shift) : incomeFloor) - pacing.BaselineIncome;
		result.Right.Shift = exponential ? 0 : costShift;
		result.Right.Base = exponential ? std::exp(rate) : 1.1;
		auto income = result.Left.Generate();
		auto cost = result.Right.Generate();
		if(!income) return std::unexpected(income.error());
		if(!cost) return std::unexpected(cost.error());
		try {
			auto vars = Math::VarMap{{"x", turnaround}};
			result.Right.Scale = pacing.MinimumWait * (pacing.BaselineIncome + income->Evaluate(vars)) / cost->Evaluate(vars);
			auto scaledCost = result.Right.Generate();
			if(!scaledCost) return std::unexpected(scaledCost.error());
			auto initial = scaledCost->Evaluate({{"x", 0}}) / (pacing.BaselineIncome + income->Evaluate({{"x", 0}}));
			if(std::abs(initial / pacing.InitialWait - 1) > 1e-6)
				return std::unexpected("Cannot represent these wait targets accurately with the selected families.");
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot generate purchase pacing: ") + error.what());
		}
		auto waits = SamplePurchaseTimes(result, pacing.Horizon, pacing.BaselineIncome);
		if(!waits) return std::unexpected(waits.error());
		return result;
	}

	std::expected<std::vector<PurchaseWait>, std::string> SamplePurchaseTimes(const GrowthCurvePair& curves, int horizon, double baselineIncome) {
		if(horizon <= 0) return std::unexpected("Purchase horizon must be positive.");
		if(!std::isfinite(baselineIncome) || baselineIncome < 0) return std::unexpected("Baseline income must be finite and nonnegative.");
		auto income = curves.Left.Generate();
		auto cost = curves.Right.Generate();
		if(!income) return std::unexpected("Income curve: " + income.error());
		if(!cost) return std::unexpected("Cost curve: " + cost.error());
		auto count = static_cast<size_t>(std::min(horizon, 501));
		std::vector<PurchaseWait> result;
		result.reserve(count);
		try {
			for(size_t i = 0; i < count; ++i) {
				auto owned = count == 1 ? 0 : i * static_cast<size_t>(horizon - 1) / (count - 1);
				auto vars = Math::VarMap{{"x", static_cast<double>(owned)}};
				auto rate = baselineIncome + income->Evaluate(vars);
				auto price = cost->Evaluate(vars);
				if(!std::isfinite(rate) || rate < 0 || price < 0)
					return std::unexpected(std::format("Invalid income or cost at purchase {}.", owned + 1));
				if(price > 0 && rate == 0)
					return std::unexpected(std::format("Purchase {} is unreachable: positive cost with zero income. Add baseline income or change the income curve.", owned + 1));
				auto seconds = price == 0 ? 0 : price / rate;
				if(!std::isfinite(seconds)) return std::unexpected(std::format("Wait time overflows at purchase {}.", owned + 1));
				result.push_back({static_cast<double>(owned + 1), seconds});
			}
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate purchase times: ") + error.what());
		}
		return result;
	}
}
