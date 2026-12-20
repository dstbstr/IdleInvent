#include <GE/Simulation/EventSimulation.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>

namespace {
	using namespace GE;

	struct Production {
		BaseTime Interval;
		f64 Payout;
	};

	class SeededStrategy : public SimulationStrategy {
	public:
		SeededStrategy(StrategyKind kind, std::uint64_t seed) : m_Kind(kind), m_Random(seed) {}
		std::optional<size_t> Choose(std::span<const PurchaseCandidate> candidates) override {
			std::vector<size_t> choices;
			std::optional<BaseTime> best;
			for(const auto& candidate : candidates) {
				if(m_Kind == StrategyKind::Greedy) {
					if(!candidate.Wait) continue;
					if(!best || *candidate.Wait < *best) { best = candidate.Wait; choices.clear(); }
					if(candidate.Wait != best) continue;
				}
				choices.push_back(candidate.GeneratorIndex);
			}
			if(choices.empty()) return std::nullopt;
			auto count = static_cast<std::uint64_t>(choices.size());
			auto threshold = (std::uint64_t{0} - count) % count;
			std::uint64_t value;
			do { value = m_Random(); } while(value < threshold);
			return choices[value % count];
		}
	private:
		StrategyKind m_Kind;
		std::mt19937_64 m_Random;
	};
}

namespace GE {
	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState state, const SimulationOptions& options, SimulationStrategy& strategy) {
		if(economy.Generators.empty() || state.Generators.size() != economy.Generators.size()) return std::unexpected("Provide state for every generator in a nonempty economy.");
		if(options.TimeLimit <= ZeroTime || options.MaxActions == 0 || options.MaxEvents == 0) return std::unexpected("Time, action, and event limits must be positive.");
		auto targets = options.Targets;
		if(options.Goal != SimulationGoal::TimeLimit && targets.empty()) targets.emplace(options.Resource, options.Target);
		for(const auto& [resource, target] : targets)
			if(resource.empty() || !std::isfinite(target) || target < 0) return std::unexpected("A resource goal requires a resource and a nonnegative finite target.");
		auto tracked = targets;
		if(!options.Resource.empty()) tracked.try_emplace(options.Resource, 0);
		for(const auto& [name, balance] : state.Resources) if(!std::isfinite(balance) || balance < 0) return std::unexpected("Starting balances must be finite and nonnegative.");
		std::set<std::string> names;
		for(size_t i = 0; i < economy.Generators.size(); ++i) {
			auto& gen = economy.Generators[i];
			auto& current = state.Generators[i];
			if(gen.Name.empty() || !names.insert(gen.Name).second || gen.OutputResource.empty() || gen.TimePerIncome <= ZeroTime) return std::unexpected("Generators require unique names, output resources, and positive intervals.");
			if(current.PayoutElapsed < ZeroTime || (!current.Count && current.PayoutElapsed != ZeroTime)) return std::unexpected("Invalid starting payout progress.");
			for(const auto& threshold : gen.Thresholds)
				if(threshold.Index < 0 || !std::isfinite(threshold.IncomeMultiplier) || threshold.IncomeMultiplier <= 0 || !std::isfinite(threshold.SpeedMultiplier) || threshold.SpeedMultiplier <= 0) return std::unexpected("Invalid threshold.");
		}
		EventSimulationResult result;
		result.FinalState = std::move(state);
		auto& current = result.FinalState;
		auto elapsed = ZeroTime;
		size_t events = 0;
		std::optional<size_t> pending;
		bool needChoice = true;
		try {
			while(true) {
				Math::VarMap vars;
				for(size_t i = 0; i < economy.Generators.size(); ++i) vars[economy.Generators[i].Name + "_Count"] = static_cast<f64>(current.Generators[i].Count);
				std::vector<Production> production;
				EventSimulationSample sample{.Elapsed = elapsed};
				for(const auto& [resource, target] : tracked) sample.Resources[resource] = {current.Resources.GetBalance(resource), 0};
				for(size_t i = 0; i < economy.Generators.size(); ++i) {
					auto& gen = economy.Generators[i];
					auto& item = current.Generators[i];
					SetCount(vars, gen, item.Count);
					auto interval = gen.GetTimePerPayout(vars);
					if(interval <= ZeroTime) return std::unexpected("Effective payout interval must be positive.");
					auto payout = item.Count ? gen.GetIncomePerPayout(vars) : 0.0;
					if(!std::isfinite(payout) || payout < 0) return std::unexpected("Payout must be finite and nonnegative.");
					if(item.PayoutElapsed > interval) return std::unexpected("Payout progress cannot exceed the effective interval.");
					production.push_back({interval, payout});
					if(auto resource = sample.Resources.find(gen.OutputResource); resource != sample.Resources.end())
						resource->second.Income += payout * static_cast<f64>(OneSecond.count()) / interval.count();
				}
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
				if(result.Actions.size() >= options.MaxActions) { result.Stop = SimulationStop::ActionLimit; break; }
				if(events >= options.MaxEvents) { result.Stop = SimulationStop::EventLimit; break; }

				bool due = false;
				for(size_t i = 0; i < production.size(); ++i) {
					if(!current.Generators[i].Count || current.Generators[i].PayoutElapsed != production[i].Interval) continue;
					current.Generators[i].PayoutElapsed = ZeroTime;
					auto& resource = economy.Generators[i].OutputResource;
					if(!std::isfinite(current.Resources.GetBalance(resource) + production[i].Payout)) return std::unexpected("Resource balance became non-finite.");
					current.Resources.AddBalance(resource, production[i].Payout);
					due = true;
				}
				if(due) { ++events; continue; }

				std::vector<std::vector<std::pair<std::string, f64>>> costs(economy.Generators.size());
				for(size_t i = 0; i < economy.Generators.size(); ++i) {
					auto& gen = economy.Generators[i];
					SetCount(vars, gen, current.Generators[i].Count);
					for(const auto& [resource, curve] : gen.Costs) {
						auto value = curve.Evaluate(vars);
						if(!std::isfinite(value) || value < 0) return std::unexpected("Purchase costs must be finite and nonnegative.");
						costs[i].emplace_back(resource, value);
					}
				}
				auto affordable = [&](size_t index, BaseTime wait) {
					for(const auto& [resource, cost] : costs[index]) {
						long double available = current.Resources.GetBalance(resource);
						for(size_t i = 0; i < production.size(); ++i) {
							if(economy.Generators[i].OutputResource != resource || !current.Generators[i].Count) continue;
							auto interval = production[i].Interval.count();
							auto ticks = wait.count() / interval;
							if(wait.count() % interval >= interval - current.Generators[i].PayoutElapsed.count()) ++ticks;
							available += static_cast<long double>(ticks) * production[i].Payout;
						}
						if(available < cost) return false;
					}
					return true;
				};
				if(needChoice) {
					std::vector<PurchaseCandidate> candidates;
					auto remaining = options.TimeLimit - elapsed;
					for(size_t i = 0; i < costs.size(); ++i) {
						bool reachable = true;
						for(const auto& [resource, cost] : costs[i]) {
							if(current.Resources.GetBalance(resource) >= cost) continue;
							bool produced = false;
							for(size_t j = 0; j < production.size(); ++j) if(economy.Generators[j].OutputResource == resource && production[j].Payout > 0) produced = true;
							if(!produced) { reachable = false; break; }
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
					pending = strategy.Choose(candidates);
					if(pending && std::none_of(candidates.begin(), candidates.end(), [&](const auto& candidate) { return candidate.GeneratorIndex == *pending; })) return std::unexpected("Strategy chose an unavailable generator.");
					needChoice = false;
				}
				if(pending && affordable(*pending, ZeroTime)) {
					auto index = *pending;
					if(current.Generators[index].Count == std::numeric_limits<size_t>::max()) return std::unexpected("Generator count is too large.");
					for(const auto& [resource, cost] : costs[index]) current.Resources.AddBalance(resource, -cost);
					++current.Generators[index].Count;
					SetCount(vars, economy.Generators[index], current.Generators[index].Count);
					auto interval = economy.Generators[index].GetTimePerPayout(vars);
					if(interval <= ZeroTime) return std::unexpected("Effective payout interval must be positive.");
					current.Generators[index].PayoutElapsed = std::min(current.Generators[index].PayoutElapsed, interval);
					result.Actions.push_back({index, elapsed});
					++events;
					pending.reset(); needChoice = true;
					continue;
				}
				auto advance = options.TimeLimit - elapsed;
				for(size_t i = 0; i < production.size(); ++i) if(current.Generators[i].Count) advance = std::min(advance, production[i].Interval - current.Generators[i].PayoutElapsed);
				elapsed += advance;
				bool paid = false;
				for(size_t i = 0; i < production.size(); ++i) {
					if(!current.Generators[i].Count) continue;
					auto& progress = current.Generators[i].PayoutElapsed;
					progress += advance;
					if(progress == production[i].Interval) {
						progress = ZeroTime;
						auto& resource = economy.Generators[i].OutputResource;
						if(!std::isfinite(current.Resources.GetBalance(resource) + production[i].Payout)) return std::unexpected("Resource balance became non-finite.");
						current.Resources.AddBalance(resource, production[i].Payout);
						paid = true;
					}
				}
				if(paid) ++events;
			}
		} catch(const std::logic_error& error) { return std::unexpected(std::string("Cannot evaluate economy: ") + error.what()); }
		result.Elapsed = elapsed;
		return result;
	}

	std::expected<EventSimulationResult, std::string> RunEventSimulation(const Economy& economy, SimulationState state, const SimulationOptions& options, StrategyKind kind, std::uint64_t seed) {
		SeededStrategy strategy(kind, seed);
		return RunEventSimulation(economy, std::move(state), options, strategy);
	}
}
