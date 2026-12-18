#pragma once

#include "Platform/NumTypes.h"

#include <expected>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace Math {
	struct ExpressionToken;
	using VarMap = std::map<std::string, f64>;

	f64 Eval(std::string_view expr, const VarMap& variables = {});
	std::expected<f64, std::string> TryEval(std::string_view expr, const VarMap& variables = {});

	f64 Eval(std::span<const ExpressionToken> postfix, const VarMap& variables = {});
}