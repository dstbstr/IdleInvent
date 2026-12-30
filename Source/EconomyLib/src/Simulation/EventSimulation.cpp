#include <unordered_map>
#include <GE/Simulation/EventSimulation.h>
#include <GE/Simulation/ExperimentalStrategies.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <iterator>
#include <limits>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>
#include <thread>

namespace {
	using namespace GE;

	thread_local SolverProfile* activeProfile{};
	thread_local ClickEvaluator* activeClick{};
	class ClickScope {
	public:
		explicit ClickScope(const Economy& economy) : m_Previous(activeClick) {
			if(economy.Click && (!activeClick || &activeClick->GetEconomy() != &economy)) {
				m_Evaluator.emplace(economy);
				activeClick = &*m_Evaluator;
			}
		}
		~ClickScope() {
			if(m_Evaluator && activeProfile) activeProfile->Click.Add(m_Evaluator->Stats());
			activeClick = m_Previous;
		}
	private:
		ClickEvaluator* m_Previous;
		std::optional<ClickEvaluator> m_Evaluator;
	};

	std::expected<ClickValues, std::string> SimulationClick(const Economy& economy, size_t upgrades, size_t prestige) {
		if(activeClick && &activeClick->GetEconomy() == &economy) return activeClick->Evaluate(upgrades, prestige);
		return EvaluateClick(economy, upgrades, prestige);
	}
	class SolverTimer;
	thread_local SolverTimer* activeTimer{};

	class SolverTimer {
	public:
		explicit SolverTimer(SolverStage stage) {
			if(!activeProfile) return;
			m_Stage = &activeProfile->Stages[static_cast<size_t>(stage)];
			++m_Stage->Calls;
			m_Parent = activeTimer;
			activeTimer = this;
			m_Started = std::chrono::steady_clock::now();
		}
		~SolverTimer() {
			if(!m_Stage) return;
			auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_Started).count();
			m_Stage->Seconds += seconds;
			m_Stage->SelfSeconds += std::max(0.0, seconds - m_Children);
			if(m_Parent) m_Parent->m_Children += seconds;
			activeTimer = m_Parent;
		}
	private:
		SolverStageProfile* m_Stage{};
		SolverTimer* m_Parent{};
		std::chrono::steady_clock::time_point m_Started;
		double m_Children{};
	};

	template<typename TWork>
	auto Profile(SolverStage stage, TWork&& work) {
		SolverTimer timing(stage);
		return work();
	}

	struct Production {
		BaseTime Interval;
		f64 Payout;
	};

	struct Checkpoint {
		SimulationState State;
		BaseTime Elapsed{};
		size_t Actions{};
		size_t Events{};
		size_t Samples{};
	};

	std::vector<size_t> ActionKinds(const Economy& economy) {
		std::vector<size_t> actions;
		for(size_t i = 0; i < economy.Generators.size(); ++i) actions.push_back(i);
		if(economy.Prestige) actions.push_back(economy.Generators.size());
		if(economy.Click) actions.push_back(economy.Generators.size() + 1);
		return actions;
	}

	std::vector<size_t> Neighbor(const std::vector<size_t>& purchases, size_t position, size_t operation, std::span<const size_t> actions) {
		auto candidate = purchases;
		auto generators = actions.size();
		if(position < purchases.size() && operation == 0) candidate.erase(candidate.begin() + position);
		else if(position < purchases.size() && operation < generators) {
			auto replacement = operation - 1;
			auto existing = std::ranges::find(actions, purchases[position]) - actions.begin();
			if(replacement >= static_cast<size_t>(existing)) ++replacement;
			candidate[position] = actions[replacement];
		} else {
			auto insertion = position < purchases.size() ? operation - generators : operation;
			candidate.insert(candidate.begin() + position, actions[insertion]);
		}
		return candidate;
	}

	class SequenceStrategy : public SimulationStrategy {
	public:
		explicit SequenceStrategy(std::span<const size_t> sequence) : m_Sequence(sequence) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate> candidates) override {
			if(m_Position == m_Sequence.size()) return std::optional<size_t>{};
			auto index = m_Sequence[m_Position++];
			if(std::none_of(candidates.begin(), candidates.end(), [index](const auto& candidate) { return candidate.GeneratorIndex == index; })) {
				m_Position = m_Sequence.size();
				return std::optional<size_t>{};
			}
			return std::optional<size_t>{index};
		}
	private:
		std::span<const size_t> m_Sequence;
		size_t m_Position{};
	};

	size_t RandomIndex(std::mt19937_64& random, size_t size) {
		auto count = static_cast<std::uint64_t>(size);
		auto threshold = (std::uint64_t{0} - count) % count;
		std::uint64_t value;
		do { value = random(); } while(value < threshold);
		return static_cast<size_t>(value % count);
	}

	class SeededStrategy : public SimulationStrategy {
	public:
		SeededStrategy(StrategyKind kind, std::uint64_t seed) : m_Kind(kind), m_Random(seed) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
			std::vector<size_t> choices;
			std::optional<BaseTime> best;
			for(const auto& candidate : candidates) {
				if(candidate.GeneratorIndex == context.EconomyData.Generators.size()) continue;
				if(m_Kind == StrategyKind::Greedy) {
					if(!candidate.Wait) continue;
					if(!best || *candidate.Wait < *best) { best = candidate.Wait; choices.clear(); }
					if(candidate.Wait != best) continue;
				}
				choices.push_back(candidate.GeneratorIndex);
			}
			if(choices.empty()) return std::optional<size_t>{};
			return std::optional<size_t>{choices[RandomIndex(m_Random, choices.size())]};
		}
	private:
		StrategyKind m_Kind;
		std::mt19937_64 m_Random;
	};

	class OpportunistStrategy : public SimulationStrategy {
	public:
		explicit OpportunistStrategy(std::string resource, double target, bool milestones = false, bool bundles = false, bool extended = false)
			: m_Resource(std::move(resource)), m_Target(target), m_Milestones(milestones), m_Bundles(bundles), m_Extended(extended) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
			if(m_Plan) {
				if(context.State.PrestigeLevel == m_Plan->Prestige) {
					for(auto [index, target] : m_Plan->Purchases) {
						auto count = index == context.State.Generators.size() + 1
							? context.State.ClickUpgrades : context.State.Generators[index].Count;
						if(count >= target) continue;
						auto next = std::ranges::find(candidates, index, &PurchaseCandidate::GeneratorIndex);
						if(next != candidates.end() && next->Wait) return std::optional{index};
						break;
					}
				}
				m_Plan.reset();
			}
			Math::VarMap vars;
			for(size_t i = 0; i < context.EconomyData.Generators.size(); ++i)
				vars[context.EconomyData.Generators[i].Name + "_Count"] = static_cast<double>(context.State.Generators[i].Count);
			// Buying one generator leaves the others' rates unchanged, unless it completes an all-generator milestone.
			std::vector<double> rates, prefix;
			auto reusable = [&](size_t i, size_t target) {
				if(rates.empty()) return false;
				auto owned = context.State.Generators[i].Count;
				return std::ranges::none_of(m_Milestone, [&](size_t milestone) { return owned < milestone && milestone <= target; });
			};
			if(!m_Analyzed) Analyze(context.EconomyData);
			auto income = [&](std::optional<size_t> purchase, std::optional<size_t> targetCount = {},
				const std::vector<size_t>* counts = nullptr) -> std::expected<double, std::string> {
				double total = 0;
				if(context.EconomyData.Click && context.Options.Clicking == ClickMode::ThreePerSecond) {
					auto upgrades = purchase == context.EconomyData.Generators.size() + 1
						? targetCount.value_or(context.State.ClickUpgrades + 1) : context.State.ClickUpgrades;
					auto click = SimulationClick(context.EconomyData, upgrades, context.State.PrestigeLevel);
					if(!click) return std::unexpected(click.error());
					total += 3 * click->Income;
				}
				auto count = context.EconomyData.Generators.size();
				auto single = !counts && purchase && *purchase < count && reusable(*purchase, targetCount.value_or(context.State.Generators[*purchase].Count + 1));
				auto record = !counts && !purchase && m_Reusable;
				auto rateOf = [&](size_t i) -> std::expected<double, std::string> {
					auto count = counts ? (*counts)[i] : purchase == i
						? targetCount.value_or(context.State.Generators[i].Count + 1) : context.State.Generators[i].Count;
					auto& generator = context.EconomyData.Generators[i];
					auto owned = static_cast<double>(count) + context.State.Generators[i].Produced;
					if(owned <= 0 || !generator.Produces.empty()) return 0.0;
					SetCount(vars, generator, count);
					auto rate = generator.GetIncomePerPayout(vars, owned) / static_cast<double>(context.EconomyData.TimePerPayout(generator, vars).count())
						* static_cast<double>(OneSecond.count()) * context.EconomyData.PrestigeMultiplier(context.State.PrestigeLevel);
					if(!std::isfinite(rate) || rate < 0) return std::unexpected("Opportunist requires finite nonnegative income rates.");
					return rate;
				};
				auto add = [&](double rate) {
					total += rate;
					return std::isfinite(total);
				};
				if(single) {
					auto rate = rateOf(*purchase);
					if(!rate) return rate;
					total = prefix[*purchase];
					if(!add(*rate)) return std::unexpected("Opportunist requires finite nonnegative income rates.");
					for(auto i = *purchase + 1; i < count; ++i) total += rates[i];
					if(!std::isfinite(total)) return std::unexpected("Opportunist requires finite nonnegative income rates.");
					return total;
				}
				for(size_t i = 0; i < count; ++i) {
					auto rate = rateOf(i);
					if(!rate) return rate;
					if(record) { prefix.push_back(total); rates.push_back(*rate); }
					if(!add(*rate)) return std::unexpected("Opportunist requires finite nonnegative income rates.");
				}
				return total;
			};
			auto current = income(std::nullopt);
			if(!current) return std::unexpected(current.error());
			auto production = [&](size_t i, size_t count, double owned) {
				if(owned <= 0) return 0.0;
				auto& generator = context.EconomyData.Generators[i];
				auto previous = vars[generator.Name + "_Count"];
				SetCount(vars, generator, count);
				auto rate = generator.GetIncomePerPayout(vars, owned) / static_cast<double>(context.EconomyData.TimePerPayout(generator, vars).count())
					* static_cast<double>(OneSecond.count());
				vars[generator.Name + "_Count"] = previous;
				return rate;
			};
			// Buying up to a count of a producer raises the resource rate by coefficient * t^(order-1) / (order-1)!.
			struct Growth { double Coefficient{}; int Order{1}; };
			auto growth = [&](size_t i, size_t target) {
				auto& item = context.State.Generators[i];
				Growth result{production(i, target, item.Owned() + static_cast<double>(target - item.Count)) - production(i, item.Count, item.Owned())};
				for(auto next = context.EconomyData.ProducedIndex(i); next; next = context.EconomyData.ProducedIndex(*next)) {
					auto& lower = context.State.Generators[*next];
					result.Coefficient *= production(*next, lower.Count, lower.Owned() + 1) - production(*next, lower.Count, lower.Owned());
					++result.Order;
				}
				result.Coefficient *= context.EconomyData.PrestigeMultiplier(context.State.PrestigeLevel);
				return result;
			};
			auto goal = context.Options.Goal;
			auto timeLeft = std::chrono::duration<double>(context.Options.TimeLimit - context.Elapsed).count();
			auto timedIncome = goal == SimulationGoal::TimeLimit && context.Options.Maximize == TimeLimitMeasure::Income;
			// Purchases are only worth it if they pay for themselves before the run ends.
			auto best = std::numeric_limits<double>::infinity();
			if(goal == SimulationGoal::ResourceBalance) {
				if(*current > 0) best = std::max(0.0, m_Target - context.State.Resources.GetBalance(m_Resource)) / *current;
			} else if(goal == SimulationGoal::TimeLimit && !timedIncome) best = timeLeft;
			auto paybackTime = [&](double wait, double cost, double gain) {
				if(timedIncome && wait >= timeLeft) return std::numeric_limits<double>::infinity();
				if(goal == SimulationGoal::ResourceIncome && *current + gain >= m_Target) return wait;
				return wait + cost / gain;
			};
			// Producers pay nothing at first, so find when the accumulated extra resources cover the cost.
			auto chainPayback = [&](double wait, double cost, Growth value) {
				auto never = std::numeric_limits<double>::infinity();
				if(!(value.Coefficient > 0) || !std::isfinite(value.Coefficient)) return never;
				if(timedIncome) {
					if(wait >= timeLeft) return never;
					return paybackTime(wait, cost, value.Coefficient * std::pow(timeLeft - wait, value.Order - 1) / std::tgamma(value.Order));
				}
				return wait + std::pow(cost * std::tgamma(value.Order + 1) / value.Coefficient, 1.0 / value.Order);
			};
			std::optional<size_t> choice;
			std::vector<std::pair<size_t, size_t>> bundlePlan;
			for(auto& candidate : candidates) {
				if(context.StopToken.stop_requested()) return std::optional<size_t>{};
				if(candidate.GeneratorIndex == context.EconomyData.Generators.size()) continue;
				if(!candidate.Wait) continue;
				if(context.EconomyData.Click && candidate.GeneratorIndex == context.EconomyData.Generators.size() + 1) {
					if(context.State.ClickUpgrades == std::numeric_limits<size_t>::max()) continue;
					auto click = SimulationClick(context.EconomyData, context.State.ClickUpgrades, context.State.PrestigeLevel);
					auto after = income(candidate.GeneratorIndex);
					if(!click) return std::unexpected(click.error());
					if(!after) return std::unexpected(after.error());
					auto gain = *after - *current;
					if(gain > 0) {
						auto payback = paybackTime(std::chrono::duration<double>(*candidate.Wait).count(), click->UpgradeCost, gain);
						if(payback < best) { best = payback; choice = candidate.GeneratorIndex; bundlePlan.clear(); }
					}
					if(m_Extended && *current > 0) {
						std::optional<size_t> next;
						auto consider = [&](s32 index) {
							if(index > 0 && static_cast<size_t>(index) > context.State.ClickUpgrades
								&& (!next || static_cast<size_t>(index) < *next)) next = static_cast<size_t>(index);
						};
						for(auto& threshold : context.EconomyData.Click->IncomeThresholds) consider(threshold.Index);
						for(auto& threshold : context.EconomyData.Click->CostThresholds) consider(threshold.Index);
						auto count = context.State.ClickUpgrades;
						if(next && *next > count + 1 && *next - count <= context.Options.MaxActions - context.Actions) {
							double totalCost = 0;
							for(auto i = count; i < *next; ++i) {
								if(context.StopToken.stop_requested()) return std::optional<size_t>{};
								auto values = SimulationClick(context.EconomyData, i, context.State.PrestigeLevel);
								if(!values) return std::unexpected(values.error());
								if(!std::isfinite(totalCost + values->UpgradeCost)) return std::unexpected("Opportunist requires finite milestone costs.");
								totalCost += values->UpgradeCost;
							}
							auto afterBundle = income(candidate.GeneratorIndex, *next);
							if(!afterBundle) return std::unexpected(afterBundle.error());
							auto gain = *afterBundle - *current;
							if(gain > 0) {
								auto wait = std::max(0.0, totalCost - context.State.Resources.GetBalance(m_Resource)) / *current;
								auto payback = paybackTime(wait, totalCost, gain);
								if(payback < best) { best = payback; choice = candidate.GeneratorIndex; bundlePlan = {{candidate.GeneratorIndex, *next}}; }
							}
						}
					}
					continue;
				}
				auto& generator = context.EconomyData.Generators[candidate.GeneratorIndex];
				auto count = context.State.Generators[candidate.GeneratorIndex].Count;
				if(count == std::numeric_limits<size_t>::max()) return std::unexpected("Generator count is too large.");
				SetCount(vars, generator, count);
				auto cost = generator.Costs.empty() ? 0.0 : generator.Costs.at(m_Resource).Evaluate(vars);
				vars[generator.Name + "_Count"] = static_cast<double>(count + 1);
				auto after = income(candidate.GeneratorIndex);
				vars[generator.Name + "_Count"] = static_cast<double>(count);
				if(!after) return std::unexpected(after.error());
				auto gain = *after - *current;
				if(m_Milestones) {
					size_t previous = 0;
					std::optional<size_t> next;
					auto consider = [&](s32 index) {
						if(index <= 0) return;
						auto milestone = static_cast<size_t>(index);
						if(milestone <= count) previous = std::max(previous, milestone);
						else if(!next || milestone < *next) next = milestone;
					};
					for(auto& threshold : generator.Thresholds) if(!threshold.AllGenerators) consider(threshold.Index);
					for(auto& threshold : generator.Income.Thresholds) consider(threshold.Index);
					for(auto& threshold : generator.PayoutIntervalMultiplier.Thresholds) consider(threshold.Index);
					if(next && *next > count + 1) {
						auto without = generator;
						std::erase_if(without.Thresholds, [&](auto& t) { return !t.AllGenerators && t.Index == static_cast<s32>(*next); });
						std::erase_if(without.Income.Thresholds, [&](auto& t) { return t.Index == static_cast<s32>(*next); });
						std::erase_if(without.PayoutIntervalMultiplier.Thresholds, [&](auto& t) { return t.Index == static_cast<s32>(*next); });
						SetCount(vars, generator, *next);
						auto bonus = (context.EconomyData.IncomePerSecond(generator, vars) - context.EconomyData.IncomePerSecond(without, vars))
							* context.EconomyData.PrestigeMultiplier(context.State.PrestigeLevel);
						SetCount(vars, generator, count);
						if(!std::isfinite(bonus)) return std::unexpected("Opportunist requires finite milestone income gains.");
						auto progress = static_cast<double>(count + 1 - previous) / static_cast<double>(*next - previous);
						gain += std::max(0.0, bonus) * progress;
					}
				}
				auto producer = !generator.Produces.empty();
				if(producer || gain > 0) {
					auto wait = std::chrono::duration<double>(*candidate.Wait).count();
					auto payback = producer ? chainPayback(wait, cost, growth(candidate.GeneratorIndex, count + 1)) : paybackTime(wait, cost, gain);
					if(payback < best) { best = payback; choice = candidate.GeneratorIndex; bundlePlan.clear(); }
				}
				if(m_Bundles && *current > 0) {
					std::optional<size_t> next;
					auto consider = [&](s32 index) {
						if(index > 0 && static_cast<size_t>(index) > count
							&& (!next || static_cast<size_t>(index) < *next)) next = static_cast<size_t>(index);
					};
					for(auto& threshold : generator.Thresholds) if(!threshold.AllGenerators) consider(threshold.Index);
					for(auto& threshold : generator.Income.Thresholds) consider(threshold.Index);
					for(auto& threshold : generator.PayoutIntervalMultiplier.Thresholds) consider(threshold.Index);
					if(next && *next > count + 1 && *next - count <= context.Options.MaxActions - context.Actions) {
						double totalCost = 0;
						for(auto i = count; i < *next; ++i) {
							if(context.StopToken.stop_requested()) return std::optional<size_t>{};
							SetCount(vars, generator, i);
							auto price = generator.Costs.empty() ? 0.0 : generator.Costs.at(m_Resource).Evaluate(vars);
							if(!std::isfinite(price) || price < 0 || !std::isfinite(totalCost + price))
								return std::unexpected("Opportunist requires finite nonnegative milestone costs.");
							totalCost += price;
						}
						vars[generator.Name + "_Count"] = static_cast<double>(*next);
						auto afterBundle = income(candidate.GeneratorIndex, *next);
						vars[generator.Name + "_Count"] = static_cast<double>(count);
						if(!afterBundle) return std::unexpected(afterBundle.error());
						auto bundleGain = *afterBundle - *current;
						if(producer || bundleGain > 0) {
							auto wait = std::max(0.0, totalCost - context.State.Resources.GetBalance(m_Resource)) / *current;
							auto payback = producer ? chainPayback(wait, totalCost, growth(candidate.GeneratorIndex, *next))
								: paybackTime(wait, totalCost, bundleGain);
							if(payback < best) { best = payback; choice = candidate.GeneratorIndex; bundlePlan = {{candidate.GeneratorIndex, *next}}; }
						}
					}
				}
			}
			if(m_Extended && *current > 0 && !context.State.Generators.empty()) {
				auto minimum = std::ranges::min(context.State.Generators, {}, &GeneratorState::Count).Count;
				std::optional<size_t> next;
				for(auto& generator : context.EconomyData.Generators)
					for(auto& threshold : generator.Thresholds)
						if(threshold.AllGenerators && threshold.Index > 0 && static_cast<size_t>(threshold.Index) > minimum
							&& (!next || static_cast<size_t>(threshold.Index) < *next)) next = static_cast<size_t>(threshold.Index);
				if(next) {
					std::vector<size_t> counts;
					for(auto& state : context.State.Generators) counts.push_back(state.Count);
					std::vector<std::pair<size_t, size_t>> plan;
					size_t purchases = 0;
					double totalCost = 0;
					auto budget = context.Options.MaxActions - context.Actions;
					bool feasible = true;
					for(size_t i = counts.size(); i-- > 0 && feasible;) {
						if(counts[i] >= *next) continue;
						auto needed = *next - counts[i];
						if(needed > budget - purchases) { feasible = false; break; }
						purchases += needed;
						plan.emplace_back(i, *next);
						auto& generator = context.EconomyData.Generators[i];
						while(counts[i] < *next) {
							if(context.StopToken.stop_requested()) return std::optional<size_t>{};
							SetCount(vars, generator, counts[i]);
							auto cost = generator.Costs.empty() ? 0.0 : generator.Costs.at(m_Resource).Evaluate(vars);
							if(!std::isfinite(cost) || cost < 0 || !std::isfinite(totalCost + cost))
								return std::unexpected("Opportunist requires finite nonnegative milestone costs.");
							totalCost += cost;
							vars[generator.Name + "_Count"] = static_cast<double>(++counts[i]);
						}
					}
					if(feasible && !plan.empty()) {
						auto first = std::ranges::find(candidates, plan.front().first, &PurchaseCandidate::GeneratorIndex);
						if(first != candidates.end() && first->Wait) {
							auto after = income(std::nullopt, {}, &counts);
							if(!after) return std::unexpected(after.error());
							auto gain = *after - *current;
							if(gain > 0) {
								auto wait = std::max(0.0, totalCost - context.State.Resources.GetBalance(m_Resource)) / *current;
								auto payback = paybackTime(wait, totalCost, gain);
								if(payback < best) { choice = plan.front().first; bundlePlan = std::move(plan); }
							}
						}
					}
				}
			}
			if(!bundlePlan.empty()) m_Plan = Plan{std::move(bundlePlan), context.State.PrestigeLevel};
			return choice;
		}
	private:
		struct Plan { std::vector<std::pair<size_t, size_t>> Purchases; size_t Prestige; };
		void Analyze(const Economy& economy) {
			m_Analyzed = true;
			m_Reusable = true;
			auto refersToCounts = [](const Curve& curve) { return curve.GetExpression().find("_Count") != std::string::npos; };
			for(auto& generator : economy.Generators) {
				if(refersToCounts(generator.Income) || refersToCounts(generator.PayoutIntervalMultiplier)) m_Reusable = false;
				for(auto& threshold : generator.Thresholds)
					if(threshold.AllGenerators && threshold.Index > 0) m_Milestone.push_back(static_cast<size_t>(threshold.Index));
			}
			std::ranges::sort(m_Milestone);
			m_Milestone.erase(std::ranges::unique(m_Milestone).begin(), m_Milestone.end());
		}
		std::vector<size_t> m_Milestone;
		bool m_Analyzed{}, m_Reusable{};
		std::string m_Resource;
		double m_Target;
		bool m_Milestones;
		bool m_Bundles;
		bool m_Extended;
		std::optional<Plan> m_Plan;
	};

	struct SearchScore {
		bool Reached{};
		BaseTime Elapsed{};
		double Progress{};
	};
	struct SearchResult {
		SearchScore Score;
		std::optional<size_t> Choice;
		std::vector<std::pair<size_t, size_t>> Plan;
	};
	bool Better(const SearchScore& left, const SearchScore& right) {
		if(left.Reached != right.Reached) return left.Reached;
		if(left.Reached && left.Elapsed != right.Elapsed) return left.Elapsed < right.Elapsed;
		return left.Progress > right.Progress;
	}
	std::expected<SearchScore, std::string> Score(const EventSimulationResult& result, const SimulationOptions& options, BaseTime offset) {
		SearchScore score{.Reached = options.Goal != SimulationGoal::TimeLimit && result.Stop == SimulationStop::ObjectiveReached,
			.Elapsed = offset + result.Elapsed};
		auto targets = options.Targets;
		if(targets.empty() && !options.Resource.empty()) targets.emplace(options.Resource, options.Target);
		if(targets.empty()) return std::unexpected("Scoring requires at least one tracked target resource.");
		auto& sample = result.Samples.back();
		for(const auto& [resource, target] : targets) {
			auto& values = sample.Resources.at(resource);
			auto value = MeasuresBalance(options.Goal, options.Maximize) ? values.Balance : values.Income;
			if(options.Goal == SimulationGoal::TimeLimit) score.Progress += value;
			else score.Progress += target > 0 ? std::min(value / target, 1.0) : 1.0;
		}
		if(!std::isfinite(score.Progress)) return std::unexpected("Simulation score is not finite.");
		return score;
	}

	class FixedChoice : public SimulationStrategy {
	public:
		explicit FixedChoice(std::optional<size_t> choice) : m_Choice(choice) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override { return m_Choice; }
	private:
		std::optional<size_t> m_Choice;
	};

	using PurchasePlan = std::vector<std::pair<size_t, size_t>>;

	std::optional<size_t> NextPurchase(const PurchasePlan& plan, const SimulationState& state) {
		if(!plan.empty() && plan.back().first == state.Generators.size() && state.PrestigeLevel >= plan.back().second) return {};
		for(auto [generator, count] : plan)
			if((generator == state.Generators.size() ? state.PrestigeLevel : generator == state.Generators.size() + 1
				? state.ClickUpgrades : state.Generators[generator].Count) < count) return generator;
		return {};
	}

	class PlannedPurchases : public SimulationStrategy {
	public:
		explicit PlannedPurchases(const PurchasePlan& plan) : m_Plan(plan) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
			auto next = NextPurchase(m_Plan, context.State);
			if(next && std::ranges::none_of(candidates, [&](auto& candidate) { return candidate.GeneratorIndex == *next; })) return std::optional<size_t>{};
			return next;
		}
	private:
		const PurchasePlan& m_Plan;
	};

	class PrestigeRoute : public SimulationStrategy {
	public:
		PrestigeRoute(size_t level, std::string resource, double requirement, double target)
			: m_Level(level), m_Build(resource, requirement), m_Finish(std::move(resource), target) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
			if(context.State.PrestigeLevel > m_Level) return m_Finish.Choose(context, candidates);
			auto reset = std::ranges::find(candidates, context.State.Generators.size(), &PurchaseCandidate::GeneratorIndex);
			if(reset != candidates.end() && reset->Wait == ZeroTime) return std::optional{reset->GeneratorIndex};
			auto purchase = m_Build.Choose(context, candidates);
			if(!purchase) return std::unexpected(purchase.error());
			if(reset != candidates.end() && reset->Wait) {
				auto next = std::ranges::find(candidates, purchase->value_or(context.State.Generators.size()), &PurchaseCandidate::GeneratorIndex);
				if(!*purchase || next == candidates.end() || !next->Wait || *reset->Wait <= *next->Wait)
					return std::optional{reset->GeneratorIndex};
			}
			return purchase;
		}
	private:
		size_t m_Level;
		OpportunistStrategy m_Build, m_Finish;
	};

	std::vector<PurchasePlan> Neighbors(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates, bool milestones, bool prestigePlans) {
		SolverTimer timing(SolverStage::Plans);
		std::vector<PurchasePlan> plans;
		auto add = [&](PurchasePlan plan) {
			if(!plan.empty() && std::ranges::find(plans, plan) == plans.end()) plans.push_back(std::move(plan));
		};
		std::optional<size_t> global;
		auto minimumOwned = std::ranges::min(context.State.Generators, {}, &GeneratorState::Count).Count;
		if(milestones) for(auto& generator : context.EconomyData.Generators)
			for(auto& threshold : generator.Thresholds)
				if(threshold.AllGenerators && threshold.Index > 0 && static_cast<size_t>(threshold.Index) > minimumOwned
					&& (!global || static_cast<size_t>(threshold.Index) < *global)) global = static_cast<size_t>(threshold.Index);
		for(auto& candidate : candidates) {
			auto g = candidate.GeneratorIndex;
			if(g == context.EconomyData.Generators.size()) {
				if(milestones && prestigePlans && candidate.Wait && *candidate.Wait < context.Options.TimeLimit - context.Elapsed
					&& context.State.PrestigeLevel < std::numeric_limits<size_t>::max())
					add({{g, context.State.PrestigeLevel + 1}});
				continue;
			}
			if(context.EconomyData.Click && g == context.EconomyData.Generators.size() + 1) {
				auto owned = context.State.ClickUpgrades;
				if(!candidate.Wait || *candidate.Wait >= context.Options.TimeLimit - context.Elapsed || owned == std::numeric_limits<size_t>::max()) continue;
				add({{g, owned + 1}});
				if(milestones) {
					std::optional<size_t> next;
					for(auto& threshold : context.EconomyData.Click->IncomeThresholds)
						if(threshold.Index > 0 && static_cast<size_t>(threshold.Index) > owned
							&& (!next || static_cast<size_t>(threshold.Index) < *next)) next = static_cast<size_t>(threshold.Index);
					if(next) add({{g, *next}});
				}
				continue;
			}
			auto owned = context.State.Generators[g].Count;
			if(!candidate.Wait || *candidate.Wait >= context.Options.TimeLimit - context.Elapsed || owned == std::numeric_limits<size_t>::max()) continue;
			add({{g, owned + 1}});
			if(!milestones) continue;
			std::optional<size_t> next;
			auto consider = [&](s32 index) {
				if(index > 0 && static_cast<size_t>(index) > owned && (!next || static_cast<size_t>(index) < *next)) next = static_cast<size_t>(index);
			};
			auto& generator = context.EconomyData.Generators[g];
			for(auto& threshold : generator.Thresholds) {
				consider(threshold.Index);
			}
			for(auto& threshold : generator.Income.Thresholds) consider(threshold.Index);
			for(auto& threshold : generator.PayoutIntervalMultiplier.Thresholds) consider(threshold.Index);
			if(next) add({{g, *next}});
		}
		if(global) {
			PurchasePlan plan;
			for(size_t i = context.State.Generators.size(); i > 0; --i)
				if(context.State.Generators[i - 1].Count < *global) plan.emplace_back(i - 1, *global);
			add(std::move(plan));
		}
		return plans;
	}

	std::expected<SearchResult, std::string> Search(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates, size_t depth, std::mt19937_64& random, bool rollout, bool milestones, bool prestigePlans);
	class SearchProbe : public SimulationStrategy {
	public:
		SearchProbe(size_t depth, std::mt19937_64& random, bool rollout, bool milestones, bool prestigePlans) : m_Depth(depth), m_Random(random), m_Rollout(rollout), m_Milestones(milestones), m_PrestigePlans(prestigePlans) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
			auto result = Search(context, candidates, m_Depth, m_Random, m_Rollout, m_Milestones, m_PrestigePlans);
			if(!result) return std::unexpected(result.error());
			Best = result->Score;
			return std::optional<size_t>{};
		}
		std::optional<SearchScore> Best;
	private:
		size_t m_Depth;
		std::mt19937_64& m_Random;
		bool m_Rollout;
		bool m_Milestones;
		bool m_PrestigePlans;
	};

	std::expected<SearchResult, std::string> Search(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates, size_t depth, std::mt19937_64& random, bool rollout, bool milestones, bool prestigePlans) {
		SolverTimer timing(SolverStage::Search);
		auto options = context.Options;
		options.TimeLimit -= context.Elapsed;
		options.MaxActions -= context.Actions;
		options.MaxEvents -= context.Events;
		std::optional<SearchResult> continuation;
		auto stopOptions = options;
		if(rollout) {
			auto result = Profile(SolverStage::Rollout, [&] {
				return RunEventSimulation(context.EconomyData, context.State, options, StrategyKind::Opportunist, 0, 1, context.StopToken);
			});
			if(!result) return std::unexpected(result.error());
			if(context.StopToken.stop_requested()) return SearchResult{};
			auto score = Score(*result, options, context.Elapsed);
			if(!score) return std::unexpected(score.error());
			continuation = SearchResult{*score, result->Actions.empty() ? std::nullopt : std::optional{result->Actions.front().GeneratorIndex}};
			// Waiting beyond a successful rollout cannot beat or tie its completion time.
			if(score->Reached) stopOptions.TimeLimit = result->Elapsed;
		}
		FixedChoice stop(std::nullopt);
		auto baseline = Profile(SolverStage::Wait, [&] {
			return RunEventSimulation(context.EconomyData, context.State, stopOptions, stop, context.StopToken);
		});
		if(!baseline) return std::unexpected(baseline.error());
		if(context.StopToken.stop_requested()) return SearchResult{};
		auto score = Score(*baseline, options, context.Elapsed);
		if(!score) return std::unexpected(score.error());
		SearchResult best{*score, std::nullopt};
		if(continuation && Better(continuation->Score, best.Score)) best = *continuation;
		std::vector<PurchasePlan> choices;
		for(const auto& plan : Neighbors(context, candidates, milestones, prestigePlans)) {
			if(context.StopToken.stop_requested()) return SearchResult{};
			auto branchOptions = options;
			size_t purchases = 0;
			for(auto [generator, count] : plan)
				purchases += std::min(count - (generator == context.State.Generators.size() ? context.State.PrestigeLevel
					: generator == context.State.Generators.size() + 1 ? context.State.ClickUpgrades
					: context.State.Generators[generator].Count), options.MaxActions - purchases);
			branchOptions.MaxActions = purchases;
			PlannedPurchases buy(plan);
			auto branch = Profile(SolverStage::Branch, [&] {
				return RunEventSimulation(context.EconomyData, context.State, branchOptions, buy, context.StopToken);
			});
			if(!branch) return std::unexpected(branch.error());
			if(context.StopToken.stop_requested()) return SearchResult{};
			if(branch->Actions.empty()) continue;
			auto branchScore = Score(*branch, options, context.Elapsed);
			if(!branchScore) return std::unexpected(branchScore.error());
			if(branch->Stop == SimulationStop::ActionLimit && branch->Elapsed < options.TimeLimit && branch->Events < options.MaxEvents) {
				auto continuation = options;
				continuation.TimeLimit -= branch->Elapsed;
				continuation.MaxActions -= branch->Actions.size();
				continuation.MaxEvents -= branch->Events;
				if(continuation.MaxActions > 0) {
					if(depth > 1) {
						SearchProbe probe(depth - 1, random, rollout, milestones, prestigePlans);
						auto tail = RunEventSimulation(context.EconomyData, branch->FinalState, continuation, probe, context.StopToken);
						if(!tail) return std::unexpected(tail.error());
						if(context.StopToken.stop_requested()) return SearchResult{};
						if(probe.Best) { branchScore = *probe.Best; branchScore->Elapsed += context.Elapsed + branch->Elapsed; }
						else branchScore = Score(*tail, options, context.Elapsed + branch->Elapsed);
					} else {
						std::optional<SearchScore> continuedScore;
						auto stopOptions = continuation;
						if(rollout) {
							auto continued = Profile(SolverStage::Rollout, [&] {
								return RunEventSimulation(context.EconomyData, branch->FinalState, continuation, StrategyKind::Opportunist, 0, 1, context.StopToken);
							});
							if(!continued) return std::unexpected(continued.error());
							if(context.StopToken.stop_requested()) return SearchResult{};
							auto score = Score(*continued, options, context.Elapsed + branch->Elapsed);
							if(!score) return std::unexpected(score.error());
							continuedScore = *score;
							if(score->Reached) stopOptions.TimeLimit = continued->Elapsed;
						}
						FixedChoice noMore(std::nullopt);
						auto tail = Profile(SolverStage::Wait, [&] {
							return RunEventSimulation(context.EconomyData, branch->FinalState, stopOptions, noMore, context.StopToken);
						});
						if(!tail) return std::unexpected(tail.error());
						if(context.StopToken.stop_requested()) return SearchResult{};
						branchScore = Score(*tail, options, context.Elapsed + branch->Elapsed);
						if(branchScore && continuedScore && Better(*continuedScore, *branchScore)) branchScore = *continuedScore;
					}
					if(!branchScore) return std::unexpected(branchScore.error());
				}
			}
			if(Better(*branchScore, best.Score)) { best.Score = *branchScore; choices.clear(); }
			if(!Better(*branchScore, best.Score) && !Better(best.Score, *branchScore)) choices.push_back(plan);
		}
		if(!choices.empty()) {
			best.Plan = choices[RandomIndex(random, choices.size())];
			best.Choice = best.Plan.front().first;
		}
		if(milestones && prestigePlans && context.EconomyData.Prestige) {
			auto requirement = PrestigeRequirement(*context.EconomyData.Prestige, context.State.PrestigeLevel);
			if(!requirement) return std::unexpected(requirement.error());
			auto target = options.Targets.empty() ? options.Target : options.Targets.begin()->second;
			PrestigeRoute route(context.State.PrestigeLevel, context.EconomyData.Prestige->Resource, *requirement, target);
			auto result = Profile(SolverStage::Cycle, [&] {
				return RunEventSimulation(context.EconomyData, context.State, options, route, context.StopToken);
			});
			if(!result) return std::unexpected(result.error());
			if(context.StopToken.stop_requested()) return SearchResult{};
			auto reset = std::ranges::find(result->Actions, context.State.Generators.size(), &SimulationAction::GeneratorIndex);
			auto routeScore = Score(*result, options, context.Elapsed);
			if(!routeScore) return std::unexpected(routeScore.error());
			if(reset != result->Actions.end() && Better(*routeScore, best.Score)) {
				best = SearchResult{*routeScore, result->Actions.front().GeneratorIndex};
				auto counts = context.State.Generators;
				auto clicks = context.State.ClickUpgrades;
				for(auto action = result->Actions.begin(); action != reset; ++action) {
					auto index = action->GeneratorIndex;
					// Click upgrades are indexed past the generators.
					best.Plan.emplace_back(index, index < counts.size() ? ++counts[index].Count : ++clicks);
				}
				best.Plan.emplace_back(context.State.Generators.size(), context.State.PrestigeLevel + 1);
			}
		}
		return best;
	}
	class LookaheadStrategy : public SimulationStrategy {
	public:
		LookaheadStrategy(size_t depth, std::uint64_t seed, bool rollout = false, bool milestones = false, bool prestigePlans = true)
			: m_Depth(depth), m_Random(seed), m_Rollout(rollout), m_Milestones(milestones), m_PrestigePlans(prestigePlans) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
			if(auto next = NextPurchase(m_Plan, context.State)) {
				if(std::ranges::any_of(candidates, [&](auto& candidate) { return candidate.GeneratorIndex == *next; })) return next;
				m_Plan.clear();
			}
			auto result = Search(context, candidates, m_Depth, m_Random, m_Rollout, m_Milestones, m_PrestigePlans);
			if(!result) return std::unexpected(result.error());
			if(m_Milestones) m_Plan = std::move(result->Plan);
			return result->Choice;
		}
	private:
		size_t m_Depth;
		std::mt19937_64 m_Random;
		bool m_Rollout;
		bool m_Milestones;
		bool m_PrestigePlans;
		PurchasePlan m_Plan;
	};
}

namespace GE {
	std::expected<double, std::string> PrestigeRequirement(const PrestigeRule& rule, size_t level) {
		try {
			// Simulations ask after every event, so the last parsed requirement is reused.
			thread_local std::pair<std::string, Curve> parsed;
			if(parsed.first != rule.Requirement) {
				parsed.second = Curve{rule.Requirement};
				parsed.first = rule.Requirement;
			}
			auto value = parsed.second.Evaluate({{"p", static_cast<double>(level)}});
			if(!std::isfinite(value) || value <= 0) return std::unexpected("Prestige requirement must be finite and positive.");
			return value;
		} catch(const std::logic_error& error) { return std::unexpected(std::string("Invalid prestige curve (use p for level): ") + error.what()); }
	}

	std::expected<void, std::string> ValidatePrestige(const Economy& economy) {
		if(!economy.Prestige) return {};
		if(economy.Prestige->Type != PrestigeType::Discrete) return std::unexpected("Unsupported prestige type.");
		if(!std::isfinite(economy.Prestige->BonusPerLevel) || economy.Prestige->BonusPerLevel <= 0)
			return std::unexpected("Prestige bonus per level must be finite and positive.");
		if(economy.Prestige->Resource.empty()) return std::unexpected("Select a prestige resource.");
		if(std::ranges::none_of(economy.Generators, [&](auto& generator) { return generator.OutputResource == economy.Prestige->Resource; }))
			return std::unexpected("Prestige resource must be produced by the economy.");
		auto first = PrestigeRequirement(*economy.Prestige, 0);
		auto second = PrestigeRequirement(*economy.Prestige, 1);
		if(!first) return std::unexpected(first.error());
		if(!second) return std::unexpected(second.error());
		if(*second <= *first) return std::unexpected("Prestige requirements must increase with level.");
		return {};
	}

	static std::expected<EventSimulationResult, std::string> Simulate(const Economy& economy, SimulationState state, const SimulationOptions& options, SimulationStrategy& strategy, std::stop_token stopToken, const Checkpoint* start = nullptr, std::vector<Checkpoint>* checkpoints = nullptr) {
		ClickScope clickScope(economy);
		if(stopToken.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
		if(economy.Click && options.Clicking == ClickMode::Unsupported)
			return std::unexpected("Click mechanics are not yet supported by event simulation.");
		if(options.Clicking != ClickMode::Unsupported && options.Clicking != ClickMode::Manual && options.Clicking != ClickMode::ThreePerSecond)
			return std::unexpected("Invalid clicking mode.");
		if(state.ClickPhase >= 1000 || (!economy.Click && (state.ClickPhase || state.ClickUpgrades)))
			return std::unexpected("Invalid click state.");
		if(economy.Generators.empty() || state.Generators.size() != economy.Generators.size()) return std::unexpected("Provide state for every generator in a nonempty economy.");
		if(options.TimeLimit <= ZeroTime || options.MaxActions == 0 || options.MaxEvents == 0) return std::unexpected("Time, action, and event limits must be positive.");
		if(auto valid = ValidatePrestige(economy); !valid) return std::unexpected(valid.error());
		if(economy.Prestige) {
			if(options.PrestigeResetCounts.size() != economy.Generators.size()) return std::unexpected("Prestige needs reset counts for every generator.");
			for(auto& [resource, balance] : options.PrestigeResetBalances)
				if(resource.empty() || !std::isfinite(balance) || balance < 0) return std::unexpected("Invalid prestige reset balance.");
		}
		if(state.PrestigeLevel && !economy.Prestige) return std::unexpected("Prestige level requires prestige rules.");
		auto targets = options.Targets;
		if(options.Goal != SimulationGoal::TimeLimit && targets.empty()) targets.emplace(options.Resource, options.Target);
		for(const auto& [resource, target] : targets)
			if(resource.empty() || !std::isfinite(target) || target < 0) return std::unexpected("A resource goal requires a resource and a nonnegative finite target.");
		auto tracked = targets;
		if(economy.Click) {
			tracked.try_emplace(economy.Click->OutputResource, 0);
			tracked.try_emplace(economy.Click->CostResource, 0);
			if(auto click = SimulationClick(economy, state.ClickUpgrades, state.PrestigeLevel); !click) return std::unexpected(click.error());
		}
		if(!options.Resource.empty()) tracked.try_emplace(options.Resource, 0);
		for(const auto& [name, balance] : state.Resources) if(!std::isfinite(balance) || balance < 0) return std::unexpected("Starting balances must be finite and nonnegative.");
		std::set<std::string> names;
		for(size_t i = 0; i < economy.Generators.size(); ++i) {
			auto& gen = economy.Generators[i];
			auto& current = state.Generators[i];
			auto produces = !gen.Produces.empty();
			if(produces && (!gen.OutputResource.empty() || !economy.ProducedIndex(i)))
				return std::unexpected("A generator that produces another must name an earlier generator and no output resource.");
			if(gen.Name.empty() || !names.insert(gen.Name).second || (!produces && gen.OutputResource.empty()) || gen.TimePerIncome <= ZeroTime) return std::unexpected("Generators require unique names, output resources, and positive intervals.");
			if(!std::isfinite(current.Produced) || current.Produced < 0) return std::unexpected("Invalid produced generator amount.");
			if(current.PayoutElapsed < ZeroTime || (!economy.IncomeTick && !current.Owned() && current.PayoutElapsed != ZeroTime)
				|| (economy.IncomeTick && current.PayoutElapsed != state.Generators.front().PayoutElapsed)) return std::unexpected("Invalid starting payout progress.");
			for(const auto& threshold : gen.Thresholds)
				if(threshold.Index < 0 || !std::isfinite(threshold.IncomeMultiplier) || threshold.IncomeMultiplier <= 0 || !std::isfinite(threshold.SpeedMultiplier) || threshold.SpeedMultiplier <= 0) return std::unexpected("Invalid threshold.");
		}
		EventSimulationResult result;
		result.FinalState = std::move(state);
		auto& current = result.FinalState;
		auto elapsed = start ? start->Elapsed : ZeroTime;
		size_t events = start ? start->Events : 0;
		size_t previousActions = start ? start->Actions : 0;
		std::optional<size_t> pending;
		bool needChoice = true;
		Math::VarMap vars;
		std::vector<Production> production(economy.Generators.size());
		std::vector<std::vector<std::pair<std::string, f64>>> costs(economy.Generators.size() + (economy.Click ? 2 : economy.Prestige ? 1 : 0));
		double clickIncome = 0;
		bool productionDirty = true, costsDirty = true;
		// A shared tick keeps running for unowned generators so that all timers stay together.
		auto runs = [&](size_t index) { return economy.IncomeTick || current.Generators[index].Owned() > 0; };
		std::vector<std::optional<size_t>> produced(economy.Generators.size());
		for(size_t i = 0; i < produced.size(); ++i) produced[i] = economy.ProducedIndex(i);
		auto pay = [&](size_t index) -> std::expected<void, std::string> {
			auto payout = production[index].Payout;
			if(auto target = produced[index]) {
				auto& amount = current.Generators[*target].Produced;
				if(!std::isfinite(amount + payout)) return std::unexpected("Produced generators became non-finite.");
				amount += payout;
				if(payout > 0) productionDirty = true;
				return {};
			}
			auto& resource = economy.Generators[index].OutputResource;
			if(!std::isfinite(current.Resources.GetBalance(resource) + payout)) return std::unexpected("Resource balance became non-finite.");
			current.Resources.AddBalance(resource, payout);
			return {};
		};
		try {
			while(true) {
				if(stopToken.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
				// Curve variables are purchased counts; only generator production changes owned amounts.
				if(productionDirty) {
					if(!pending) needChoice |= economy.ProducesGenerators();
					if(economy.Click) {
						auto click = SimulationClick(economy, current.ClickUpgrades, current.PrestigeLevel);
						if(!click) return std::unexpected(click.error());
						clickIncome = click->Income;
					}
					for(size_t i = 0; i < economy.Generators.size(); ++i) vars[economy.Generators[i].Name + "_Count"] = static_cast<f64>(current.Generators[i].Count);
					for(size_t i = 0; i < economy.Generators.size(); ++i) {
						auto& gen = economy.Generators[i];
						auto& item = current.Generators[i];
						SetCount(vars, gen, item.Count);
						auto interval = economy.TimePerPayout(gen, vars);
						if(interval <= ZeroTime) return std::unexpected("Effective payout interval must be positive.");
						// Prestige multiplies resources only, so it does not compound through production chains.
						auto multiplier = produced[i] ? 1.0 : economy.PrestigeMultiplier(current.PrestigeLevel);
						auto payout = item.Owned() > 0 ? gen.GetIncomePerPayout(vars, item.Owned()) * multiplier : 0.0;
						if(!std::isfinite(payout) || payout < 0) return std::unexpected("Payout must be finite and nonnegative.");
						if(item.PayoutElapsed > interval) return std::unexpected("Payout progress cannot exceed the effective interval.");
						production[i] = {interval, payout};
					}
					productionDirty = false;
				}
				EventSimulationSample sample{.Elapsed = elapsed};
				for(const auto& [resource, target] : tracked) sample.Resources[resource] = {current.Resources.GetBalance(resource), 0};
				for(size_t i = 0; i < production.size(); ++i) {
					if(auto resource = sample.Resources.find(economy.Generators[i].OutputResource); resource != sample.Resources.end())
						resource->second.Income += production[i].Payout * static_cast<f64>(OneSecond.count()) / production[i].Interval.count();
				}
				if(economy.Click && options.Clicking == ClickMode::ThreePerSecond)
					sample.Resources.at(economy.Click->OutputResource).Income += 3 * clickIncome;
				for(const auto& [resource, values] : sample.Resources) if(!std::isfinite(values.Income)) return std::unexpected("Income rate must be finite.");
				if(auto resource = sample.Resources.find(options.Resource); resource != sample.Resources.end()) {
					sample.ResourceBalance = resource->second.Balance;
					sample.ResourceIncome = resource->second.Income;
				}
				bool reached = options.Goal != SimulationGoal::TimeLimit;
				for(const auto& [resource, target] : targets) {
					auto& values = sample.Resources.at(resource);
					if((options.Goal == SimulationGoal::ResourceBalance ? values.Balance : values.Income) < target) reached = false;
				}
				result.Samples.push_back(std::move(sample));
				if(reached) { result.Stop = SimulationStop::ObjectiveReached; break; }
				if(elapsed >= options.TimeLimit) { result.Stop = options.Goal == SimulationGoal::TimeLimit ? SimulationStop::ObjectiveReached : SimulationStop::TimeLimit; break; }
				if(previousActions + result.Actions.size() >= options.MaxActions) { result.Stop = SimulationStop::ActionLimit; break; }
				if(events >= options.MaxEvents) { result.Stop = SimulationStop::EventLimit; break; }

				bool due = false;
				for(size_t i = 0; i < production.size(); ++i) {
					if(!runs(i) || current.Generators[i].PayoutElapsed != production[i].Interval) continue;
					current.Generators[i].PayoutElapsed = ZeroTime;
					if(auto paid = pay(i); !paid) return std::unexpected(paid.error());
					if(current.Generators[i].Owned() > 0) due = true;
				}
				if(due) { ++events; continue; }

				if(costsDirty) {
					for(size_t i = 0; i < economy.Generators.size(); ++i) {
						auto& gen = economy.Generators[i];
						SetCount(vars, gen, current.Generators[i].Count);
						costs[i].clear();
						for(const auto& [resource, curve] : gen.Costs) {
							auto value = curve.Evaluate(vars);
							if(!std::isfinite(value) || value < 0) return std::unexpected("Purchase costs must be finite and nonnegative.");
							costs[i].emplace_back(resource, value);
						}
					}
					if(economy.Prestige) {
						auto required = PrestigeRequirement(*economy.Prestige, current.PrestigeLevel);
						if(!required) return std::unexpected(required.error());
						if(current.PrestigeLevel) {
							auto previous = PrestigeRequirement(*economy.Prestige, current.PrestigeLevel - 1);
							if(!previous || *required <= *previous) return std::unexpected("Prestige requirements must increase with level.");
						}
						costs[economy.Generators.size()] = {{economy.Prestige->Resource, *required}};
					}
					if(economy.Click) {
						auto click = SimulationClick(economy, current.ClickUpgrades, current.PrestigeLevel);
						if(!click) return std::unexpected(click.error());
						costs[economy.Generators.size() + 1] = {{economy.Click->CostResource, click->UpgradeCost}};
					}
					costsDirty = false;
				}
				// What can be afforded after a wait is shared by every candidate costing the same resource.
				struct Producer { BaseTime::rep Interval, UntilPayout; f64 Payout; };
				struct Supply {
					std::string_view Resource;
					f64 Balance{};
					bool Clicks{};
					std::vector<Producer> Producers;
					std::unordered_map<BaseTime::rep, long double> Available;
				};
				std::vector<Supply> supplies;
				auto supplyOf = [&](const std::string& resource) -> Supply& {
					for(auto& supply : supplies) if(supply.Resource == resource) return supply;
					auto& supply = supplies.emplace_back();
					supply.Resource = resource;
					supply.Balance = current.Resources.GetBalance(resource);
					supply.Clicks = economy.Click && options.Clicking == ClickMode::ThreePerSecond && economy.Click->OutputResource == resource;
					for(size_t i = 0; i < production.size(); ++i) {
						if(current.Generators[i].Owned() <= 0 || economy.Generators[i].OutputResource != resource) continue;
						auto interval = production[i].Interval.count();
						supply.Producers.push_back({interval, interval - current.Generators[i].PayoutElapsed.count(), production[i].Payout});
					}
					return supply;
				};
				auto affordable = [&](size_t index, BaseTime wait) {
					for(const auto& [resource, cost] : costs[index]) {
						auto& supply = supplyOf(resource);
						auto [found, added] = supply.Available.try_emplace(wait.count());
						if(added) {
							long double available = supply.Balance;
							if(supply.Clicks)
								available += std::floor((static_cast<long double>(current.ClickPhase) + 3 * static_cast<long double>(wait.count())) / 1000) * clickIncome;
							for(auto& producer : supply.Producers) {
								auto ticks = wait.count() / producer.Interval;
								if(wait.count() % producer.Interval >= producer.UntilPayout) ++ticks;
								available += static_cast<long double>(ticks) * producer.Payout;
							}
							found->second = available;
						}
						if(found->second < cost) return false;
					}
					return true;
				};
				if(needChoice) {
					std::vector<PurchaseCandidate> candidates;
					std::vector<std::string_view> supplied;
					for(size_t j = 0; j < production.size(); ++j) {
						if(production[j].Payout <= 0) continue;
						auto source = j;
						while(auto target = produced[source]) source = *target;
						std::string_view name = economy.Generators[source].OutputResource;
						if(std::ranges::find(supplied, name) == supplied.end()) supplied.push_back(name);
					}
					auto remaining = options.TimeLimit - elapsed;
					for(size_t i = 0; i < costs.size(); ++i) {
						if(i == economy.Generators.size() && !economy.Prestige) continue;
						if(stopToken.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
						bool reachable = true;
						for(const auto& [resource, cost] : costs[i]) {
							if(current.Resources.GetBalance(resource) >= cost) continue;
							bool available = economy.Click && options.Clicking == ClickMode::ThreePerSecond && economy.Click->OutputResource == resource && clickIncome > 0;
							if(std::ranges::find(supplied, std::string_view{resource}) != supplied.end()) available = true;
							if(!available) { reachable = false; break; }
						}
						if(!reachable) continue;
						std::optional<BaseTime> wait;
						if(affordable(i, remaining)) {
							auto low = BaseTime::rep{0}, high = remaining.count();
							while(low < high) { auto mid = low + (high - low) / 2; if(affordable(i, BaseTime{mid})) high = mid; else low = mid + 1; }
							wait = BaseTime{low};
						}
						candidates.push_back({i, wait});
					}
					// One checkpoint per purchase position, even when production makes the strategy choose again.
					if(checkpoints && checkpoints->size() <= result.Actions.size()) checkpoints->push_back({current, elapsed, previousActions + result.Actions.size(), events, result.Samples.size() - 1});
					auto choice = strategy.Choose({economy, current, options, elapsed, previousActions + result.Actions.size(), events, stopToken}, candidates);
					if(stopToken.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
					if(!choice) return std::unexpected("Strategy failed: " + choice.error());
					pending = *choice;
					if(pending && std::none_of(candidates.begin(), candidates.end(), [&](const auto& candidate) { return candidate.GeneratorIndex == *pending; })) return std::unexpected("Strategy chose an unavailable generator.");
					needChoice = false;
				}
				if(pending && affordable(*pending, ZeroTime)) {
					auto index = *pending;
					if(index == economy.Generators.size() && economy.Prestige) {
						if(current.PrestigeLevel == std::numeric_limits<size_t>::max()) return std::unexpected("Prestige level is too large.");
						++current.PrestigeLevel;
						current.Resources = {};
						for(auto& [resource, balance] : options.PrestigeResetBalances) current.Resources.AddBalance(resource, balance);
						for(size_t i = 0; i < current.Generators.size(); ++i) current.Generators[i] = {options.PrestigeResetCounts[i], ZeroTime};
						current.ClickUpgrades = 0;
						current.ClickPhase = 0;
						productionDirty = costsDirty = true;
						result.Actions.push_back({index, elapsed});
						++events;
						pending.reset(); needChoice = true;
						continue;
					}
					if(economy.Click && index == economy.Generators.size() + 1) {
						if(current.ClickUpgrades == std::numeric_limits<size_t>::max()) return std::unexpected("Click upgrade count is too large.");
						for(const auto& [resource, cost] : costs[index]) current.Resources.AddBalance(resource, -cost);
						++current.ClickUpgrades;
						productionDirty = costsDirty = true;
						result.Actions.push_back({index, elapsed});
						++events;
						pending.reset(); needChoice = true;
						continue;
					}
					if(current.Generators[index].Count == std::numeric_limits<size_t>::max()) return std::unexpected("Generator count is too large.");
					for(const auto& [resource, cost] : costs[index]) current.Resources.AddBalance(resource, -cost);
					++current.Generators[index].Count;
					productionDirty = costsDirty = true;
					// A global milestone can shorten every timer, not only the purchased one.
					for(size_t i = 0; i < economy.Generators.size(); ++i) vars[economy.Generators[i].Name + "_Count"] = static_cast<f64>(current.Generators[i].Count);
					for(size_t i = 0; i < economy.Generators.size(); ++i) {
						if(!runs(i)) continue;
						SetCount(vars, economy.Generators[i], current.Generators[i].Count);
						auto interval = economy.TimePerPayout(economy.Generators[i], vars);
						if(interval <= ZeroTime) return std::unexpected("Effective payout interval must be positive.");
						current.Generators[i].PayoutElapsed = std::min(current.Generators[i].PayoutElapsed, interval);
					}
					result.Actions.push_back({index, elapsed});
					++events;
					pending.reset(); needChoice = true;
					continue;
				}
				auto advance = options.TimeLimit - elapsed;
				for(size_t i = 0; i < production.size(); ++i) if(runs(i)) advance = std::min(advance, production[i].Interval - current.Generators[i].PayoutElapsed);
				bool paid = false;
				if(economy.Click && options.Clicking == ClickMode::ThreePerSecond) {
					// Clicks change only a balance, so pay them together until one can trigger a purchase or reach the goal.
					auto& resource = economy.Click->OutputResource;
					auto balance = current.Resources.GetBalance(resource);
					auto stopAt = std::numeric_limits<double>::infinity();
					if(pending)
						for(const auto& [name, cost] : costs[*pending]) if(name == resource && balance < cost) stopAt = std::min(stopAt, static_cast<double>(cost));
					if(options.Goal == SimulationGoal::ResourceBalance)
						if(auto target = targets.find(resource); target != targets.end() && balance < target->second) stopAt = std::min(stopAt, static_cast<double>(target->second));
					auto remaining = advance;
					bool clicked = false;
					while(remaining > ZeroTime) {
						if(stopToken.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
						auto step = std::min(remaining, BaseTime{(1000 - current.ClickPhase + 2) / 3});
						remaining -= step;
						auto phase = current.ClickPhase + 3 * static_cast<unsigned>(step.count());
						current.ClickPhase = phase % 1000;
						if(phase < 1000) continue;
						clicked = true;
						balance += clickIncome;
						if(!std::isfinite(balance)) return std::unexpected("Click balance became non-finite.");
						if(balance >= stopAt) break;
					}
					advance -= remaining;
					if(clicked) current.Resources.SetBalance(resource, balance);
				}
				elapsed += advance;
				for(size_t i = 0; i < production.size(); ++i) {
					if(!runs(i)) continue;
					auto& progress = current.Generators[i].PayoutElapsed;
					progress += advance;
					if(progress == production[i].Interval) {
						progress = ZeroTime;
						if(auto result = pay(i); !result) return std::unexpected(result.error());
						if(current.Generators[i].Owned() > 0) paid = true;
					}
				}
				if(paid) ++events;
			}
		} catch(const std::logic_error& error) { return std::unexpected(std::string("Cannot evaluate economy: ") + error.what()); }
		result.Elapsed = elapsed;
		result.Events = events;
		return result;
	}

	std::expected<std::optional<HillClimbResult>, std::string> RunHillClimbPass(const Economy& economy, SimulationState start, const SimulationOptions& options, std::span<const size_t> sequence, std::stop_token stopToken, const HillClimbProgressCallback& progress, HillClimbExecution execution) {
		if(!execution.Workers || !execution.BatchSize) return std::unexpected("Hill climb worker count and batch size must be positive.");
		if(execution.Mode != HillClimbMode::BestNeighbor && execution.Mode != HillClimbMode::ForwardPass)
			return std::unexpected("Unknown purchase optimizer mode.");
		auto actions = ActionKinds(economy);
		auto actionKinds = actions.size();
		for(auto index : sequence) if(!economy.ValidAction(index)) return std::unexpected("Sequence contains an invalid action index.");
		HillClimbProgress current;
		if(progress) progress(current);
		std::vector<Checkpoint> checkpoints;
		SequenceStrategy replay(sequence);
		auto baseline = Simulate(economy, std::move(start), options, replay, stopToken, nullptr, &checkpoints);
		if(!baseline) return std::unexpected(baseline.error());
		if(baseline->Stop == SimulationStop::Cancelled) return std::optional<HillClimbResult>{};
		auto bestScore = Score(*baseline, options, ZeroTime);
		if(!bestScore) return std::unexpected(bestScore.error());
		auto baselineScore = *bestScore;
		HillClimbResult best{.Best = *baseline};
		std::vector<size_t> purchases;
		for(const auto& action : baseline->Actions) purchases.push_back(action.GeneratorIndex);
		current.BaselineReady = true;
		current.Total = purchases.size() * actionKinds * 2 + actionKinds;
		if(progress) progress(current);

		if(execution.Mode == HillClimbMode::ForwardPass) {
			struct Evaluation {
				std::optional<std::expected<EventSimulationResult, std::string>> Result;
				std::exception_ptr Exception;
			};
			size_t position = 0;
			for(size_t remaining = purchases.size() + 1; remaining && position <= purchases.size(); --remaining) {
				if(stopToken.stop_requested()) return std::optional<HillClimbResult>{std::move(best)};
				if(position >= checkpoints.size()) break;
				auto generators = actionKinds;
				auto tail = position == purchases.size();
				auto count = tail ? generators : 2 * generators;
				std::vector<Evaluation> evaluations(count);
				std::atomic<size_t> next{0};
				auto& prefix = checkpoints[position];
				auto worker = [&] {
					for(auto operation = next.fetch_add(1); operation < count && !stopToken.stop_requested(); operation = next.fetch_add(1)) {
						auto& evaluated = evaluations[operation];
						try {
							auto candidate = Neighbor(purchases, position, operation, actions);
							SequenceStrategy suffix(std::span<const size_t>{candidate}.subspan(position));
							evaluated.Result = Simulate(economy, prefix.State, options, suffix, stopToken, &prefix);
						} catch(...) { evaluated.Exception = std::current_exception(); }
					}
				};
				{
					std::vector<std::jthread> workers;
					for(size_t i = 1; i < std::min(execution.Workers, count); ++i) workers.emplace_back(worker);
					worker();
				}
				auto positionScore = *bestScore;
				std::optional<size_t> selected;
				for(size_t operation = 0; operation < count; ++operation) {
					auto& evaluated = evaluations[operation];
					if(evaluated.Exception) std::rethrow_exception(evaluated.Exception);
					if(!evaluated.Result) continue;
					auto& result = *evaluated.Result;
					if(!result) return std::unexpected(result.error());
					if(result->Stop == SimulationStop::Cancelled) continue;
					++best.Evaluations;
					auto score = Score(*result, options, ZeroTime);
					if(!score) return std::unexpected(score.error());
					if(Better(*score, positionScore)) ++current.Improvements;
					if(Better(*score, *bestScore)) {
						bestScore = *score;
						result->Actions.insert(result->Actions.begin(), baseline->Actions.begin(), baseline->Actions.begin() + position);
						result->Samples.insert(result->Samples.begin(), baseline->Samples.begin(), baseline->Samples.begin() + prefix.Samples);
						best.Best = std::move(*result);
						best.Improved = true;
						selected = operation;
						current.BestChangePosition = position;
					}
					current.Evaluated = best.Evaluations;
					if(progress) progress(current);
				}
				if(selected) {
					purchases.clear();
					for(auto& action : best.Best.Actions) purchases.push_back(action.GeneratorIndex);
					std::vector<Checkpoint> suffix;
					SequenceStrategy replaySuffix(std::span<const size_t>{purchases}.subspan(position));
					auto refreshed = Simulate(economy, prefix.State, options, replaySuffix, stopToken, &prefix, &suffix);
					if(!refreshed) return std::unexpected(refreshed.error());
					if(refreshed->Stop == SimulationStop::Cancelled) return std::optional<HillClimbResult>{std::move(best)};
					for(auto& checkpoint : suffix) checkpoint.Samples += prefix.Samples;
					checkpoints.resize(position);
					checkpoints.insert(checkpoints.end(), std::make_move_iterator(suffix.begin()), std::make_move_iterator(suffix.end()));
					// Consume one original purchase, not the newly inserted purchase.
					if(count == generators) ++position;
					else if(*selected >= generators) position += 2;
					else if(*selected != 0) ++position;
					baseline = best.Best;
				} else ++position;
				if(tail) break;
			}
			if(stopToken.stop_requested()) return std::optional<HillClimbResult>{std::move(best)};
			current.Total = current.Evaluated;
			best.Complete = true;
			if(progress) progress(current);
			return std::optional<HillClimbResult>{std::move(best)};
		}

		if(execution.Workers > 1 && current.Total > 1) {
			std::atomic<size_t> next{0};
			std::mutex mutex;
			std::condition_variable changed;
			std::stop_source stop;
			std::stop_callback forwardStop(stopToken, [&] { stop.request_stop(); });
			std::optional<std::string> error;
			std::exception_ptr exception;
			size_t active = std::min(execution.Workers, current.Total);
			size_t revision = 0;
			size_t bestIndex = current.Total;
			auto worker = [&] {
			try {
				while(!stop.stop_requested()) {
					auto first = next.load();
					size_t end;
					do {
						if(first >= current.Total) break;
						end = first + std::min(execution.BatchSize, current.Total - first);
					} while(!next.compare_exchange_weak(first, end));
					if(first >= current.Total) break;
					for(auto index = first; index < end && !stop.stop_requested(); ++index) {
							auto generatorCount = actionKinds;
							auto position = std::min(index / (2 * generatorCount), purchases.size());
							auto operation = index - position * 2 * generatorCount;
							auto candidate = Neighbor(purchases, position, operation, actions);
							std::optional<EventSimulationResult> evaluated;
							std::optional<SearchScore> score;
							if(position < checkpoints.size()) {
								auto& prefix = checkpoints[position];
								SequenceStrategy suffix(std::span<const size_t>{candidate}.subspan(position));
								auto result = Simulate(economy, prefix.State, options, suffix, stop.get_token(), &prefix);
								if(!result) {
									std::lock_guard lock(mutex);
									if(!error) error = result.error();
									stop.request_stop();
									break;
								}
								if(result->Stop == SimulationStop::Cancelled) break;
								auto value = Score(*result, options, ZeroTime);
								if(!value) {
									std::lock_guard lock(mutex);
									if(!error) error = value.error();
									stop.request_stop();
									break;
								}
								score = *value;
								evaluated = std::move(*result);
							}
							{
								std::lock_guard lock(mutex);
								++best.Evaluations;
								if(score && Better(*score, baselineScore)) {
									++current.Improvements;
									if(Better(*score, *bestScore) || (!Better(*bestScore, *score) && index < bestIndex)) {
										bestScore = *score;
										bestIndex = index;
										auto& prefix = checkpoints[position];
										evaluated->Actions.insert(evaluated->Actions.begin(), baseline->Actions.begin(), baseline->Actions.begin() + position);
										evaluated->Samples.insert(evaluated->Samples.begin(), baseline->Samples.begin(), baseline->Samples.begin() + prefix.Samples);
										best.Best = std::move(*evaluated);
										best.Improved = true;
										current.BestChangePosition = position;
									}
								}
								current.Evaluated = best.Evaluations;
								++revision;
							}
							changed.notify_one();
						}
					}
				} catch(...) {
					std::lock_guard lock(mutex);
					if(!exception) exception = std::current_exception();
					stop.request_stop();
				}
				{
					std::lock_guard lock(mutex);
					--active;
				}
				changed.notify_one();
			};
			std::vector<std::jthread> workers;
			workers.reserve(active);
			for(size_t i = 0; i < std::min(execution.Workers, current.Total); ++i) workers.emplace_back(worker);
			size_t reported = 0;
			std::unique_lock lock(mutex);
			while(active || revision != reported) {
				changed.wait(lock, [&] { return revision != reported || active == 0; });
				if(revision != reported) {
					auto snapshot = current;
					reported = revision;
					lock.unlock();
					if(progress) progress(snapshot);
					lock.lock();
				}
			}
			lock.unlock();
			for(auto& thread : workers) thread.join();
			if(exception) std::rethrow_exception(exception);
			if(error) return std::unexpected(*error);
			best.Complete = best.Evaluations == current.Total;
			return std::optional<HillClimbResult>{std::move(best)};
		}

		auto evaluate = [&](size_t position, const std::vector<size_t>& candidate) -> std::expected<bool, std::string> {
			if(stopToken.stop_requested()) return false;
			if(position >= checkpoints.size()) {
				++best.Evaluations;
				current.Evaluated = best.Evaluations;
				if(progress) progress(current);
				return true;
			}
			auto& prefix = checkpoints[position];
			SequenceStrategy suffix(std::span<const size_t>{candidate}.subspan(position));
			auto result = Simulate(economy, prefix.State, options, suffix, stopToken, &prefix);
			if(!result) return std::unexpected(result.error());
			if(result->Stop == SimulationStop::Cancelled) return false;
			++best.Evaluations;
			auto score = Score(*result, options, ZeroTime);
			if(!score) return std::unexpected(score.error());
			if(progress && Better(*score, baselineScore)) ++current.Improvements;
			if(Better(*score, *bestScore)) {
				bestScore = score;
				result->Actions.insert(result->Actions.begin(), baseline->Actions.begin(), baseline->Actions.begin() + position);
				result->Samples.insert(result->Samples.begin(), baseline->Samples.begin(), baseline->Samples.begin() + prefix.Samples);
				best.Best = std::move(*result);
				best.Improved = true;
				current.BestChangePosition = position;
			}
			current.Evaluated = best.Evaluations;
			if(progress) progress(current);
			return true;
		};
		for(size_t position = 0; position <= purchases.size(); ++position) {
			auto generators = actionKinds;
			auto count = position < purchases.size() ? 2 * generators : generators;
			for(size_t operation = 0; operation < count; ++operation) {
				auto done = evaluate(position, Neighbor(purchases, position, operation, actions));
				if(!done) return std::unexpected(done.error());
				if(!*done) return std::optional<HillClimbResult>{std::move(best)};
			}
		}
		best.Complete = true;
		return std::optional<HillClimbResult>{std::move(best)};
	}

	std::expected<std::optional<HillClimbSearchResult>, std::string> RunHillClimb(const Economy& economy, SimulationState start, const SimulationOptions& options, std::span<const size_t> sequence, std::stop_token stopToken, const HillClimbProgressCallback& progress, HillClimbExecution execution) {
		std::vector<size_t> purchases(sequence.begin(), sequence.end());
		std::optional<HillClimbSearchResult> search;
		std::optional<SearchScore> bestScore;
		std::mt19937_64 random(execution.Seed);
		auto actions = ActionKinds(economy);
		HillClimbProgressCallback report;
		if(progress) report = [&](const HillClimbProgress& passProgress) {
			auto current = passProgress;
			current.CompletedPasses = search ? search->CompletedPasses : 0;
			current.Restarts = search ? search->Restarts : 0;
			progress(current);
		};
		while(true) {
			auto pass = RunHillClimbPass(economy, start, options, purchases, stopToken, report, execution);
			if(!pass) return std::unexpected(pass.error());
			if(!*pass) return search;
			auto& completed = **pass;
			auto score = Score(completed.Best, options, ZeroTime);
			if(!score) return std::unexpected(score.error());
			purchases.clear();
			for(const auto& action : completed.Best.Actions) purchases.push_back(action.GeneratorIndex);
			if(!search) search.emplace();
			search->Evaluations += completed.Evaluations;
			if(!bestScore || Better(*score, *bestScore)) {
				bestScore = *score;
				search->Best = std::move(completed.Best);
			}
			if(!completed.Complete) return search;
			++search->CompletedPasses;
			if(!completed.Improved) {
				if(search->Restarts >= execution.MaxRestarts || economy.Generators.empty() || options.MaxActions == 0) {
					search->Converged = true;
					return search;
				}
				if(stopToken.stop_requested() || (execution.MaxPasses && search->CompletedPasses >= execution.MaxPasses)) return search;
				purchases.clear();
				for(const auto& action : search->Best.Actions) purchases.push_back(action.GeneratorIndex);
				auto original = purchases;
				auto edits = 2 + RandomIndex(random, 3);
				for(size_t edit = 0; edit < edits; ++edit) {
					auto position = RandomIndex(random, purchases.size() + (purchases.size() < options.MaxActions ? 1 : 0));
					auto generators = actions.size();
					auto operations = position == purchases.size() || purchases.size() >= options.MaxActions ? generators : 2 * generators;
					purchases = Neighbor(purchases, position, RandomIndex(random, operations), actions);
				}
				if(purchases == original) {
					if(purchases.size() < options.MaxActions) purchases.push_back(actions[RandomIndex(random, actions.size())]);
					else purchases.pop_back();
				}
				++search->Restarts;
			}
			if(execution.MaxPasses && search->CompletedPasses >= execution.MaxPasses) return search;
		}
	}

	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState state, const SimulationOptions& options, SimulationStrategy& strategy, std::stop_token stopToken) {
		return Simulate(economy, std::move(state), options, strategy, stopToken);
	}

	static std::expected<EventSimulationResult, std::string> RunPrestigeCycles(const Economy& economy, SimulationState start,
		const SimulationOptions& options, std::uint64_t seed, size_t depth, std::stop_token token) {
		if(!economy.Prestige) return std::unexpected("Prestige Cycles requires enabled prestige rules.");
		if(auto valid = ValidateOpportunist(economy, options); !valid) return std::unexpected(valid.error());
		auto resource = options.Targets.empty() ? options.Resource : options.Targets.begin()->first;
		auto goal = options.Targets.empty() ? options.Target : options.Targets.begin()->second;
		if(economy.Prestige->Resource != resource) return std::unexpected("Prestige Cycles requires prestige and the goal to use the same resource.");
		if(depth == 0 || depth > MaxLookaheadDepth) return std::unexpected("Lookahead depth must be between 1 and 3.");
		std::optional<EventSimulationResult> best;
		std::optional<SearchScore> bestScore;
		auto state = start;
		auto remaining = options;
		auto elapsed = ZeroTime;
		std::vector<size_t> prefix;
		while(true) {
			if(token.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
			LookaheadStrategy finish(depth, seed, true, true, false);
			auto tail = Profile(SolverStage::Finish, [&] { return Simulate(economy, state, remaining, finish, token); });
			if(!tail) return std::unexpected(tail.error());
			if(token.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
			auto sequence = prefix;
			for(auto& action : tail->Actions) sequence.push_back(action.GeneratorIndex);
			SequenceStrategy replay(sequence);
			auto candidate = Profile(SolverStage::Replay, [&] { return Simulate(economy, start, options, replay, token); });
			if(!candidate) return std::unexpected(candidate.error());
			if(token.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
			auto score = Score(*candidate, options, ZeroTime);
			if(!score) return std::unexpected(score.error());
			if(!bestScore || Better(*score, *bestScore)) {
				bestScore = *score;
				best = std::move(*candidate);
			}
			auto required = PrestigeRequirement(*economy.Prestige, state.PrestigeLevel);
			if(!required) return std::unexpected(required.error());
			// Reaching the final balance ends the run before a reset can occur.
			if(*required >= goal || (bestScore->Reached && elapsed >= best->Elapsed)) break;
			auto cycleOptions = remaining;
			cycleOptions.Targets = {{resource, *required}};
			cycleOptions.Resource.clear();
			cycleOptions.Target = 0;
			LookaheadStrategy build(depth, seed, true, true, false);
			auto cycle = Profile(SolverStage::Cycle, [&] { return Simulate(economy, state, cycleOptions, build, token); });
			if(!cycle) return std::unexpected(cycle.error());
			if(token.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
			if(cycle->Stop != SimulationStop::ObjectiveReached || cycle->Elapsed >= remaining.TimeLimit
				|| cycle->Actions.size() >= remaining.MaxActions || cycle->Events >= remaining.MaxEvents) break;
			elapsed += cycle->Elapsed;
			if(bestScore->Reached && elapsed >= best->Elapsed) break;
			remaining.TimeLimit -= cycle->Elapsed;
			remaining.MaxActions -= cycle->Actions.size();
			remaining.MaxEvents -= cycle->Events;
			for(auto& action : cycle->Actions) prefix.push_back(action.GeneratorIndex);
			auto resetOptions = remaining;
			resetOptions.MaxActions = 1;
			FixedChoice reset(economy.Generators.size());
			auto resetResult = Profile(SolverStage::Reset, [&] {
				return Simulate(economy, std::move(cycle->FinalState), resetOptions, reset, token);
			});
			if(!resetResult) return std::unexpected(resetResult.error());
			if(token.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
			if(resetResult->Actions.empty()) break;
			prefix.push_back(economy.Generators.size());
			state = std::move(resetResult->FinalState);
			remaining.MaxActions -= resetResult->Actions.size();
			remaining.MaxEvents -= resetResult->Events;
			if(!remaining.MaxActions || !remaining.MaxEvents) {
				SequenceStrategy limited(prefix);
				auto candidate = Profile(SolverStage::Replay, [&] { return Simulate(economy, start, options, limited, token); });
				if(!candidate) return std::unexpected(candidate.error());
				if(token.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
				auto score = Score(*candidate, options, ZeroTime);
				if(!score) return std::unexpected(score.error());
				if(Better(*score, *bestScore)) best = std::move(*candidate);
				break;
			}
		}
		return std::move(*best);
	}

	std::expected<void, std::string> ValidateOpportunist(const Economy& economy, const SimulationOptions& options, bool anyGoal) {
		auto required = anyGoal ? "Opportunist requires a single resource objective." : "Opportunist requires a single resource-balance objective.";
		if((!anyGoal && options.Goal != SimulationGoal::ResourceBalance) || options.Targets.size() > 1)
			return std::unexpected(required);
		auto resource = options.Targets.empty() ? options.Resource : options.Targets.begin()->first;
		if(resource.empty()) return std::unexpected(required);
		if(economy.Click && (economy.Click->OutputResource != resource || economy.Click->CostResource != resource))
			return std::unexpected("Opportunist requires click income and costs to use the objective resource.");
		for(auto& generator : economy.Generators) {
			if((generator.Produces.empty() && generator.OutputResource != resource) || (!generator.Costs.empty() && (generator.Costs.size() != 1 || !generator.Costs.contains(resource))))
				return std::unexpected("Opportunist requires all generators and costs to use the objective resource.");
		}
		return {};
	}

	static std::expected<EventSimulationResult, std::string> RunExperimentalOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, bool milestones, bool bundles, bool extended, bool prestige, std::stop_token token) {
		if(auto valid = ValidateOpportunist(economy, options, true); !valid) return std::unexpected(valid.error());
		auto resource = options.Targets.empty() ? options.Resource : options.Targets.begin()->first;
		auto target = options.Targets.empty() ? options.Target : options.Targets.begin()->second;
		if(prestige && economy.Prestige && economy.Prestige->Resource != resource)
			return std::unexpected("Prestige threshold strategy requires prestige and the goal to use the same resource.");
		class Strategy : public OpportunistStrategy {
		public:
			Strategy(const std::string& resource, double target, bool milestones, bool bundles, bool extended, bool prestige, size_t maxLevel)
				: OpportunistStrategy(resource, target, milestones, bundles, extended), m_Target(target), m_Prestige(prestige), m_MaxLevel(maxLevel) {}
			std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext& context, std::span<const PurchaseCandidate> candidates) override {
				auto purchase = OpportunistStrategy::Choose(context, candidates);
				if(!purchase) return std::unexpected(purchase.error());
				if(m_Prestige && context.EconomyData.Prestige && context.State.PrestigeLevel < m_MaxLevel) {
					auto reset = std::ranges::find(candidates, context.State.Generators.size(), &PurchaseCandidate::GeneratorIndex);
					if(reset != candidates.end() && reset->Wait) {
						auto& rule = *context.EconomyData.Prestige;
						auto required = PrestigeRequirement(rule, context.State.PrestigeLevel);
						if(!required) return std::unexpected(required.error());
						auto gain = rule.Compounding ? rule.BonusPerLevel : rule.BonusPerLevel / rule.Multiplier(context.State.PrestigeLevel);
						auto fraction = gain / (1 + 2 * gain);
						// Only a balance target says whether a reset is worthwhile; other goals compare reset limits instead.
						if(context.Options.Goal != SimulationGoal::ResourceBalance || *required < m_Target * fraction) {
							auto next = std::ranges::find(candidates, purchase->value_or(context.State.Generators.size()), &PurchaseCandidate::GeneratorIndex);
							if(!*purchase || next == candidates.end() || !next->Wait || *reset->Wait <= *next->Wait)
								return std::optional{reset->GeneratorIndex};
						}
					}
				}
				return purchase;
			}
		private:
			double m_Target;
			bool m_Prestige;
			size_t m_MaxLevel;
		};
		ClickScope clickScope(economy);
		auto run = [&](size_t maxLevel) {
			Strategy strategy(resource, target, milestones, bundles, extended, prestige, maxLevel);
			return RunEventSimulation(economy, state, options, strategy, token);
		};
		if(options.Goal == SimulationGoal::ResourceBalance || !prestige || !economy.Prestige)
			return run(std::numeric_limits<size_t>::max());
		// The most resets, or one fewer, nearly always wins, so search downward and stop at the first run that's no better.
		constexpr size_t MaximumResets = 10;
		auto best = run(state.PrestigeLevel + MaximumResets);
		if(!best || token.stop_requested()) return best;
		auto bestScore = Score(*best, options, ZeroTime);
		if(!bestScore) return std::unexpected(bestScore.error());
		auto resets = static_cast<size_t>(std::ranges::count(best->Actions, economy.Generators.size(), &SimulationAction::GeneratorIndex));
		while(resets-- > 0) {
			auto next = run(state.PrestigeLevel + resets);
			if(!next || token.stop_requested()) return next;
			auto score = Score(*next, options, ZeroTime);
			if(!score) return std::unexpected(score.error());
			if(!Better(*score, *bestScore)) break;
			bestScore = *score;
			best = std::move(*next);
		}
		return best;
	}

	std::expected<EventSimulationResult, std::string> Experimental::RunPrestigeThresholdOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, std::stop_token token) {
		return RunExperimentalOpportunist(economy, std::move(state), options, false, false, false, true, token);
	}

	std::expected<EventSimulationResult, std::string> Experimental::RunMilestoneOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, bool prestigeThreshold, std::stop_token token) {
		return RunExperimentalOpportunist(economy, std::move(state), options, true, false, false, prestigeThreshold, token);
	}

	std::expected<EventSimulationResult, std::string> Experimental::RunMilestoneBundleOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, bool prestigeThreshold, std::stop_token token) {
		return RunExperimentalOpportunist(economy, std::move(state), options, false, true, false, prestigeThreshold, token);
	}

	std::expected<EventSimulationResult, std::string> Experimental::RunExtendedBundleOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, bool prestigeThreshold, std::stop_token token) {
		return RunExperimentalOpportunist(economy, std::move(state), options, false, true, true, prestigeThreshold, token);
	}

	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState state, const SimulationOptions& options, StrategyKind kind, std::uint64_t seed, size_t lookaheadDepth, std::stop_token stopToken) {
		ClickScope clickScope(economy);
		if(economy.ProducesGenerators() && kind != StrategyKind::Greedy && kind != StrategyKind::Random
			&& kind != StrategyKind::Opportunist && kind != StrategyKind::ExtendedOpportunist)
			return std::unexpected("Generators that produce generators require Greedy, Random, Opportunist or Extended Opportunist.");
		if(kind == StrategyKind::PrestigeCycles) return RunPrestigeCycles(economy, std::move(state), options, seed, lookaheadDepth, stopToken);
		if(kind == StrategyKind::AStar) return RunAStar(economy, std::move(state), options, {}, stopToken);
		if(kind == StrategyKind::ExtendedOpportunist)
			return Experimental::RunExtendedBundleOpportunist(economy, std::move(state), options, economy.Prestige.has_value(), stopToken);
		if(kind == StrategyKind::Opportunist) {
			if(auto valid = ValidateOpportunist(economy, options); !valid) return std::unexpected(valid.error());
			auto resource = options.Targets.empty() ? options.Resource : options.Targets.begin()->first;
			auto target = options.Targets.empty() ? options.Target : options.Targets.begin()->second;
			OpportunistStrategy strategy(resource, target);
			return RunEventSimulation(economy, std::move(state), options, strategy, stopToken);
		}
		if(kind == StrategyKind::Lookahead || kind == StrategyKind::Hybrid || kind == StrategyKind::MilestoneHybrid) {
			if(kind != StrategyKind::Lookahead)
				if(auto valid = ValidateOpportunist(economy, options); !valid) return std::unexpected(valid.error());
			if(lookaheadDepth == 0 || lookaheadDepth > MaxLookaheadDepth) return std::unexpected("Lookahead depth must be between 1 and 3.");
			LookaheadStrategy strategy(lookaheadDepth, seed, kind != StrategyKind::Lookahead, kind == StrategyKind::MilestoneHybrid);
			return RunEventSimulation(economy, std::move(state), options, strategy, stopToken);
		}
		if(kind != StrategyKind::Greedy && kind != StrategyKind::Random) return std::unexpected("Unknown strategy.");
		SeededStrategy strategy(kind, seed);
		return RunEventSimulation(economy, std::move(state), options, strategy, stopToken);
	}

	std::expected<EventSimulationResult, std::string> RunProfiledEventSimulation(const Economy& economy, SimulationState start,
		const SimulationOptions& options, StrategyKind strategy, std::uint64_t seed, size_t lookaheadDepth,
		std::stop_token stopToken, SolverProfile& profile) {
		struct Scope {
			SolverProfile* Previous{activeProfile};
			SolverTimer* Parent{activeTimer};
			~Scope() { activeProfile = Previous; activeTimer = Parent; }
		} scope;
		activeProfile = &profile;
		activeTimer = nullptr;
		return RunEventSimulation(economy, std::move(start), options, strategy, seed, lookaheadDepth, stopToken);
	}
}
