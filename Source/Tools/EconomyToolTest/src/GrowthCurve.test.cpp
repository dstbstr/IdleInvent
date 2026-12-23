#include <EconomyTool/GrowthCurve.h>
#include <gtest/gtest.h>

#include <cmath>
#include <limits>

using namespace EconomyTool;

TEST(GrowthCurveTest, GeneratesPolynomialWithScaleDegreeAndOffset) {
	GrowthCurve parameters{.Scale = 2.5, .Offset = 7, .Degree = 3};
	auto curve = parameters.Generate();
	ASSERT_TRUE(curve) << curve.error();
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 0}}), 7);
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 2}}), 27);
	parameters.Degree = 1;
	curve = parameters.Generate();
	ASSERT_TRUE(curve) << curve.error();
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 4}}), 17);
}

TEST(GrowthCurveTest, GeneratesExponentialIncludingZeroAndFractionalCounts) {
	GrowthCurve parameters{.Family = GrowthFamily::Exponential, .Scale = 3, .Offset = 2, .Base = 1.5};
	auto curve = parameters.Generate();
	ASSERT_TRUE(curve) << curve.error();
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 0}}), 5);
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 2}}), 8.75);
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 0.5}}), 3 * std::sqrt(1.5) + 2);
	parameters.Base = std::nextafter(1.0, 2.0);
	curve = parameters.Generate();
	ASSERT_TRUE(curve) << curve.error();
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 10}}), 3 * std::pow(parameters.Base, 10) + 2);
}

TEST(GrowthCurveTest, PreservesSmallAndLargeCoefficientsWithoutScientificNotation) {
	for(auto scale : {1e-20, 1e20, 1.2345678901234567}) {
		auto curve = GrowthCurve{.Scale = scale}.Generate();
		ASSERT_TRUE(curve) << curve.error();
		EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 1}}), scale);
	}
}

TEST(GrowthCurveTest, CustomEquationOverridesComponentsWithoutDiscardingThem) {
	GrowthCurve parameters{.Scale = 2, .Degree = 3, .Expression = "1.235 * (x + 1) ^ 2 - x / 2"};
	auto curve = parameters.Generate();
	ASSERT_TRUE(curve) << curve.error();
	EXPECT_EQ(curve->GetExpression(), *parameters.Expression);
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 2}}), 1.235 * 9 - 1);
	parameters.Expression.reset();
	curve = parameters.Generate();
	ASSERT_TRUE(curve) << curve.error();
	EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 2}}), 16);
	parameters.Scale = -1;
	parameters.Expression = "x + 1";
	EXPECT_TRUE(parameters.Generate());
}

TEST(GrowthCurveTest, CustomEquationsDrivePurchasePacingAndReportErrors) {
	GrowthCurvePair curves{.Left = {.Expression = "2 * x + 1"}, .Right = {.Expression = "12 + x ^ 2"}};
	auto waits = SamplePurchaseTimes(curves, 3, 1);
	ASSERT_TRUE(waits) << waits.error();
	ASSERT_EQ(waits->size(), 3u);
	EXPECT_DOUBLE_EQ((*waits)[0].Seconds, 6);
	EXPECT_DOUBLE_EQ((*waits)[1].Seconds, 13.0 / 4);
	EXPECT_DOUBLE_EQ((*waits)[2].Seconds, 16.0 / 6);
	for(auto expression : {"", "x + )", "missing + 1", "1 / (x - 1)", "0 - 1"}) {
		curves.Left.Expression = expression;
		waits = SamplePurchaseTimes(curves, 3, 1);
		ASSERT_FALSE(waits) << expression;
		EXPECT_FALSE(waits.error().empty());
	}
}

TEST(GrowthCurveTest, RejectsParametersOutsideTheSelectedFamily) {
	GrowthCurve parameters;
	for(auto value : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
		parameters.Scale = value;
		EXPECT_FALSE(parameters.Generate());
	}
	parameters = {};
	parameters.Degree = 0;
	EXPECT_FALSE(parameters.Generate());
	parameters = {};
	parameters.Offset = -1;
	EXPECT_FALSE(parameters.Generate());
	parameters.Offset = std::numeric_limits<double>::infinity();
	EXPECT_FALSE(parameters.Generate());
	parameters.Offset = std::numeric_limits<double>::quiet_NaN();
	EXPECT_FALSE(parameters.Generate());
	parameters = {.Family = GrowthFamily::Exponential};
	for(auto value : {0.0, 1.0, -2.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
		parameters.Base = value;
		EXPECT_FALSE(parameters.Generate());
	}
	parameters.Family = static_cast<GrowthFamily>(-1);
	EXPECT_FALSE(parameters.Generate());
}

TEST(GrowthCurveTest, ShuffleMatchesWaitTargetsAcrossHorizonsAndTimeScales) {
	std::mt19937_64 random{42};
	for(auto horizon : {3, 100, 1000, 10000}) {
		for(auto percent : {1.0, 27.5, 50.0, 99.0}) {
			for(auto initial : {1.0, 10.0, 1000.0}) {
				PurchasePacing pacing{.Horizon = horizon, .TurnaroundPercent = percent, .InitialWait = initial};
				SCOPED_TRACE(::testing::Message() << "horizon=" << horizon << " percent=" << percent << " initial=" << initial);
				auto pair = ShuffleGrowthCurves(pacing, random);
				ASSERT_TRUE(pair) << pair.error();
				auto income = pair->Left.Generate();
				auto cost = pair->Right.Generate();
				ASSERT_TRUE(income);
				ASSERT_TRUE(cost);
				auto wait = [&](double x) { return cost->Evaluate({{"x", x}}) / (pacing.BaselineIncome + income->Evaluate({{"x", x}})); };
				EXPECT_NEAR(wait(0) / initial, 1, 1e-6);
				EXPECT_NEAR(wait(pacing.TurnaroundOwned()) / pacing.MinimumWait, 1, 1e-10);
				auto samples = SamplePurchaseTimes(*pair, horizon, pacing.BaselineIncome);
				ASSERT_TRUE(samples) << samples.error();
				EXPECT_NEAR(samples->front().Seconds / initial, 1, 1e-6);
				for(auto& point : *samples) EXPECT_GE(point.Seconds / pacing.MinimumWait, 1 - 1e-9);
			}
		}
	}
}

TEST(GrowthCurveTest, ShuffleIsReproducibleAndVariesBothCurves) {
	std::mt19937_64 random{17}, sameSeed{17};
	auto first = ShuffleGrowthCurves({}, random);
	auto repeated = ShuffleGrowthCurves({}, sameSeed);
	auto next = ShuffleGrowthCurves({}, random);
	ASSERT_TRUE(first);
	ASSERT_TRUE(repeated);
	ASSERT_TRUE(next);
	EXPECT_DOUBLE_EQ(first->Left.Scale, repeated->Left.Scale);
	EXPECT_DOUBLE_EQ(first->Right.Base, repeated->Right.Base);
	EXPECT_NE(first->Left.Scale, next->Left.Scale);
	EXPECT_NE(first->Right.Base, next->Right.Base);
}

TEST(GrowthCurveTest, ShuffleRejectsInvalidTargetsAndUnrepresentableRanges) {
	std::mt19937_64 random{42};
	for(auto horizon : {-1, 0, 1, 2}) EXPECT_FALSE(ShuffleGrowthCurves({.Horizon = horizon}, random));
	for(auto percent : {0.0, -1.0, 100.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
		EXPECT_FALSE(ShuffleGrowthCurves({.TurnaroundPercent = percent}, random));
	for(auto value : {-1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
		EXPECT_FALSE(ShuffleGrowthCurves({.InitialWait = value}, random));
		EXPECT_FALSE(ShuffleGrowthCurves({.MinimumWait = value}, random));
		EXPECT_FALSE(ShuffleGrowthCurves({.BaselineIncome = value}, random));
	}
	EXPECT_FALSE(ShuffleGrowthCurves({.InitialWait = 0.5}, random));
	EXPECT_FALSE(ShuffleGrowthCurves({.MinimumWait = 0}, random));
	auto result = ShuffleGrowthCurves({.TurnaroundPercent = 0.0001}, random);
	ASSERT_FALSE(result);
	EXPECT_FALSE(result.error().empty());
}

TEST(GrowthCurveTest, GeneratesAdditionalFamiliesWithScaleShiftAndOffset) {
	for(auto family : {GrowthFamily::Constant, GrowthFamily::Logarithmic, GrowthFamily::FractionalPower, GrowthFamily::Linear}) {
		GrowthCurve parameters{.Family = family, .Scale = 2, .Offset = 3, .Shift = 1};
		auto curve = parameters.Generate();
		ASSERT_TRUE(curve) << curve.error();
		switch(family) {
		case GrowthFamily::Constant:
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 0}}), 5);
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 3}}), 5);
			break;
		case GrowthFamily::Logarithmic:
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 0}}), 3);
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 3}}), 2 * std::log(4.0) + 3);
			break;
		case GrowthFamily::FractionalPower:
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 0}}), 5);
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 3}}), 7);
			break;
		case GrowthFamily::Linear:
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 0}}), 5);
			EXPECT_DOUBLE_EQ(curve->Evaluate({{"x", 3}}), 11);
			break;
		default: FAIL() << "Unexpected test family";
		}
	}
}

TEST(GrowthCurveTest, RejectsInvalidShiftsAndFractionalPowers) {
	GrowthCurve parameters{.Family = GrowthFamily::FractionalPower};
	for(auto power : {0.0, 1.0, -0.5, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
		parameters.Power = power;
		EXPECT_FALSE(parameters.Generate());
	}
	parameters = {.Family = GrowthFamily::Logarithmic};
	EXPECT_FALSE(parameters.Generate());
	parameters.Shift = 1;
	EXPECT_TRUE(parameters.Generate());
	for(auto shift : {-1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
		parameters.Shift = shift;
		EXPECT_FALSE(parameters.Generate());
	}
}

TEST(GrowthCurveTest, SupportedFamilyPairsDecreaseThenIncreaseAtTurnaround) {
	std::mt19937_64 random{123};
	for(int left = 0; left < 6; ++left) {
		for(int right = 0; right < 6; ++right) {
			for(auto baseline : {0.0, 1.0, 100.0}) {
				for(int sample = 0; sample < 8; ++sample) {
					SCOPED_TRACE(::testing::Message() << left << "," << right << " baseline=" << baseline << " sample=" << sample);
					PurchasePacing pacing{.BaselineIncome = baseline};
					auto pair = ShuffleGrowthCurves(pacing, random, static_cast<GrowthFamily>(left), static_cast<GrowthFamily>(right));
					if(left == 0 || left >= right) { EXPECT_FALSE(pair); continue; }
					ASSERT_TRUE(pair) << pair.error();
					EXPECT_EQ(pair->Left.Family, static_cast<GrowthFamily>(left));
					EXPECT_EQ(pair->Right.Family, static_cast<GrowthFamily>(right));
					auto a = pair->Left.Generate();
					auto b = pair->Right.Generate();
					ASSERT_TRUE(a) << a.error();
					ASSERT_TRUE(b) << b.error();
					auto wait = [&](double x) { return b->Evaluate({{"x", x}}) / (baseline + a->Evaluate({{"x", x}})); };
					EXPECT_NEAR(wait(0), pacing.InitialWait, 1e-5);
					auto t = pacing.TurnaroundOwned();
					EXPECT_NEAR(wait(t), pacing.MinimumWait, 1e-10);
					for(int step = 1; step <= 100; ++step) {
						EXPECT_LT(wait(t * step / 100), wait(t * (step - 1) / 100));
						EXPECT_GT(wait(t + (99 - t) * step / 100), wait(t + (99 - t) * (step - 1) / 100));
					}
				}
			}
		}
	}
}

TEST(GrowthCurveTest, PurchaseTimesUseTotalIncomeBeforeEachPurchaseAndBaseline) {
	GrowthCurvePair curves{
		.Left = {.Family = GrowthFamily::Linear, .Scale = 2},
		.Right = {.Family = GrowthFamily::Constant, .Scale = 12}
	};
	auto waits = SamplePurchaseTimes(curves, 3, 2);
	ASSERT_TRUE(waits) << waits.error();
	ASSERT_EQ(waits->size(), 3u);
	for(size_t i = 0; i < waits->size(); ++i) {
		EXPECT_DOUBLE_EQ((*waits)[i].Purchase, static_cast<double>(i + 1));
		EXPECT_DOUBLE_EQ((*waits)[i].Seconds, 12.0 / (2 + 2 * static_cast<double>(i)));
	}
}

TEST(GrowthCurveTest, PurchaseTimesDoNotClampFastOrFreePurchases) {
	GrowthCurvePair curves{
		.Left = {.Family = GrowthFamily::Constant, .Scale = 100},
		.Right = {.Family = GrowthFamily::Linear}
	};
	auto waits = SamplePurchaseTimes(curves, 3, 0);
	ASSERT_TRUE(waits) << waits.error();
	EXPECT_DOUBLE_EQ((*waits)[0].Seconds, 0);
	EXPECT_DOUBLE_EQ((*waits)[1].Seconds, 0.01);
	EXPECT_DOUBLE_EQ((*waits)[2].Seconds, 0.02);
	curves.Left = {.Family = GrowthFamily::Linear};
	waits = SamplePurchaseTimes(curves, 2, 0);
	ASSERT_TRUE(waits) << waits.error();
	EXPECT_DOUBLE_EQ((*waits)[0].Seconds, 0);
	EXPECT_DOUBLE_EQ((*waits)[1].Seconds, 1);
}

TEST(GrowthCurveTest, PurchaseTimesSampleIntegerPurchasesIncludingBothEndpoints) {
	GrowthCurvePair curves{.Left = {.Family = GrowthFamily::Constant}, .Right = {.Family = GrowthFamily::Constant}};
	for(auto horizon : {1, 501, 10000}) {
		auto waits = SamplePurchaseTimes(curves, horizon, 0);
		ASSERT_TRUE(waits) << waits.error();
		EXPECT_EQ(waits->size(), static_cast<size_t>(horizon < 501 ? horizon : 501));
		EXPECT_DOUBLE_EQ(waits->front().Purchase, 1);
		EXPECT_DOUBLE_EQ(waits->back().Purchase, horizon);
		for(auto& point : *waits) {
			EXPECT_DOUBLE_EQ(point.Purchase, std::floor(point.Purchase));
			EXPECT_DOUBLE_EQ(point.Seconds, 1);
		}
	}
}

TEST(GrowthCurveTest, PurchaseTimesRejectUnreachableInvalidAndOverflowingInputs) {
	GrowthCurvePair curves;
	EXPECT_FALSE(SamplePurchaseTimes(curves, 3, 0));
	for(auto horizon : {0, -1}) EXPECT_FALSE(SamplePurchaseTimes(curves, horizon, 1));
	for(auto baseline : {-1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
		EXPECT_FALSE(SamplePurchaseTimes(curves, 3, baseline));
	curves.Left.Scale = -1;
	EXPECT_FALSE(SamplePurchaseTimes(curves, 3, 1));
	curves.Left = {.Family = GrowthFamily::Constant};
	curves.Right.Base = 1;
	EXPECT_FALSE(SamplePurchaseTimes(curves, 3, 1));
	curves.Right = {.Family = GrowthFamily::Exponential, .Base = 100};
	EXPECT_FALSE(SamplePurchaseTimes(curves, 1000, 1));
	curves.Left.Scale = 1e-200;
	curves.Right = {.Family = GrowthFamily::Constant, .Scale = 1e200};
	EXPECT_FALSE(SamplePurchaseTimes(curves, 1, 0));
}
