#include "Math/MathEval.h"
#include "Math/MathParser.h"
#include <clocale>

namespace Math {
	TEST(MathEval, ScalarXMatchesMapValuesAndErrors) {
		for(auto expression : {"1.25 + 2 * x", "sin(x) + sqrt(4)", "2 ^ x", "1 / x", "log(x)", "missing + x"}) {
			auto postfix = ToPostfix(Normalize(Tokenize(expression)));
			NumericLiterals literals(postfix);
			for(auto x : {-1.0, 0.0, 2.0}) {
				std::optional<double> value;
				std::string error;
				try { value = Eval(postfix, VarMap{{"x", x}}, literals); }
				catch(const std::logic_error& failure) { error = failure.what(); }
				if(value) {
					EXPECT_DOUBLE_EQ(Eval(postfix, x), *value);
					EXPECT_DOUBLE_EQ(Eval(postfix, x, literals), *value);
				} else {
					try { (void)Eval(postfix, x, literals); FAIL() << error; }
					catch(const std::logic_error& failure) { EXPECT_EQ(failure.what(), error); }
				}
			}
		}
	}

	TEST(MathEval, CachedLiteralsPreserveValuesAndDeferredErrors) {
		for(auto expression : {"1.25 + 2 * x", "-0.0", "sqrt(4) + 2 ^ x", "1 / 0", "missing + 2"}) {
			auto postfix = ToPostfix(Normalize(Tokenize(expression)));
			NumericLiterals literals(postfix);
			for(auto x : {0.0, 1.0, 3.0}) {
				VarMap vars{{"x", x}};
				try {
					auto original = Eval(postfix, vars);
					EXPECT_DOUBLE_EQ(Eval(postfix, vars, literals), original);
				} catch(const std::logic_error& error) {
					try {
						(void)Eval(postfix, vars, literals);
						FAIL() << "Expected error: " << error.what();
					} catch(const std::logic_error& cached) {
						EXPECT_STREQ(cached.what(), error.what());
					}
				}
			}
		}
		std::vector<ExpressionToken> postfix{{ExpressionTokenType::Variable, "missing"},
			{ExpressionTokenType::Number, "1e9999"}, {ExpressionTokenType::BinaryOperator, "+"}};
		NumericLiterals literals(postfix);
		try {
			(void)Eval(postfix, {}, literals);
			FAIL();
		} catch(const std::invalid_argument& error) {
			EXPECT_STREQ(error.what(), "Unknown variable: missing");
		}
		EXPECT_THROW(Eval(postfix, {{"missing", 1}}, literals), std::out_of_range);
		postfix[1].Text = "invalid";
		NumericLiterals invalid(postfix);
		EXPECT_THROW(Eval(postfix, {{"missing", 1}}, invalid), std::invalid_argument);
	}

	TEST(MathEval, CachedLiteralsFallBackWhenNumericLocaleChanges) {
		struct Restore {
			std::string Locale{std::setlocale(LC_NUMERIC, nullptr)};
			~Restore() { std::setlocale(LC_NUMERIC, Locale.c_str()); }
		} restore;
		ASSERT_NE(std::setlocale(LC_NUMERIC, "C"), nullptr);
		std::vector<ExpressionToken> postfix{{ExpressionTokenType::Number, "1.5"}};
		NumericLiterals literals(postfix);
		bool changed = false;
		for(auto locale : {"German_Germany.1252", "de_DE.UTF-8", "de_DE"}) {
			if(std::setlocale(LC_NUMERIC, locale)) { changed = true; break; }
		}
		ASSERT_TRUE(changed) << "No comma-decimal locale is installed.";
		EXPECT_DOUBLE_EQ(Eval(postfix, {}, literals), Eval(postfix));
		NumericLiterals localized(postfix);
		ASSERT_NE(std::setlocale(LC_NUMERIC, "C"), nullptr);
		EXPECT_DOUBLE_EQ(Eval(postfix, {}, localized), 1.5);
	}

	TEST(MathEval, Eval_SimpleNumber_ReturnsNumber) {
		ASSERT_EQ(Eval("42"), 42.0);
	}
	TEST(MathEval, Eval_Addition_ReturnsSum) {
		ASSERT_EQ(Eval("1 + 2"), 3.0);
	}
	TEST(MathEval, Eval_Subtraction_ReturnsDifference) {
		ASSERT_EQ(Eval("5 - 3"), 2.0);
	}
	TEST(MathEval, Eval_Multiplication_ReturnsProduct) {
		ASSERT_EQ(Eval("4 * 3"), 12.0);
	}
	TEST(MathEval, Eval_Division_ReturnsQuotient) {
		ASSERT_EQ(Eval("10 / 2"), 5.0);
	}
	TEST(MathEval, Eval_Exponent_ReturnsExponent) {
		ASSERT_EQ(Eval("2 ^ 3"), 8.0);
	}
	TEST(MathEval, Eval_Parentheses_ReturnsCorrectResult) {
		ASSERT_EQ(Eval("2 * (3 + 4)"), 14.0);
	}
	TEST(MathEval, Eval_ComplexExpression_ReturnsCorrectResult) {
		ASSERT_EQ(Eval("1 + 2 * 3"), 7.0);
		ASSERT_EQ(Eval("(1 + 2) * 3"), 9.0);
		ASSERT_EQ(Eval("10 / (5 - 3)"), 5.0);
	}
	TEST(MathEval, Eval_WhitespaceHandling_ReturnsCorrectResult) {
		ASSERT_EQ(Eval("  1 + 2 "), 3.0);
		ASSERT_EQ(Eval("3*4"), 12.0);
		ASSERT_EQ(Eval(" 5 / 2 "), 2.5);
	}
	TEST(MathEval, Eval_NestedParentheses_ReturnsCorrectResult) {
		ASSERT_EQ(Eval("2 * (3 + (4 - 1))"), 12.0);
		ASSERT_EQ(Eval("(1 + (2 * 3)) - 4"), 3.0);
	}

	TEST(MathEval, Eval_WithVariableX_ReturnsCorrectResult) {
		VarMap vars{ { "x", 3.0 } };
		ASSERT_EQ(Eval("x + 2", vars), 5.0);
		ASSERT_EQ(Eval("2 * x - 1", vars), 5.0);
		ASSERT_EQ(Eval("(x + 1) * (x - 1)", vars), 8.0);
	}
}
