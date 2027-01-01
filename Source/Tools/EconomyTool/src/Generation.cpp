#include <EconomyTool/Generation.h>
#include <EconomyTool/Ui/EconomyFiles.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <ranges>
#include <span>
#include <stdexcept>

namespace {
	using namespace EconomyTool;
	using Clock = std::chrono::steady_clock;

	class StageTimer {
	public:
		StageTimer(GenerationStage& stage, std::stop_token token) : m_Stage(stage), m_Token(token) { ++stage.Started; }
		~StageTimer() {
			m_Stage.WorkerSeconds += std::chrono::duration<double>(Clock::now() - m_Started).count();
			if(m_Completed) ++m_Stage.Completed;
			else if(m_Token.stop_requested()) ++m_Stage.Unfinished;
			else ++m_Stage.Failed;
		}
		void Complete() { m_Completed = true; }
	private:
		GenerationStage& m_Stage;
		std::stop_token m_Token;
		Clock::time_point m_Started{Clock::now()};
		bool m_Completed{};
	};

	class Deadline {
	public:
		Deadline(double seconds, std::stop_token parent) : m_Expires(Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds))) {
			m_Parent.emplace(parent, [this] { m_Stop.request_stop(); });
			m_Thread = std::jthread([this](std::stop_token token) {
				std::mutex mutex;
				std::condition_variable_any wake;
				std::unique_lock lock(mutex);
				wake.wait_until(lock, token, m_Expires, [] { return false; });
				if(!token.stop_requested()) m_Stop.request_stop();
			});
		}
		std::stop_token Token() {
			if(Clock::now() >= m_Expires) m_Stop.request_stop();
			return m_Stop.get_token();
		}
	private:
		Clock::time_point m_Expires;
		std::stop_source m_Stop;
		std::optional<std::stop_callback<std::function<void()>>> m_Parent;
		std::jthread m_Thread;
	};

	std::string Decimal(double magnitude) {
		char buffer[1024];
		auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), magnitude, std::chars_format::fixed);
		if(error != std::errc{}) throw std::invalid_argument("Cannot represent curve magnitude.");
		return std::string(buffer, end);
	}

	void Scale(GE::Curve& curve, double magnitude) {
		if(magnitude != 1) curve.SetExpression("(" + curve.GetExpression() + ") * " + Decimal(magnitude));
	}

	void SamplePrestige(GE::PrestigeRule& rule, const GenerationSettings& settings, std::mt19937_64& random, bool initial) {
		auto logarithmic = [&](double minimum, double maximum) {
			if(minimum == maximum) return minimum;
			return std::clamp(std::exp(std::uniform_real_distribution<double>(std::log(minimum), std::log(maximum))(random)), minimum, maximum);
		};
		auto requirement = settings.VaryPrestigeRequirement && (initial || !settings.VaryPrestigeBonus || std::bernoulli_distribution(0.5)(random));
		if(requirement) {
			auto first = logarithmic(settings.MinimumFirstPrestige, settings.MaximumFirstPrestige);
			auto growth = logarithmic(settings.MinimumPrestigeGrowth, settings.MaximumPrestigeGrowth);
			rule.Requirement = Decimal(first) + " * " + Decimal(growth) + " ^ p";
		}
		if(settings.VaryPrestigeBonus && (initial || !requirement))
			rule.BonusPerLevel = std::clamp(logarithmic(1 + settings.MinimumPrestigeBonus, 1 + settings.MaximumPrestigeBonus) - 1,
				settings.MinimumPrestigeBonus, settings.MaximumPrestigeBonus);
	}

	double ShapeAnchor(const GE::Curve& curve, bool income) {
		auto value = GE::Curve(curve.GetExpression()).Evaluate({{"x", income ? 1.0 : 0.0}});
		if(!std::isfinite(value) || value <= 0)
			throw std::invalid_argument("Shape search requires positive finite income at x=1 and cost at x=0.");
		return value;
	}

	void Reshape(GE::Curve& curve, const GenerationShape& shape, bool income) {
		auto anchor = ShapeAnchor(curve, income);
		GrowthCurve growth{.Family = shape.Family};
		growth.Shift = !income || shape.Family == GrowthFamily::Logarithmic ? 1 : 0;
		if(!income && shape.Family == GrowthFamily::Logarithmic) growth.Offset = 1;
		if(shape.Family == GrowthFamily::Polynomial) growth.Degree = static_cast<int>(shape.Parameter);
		else if(shape.Family == GrowthFamily::FractionalPower) growth.Power = shape.Parameter;
		else if(shape.Family == GrowthFamily::Exponential) growth.Base = shape.Parameter;
		auto generated = growth.Generate();
		if(!generated) throw std::invalid_argument(generated.error());
		if(income && shape.Family == GrowthFamily::Exponential)
			generated->SetExpression("(" + generated->GetExpression() + ") - 1");
		Scale(*generated, anchor / generated->Evaluate({{"x", income ? 1.0 : 0.0}}));
		curve.SetExpression(generated->GetExpression());
	}

	GrowthFamily SampleFamily(std::mt19937_64& random, bool allowOriginal) {
		return static_cast<GrowthFamily>(std::uniform_int_distribution<int>(
			static_cast<int>(allowOriginal ? GrowthFamily::Constant : GrowthFamily::Logarithmic),
			static_cast<int>(GrowthFamily::Exponential))(random));
	}

	// Click curves start much steeper than generator curves (about 1.2 to 2.5 per level).
	constexpr std::pair ExponentialBases{1.01, 1.3}, ClickExponentialBases{1.1, 3.5};

	GenerationShape SampleShape(GrowthFamily family, std::mt19937_64& random, bool click = false) {
		auto [minimum, maximum] = click ? ClickExponentialBases : ExponentialBases;
		switch(family) {
		case GrowthFamily::FractionalPower: return {family, std::uniform_real_distribution<double>(0.25, 0.95)(random)};
		case GrowthFamily::Polynomial: return {family, static_cast<double>(std::uniform_int_distribution<int>(2, 4)(random))};
		case GrowthFamily::Exponential: return {family, std::uniform_real_distribution<double>(minimum, maximum)(random)};
		default: return {family};
		}
	}

	bool ResampleFamily(const std::optional<GenerationShape>& shape, std::mt19937_64& random) {
		return !shape || std::bernoulli_distribution(0.5)(random)
			|| shape->Family == GrowthFamily::Linear || shape->Family == GrowthFamily::Logarithmic;
	}

	void MutateShapeParameter(GenerationShape& shape, std::mt19937_64& random, double change, bool click) {
		auto [minimum, maximum] = click ? ClickExponentialBases : ExponentialBases;
		switch(shape.Family) {
		case GrowthFamily::FractionalPower: shape.Parameter = std::clamp(shape.Parameter * std::exp(change), 0.25, 0.95); break;
		case GrowthFamily::Polynomial: shape = SampleShape(shape.Family, random); break;
		case GrowthFamily::Exponential: shape.Parameter = 1 + std::clamp((shape.Parameter - 1) * std::exp(change), minimum - 1, maximum - 1); break;
		default: break;
		}
	}

	void ResampleSharedShapes(std::vector<std::optional<GenerationShape>>& shapes, std::span<const size_t> group, std::mt19937_64& random) {
		if(group.empty()) return;
		auto family = SampleFamily(random, false);
		for(auto index : group) shapes[index] = SampleShape(family, random);
	}

	void MutateShape(std::vector<std::optional<GenerationShape>>& shapes, size_t index, std::span<const size_t> group,
		std::mt19937_64& random, double change, bool click = false) {
		auto& shape = shapes[index];
		if(!ResampleFamily(shape, random)) {
			MutateShapeParameter(*shape, random, change, click);
		} else if(!group.empty()) {
			ResampleSharedShapes(shapes, group, random);
		} else {
			auto family = SampleFamily(random, true);
			shape = family == GrowthFamily::Constant ? std::nullopt : std::optional{SampleShape(family, random, click)};
		}
	}

	std::pair<double, double> IntervalBounds(const GenerationSettings& settings) {
		return {std::ceil(std::nextafter(settings.MinimumIntervalSeconds * OneSecond.count(), 0.0)),
			std::floor(std::nextafter(settings.MaximumIntervalSeconds * OneSecond.count(), std::numeric_limits<double>::infinity()))};
	}

	BaseTime MutateInterval(BaseTime interval, double change, const GenerationSettings& settings) {
		auto [minimum, maximum] = IntervalBounds(settings);
		auto ticks = std::clamp(std::round(interval.count() * std::exp(change)), minimum, maximum);
		return BaseTime{static_cast<BaseTime::rep>(ticks)};
	}

	constexpr std::array ThresholdCounts{5, 10, 25};

	void SampleThresholds(std::vector<double>& multipliers, size_t group, double minimum, double maximum,
		const GenerationSettings& settings, std::mt19937_64& random) {
		auto range = maximum - minimum;
		std::uniform_real_distribution<double> jitter(-settings.ThresholdJitterPercent / 100, settings.ThresholdJitterPercent / 100);
		for(size_t i = 0; i < ThresholdCounts.size(); ++i) {
			auto fraction = static_cast<double>(ThresholdCounts[i] - ThresholdCounts.front()) / (ThresholdCounts.back() - ThresholdCounts.front());
			multipliers[group * 3 + i] = std::clamp(std::lerp(minimum, maximum, fraction)
				+ jitter(random) * range, minimum, maximum);
		}
		std::sort(multipliers.begin() + group * 3, multipliers.begin() + (group + 1) * 3);
	}

	void ClearGeneratedThresholds(GE::Economy& economy, bool costs) {
		auto generated = [](auto& threshold) { return std::ranges::find(ThresholdCounts, threshold.Index) != ThresholdCounts.end(); };
		for(auto& generator : economy.Generators) {
			std::erase_if(generator.Thresholds, generated);
			if(costs) for(auto& [resource, curve] : generator.Costs) std::erase_if(curve.Thresholds, generated);
		}
	}

	void ApplyThresholds(GE::Economy& economy, const std::vector<double>& multipliers, bool costs) {
		if(multipliers.empty()) return;
		ClearGeneratedThresholds(economy, costs);
		auto global = economy.Generators.size() * 3;
		auto cost = global + 3;
		for(size_t g = 0; g < economy.Generators.size(); ++g) {
			auto& thresholds = economy.Generators[g].Thresholds;
			for(size_t i = 0; i < ThresholdCounts.size(); ++i) {
				thresholds.push_back({ThresholdCounts[i], multipliers[g * 3 + i], 1, false});
				thresholds.push_back({ThresholdCounts[i], multipliers[global + i], 1, true});
			}
			if(costs) for(auto& [resource, curve] : economy.Generators[g].Costs)
				for(auto count : ThresholdCounts) curve.Thresholds.push_back({count, multipliers[cost++]});
		}
	}

	constexpr double MinimumTickSpeed = 1.2, MaximumTickSpeed = 2;

	std::map<int, double> GlobalTickSpeeds(const GE::Economy& economy) {
		std::map<int, double> speeds;
		for(auto& generator : economy.Generators)
			for(auto& threshold : generator.Thresholds)
				if(threshold.AllGenerators && threshold.SpeedMultiplier != 1) speeds[threshold.Index] = threshold.SpeedMultiplier;
		return speeds;
	}

	// Keeps each milestone's total bonus, moving it between tick speed and payout size.
	void ApplyTickSpeeds(GE::Economy& economy, const std::vector<double>& speeds) {
		if(speeds.empty()) return;
		auto milestones = GlobalTickSpeeds(economy);
		for(auto& generator : economy.Generators)
			for(auto& threshold : generator.Thresholds) {
				if(!threshold.AllGenerators || threshold.SpeedMultiplier == 1) continue;
				auto speed = speeds[std::distance(milestones.begin(), milestones.find(threshold.Index))];
				threshold.IncomeMultiplier *= threshold.SpeedMultiplier / speed;
				threshold.SpeedMultiplier = speed;
			}
	}

	GE::Economy Apply(const GE::Economy& original, const std::vector<double>& magnitudes,
		const std::vector<std::optional<GenerationShape>>& shapes, const std::vector<BaseTime>& intervals, const GenerationSettings& settings) {
		auto economy = original;
		size_t index = 0;
		auto apply = [&](GE::Curve& curve, bool isIncome) {
			if(!shapes.empty() && shapes[index]) Reshape(curve, *shapes[index], isIncome);
			Scale(curve, magnitudes[index++]);
		};
		for(size_t i = 0; i < economy.Generators.size(); ++i) {
			auto& generator = economy.Generators[i];
			if(settings.VaryIncome) apply(generator.Income, true);
			if(settings.VaryCosts) for(auto& [resource, curve] : generator.Costs) apply(curve, false);
			if(!intervals.empty() && settings.PreservePayoutIncome) {
				auto before = economy.IncomeTick.value_or(generator.TimePerIncome);
				auto after = intervals[economy.IncomeTick ? 0 : i];
				if(before != after) Scale(generator.Income, static_cast<double>(after.count()) / before.count());
			}
			if(!intervals.empty() && !economy.IncomeTick) generator.TimePerIncome = intervals[i];
		}
		if(!intervals.empty() && economy.IncomeTick) economy.IncomeTick = intervals.front();
		if(economy.Click) {
			// Level zero already has click income, so both click curves anchor at x=0 like costs.
			auto applyClick = [&](std::string& expression) {
				GE::Curve curve(expression);
				apply(curve, false);
				expression = curve.GetExpression();
			};
			if(settings.VaryClickIncome) applyClick(economy.Click->Income);
			if(settings.VaryClickCosts) applyClick(economy.Click->Cost);
		}
		return economy;
	}

	// Upgrades must get relatively more expensive, or buying them eventually becomes free.
	bool ClickCostOutgrowsIncome(const GE::ClickRule& click) {
		GE::Curve income(click.Income), cost(click.Cost);
		auto ratio = [&](double level) { return cost.Evaluate({{"x", level}}) / income.Evaluate({{"x", level}}); };
		auto first = ratio(0);
		return ratio(10) > first && ratio(30) > ratio(10);
	}

	std::optional<GrowthFamily> ClassifyFamily(const GE::Curve& curve) {
		using enum GrowthFamily;
		using enum Math::ExpressionTokenType;
		struct Term {
			GrowthFamily Family;
			size_t Start;
			double Value{};
		};
		auto tokens = Math::ToPostfix(Math::Normalize(Math::Tokenize(curve.GetExpression())));
		std::vector<Term> stack;
		auto pop = [&] {
			auto term = stack.back();
			stack.pop_back();
			return term;
		};
		for(size_t i = 0; i < tokens.size(); ++i) {
			auto& token = tokens[i];
			if(token.Type == Number) stack.push_back({Constant, i, Math::Eval(std::span(tokens).subspan(i, 1))});
			else if(token.Type == Variable && token.Text == "x") stack.push_back({Linear, i});
			else if((token.Type == UnaryOperator || token.Type == Function) && !stack.empty()) {
				auto term = pop();
				if(term.Family == Constant) term.Value = Math::Eval(std::span(tokens).subspan(term.Start, i - term.Start + 1));
				else if(token.Type == Function && term.Family == Linear && token.Text == "log") term.Family = Logarithmic;
				else if(token.Type == Function && term.Family == Linear && token.Text == "sqrt") term.Family = FractionalPower;
				else if(token.Type != UnaryOperator || token.Text != "+") return std::nullopt;
				stack.push_back(term);
			} else if(token.Type == BinaryOperator && stack.size() >= 2) {
				auto right = pop();
				auto left = pop();
				if(left.Family == Constant && right.Family == Constant) {
					left.Value = Math::Eval(std::span(tokens).subspan(left.Start, i - left.Start + 1));
				} else if((token.Text == "+" || token.Text == "*") && left.Family == Constant && right.Family != Constant) {
					if(token.Text == "*" && left.Value <= 0) return std::nullopt;
					left.Family = right.Family;
				} else if(right.Family == Constant && (token.Text == "+" || token.Text == "-"
					|| ((token.Text == "*" || token.Text == "/") && right.Value > 0))) {
					// Scaling and offsets do not change the family.
				} else if(token.Text == "^" && left.Family == Linear && right.Family == Constant && right.Value > 0) {
					left.Family = right.Value < 1 ? FractionalPower : right.Value == 1 ? Linear : Polynomial;
				} else if(token.Text == "^" && left.Family == Constant && left.Value > 1 && right.Family == Linear) {
					left.Family = Exponential;
				} else return std::nullopt;
				stack.push_back(left);
			} else return std::nullopt;
		}
		return stack.size() == 1 ? std::optional{stack.back().Family} : std::nullopt;
	}

	class FamilyOrder {
	public:
		explicit FamilyOrder(const GE::Economy& economy, bool varyIncome, bool varyCosts)
			: m_Economy(economy), m_VaryIncome(varyIncome), m_VaryCosts(varyCosts) {
			auto classify = [](const GE::Curve& curve) {
				try { return ClassifyFamily(curve); }
				catch(const std::logic_error&) { return std::optional<GrowthFamily>{}; }
			};
			for(auto& generator : economy.Generators) {
				m_Original.push_back(generator.Costs.empty() ? std::nullopt : classify(generator.Income));
				for(auto& [resource, curve] : generator.Costs) m_Original.push_back(classify(curve));
			}
		}

		std::string Rejection(std::span<const std::optional<GenerationShape>> shapes) const {
			size_t original = 0, selected = 0;
			auto family = [&](bool varied) {
				auto retained = m_Original[original++];
				if(!varied || shapes.empty()) return retained;
				auto& shape = shapes[selected++];
				return shape ? std::optional{shape->Family} : retained;
			};
			for(auto& generator : m_Economy.Generators) {
				auto income = family(m_VaryIncome);
				if(!generator.Costs.empty() && !income)
					return "Cannot identify the income growth family for " + generator.Name + ".";
				for(auto& [resource, curve] : generator.Costs) {
					auto cost = family(m_VaryCosts);
					if(!cost) return "Cannot identify the " + resource + " cost growth family for " + generator.Name + ".";
					if(*cost <= *income)
						return "Growth family order: " + generator.Name + " " + resource + " cost must grow faster than its income.";
				}
			}
			return {};
		}
	private:
		const GE::Economy& m_Economy;
		bool m_VaryIncome, m_VaryCosts;
		std::vector<std::optional<GrowthFamily>> m_Original;
	};

	class TierOrder {
	public:
		explicit TierOrder(const GE::Economy& economy) {
			auto& generators = economy.Generators;
			std::vector<bool> compared(generators.size());
			for(size_t later = 0; later < generators.size(); ++later) {
				auto& tier = generators[later];
				for(size_t earlier = later; earlier > 0;) {
					auto& previous = generators[--earlier];
					if(previous.OutputResource != tier.OutputResource
						|| !std::ranges::equal(previous.Costs | std::views::keys, tier.Costs | std::views::keys)) continue;
					m_Pairs.emplace_back(earlier, later);
					compared[earlier] = compared[later] = true;
					break;
				}
			}
			if(m_Pairs.empty()) return;
			m_Counts = {0, 1, 4, 9, 24, 49, 99};
			auto addThresholds = [&](const auto& thresholds) {
				for(auto& threshold : thresholds) {
					if(threshold.Index <= 0) continue;
					auto count = static_cast<size_t>(threshold.Index);
					m_Counts.push_back(count - 1);
					m_Counts.push_back(count);
				}
			};
			for(size_t i = 0; i < generators.size(); ++i) {
				auto& generator = generators[i];
				m_CountKeys.push_back(generator.Name + "_Count");
				if(!compared[i]) continue;
				m_Compared.push_back(i);
				addThresholds(generator.Income.Thresholds);
				addThresholds(generator.PayoutIntervalMultiplier.Thresholds);
				addThresholds(generator.Thresholds);
				for(auto& [resource, curve] : generator.Costs) addThresholds(curve.Thresholds);
			}
			std::ranges::sort(m_Counts);
			m_Counts.erase(std::ranges::unique(m_Counts).begin(), m_Counts.end());
		}

		std::string Rejection(const GE::Economy& economy) const {
			if(m_Pairs.empty()) return {};
			Math::VarMap vars{{"x", 0}};
			for(auto& key : m_CountKeys) vars.emplace(key, 0);
			std::vector<double> gains(economy.Generators.size());
			std::vector<std::vector<double>> prices(economy.Generators.size());
			for(auto count : m_Counts) {
				auto owned = static_cast<double>(count);
				for(auto& [key, value] : vars) value = owned;
				for(auto i : m_Compared) {
					auto& generator = economy.Generators[i];
					auto& namedCount = vars.at(m_CountKeys[i]);
					auto before = count == 0 ? 0.0 : economy.IncomePerSecond(generator, vars);
					vars.at("x") = namedCount = owned + 1;
					auto after = economy.IncomePerSecond(generator, vars);
					vars.at("x") = namedCount = owned;
					gains[i] = after - before;
					prices[i].clear();
					for(auto& [resource, curve] : generator.Costs) prices[i].push_back(curve.Evaluate(vars));
				}
				for(auto [earlier, later] : m_Pairs) {
					if(!std::ranges::equal(prices[earlier], prices[later], std::less{}))
						return "Tier order: " + economy.Generators[later].Name + " must cost more than "
							+ economy.Generators[earlier].Name + " at " + std::to_string(count) + " owned.";
					if(!economy.Generators[earlier].Produces.empty() || !economy.Generators[later].Produces.empty()) continue;
					if(std::isfinite(gains[earlier]) && std::isfinite(gains[later]) && gains[later] > gains[earlier]) continue;
					return "Tier order: buying " + economy.Generators[later].Name + " must add more income/sec than buying "
						+ economy.Generators[earlier].Name + " at " + std::to_string(count) + " owned.";
				}
			}
			return {};
		}
	private:
		std::vector<std::pair<size_t, size_t>> m_Pairs;
		std::vector<size_t> m_Counts, m_Compared;
		std::vector<std::string> m_CountKeys;
	};

	// Changes to one tier spread over its neighbors once an economy has more than a few, since closely spaced tiers
	// would otherwise swap places and be rejected. Smaller economies change each tier on its own.
	class TierMagnitudes {
	public:
		TierMagnitudes(const GE::Economy& economy, const GenerationSettings& settings) : m_Tiers(economy.Generators.size()) {
			if(m_Tiers <= Anchors) return;
			for(size_t tier = 0; tier < m_Tiers; ++tier) {
				size_t series = 0;
				if(settings.VaryIncome) m_Places.push_back({series++, tier});
				if(settings.VaryCosts) for(size_t i = 0; i < economy.Generators[tier].Costs.size(); ++i) m_Places.push_back({series++, tier});
				m_Series = std::max(m_Series, series);
			}
		}

		template<typename Change> void Randomize(std::vector<double>& magnitudes, Change change) const {
			std::vector<std::array<double, Anchors>> anchors(m_Series);
			for(auto& series : anchors) for(auto& anchor : series) anchor = change();
			for(size_t i = 0; i < magnitudes.size(); ++i) {
				if(i >= m_Places.size()) { magnitudes[i] *= std::exp(change()); continue; }
				auto [series, tier] = m_Places[i];
				auto position = static_cast<double>(tier) / static_cast<double>(m_Tiers - 1) * (Anchors - 1);
				auto left = std::min(static_cast<size_t>(position), Anchors - 2);
				magnitudes[i] *= std::exp(std::lerp(anchors[series][left], anchors[series][left + 1], position - static_cast<double>(left)));
			}
		}

		void Mutate(std::vector<double>& magnitudes, size_t index, double change) const {
			if(index >= m_Places.size()) { magnitudes[index] *= std::exp(change); return; }
			auto [series, center] = m_Places[index];
			auto width = static_cast<double>(m_Tiers) / Anchors;
			for(size_t i = 0; i < m_Places.size(); ++i) {
				auto distance = std::abs(static_cast<double>(m_Places[i].Tier) - static_cast<double>(center));
				if(m_Places[i].Series == series && distance < width) magnitudes[i] *= std::exp(change * (1 - distance / width));
			}
		}
	private:
		static constexpr size_t Anchors = 5;
		struct Place { size_t Series, Tier; };
		std::vector<Place> m_Places;
		size_t m_Tiers, m_Series{};
	};

	bool SamePlaythrough(const GE::EventSimulationResult& left, const GE::EventSimulationResult& right) {
		if(left.Stop != right.Stop || left.Elapsed != right.Elapsed || left.Actions.size() != right.Actions.size()) return false;
		for(size_t i = 0; i < left.Actions.size(); ++i)
			if(left.Actions[i].GeneratorIndex != right.Actions[i].GeneratorIndex || left.Actions[i].Elapsed != right.Actions[i].Elapsed) return false;
		return true;
	}

	struct Screening {
		std::optional<Ui::SimulationRun> Run;
		double Score{};
		std::string Error;
		bool Evaluated{false};
		GenerationStage Timing;
		PlaythroughProfile Profile;
	};
	struct Proposal {
		std::vector<double> Magnitudes;
		std::vector<std::optional<GenerationShape>> Shapes;
		std::vector<BaseTime> PayoutIntervals;
		std::vector<double> ThresholdMultipliers;
		std::vector<double> TickSpeeds;
		std::optional<GE::PrestigeRule> Prestige;
		Screening Screened{};
	};

	class MagnitudeSwarm {
	public:
		MagnitudeSwarm(size_t count, size_t dimensions, double factor, std::mt19937_64& random)
			: Bound(std::log(factor)), Speed(Bound * 0.2), m_Particles(count), m_Best(dimensions) {
			std::vector<size_t> strata(count);
			std::iota(strata.begin(), strata.end(), 0);
			for(auto& particle : m_Particles) {
				particle.Position.resize(dimensions);
				particle.Velocity.resize(dimensions);
			}
			for(size_t d = 0; d < dimensions; ++d) {
				std::shuffle(strata.begin(), strata.end(), random);
				for(size_t i = 0; i < count; ++i) {
					auto& particle = m_Particles[i];
					particle.Position[d] = std::lerp(-Bound, Bound,
						(strata[i] + std::uniform_real_distribution<double>(0, 1)(random)) / count);
					particle.Velocity[d] = std::uniform_real_distribution<double>(-Speed, Speed)(random);
				}
			}
			// Keep one particle at the supplied design.
			std::ranges::fill(m_Particles.front().Position, 0);
			for(auto& particle : m_Particles) particle.Best = particle.Position;
		}
		std::vector<double> Magnitudes(size_t index) const {
			auto magnitudes = m_Particles[index].Position;
			for(auto& value : magnitudes) value = std::exp(value);
			return magnitudes;
		}
		void Observe(size_t index, double score) {
			auto& particle = m_Particles[index];
			if(score > particle.Score) { particle.Score = score; particle.Best = particle.Position; }
			if(score > m_Score) { m_Score = score; m_Best = particle.Position; }
		}
		void Advance(double fraction, std::mt19937_64& random) {
			auto inertia = std::lerp(0.8, 0.4, fraction);
			auto social = std::lerp(0.5, 2.5, fraction);
			std::uniform_real_distribution<double> draw(0, 1);
			for(auto& particle : m_Particles)
				for(size_t d = 0; d < particle.Position.size(); ++d) {
					auto velocity = inertia * particle.Velocity[d];
					if(particle.Score >= 0) velocity += 1.5 * draw(random) * (particle.Best[d] - particle.Position[d]);
					if(m_Score >= 0) velocity += social * draw(random) * (m_Best[d] - particle.Position[d]);
					velocity = std::clamp(velocity, -Speed, Speed);
					auto position = particle.Position[d] + velocity;
					// Reflect at the boundary rather than pinning particles to it.
					if(position < -Bound) { position = -2 * Bound - position; velocity = -velocity; }
					else if(position > Bound) { position = 2 * Bound - position; velocity = -velocity; }
					particle.Position[d] = position;
					particle.Velocity[d] = velocity;
				}
		}
	private:
		double Bound, Speed;
		struct Particle {
			std::vector<double> Position, Velocity, Best;
			double Score{-1};
		};
		std::vector<Particle> m_Particles;
		std::vector<double> m_Best;
		double m_Score{-1};
	};

	const Ui::SimulationRun& RunOf(const Proposal& proposal) { return *proposal.Screened.Run; }
	double ScoreOf(const Proposal& proposal) { return proposal.Screened.Score; }
	const PlaythroughProfile& ProfileOf(const Proposal& proposal) { return proposal.Screened.Profile; }
	const PlaythroughProfile& ProfileOf(const GenerationCandidate& candidate) { return candidate.Profile; }
	const Ui::SimulationRun& RunOf(const GenerationCandidate& candidate) { return candidate.Optimized ? *candidate.Optimized : candidate.Source; }
	double ScoreOf(const GenerationCandidate& candidate) { return candidate.Fitness.Score; }

	struct Selection {
		bool Added{};
		size_t Duplicates{}, TooSimilar{}, Filtered{};
	};

	template<typename T>
	bool Similar(const T& left, const T& right, double minimumDistance) {
		return SamePlaythrough(RunOf(left).Result, RunOf(right).Result) || PlaythroughDistance(ProfileOf(left), ProfileOf(right)) < minimumDistance;
	}

	// Keeps the best-scoring entries whose playthroughs are neither identical nor closer than the minimum distance.
	template<typename T>
	Selection Retain(std::vector<T>& kept, T candidate, size_t limit, double minimumDistance) {
		auto same = [&](const T& existing) { return SamePlaythrough(RunOf(existing).Result, RunOf(candidate).Result); };
		auto close = [&](const T& existing) { return Similar(existing, candidate, minimumDistance); };
		Selection selection;
		auto better = std::find_if(kept.begin(), kept.end(), [&](const T& existing) { return ScoreOf(existing) >= ScoreOf(candidate) && close(existing); });
		if(better != kept.end()) {
			++(same(*better) ? selection.Duplicates : selection.TooSimilar);
			return selection;
		}
		if(kept.size() == limit && ScoreOf(candidate) <= ScoreOf(kept.back())) {
			++selection.Filtered;
			return selection;
		}
		for(const auto& existing : kept)
			if(close(existing)) ++(same(existing) ? selection.Duplicates : selection.TooSimilar);
		std::erase_if(kept, close);
		kept.push_back(std::move(candidate));
		std::stable_sort(kept.begin(), kept.end(), [](const T& left, const T& right) { return ScoreOf(left) > ScoreOf(right); });
		if(kept.size() > limit) {
			kept.pop_back();
			++selection.Filtered;
		}
		selection.Added = true;
		return selection;
	}
	std::string GenerationScope(const GenerationSettings& settings) {
		std::string scope;
		for(auto [enabled, name] : {std::pair{settings.VaryIncome, "Income"}, {settings.VaryCosts, "Cost"}, {settings.VaryIntervals, "Interval"},
			{settings.VaryThresholds, "Threshold"}, {settings.VariesPrestige(), "Prestige"}, {settings.VaryClickIncome || settings.VaryClickCosts, "Click"}})
			if(enabled) { if(!scope.empty()) scope += "+"; scope += name; }
		return scope;
	}

	template<typename TWork>
	void RunBatch(size_t count, size_t workers, TWork work) {
		if(count == 0) return;
		if(workers == 1) {
			for(size_t i = 0; i < count; ++i) work(i);
			return;
		}
		std::atomic<size_t> next{0};
		std::mutex mutex;
		std::exception_ptr failure;
		std::vector<std::jthread> threads;
		threads.reserve(std::min(count, workers));
		for(size_t i = 0; i < std::min(count, workers); ++i) {
			threads.emplace_back([&] {
				try {
					for(auto index = next.fetch_add(1); index < count; index = next.fetch_add(1)) work(index);
				} catch(...) {
					std::lock_guard lock(mutex);
					if(!failure) failure = std::current_exception();
					next.store(count);
				}
			});
		}
		for(auto& thread : threads) thread.join();
		if(failure) std::rethrow_exception(failure);
	}

	std::expected<GenerationCandidate, std::string> Finalize(Ui::SimulationRun source, std::vector<double> magnitudes,
		std::vector<std::optional<GenerationShape>> shapes, std::vector<BaseTime> intervals,
		const FitnessTargets& targets, const GenerationSettings& settings, size_t workers, std::stop_token token,
		GenerationDiagnostics& diagnostics, std::span<const size_t> start = {}) {
		auto finalizedAt = Clock::now();
		StageTimer finalization(diagnostics.Finalization, token);
		if(settings.IntelligentFinalists) {
			StageTimer timing(diagnostics.Benchmark, token);
			auto inputs = source.Inputs;
			inputs.Strategy = source.Economy.Prestige ? GE::StrategyKind::PrestigeCycles : GE::StrategyKind::MilestoneHybrid;
			auto benchmark = Ui::RunSimulation(source.Economy, inputs, token, &diagnostics.Solver);
			if(!benchmark) return std::unexpected(benchmark.error());
			if(token.stop_requested())
				return std::unexpected("Intelligent finalist benchmark stopped at the overall search limit.");
			if(inputs.Goal != GE::SimulationGoal::TimeLimit && benchmark->Result.Stop != GE::SimulationStop::ObjectiveReached)
				return std::unexpected("Intelligent finalist benchmark did not reach the objective.");
			source = std::move(*benchmark);
			timing.Complete();
		}
		Deadline deadline(settings.OptimizerSeconds, token);
		auto prepared = Ui::PrepareSimulation(source.Economy, source.Inputs);
		if(!prepared) return std::unexpected(prepared.error());
		auto optimized = source;
		optimized.HillClimb = Ui::HillClimbStats{.Execution = {.Workers = workers, .Mode = settings.OptimizerMode, .MaxPasses = static_cast<size_t>(settings.OptimizerPasses),
			.MaxRestarts = static_cast<size_t>(settings.OptimizerRestarts), .Seed = settings.Seed},
			.SourceActions = source.Result.Actions, .SourceElapsed = source.Result.Elapsed};
		auto started = Clock::now();
		std::vector<size_t> sequence;
		for(auto& action : source.Result.Actions) sequence.push_back(action.GeneratorIndex);
		if(!start.empty()) sequence.assign(start.begin(), start.end());
		auto result = [&] {
			StageTimer timing(diagnostics.Optimization, deadline.Token());
			auto run = GE::RunHillClimb(source.Economy, prepared->first, prepared->second, sequence, deadline.Token(), {}, optimized.HillClimb->Execution);
			if(run && !deadline.Token().stop_requested()) timing.Complete();
			return run;
		}();
		if(!result) return std::unexpected(result.error());
		if(*result) {
			auto& completed = **result;
			optimized.Result = std::move(completed.Best);
			optimized.HillClimb->Evaluations = completed.Evaluations;
			optimized.HillClimb->CompletedPasses = completed.CompletedPasses;
			optimized.HillClimb->Converged = completed.Converged;
			optimized.HillClimb->Restarts = completed.Restarts;
		}
		optimized.ProcessingTime = Clock::now() - started;
		auto effective = targets;
		if(source.Options.Goal == GE::SimulationGoal::TimeLimit) effective.OptimizationGain.Weight = 0;
		auto score = EvaluateFitness(optimized, effective, source.Options.Goal == GE::SimulationGoal::TimeLimit ? nullptr : &source);
		if(!score) return std::unexpected(score.error());
		auto profile = SummarizePlaythrough(optimized);
		finalization.Complete();
		return GenerationCandidate{std::move(magnitudes), std::move(source), std::move(optimized), *score, std::move(shapes), std::move(intervals), GenerationScope(settings), {},
			{diagnostics.Benchmark.WorkerSeconds, diagnostics.Optimization.WorkerSeconds,
				std::chrono::duration<double>(Clock::now() - finalizedAt).count()}, std::move(profile)};
	}

	// Scaling every money amount together keeps all purchase timing and scales the final amount.
	void ScaleMoney(GE::Economy& economy, double factor) {
		// Keeps significant digits even for tiny factors.
		auto precision = std::max(20, 4 - static_cast<int>(std::floor(std::log10(factor))));
		auto scaled = [suffix = ") * " + std::format("{:.{}f}", factor, precision)](const std::string& expression) {
			return "(" + expression + suffix;
		};
		for(auto& generator : economy.Generators) {
			// Producer output is generators, not money.
			if(generator.Produces.empty()) generator.Income.SetExpression(scaled(generator.Income.GetExpression()));
			for(auto& [resource, cost] : generator.Costs) cost.SetExpression(scaled(cost.GetExpression()));
		}
		if(economy.Click) {
			economy.Click->Income = scaled(economy.Click->Income);
			economy.Click->Cost = scaled(economy.Click->Cost);
		}
		if(economy.Prestige) economy.Prestige->Requirement = scaled(economy.Prestige->Requirement);
	}

	// How far the run's final amount is from its single target.
	double TargetRatio(const Ui::SimulationRun& run) {
		auto& [resource, target] = *run.Inputs.Targets.begin();
		auto& amounts = run.Result.Samples.back().Resources.at(resource);
		return (run.Inputs.Maximize == GE::TimeLimitMeasure::Balance ? amounts.Balance : amounts.Income) / target;
	}

	std::expected<GenerationCandidate, std::string> Calibrate(const GenerationCandidate& candidate, const FitnessTargets& targets,
		const GenerationSettings& settings, size_t workers, std::stop_token token, GenerationDiagnostics& diagnostics,
		const GE::Economy& base, double& scale) {
		auto& optimized = *candidate.Optimized;
		auto& resource = optimized.Inputs.Targets.begin()->first;
		auto factor = 1 / TargetRatio(optimized);
		if(!(std::isfinite(factor) && factor > 0))
			return std::unexpected("Cannot rescale a run that ends with no " + resource + " to the target.");
		// Four significant digits keep expressions readable and still land on the target.
		factor *= scale;
		auto digit = std::pow(10.0, std::floor(std::log10(factor)) - 3);
		scale = std::round(factor / digit) * digit;
		auto economy = base;
		ScaleMoney(economy, scale);
		auto source = Ui::RunSimulation(economy, candidate.Source.Inputs, token, &diagnostics.Solver);
		if(!source) return std::unexpected(source.error());
		std::vector<size_t> start;
		for(auto& action : optimized.Result.Actions) start.push_back(action.GeneratorIndex);
		return Finalize(std::move(*source), candidate.Magnitudes, candidate.Shapes, candidate.PayoutIntervals, targets, settings,
			workers, token, diagnostics, start);
	}
}

namespace EconomyTool {
	double ClickPaybackRatio(const GE::Economy& economy) {
		if(!economy.Click) return 0;
		auto first = GE::EvaluateClick(economy, 0, 0), next = GE::EvaluateClick(economy, 1, 0);
		if(!first || !next || next->Income <= first->Income) return std::numeric_limits<double>::infinity();
		auto best = std::numeric_limits<double>::infinity();
		Math::VarMap vars{{"x", 0}};
		for(auto& generator : economy.Generators) vars.emplace(generator.Name + "_Count", 0);
		for(auto& generator : economy.Generators) {
			auto price = generator.Costs.find(economy.Click->CostResource);
			if(price == generator.Costs.end() || generator.OutputResource != economy.Click->OutputResource) continue;
			auto cost = price->second.Evaluate(vars);
			auto& count = vars.at(generator.Name + "_Count");
			vars.at("x") = count = 1;
			auto gain = economy.IncomePerSecond(generator, vars);
			vars.at("x") = count = 0;
			if(gain > 0) best = std::min(best, cost / gain);
		}
		return first->UpgradeCost / (3 * (next->Income - first->Income)) / best;
	}

	double OpeningIncome(const GE::Economy& economy) {
		if(economy.Generators.empty()) return 0;
		auto& first = economy.Generators.front();
		Math::VarMap vars{{"x", 1}};
		for(auto& generator : economy.Generators) vars.emplace(generator.Name + "_Count", 0);
		vars.at(first.Name + "_Count") = 1;
		return economy.IncomePerSecond(first, vars);
	}

	double OpeningPayback(const GE::Economy& economy) {
		auto income = OpeningIncome(economy);
		if(!(income > 0)) return std::numeric_limits<double>::infinity();
		auto& first = economy.Generators.front();
		auto cost = first.Costs.find(first.OutputResource);
		if(cost == first.Costs.end()) return std::numeric_limits<double>::infinity();
		Math::VarMap vars{{"x", 0}};
		for(auto& generator : economy.Generators) vars.emplace(generator.Name + "_Count", 0);
		return cost->second.Evaluate(vars) / income;
	}

	std::expected<void, std::string> ValidateGenerationSettings(const GenerationSettings& settings) {
		if(!std::isfinite(settings.SwarmBoundFactor) || settings.SwarmBoundFactor <= 1)
			return std::unexpected("Swarm bound factor must be finite and greater than one.");
		if(settings.ParticleSwarm && (settings.VaryShapes || settings.VaryClickShapes || settings.VaryIntervals
			|| settings.VaryThresholds || settings.VariesPrestige()))
			return std::unexpected("Particle swarm currently varies income and cost magnitudes only; disable shape, interval, threshold and prestige variation.");
		if(!settings.VaryIncome && !settings.VaryCosts && !settings.VaryIntervals && !settings.VaryThresholds && !settings.VariesPrestige()
			&& !settings.VaryClickIncome && !settings.VaryClickCosts)
			return std::unexpected("Select income, costs, payout intervals, thresholds, or prestige to vary.");
		if(settings.TargetMatch && (!std::isfinite(*settings.TargetMatch) || *settings.TargetMatch <= 0 || *settings.TargetMatch > 1))
			return std::unexpected("Target match must be within (0, 1].");
		auto validRange = [](double low, double high) { return low > 0 && low <= high && std::isfinite(high); };
		if(settings.VaryPrestigeRequirement && (!validRange(settings.MinimumFirstPrestige, settings.MaximumFirstPrestige)
			|| !validRange(settings.MinimumPrestigeGrowth, settings.MaximumPrestigeGrowth) || settings.MinimumPrestigeGrowth <= 1))
			return std::unexpected("Prestige ranges must be positive, finite and ordered, with growth greater than 1.");
		if(settings.VaryPrestigeBonus && !validRange(settings.MinimumPrestigeBonus, settings.MaximumPrestigeBonus))
			return std::unexpected("Prestige bonus bounds must be positive, finite and ordered.");
		if(settings.VaryThresholds) {
			if(!std::isfinite(settings.MinimumThresholdMultiplier) || !std::isfinite(settings.MaximumThresholdMultiplier)
				|| settings.MinimumThresholdMultiplier < 1 || settings.MinimumThresholdMultiplier > settings.MaximumThresholdMultiplier
				|| !std::isfinite(settings.ThresholdJitterPercent) || settings.ThresholdJitterPercent < 0 || settings.ThresholdJitterPercent > 100)
				return std::unexpected("Threshold multipliers must be finite and ordered, at least 1; jitter must be within [0, 100] percent.");
			if(settings.GenerateCostThresholds && (!std::isfinite(settings.MinimumCostThresholdMultiplier)
				|| !std::isfinite(settings.MaximumCostThresholdMultiplier) || settings.MinimumCostThresholdMultiplier < 1
				|| settings.MinimumCostThresholdMultiplier > settings.MaximumCostThresholdMultiplier))
				return std::unexpected("Cost threshold multipliers must be finite, ordered, and at least 1.");
			if(settings.Strategy == GE::StrategyKind::AStar)
				return std::unexpected("Threshold generation requires a strategy supporting cross-generator bonuses, not A*.");
		}
		if(settings.Starts < 1 || settings.Variations < 1 || settings.Keep < 1 || settings.Finalists < 1 || settings.OptimizerPasses < 1
			|| settings.MaxPasses < 1 || settings.StalledPasses < 1)
			return std::unexpected("Search counts and pass limits must be positive.");
		if(!std::isfinite(settings.MinimumDiversity) || settings.MinimumDiversity < 0 || settings.MinimumDiversity > 1)
			return std::unexpected("Minimum diversity must be within [0, 1].");
		if(settings.Workers < 0) return std::unexpected("Worker budget must be nonnegative; zero selects automatically.");
		if(settings.CalibrateTarget && !settings.DeferredOptimization)
			return std::unexpected("Target calibration requires deferred optimization.");
		for(auto& limit : {settings.MaximumOpeningIncome, settings.MaximumOpeningPayback})
			if(limit && (!std::isfinite(*limit) || *limit <= 0)) return std::unexpected("Opening limits must be positive and finite.");
		if(settings.OptimizerRestarts < 0) return std::unexpected("Optimizer restarts must be nonnegative.");
		if(!GE::FindHillClimbMode(settings.OptimizerMode))
			return std::unexpected("Unknown purchase optimizer mode.");
		if(!std::isfinite(settings.MutationPercent) || settings.MutationPercent <= 0
			|| !std::isfinite(settings.SearchSeconds) || settings.SearchSeconds <= 0 || settings.SearchSeconds > std::numeric_limits<int>::max()
			|| !std::isfinite(settings.OptimizerSeconds) || settings.OptimizerSeconds <= 0 || settings.OptimizerSeconds > 86400)
			return std::unexpected("Mutation size must be positive and finite; search time must be in (0, INT_MAX] seconds and optimizer time in (0, 86400].");
		if(settings.Strategy != GE::StrategyKind::Greedy && settings.Strategy != GE::StrategyKind::Random && settings.Strategy != GE::StrategyKind::Lookahead
			&& settings.Strategy != GE::StrategyKind::Opportunist && settings.Strategy != GE::StrategyKind::ExtendedOpportunist && settings.Strategy != GE::StrategyKind::Hybrid
			&& settings.Strategy != GE::StrategyKind::MilestoneHybrid && settings.Strategy != GE::StrategyKind::AStar
			&& settings.Strategy != GE::StrategyKind::PrestigeCycles)
			return std::unexpected("Unknown screening strategy.");
		if(settings.LookaheadDepth < 1 || settings.LookaheadDepth > static_cast<int>(GE::MaxLookaheadDepth))
			return std::unexpected("Lookahead depth must be between 1 and 3.");
		if(settings.VaryIntervals) {
			if(!std::isfinite(settings.MinimumIntervalSeconds) || !std::isfinite(settings.MaximumIntervalSeconds)
				|| settings.MinimumIntervalSeconds < 0.001 || settings.MaximumIntervalSeconds > 86400
				|| settings.MinimumIntervalSeconds > settings.MaximumIntervalSeconds)
				return std::unexpected("Payout interval bounds must be finite, ordered, and within [0.001, 86400] seconds.");
			auto [minimum, maximum] = IntervalBounds(settings);
			if(minimum > maximum) return std::unexpected("Payout interval bounds must contain a whole millisecond.");
		}
		return {};
	}

	std::expected<GenerationResult, std::string> GenerateEconomies(const Ui::Scenario& scenario, const FitnessTargets& targets,
		const GenerationSettings& settings, std::stop_token token, const GenerationProgressCallback& progress) {
		auto started = Clock::now();
		if(auto valid = ValidateGenerationSettings(settings); !valid) return std::unexpected(valid.error());
		if(auto valid = ValidateFitnessTargets(targets); !valid) return std::unexpected(valid.error());
		auto screeningTargets = targets;
		screeningTargets.OptimizationGain.Weight = 0;
		if(auto valid = ValidateFitnessTargets(screeningTargets); !valid)
			return std::unexpected("Screening needs a positive purchase wait, streak, completion, or final wait weight.");
		auto prepared = Ui::PrepareSimulation(scenario.Economy, scenario.Inputs);
		if(!prepared) return std::unexpected(prepared.error());
		if(settings.CalibrateTarget && (scenario.Inputs.Goal != GE::SimulationGoal::TimeLimit || scenario.Inputs.Targets.size() != 1))
			return std::unexpected("Target calibration requires a time limit goal with one target amount.");
		if(settings.VariesPrestige() && !scenario.Economy.Prestige)
			return std::unexpected("Prestige variation requires an economy with discrete prestige.");
		if((settings.VaryClickIncome || settings.VaryClickCosts) && !scenario.Economy.Click)
			return std::unexpected("Click variation requires enabled clicking.");
		if(settings.Strategy == GE::StrategyKind::AStar && scenario.Economy.Prestige)
			return std::unexpected("A* does not support prestige; use Milestone Hybrid.");
		if(settings.Strategy == GE::StrategyKind::PrestigeCycles) {
			if(!scenario.Economy.Prestige) return std::unexpected("Prestige Cycles requires enabled prestige rules.");
			if(scenario.Inputs.Targets.size() != 1 || scenario.Inputs.Targets.begin()->first != scenario.Economy.Prestige->Resource)
				return std::unexpected("Prestige Cycles requires prestige and the goal to use the same resource.");
		}
		if(settings.Strategy == GE::StrategyKind::ExtendedOpportunist && scenario.Economy.Prestige) {
			auto& options = prepared->second;
			auto resource = options.Targets.empty() ? options.Resource : options.Targets.begin()->first;
			if(scenario.Economy.Prestige->Resource != resource)
				return std::unexpected("Extended Opportunist requires prestige and the goal to use the same resource.");
		}
		if(targets.PrestigeCycle.Weight > 0 && !scenario.Economy.Prestige)
			return std::unexpected("Prestige cycle fitness requires enabled prestige rules.");
		if(settings.Strategy == GE::StrategyKind::Opportunist || settings.Strategy == GE::StrategyKind::ExtendedOpportunist || settings.Strategy == GE::StrategyKind::Hybrid
			|| settings.Strategy == GE::StrategyKind::MilestoneHybrid || settings.Strategy == GE::StrategyKind::AStar
			|| settings.Strategy == GE::StrategyKind::PrestigeCycles)
			if(auto valid = GE::ValidateOpportunist(scenario.Economy, prepared->second, settings.Strategy == GE::StrategyKind::ExtendedOpportunist); !valid) return std::unexpected(valid.error());
		size_t dimensions = 0;
		std::vector<size_t> sharedIncome, sharedCosts;
		for(auto& generator : scenario.Economy.Generators) {
			if(settings.VaryIncome) {
				if(settings.VaryShapes && settings.ShareIncomeFamily) sharedIncome.push_back(dimensions);
				++dimensions;
			}
			if(settings.VaryCosts) {
				if(settings.VaryShapes && settings.ShareCostFamily)
					for(size_t i = 0; i < generator.Costs.size(); ++i) sharedCosts.push_back(dimensions + i);
				dimensions += generator.Costs.size();
			}
		}
		auto clickDimensionStart = dimensions;
		if(settings.VaryClickIncome) ++dimensions;
		if(settings.VaryClickCosts) ++dimensions;
		std::vector<std::span<const size_t>> shapeGroups(settings.VaryShapes || settings.VaryClickShapes ? dimensions : 0);
		for(auto index : sharedIncome) shapeGroups[index] = sharedIncome;
		for(auto index : sharedCosts) shapeGroups[index] = sharedCosts;
		auto prestigeOnly = dimensions == 0 && !settings.VaryIntervals && !settings.VaryThresholds;
		if(dimensions == 0 && ((prestigeOnly && !settings.VariesPrestige()) || scenario.Economy.Generators.empty()))
			return std::unexpected("The selected economy has no curves or payout intervals to vary.");
		if(settings.VaryIntervals)
			for(auto& generator : scenario.Economy.Generators)
				if(generator.TimePerIncome <= ZeroTime) return std::unexpected("Payout interval mutation requires positive base intervals.");
		auto varyClickShapes = settings.VaryShapes || settings.VaryClickShapes;
		if(settings.VaryShapes || varyClickShapes) {
			try {
				if(varyClickShapes && settings.VaryClickIncome) ShapeAnchor(GE::Curve(scenario.Economy.Click->Income), false);
				if(varyClickShapes && settings.VaryClickCosts) ShapeAnchor(GE::Curve(scenario.Economy.Click->Cost), false);
				if(settings.VaryShapes)
				for(auto& generator : scenario.Economy.Generators) {
					if(settings.VaryIncome) ShapeAnchor(generator.Income, true);
					if(settings.VaryCosts) for(auto& [resource, curve] : generator.Costs) ShapeAnchor(curve, false);
				}

			} catch(const std::logic_error& error) {
				return std::unexpected(std::string("Cannot vary curve shapes; selected expressions must use only x: ") + error.what());
			}
		}
		FamilyOrder familyOrder(scenario.Economy, settings.VaryIncome, settings.VaryCosts);
		TierOrder tierOrder(scenario.Economy);
		Deadline deadline(settings.SearchSeconds, token);
		auto inputs = scenario.Inputs;
		inputs.Strategy = settings.Strategy;
		inputs.LookaheadDepth = settings.LookaheadDepth;
		inputs.Seed = settings.Seed;
		GenerationResult output;
		output.DeferredOptimization = settings.DeferredOptimization;
		auto hardware = std::max(1u, std::thread::hardware_concurrency());
		output.Workers = settings.Workers == 0 ? std::max(1u, hardware - 1) : std::min(static_cast<size_t>(settings.Workers), static_cast<size_t>(hardware));
		auto reject = [&](const std::string& reason) { ++output.Rejected; output.LastRejection = reason; };
		auto recordOptimization = [&](const GenerationCandidate& candidate) {
			if(candidate.Optimized && candidate.Optimized->HillClimb) {
				output.OptimizerEvaluations += candidate.Optimized->HillClimb->Evaluations;
				output.OptimizerCompletedPasses += candidate.Optimized->HillClimb->CompletedPasses;
			}
		};
		// Deferred candidates that have already been optimized, and the playthroughs they came from.
		std::vector<GenerationCandidate> finalized;
		std::set<std::pair<std::vector<size_t>, BaseTime>> tried;
		// Screened versions of candidates that met the target, so near-copies don't compete for the remaining places.
		std::vector<GenerationCandidate> winners;
		// A perfect set cannot improve, so it also ends searches without a target.
		auto enough = std::min(settings.TargetMatch.value_or(1.0), 1.0 - 1e-9);
		auto won = [&](const GenerationCandidate& candidate) {
			return std::ranges::any_of(winners, [&](auto& winner) { return Similar(winner, candidate, settings.MinimumDiversity); });
		};
		auto playthrough = [](const Ui::SimulationRun& run) {
			std::vector<size_t> purchases;
			for(auto& action : run.Result.Actions) purchases.push_back(action.GeneratorIndex);
			return std::pair{std::move(purchases), run.Result.Elapsed};
		};
		auto report = [&] {
			output.Diagnostics.WallSeconds = std::chrono::duration<double>(Clock::now() - started).count();
			auto& best = finalized.empty() ? output.Candidates : finalized;
			if(progress) progress({output.Passes, output.Evaluated, output.Rejected,
				std::min(finalized.size() + output.Candidates.size(), static_cast<size_t>(settings.Keep)),
				best.empty() ? std::nullopt : std::optional{best.front().Fitness.Score}, output.LastRejection,
				output.Diagnostics, output.Workers});
		};
		TierMagnitudes tiers(scenario.Economy, settings);
		auto screen = [&](const std::vector<double>& magnitudes, const std::vector<std::optional<GenerationShape>>& shapes,
			const std::vector<BaseTime>& intervals, const std::vector<double>& thresholds, const std::vector<double>& speeds,
			const std::optional<GE::PrestigeRule>& prestige, bool baseline = false) {
			Screening result;
			if(deadline.Token().stop_requested()) return result;
			result.Evaluated = true;
			[&] {
				StageTimer timing(result.Timing, deadline.Token());
				try {
					if(!baseline) {
						result.Error = familyOrder.Rejection(shapes);
						if(!result.Error.empty()) return;
					}
					auto economy = Apply(scenario.Economy, magnitudes, shapes, intervals, settings);
					economy.Prestige = prestige;
					ApplyTickSpeeds(economy, speeds);
					if(!baseline) {
						if(settings.VaryThresholds) ClearGeneratedThresholds(economy, settings.GenerateCostThresholds);
						result.Error = tierOrder.Rejection(economy);
						if(!result.Error.empty()) return;
						auto reshapedClick = std::any_of(shapes.begin() + std::min(shapes.size(), clickDimensionStart), shapes.end(),
							[](auto& shape) { return shape.has_value(); });
						if(reshapedClick && !ClickCostOutgrowsIncome(*economy.Click)) {
							result.Error = "Click growth order: upgrade costs must grow faster than click income.";
							return;
						}
						if(settings.RequireClickPayback && ClickPaybackRatio(economy) > 1) {
							result.Error = "Click payback: the first click upgrade must pay back as fast as the best first generator.";
							return;
						}
						if(settings.MaximumOpeningPayback && !(OpeningPayback(economy) <= *settings.MaximumOpeningPayback)) {
							result.Error = std::format("Opening payback: the first generator must earn back its cost within {:g} seconds.", *settings.MaximumOpeningPayback);
							return;
						}
					}
					// Check the underlying tiers before adding bonuses that intentionally allow overtaking.
					ApplyThresholds(economy, thresholds, settings.GenerateCostThresholds);
					auto run = Ui::RunSimulation(economy, inputs, deadline.Token());
					if(!run) { if(!deadline.Token().stop_requested()) result.Error = run.error(); return; }
					if(deadline.Token().stop_requested()) return;
					if(!baseline && settings.MaximumOpeningIncome) {
						auto income = OpeningIncome(economy);
						// Optimizing afterwards rarely lowers the final amount, so rescaling to it shouldn't raise this.
						if(settings.CalibrateTarget) income /= TargetRatio(*run);
						if(!(income < *settings.MaximumOpeningIncome)) {
							result.Error = std::format("Opening income: the first generator must produce less than {:g} per second, but this goal needs {:.3g}.",
								*settings.MaximumOpeningIncome, income);
							return;
						}
					}
					auto fitness = EvaluateFitness(*run, screeningTargets);
					if(!fitness) { result.Error = fitness.error(); return; }
					result.Score = fitness->Score;
					result.Profile = SummarizePlaythrough(*run);
					result.Run = std::move(*run);
					timing.Complete();
				} catch(const std::logic_error& error) { result.Error = error.what(); }
			}();
			return result;
		};
		auto record = [&](const Screening& screened) {
			if(screened.Evaluated) ++output.Evaluated;
			output.Diagnostics.Screening.Add(screened.Timing);
			if(!screened.Error.empty()) reject(screened.Error);
		};
		auto finalSettings = settings;
		finalSettings.IntelligentFinalists = false;
		// Candidates are optimized side by side, sharing the workers, to keep the wait short.
		auto finalize = [&](std::vector<GenerationCandidate>& pending) {
			output.Diagnostics.FinalizationQueued += pending.size();
			report();
			auto concurrent = std::max(size_t{1}, std::min(output.Workers, pending.size()));
			std::vector<std::optional<std::expected<GenerationCandidate, std::string>>> results(pending.size());
			std::mutex progressMutex;
			auto finalStarted = Clock::now();
			RunBatch(pending.size(), concurrent, [&](size_t i) {
				if(token.stop_requested()) return;
				auto& candidate = pending[i];
				GenerationDiagnostics timing;
				auto workers = std::max(size_t{1}, output.Workers / concurrent);
				auto result = Finalize(candidate.Source, candidate.Magnitudes, candidate.Shapes,
					candidate.PayoutIntervals, targets, finalSettings, workers, token, timing);
				// Re-optimizing the rescaled economy can find a better path (especially for chains), so rescale until it settles.
				double scale = 1;
				auto passes = candidate.Source.Economy.ProducesGenerators() ? 3 : 1;
				for(int pass = 0; settings.CalibrateTarget && pass < passes && result && !token.stop_requested(); ++pass) {
					if(pass && std::abs(TargetRatio(*result->Optimized) - 1) <= 0.02) break;
					GenerationDiagnostics rescale;
					result = Calibrate(*result, targets, finalSettings, workers, token, rescale, candidate.Source.Economy, scale);
					// Rescaling is part of the same finalist, so only its time and optimizations are added.
					timing.Finalization.WorkerSeconds += rescale.Finalization.WorkerSeconds;
					timing.Optimization.Add(rescale.Optimization);
				}
				std::lock_guard lock(progressMutex);
				results[i] = std::move(result);
				output.Diagnostics.Finalization.Add(timing.Finalization);
				output.Diagnostics.Optimization.Add(timing.Optimization);
				report();
			});
			output.Diagnostics.FinalizationWallSeconds += std::chrono::duration<double>(Clock::now() - finalStarted).count();
			for(size_t i = 0; i < results.size(); ++i) {
				if(!results[i] || token.stop_requested()) continue;
				auto& result = *results[i];
				if(!result) { reject(result.error()); continue; }
				auto& candidate = pending[i];
				result->ThresholdMultipliers = candidate.ThresholdMultipliers;
				result->TickSpeeds = candidate.TickSpeeds;
				recordOptimization(*result);
				if(result->Fitness.Score >= enough) winners.push_back(candidate);
				Retain(finalized, std::move(*result), static_cast<size_t>(settings.Keep), settings.MinimumDiversity);
				report();
			}
		};
		bool targetMet = false;
		std::vector<double> original(dimensions, 1);
		std::vector<std::optional<GenerationShape>> originalShapes(shapeGroups.size());
		std::vector<BaseTime> originalIntervals;
		if(settings.VaryIntervals)
		{
			if(scenario.Economy.IncomeTick) originalIntervals.push_back(*scenario.Economy.IncomeTick);
			else for(auto& generator : scenario.Economy.Generators) originalIntervals.push_back(generator.TimePerIncome);
		}
		std::vector<double> originalSpeeds;
		if(settings.VaryIntervals && settings.PreservePayoutIncome && scenario.Economy.IncomeTick)
			for(auto& [count, speed] : GlobalTickSpeeds(scenario.Economy)) originalSpeeds.push_back(speed);
		std::vector<GenerationCandidate> parents;
		auto phaseStarted = Clock::now();
		auto baseline = screen(original, originalShapes, originalIntervals, {}, originalSpeeds, scenario.Economy.Prestige, true);
		output.Diagnostics.ScreeningWallSeconds += std::chrono::duration<double>(Clock::now() - phaseStarted).count();
		record(baseline);
		if(baseline.Run && settings.DeferredOptimization) {
			++output.Diagnostics.Forwarded;
			output.BaselineScore = baseline.Score;
		} else if(baseline.Run) {
			++output.Diagnostics.Forwarded;
			++output.Diagnostics.FinalizationQueued;
			phaseStarted = Clock::now();
			auto finalized = Finalize(std::move(*baseline.Run), original, originalShapes, originalIntervals, targets, settings, output.Workers, deadline.Token(), output.Diagnostics);
			output.Diagnostics.FinalizationWallSeconds += std::chrono::duration<double>(Clock::now() - phaseStarted).count();
			if(finalized) { output.BaselineScore = finalized->Fitness.Score; recordOptimization(*finalized); }
			else if(!deadline.Token().stop_requested()) reject(finalized.error());
		}
		std::mt19937_64 random(settings.Seed);
		std::optional<MagnitudeSwarm> swarm;
		if(settings.ParticleSwarm) swarm.emplace(settings.Starts, dimensions, settings.SwarmBoundFactor, random);
		auto step = std::log1p(settings.MutationPercent / 100);
		std::uniform_real_distribution<double> change(-step, step);
		std::uniform_int_distribution<size_t> dimension(0, std::max(size_t{1}, dimensions) - 1);
		std::vector<std::pair<double, double>> thresholdRanges;
		if(settings.VaryThresholds) {
			thresholdRanges.resize(scenario.Economy.Generators.size(), {settings.MinimumThresholdMultiplier, settings.MaximumThresholdMultiplier});
			thresholdRanges.emplace_back(2, 2);
			if(settings.GenerateCostThresholds) for(auto& generator : scenario.Economy.Generators)
				for(size_t i = 0; i < generator.Costs.size(); ++i)
					thresholdRanges.emplace_back(settings.MinimumCostThresholdMultiplier, settings.MaximumCostThresholdMultiplier);
		}
		auto sampleThresholds = [&](std::vector<double>& thresholds, size_t group) {
			auto [minimum, maximum] = thresholdRanges[group];
			SampleThresholds(thresholds, group, minimum, maximum, settings, random);
		};
		size_t stalled = 0;
		auto minimumDistance = settings.MinimumDiversity;
		for(int pass = 0; pass < settings.MaxPasses && !deadline.Token().stop_requested(); ++pass) {
			std::vector<Proposal> finalists, batch;
			auto evaluate = [&] {
				auto screeningStarted = Clock::now();
				RunBatch(batch.size(), output.Workers, [&](size_t i) {
					auto& item = batch[i];
					item.Screened = screen(item.Magnitudes, item.Shapes, item.PayoutIntervals, item.ThresholdMultipliers,
						item.TickSpeeds, item.Prestige);
				});
				output.Diagnostics.ScreeningWallSeconds += std::chrono::duration<double>(Clock::now() - screeningStarted).count();
				for(size_t i = 0; i < batch.size(); ++i) {
					auto& proposal = batch[i];
					record(proposal.Screened);
					if(proposal.Screened.Run) {
						if(swarm) swarm->Observe(i, proposal.Screened.Score);
						auto selection = Retain(finalists, std::move(proposal), static_cast<size_t>(settings.Finalists), minimumDistance);
						output.Diagnostics.Duplicates += selection.Duplicates;
						output.Diagnostics.TooSimilar += selection.TooSimilar;
						output.Diagnostics.Filtered += selection.Filtered;
					}
					report();
				}
				batch.clear();
			};
			if(swarm) {
				for(size_t i = 0; i < static_cast<size_t>(settings.Starts); ++i)
					batch.push_back({swarm->Magnitudes(i), originalShapes, originalIntervals, {}, originalSpeeds, scenario.Economy.Prestige});
			} else for(size_t start = 0; start < static_cast<size_t>(settings.Starts) && !deadline.Token().stop_requested(); ++start) {
				for(int variant = 0; variant < settings.Variations && !deadline.Token().stop_requested(); ++variant) {
					auto magnitudes = start < parents.size() ? parents[start].Magnitudes : original;
					auto shapes = start < parents.size() ? parents[start].Shapes : originalShapes;
					auto intervals = start < parents.size() ? parents[start].PayoutIntervals : originalIntervals;
					auto prestige = start < parents.size() ? parents[start].Source.Economy.Prestige : scenario.Economy.Prestige;
					auto thresholds = start < parents.size() ? parents[start].ThresholdMultipliers :
						std::vector<double>(thresholdRanges.size() * 3);
					auto speeds = start < parents.size() ? parents[start].TickSpeeds : originalSpeeds;
					if(start >= parents.size()) {
						tiers.Randomize(magnitudes, [&] { return change(random) * 3; });
						ResampleSharedShapes(shapes, sharedIncome, random);
						ResampleSharedShapes(shapes, sharedCosts, random);
						for(size_t i = 0; i < shapes.size(); ++i)
							// Click curves mostly keep their family, so random starts don't crowd out well-paced exponentials.
							if(shapeGroups[i].empty() && (i < clickDimensionStart ? settings.VaryShapes : std::bernoulli_distribution(0.25)(random)))
								MutateShape(shapes, i, {}, random, change(random), i >= clickDimensionStart);
						for(auto& interval : intervals) interval = MutateInterval(interval, change(random) * 3, settings);
						for(auto& speed : speeds) speed = std::uniform_real_distribution<double>(MinimumTickSpeed, MaximumTickSpeed)(random);
						for(size_t group = 0; group < thresholds.size() / 3; ++group) sampleThresholds(thresholds, group);
						if(settings.VariesPrestige()) SamplePrestige(*prestige, settings, random, true);
					} else if(settings.VariesPrestige() && (prestigeOnly || std::bernoulli_distribution(0.5)(random))) {
						SamplePrestige(*prestige, settings, random, false);
					} else if(settings.VaryThresholds && ((dimensions == 0 && !settings.VaryIntervals) || std::bernoulli_distribution(0.5)(random))) {
						auto group = std::uniform_int_distribution<size_t>(0, thresholds.size() / 3 - 1)(random);
						sampleThresholds(thresholds, group);
					// Pacing-only intervals barely affect balance, so they get fewer mutations.
					} else if(settings.VaryIntervals && (dimensions == 0 || std::bernoulli_distribution(settings.PreservePayoutIncome ? 0.2 : 0.5)(random))) {
						auto index = std::uniform_int_distribution<size_t>(0, intervals.size() + speeds.size() - 1)(random);
						if(index < intervals.size()) intervals[index] = MutateInterval(intervals[index], change(random), settings);
						else {
							auto& speed = speeds[index - intervals.size()];
							speed = std::clamp(speed * std::exp(change(random) / 2), MinimumTickSpeed, MaximumTickSpeed);
						}
					} else if(!shapes.empty() && std::bernoulli_distribution(0.5)(random)) {
						auto index = dimension(random);
						if(index < clickDimensionStart ? settings.VaryShapes : std::bernoulli_distribution(0.25)(random))
							MutateShape(shapes, index, shapeGroups[index], random, change(random), index >= clickDimensionStart);
						else tiers.Mutate(magnitudes, index, change(random));
					} else {
						auto index = dimension(random);
						tiers.Mutate(magnitudes, index, change(random));
					}
					if(std::any_of(magnitudes.begin(), magnitudes.end(), [](double value) { return !std::isfinite(value) || value <= 0; })) {
						reject("Curve magnitude overflow or underflow."); continue;
					}
					batch.push_back({std::move(magnitudes), std::move(shapes), std::move(intervals), std::move(thresholds), std::move(speeds),
						std::move(prestige)});
					// Several runs per worker avoid idle threads at each barrier, while progress still updates in large passes.
					if(batch.size() == output.Workers * 4) evaluate();
				}
			}
			evaluate();
			auto concurrent = std::min(output.Workers, finalists.size());
			auto optimizerWorkers = output.Workers / std::max(size_t{1}, concurrent);
			std::vector<std::optional<std::expected<GenerationCandidate, std::string>>> results(finalists.size());
			std::vector<GenerationDiagnostics> timings(finalists.size());
			output.Diagnostics.Forwarded += finalists.size();
			if(!settings.DeferredOptimization) output.Diagnostics.FinalizationQueued += finalists.size();
			phaseStarted = Clock::now();
			RunBatch(finalists.size(), output.Workers, [&](size_t i) {
				// Deferred candidates are only collected here, so keep them even when the search time is up.
				if(settings.DeferredOptimization ? token.stop_requested() : deadline.Token().stop_requested()) return;
				auto& proposal = finalists[i];
				if(settings.DeferredOptimization) {
					auto fitness = EvaluateFitness(*proposal.Screened.Run, screeningTargets);
					if(!fitness) results[i] = std::unexpected(fitness.error());
					else results[i] = GenerationCandidate{std::move(proposal.Magnitudes), std::move(*proposal.Screened.Run), std::nullopt,
						*fitness, std::move(proposal.Shapes), std::move(proposal.PayoutIntervals), GenerationScope(settings), {}, {}, std::move(proposal.Screened.Profile)};
				} else results[i] = Finalize(std::move(*proposal.Screened.Run), std::move(proposal.Magnitudes), std::move(proposal.Shapes),
					std::move(proposal.PayoutIntervals), targets, settings, optimizerWorkers, deadline.Token(), timings[i]);
				if(*results[i]) {
					(**results[i]).ThresholdMultipliers = std::move(proposal.ThresholdMultipliers);
					(**results[i]).TickSpeeds = std::move(proposal.TickSpeeds);
				}
			});
			if(!settings.DeferredOptimization)
				output.Diagnostics.FinalizationWallSeconds += std::chrono::duration<double>(Clock::now() - phaseStarted).count();
			bool improved = false;
			for(size_t i = 0; i < finalists.size(); ++i) {
				output.Diagnostics.Benchmark.Add(timings[i].Benchmark);
				output.Diagnostics.Optimization.Add(timings[i].Optimization);
				output.Diagnostics.Finalization.Add(timings[i].Finalization);
				output.Diagnostics.Solver.Add(timings[i].Solver);
				if(!results[i]) continue;
				auto& candidate = *results[i];
				if(!candidate) { if(!deadline.Token().stop_requested()) reject(candidate.error()); continue; }
				recordOptimization(*candidate);
				output.Evaluations.push_back({candidate->Fitness.Score, candidate->Timing});
				improved |= Retain(parents, *candidate, static_cast<size_t>(settings.Starts), minimumDistance).Added;
				if(!settings.DeferredOptimization || (!tried.contains(playthrough(candidate->Source)) && !won(*candidate)))
					Retain(output.Candidates, std::move(*candidate), static_cast<size_t>(settings.Keep), minimumDistance);
			}
			++output.Passes;
			stalled = improved ? 0 : stalled + 1;
			report();
			auto keep = static_cast<size_t>(settings.Keep);
			auto matching = [&](const std::vector<GenerationCandidate>& candidates) {
				return static_cast<size_t>(std::ranges::count_if(candidates, [&](auto& candidate) { return candidate.Fitness.Score >= enough; }));
			};
			if(!settings.DeferredOptimization) targetMet = output.Candidates.size() >= keep && matching(output.Candidates) >= keep;
			else if(!token.stop_requested()) {
				// Screening only predicts the final score, so optimize promising candidates now and keep searching if they fall short.
				std::vector<GenerationCandidate> pending;
				auto needed = keep - std::min(keep, matching(finalized));
				for(auto& candidate : output.Candidates)
					if(pending.size() < needed && candidate.Fitness.Score >= enough) pending.push_back(candidate);
				if(!pending.empty()) {
					finalize(pending);
					if(!token.stop_requested()) for(auto& candidate : pending) {
						auto key = playthrough(candidate.Source);
						std::erase_if(output.Candidates, [&](auto& other) { return playthrough(other.Source) == key; });
						tried.insert(std::move(key));
					}
					std::erase_if(output.Candidates, won);
				}
				targetMet = matching(finalized) >= keep;
			}
			if(targetMet) { output.Stop = "Target match"; break; }
			if(!swarm && stalled >= static_cast<size_t>(settings.StalledPasses)) { output.Stop = "No improvement"; break; }
			if(swarm && pass + 1 < settings.MaxPasses)
				swarm->Advance(settings.MaxPasses > 2 ? static_cast<double>(pass) / (settings.MaxPasses - 2) : 1.0, random);
		}
		if(token.stop_requested()) output.Stop = "Cancelled";
		else if(deadline.Token().stop_requested()) output.Stop = "Time budget";
		else if(output.Stop.empty()) output.Stop = "Pass limit";
		if(settings.DeferredOptimization) {
			if(token.stop_requested()) {
				// Keep what was already optimized, filling any space with screened candidates.
				for(auto& candidate : output.Candidates)
					if(finalized.size() < static_cast<size_t>(settings.Keep)) finalized.push_back(std::move(candidate));
				std::stable_sort(finalized.begin(), finalized.end(), [](auto& a, auto& b) { return a.Fitness.Score > b.Fitness.Score; });
				output.Candidates = std::move(finalized);
			} else {
				if(!targetMet && !output.Candidates.empty()) finalize(output.Candidates);
				if(token.stop_requested()) {
					output.Stop = "Cancelled";
					if(!finalized.empty()) output.Candidates = std::move(finalized);
				} else {
					auto attempted = !output.Candidates.empty() || !tried.empty();
					output.Candidates = std::move(finalized);
					if(attempted && output.Candidates.empty())
						return std::unexpected("No candidates could be optimized. " + output.LastRejection);
				}
			}
		}
		output.Diagnostics.WallSeconds = std::chrono::duration<double>(Clock::now() - started).count();
		if(output.Candidates.empty() && output.Stop != "Cancelled" && output.Stop != "Time budget")
			return std::unexpected("No valid candidates. " + output.LastRejection);
		return output;
	}

	void SaveGenerationCandidate(const std::filesystem::path& root, size_t economyId, const std::string& scenarioName,
		const GenerationCandidate& candidate, SavedGenerationCandidate& saved) {
		Ui::EconomyFiles economies(root);
		auto parent = economies.Load(economyId);
		if(saved.EconomyId && *saved.EconomyId != economyId) throw std::invalid_argument("Candidate belongs to another economy.");
		if(!saved.VariationId) {
			auto entries = economies.ListVariations(economyId);
			size_t id = entries.empty() ? 1 : entries.rbegin()->first;
			if(!entries.empty()) {
				if(id == std::numeric_limits<size_t>::max()) throw std::overflow_error("No variation IDs remain.");
				++id;
			}
			while(std::filesystem::exists(economies.Directory(economyId, id))) {
				if(id == std::numeric_limits<size_t>::max()) throw std::overflow_error("No variation IDs remain.");
				++id;
			}
			auto economy = candidate.Source.Economy;
			economy.Name = parent.Name + " - " + (candidate.Scope.empty() ? "Variation" : candidate.Scope) + " " + std::to_string(id);
			auto outcome = economies.Save(economyId, economy, false, id);
			if(!outcome.Committed) throw std::runtime_error("Candidate variation was not saved.");
			saved.EconomyId = economyId;
			saved.VariationId = id;
			if(!outcome.Warning.empty()) throw std::runtime_error(outcome.Warning);
		}
		Ui::ScenarioFiles scenarios(root, saved.VariationId);
		auto source = candidate.Source;
		source.Economy = economies.Load(economyId, saved.VariationId);
		if(!saved.ScenarioId) saved.ScenarioId = scenarios.CreateScenario(*saved.EconomyId, {scenarioName, source.Economy, source.Inputs});
		if(!saved.SourceRunId) saved.SourceRunId = scenarios.SaveRun(*saved.EconomyId, *saved.ScenarioId, source);
		if(candidate.Optimized && !saved.OptimizedRunId) {
			auto optimized = *candidate.Optimized;
			optimized.Economy = source.Economy;
			saved.OptimizedRunId = scenarios.SaveRun(*saved.EconomyId, *saved.ScenarioId, optimized);
		}
	}

	void BackgroundGeneration::Start(Ui::Scenario scenario, FitnessTargets targets, GenerationSettings settings) {
		if(Running()) throw std::logic_error("Generation is already running.");
		std::packaged_task<std::expected<GenerationResult, std::string>(std::stop_token)> task(
			[this, scenario = std::move(scenario), targets, settings](std::stop_token token) {
				return GenerateEconomies(scenario, targets, settings, token, [this](const GenerationProgress& progress) {
					std::lock_guard lock(m_Mutex);
					m_Progress = progress;
				});
			});
		{ std::lock_guard lock(m_Mutex); m_Progress.reset(); }
		auto result = task.get_future();
		std::jthread thread(std::move(task));
		m_Result = std::move(result);
		m_Thread = std::move(thread);
	}

	bool BackgroundGeneration::Running() const { return m_Result.valid(); }
	void BackgroundGeneration::Cancel() { m_Thread.request_stop(); }
	std::optional<GenerationProgress> BackgroundGeneration::Progress() const { std::lock_guard lock(m_Mutex); return m_Progress; }
	std::optional<std::expected<GenerationResult, std::string>> BackgroundGeneration::Poll() {
		if(!Running() || m_Result.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return std::nullopt;
		if(m_Thread.joinable()) m_Thread.join();
		try { return m_Result.get(); }
		catch(const std::exception& error) { return std::unexpected(std::string("Generation failed: ") + error.what()); }
	}
	std::optional<std::expected<GenerationResult, std::string>> BackgroundGeneration::ShutDown() {
		Cancel();
		if(m_Thread.joinable()) m_Thread.join();
		return Poll();
	}
}
