#include "Math/MathEval.h"
#include "Math/MathTokenizer.h"
#include "Math/MathParser.h"

#include <map>
#include <clocale>

namespace {
}

namespace Math {
	NumericLiterals::NumericLiterals(std::span<const ExpressionToken> postfix)
		: Values(postfix.size()), DecimalPoint(std::localeconv()->decimal_point) {
		for(size_t i = 0; i < postfix.size(); ++i) {
			if(postfix[i].Type != ExpressionTokenType::Number) continue;
			LocaleSensitive |= postfix[i].Text.find_first_not_of("0123456789eE+-") != std::string::npos;
			try {
				Values[i] = std::stod(postfix[i].Text);
			} catch(const std::logic_error&) {
				// Conversion errors must occur only when evaluation reaches this token.
			}
		}
	}

	template<typename TVariable>
	static f64 Evaluate(std::span<const ExpressionToken> postfix, TVariable variable,
		std::span<const std::optional<f64>> literals) {
		std::vector<f64> stack;
		stack.reserve(postfix.size());

		auto pop = [&] {
			if (stack.empty()) throw std::invalid_argument("Stack underflow");
			auto val = stack.back();
			stack.pop_back();
			return val;
			};

		for (size_t i = 0; i < postfix.size(); ++i) {
			const auto& token = postfix[i];
			switch (token.Type) {
				using enum ExpressionTokenType;
			case Number:
				stack.push_back(!literals.empty() && literals[i] ? *literals[i] : std::stod(token.Text));
				break;
			case Variable:
				stack.push_back(variable(token.Text));
				break;

			case UnaryOperator: {
				auto val = pop();
				if (token.Text == "-") val = -val;
				else if (token.Text != "+") throw std::invalid_argument("Unknown unary operator: " + std::string(token.Text));
				stack.push_back(val);
				break;
			}
			case BinaryOperator: {
				auto right = pop();
				auto left = pop();
				f64 value = 0.0;
				if (token.Text == "+") value = left + right;
				else if (token.Text == "-") value = left - right;
				else if (token.Text == "*") value = left * right;
				else if (token.Text == "/") {
					if (right == 0.0) throw std::invalid_argument("Division by zero");
					value = left / right;
				}
				else if (token.Text == "^") value = std::pow(left, right);
				else throw std::invalid_argument("Unknown binary operator: " + std::string(token.Text));
				stack.push_back(value);
				break;
			}
			case Function: {
				auto val = pop();
				if (token.Text == "sin") val = std::sin(val);
				else if (token.Text == "cos") val = std::cos(val);
				else if (token.Text == "tan") val = std::tan(val);
				else if (token.Text == "log") {
					if (val <= 0.0) throw std::invalid_argument("Logarithm of non-positive number");
					val = std::log(val);
				}
				else if (token.Text == "sqrt") val = std::sqrt(val);
				else throw std::invalid_argument("Unknown function: " + std::string(token.Text));
				stack.push_back(val);
				break;
			}
			default: throw std::invalid_argument("Unexpected token type in postfix expression");
			}

			if (!std::isfinite(stack.back())) throw std::invalid_argument("Non-finite result during evaluation");
		}

		if (stack.size() != 1) throw std::invalid_argument("Invalid expression: stack size not equal to 1 after evaluation");
		return stack.back();
	}

	f64 Eval(std::span<const ExpressionToken> postfix, const VarMap& variables) {
		return Evaluate(postfix, [&](const std::string& name) {
			auto found = variables.find(name);
			if(found == variables.end()) throw std::invalid_argument("Unknown variable: " + name);
			return found->second;
		}, {});
	}

	f64 Eval(std::span<const ExpressionToken> postfix, const VarMap& variables, const NumericLiterals& literals) {
		return Evaluate(postfix, [&](const std::string& name) {
			auto found = variables.find(name);
			if(found == variables.end()) throw std::invalid_argument("Unknown variable: " + name);
			return found->second;
		}, literals.Values.size() == postfix.size()
			&& (!literals.LocaleSensitive || literals.DecimalPoint == std::localeconv()->decimal_point)
			? std::span<const std::optional<f64>>{literals.Values} : std::span<const std::optional<f64>>{});
	}

	f64 Eval(std::span<const ExpressionToken> postfix, f64 x) {
		return Evaluate(postfix, [x](const std::string& name) {
			if(name != "x") throw std::invalid_argument("Unknown variable: " + name);
			return x;
		}, {});
	}

	f64 Eval(std::span<const ExpressionToken> postfix, f64 x, const NumericLiterals& literals) {
		return Evaluate(postfix, [x](const std::string& name) {
			if(name != "x") throw std::invalid_argument("Unknown variable: " + name);
			return x;
		}, literals.Values.size() == postfix.size()
			&& (!literals.LocaleSensitive || literals.DecimalPoint == std::localeconv()->decimal_point)
			? std::span<const std::optional<f64>>{literals.Values} : std::span<const std::optional<f64>>{});
	}

	f64 Eval(std::string_view expr, const std::map<std::string, f64>& variables) {
		auto postfix = ToPostfix(Normalize(Tokenize(expr)));
		return Eval(postfix, variables);
	}

	std::expected<f64, std::string> TryEval(std::string_view expr, const std::map<std::string, f64>& variables) {
		try {
			return Eval(expr, variables);
		} catch (const std::logic_error& err) {
			return std::unexpected(std::string(err.what()));
		}
	}
}