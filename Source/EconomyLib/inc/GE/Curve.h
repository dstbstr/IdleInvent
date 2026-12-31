#pragma once

#include "Math/MathEval.h"
#include "Math/MathParser.h"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace GE {
    struct CurveThreshold {
        s32 Index{0};
        f64 Multiplier{1.0};
        bool operator==(const CurveThreshold&) const = default;
    };

    class Curve {
    public:
        Curve() = default;
        explicit Curve(const std::string& expr) {
			SetExpression(expr);
		}

		void SetExpression(const std::string& expr) {
			auto postfix = Math::ToPostfix(Math::Normalize(Math::Tokenize(expr)));
			Math::NumericLiterals literals(postfix);
            m_Expression = expr;
			m_Postfix = std::move(postfix);
			m_Literals = std::move(literals);
		}

        const std::string& GetExpression() const { return m_Expression; }
        bool DependsOnlyOnX() const {
            for(const auto& token : m_Postfix)
                if(token.Type == Math::ExpressionTokenType::Variable && token.Text != "x") return false;
            return true;
        }
        f64 Evaluate(const Math::VarMap& vars) const {
            auto x = vars.find("x");
            return Evaluate(vars, x != vars.end() ? x->second : 0);
        }
        // Thresholds are reached by thresholdCount, which can differ from the curve's x.
        f64 Evaluate(const Math::VarMap& vars, f64 thresholdCount) const {
            auto value = Math::Eval(m_Postfix, vars, m_Literals);
            for(const auto& threshold : Thresholds) {
                if(threshold.Index < 0 || !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0)
                    throw std::invalid_argument("Curve thresholds require nonnegative counts and positive finite multipliers.");
                if(thresholdCount >= threshold.Index) value *= threshold.Multiplier;
            }
            return value;
        }

        f64 Evaluate(f64 x) const {
            auto value = Math::Eval(m_Postfix, x, m_Literals);
            for(const auto& threshold : Thresholds) {
                if(threshold.Index < 0 || !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0)
                    throw std::invalid_argument("Curve thresholds require nonnegative counts and positive finite multipliers.");
                if(x >= threshold.Index) value *= threshold.Multiplier;
            }
            return value;
        }

        std::vector<CurveThreshold> Thresholds{};

    private:
        std::string m_Expression{"1"};
        std::vector<Math::ExpressionToken> m_Postfix{{Math::ExpressionTokenType::Number, "1"}};
        Math::NumericLiterals m_Literals{m_Postfix};
    };
}