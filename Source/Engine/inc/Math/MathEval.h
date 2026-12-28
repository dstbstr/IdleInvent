#pragma once

#include "Platform/NumTypes.h"

#include <expected>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <optional>
#include <vector>

namespace Math {
	struct ExpressionToken;
	using VarMap = std::map<std::string, f64>;

	f64 Eval(std::string_view expr, const VarMap& variables = {});
	std::expected<f64, std::string> TryEval(std::string_view expr, const VarMap& variables = {});

	f64 Eval(std::span<const ExpressionToken> postfix, const VarMap& variables = {});

	// Cache belongs to an unchanged postfix sequence; failed conversions remain deferred.
	struct NumericLiterals {
		explicit NumericLiterals(std::span<const ExpressionToken> postfix);
		std::vector<std::optional<f64>> Values;
		std::string DecimalPoint;
		bool LocaleSensitive{};
	};
	f64 Eval(std::span<const ExpressionToken> postfix, const VarMap& variables, const NumericLiterals& literals);
	f64 Eval(std::span<const ExpressionToken> postfix, f64 x);
	f64 Eval(std::span<const ExpressionToken> postfix, f64 x, const NumericLiterals& literals);
}