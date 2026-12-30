#include <GE/Simulation/EventSimulation.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <queue>
#include <thread>
#include <unordered_map>

namespace {
	using namespace GE;
	using Clock = std::chrono::steady_clock;

	struct Table {
		size_t Start{};
		BaseTime Interval{};
		std::vector<double> Income, Cost;
	};

	void OwnCountOnly(const Curve& curve, const Generator& generator) {
		for(auto& token : Math::Normalize(Math::Tokenize(curve.GetExpression())))
			if(token.Type == Math::ExpressionTokenType::Variable && token.Text != "x" && token.Text != generator.Name + "_Count")
				throw std::invalid_argument("A* requires curves depending only on their own generator count.");
	}

	std::vector<Table> Tables(const Economy& economy, const SimulationState& start, const SimulationOptions& options,
		const std::string& resource, double target, std::stop_token token) {
		std::vector<Table> tables;
		for(size_t i = 0; i < economy.Generators.size(); ++i) {
			auto& generator = economy.Generators[i];
			if(std::ranges::any_of(generator.Thresholds, [](auto& threshold) { return threshold.AllGenerators; }))
				throw std::invalid_argument("A* does not support all-generator thresholds.");
			OwnCountOnly(generator.Income, generator);
			OwnCountOnly(generator.PayoutIntervalMultiplier, generator);
			for(auto& [name, cost] : generator.Costs) OwnCountOnly(cost, generator);
			auto first = start.Generators[i].Count;
			if(first > std::numeric_limits<size_t>::max() - options.MaxActions)
				throw std::invalid_argument("A* generator count is too large.");
			Table table{.Start = first};
			Math::VarMap vars;
			for(size_t added = 0; added <= options.MaxActions; ++added) {
				if(token.stop_requested()) return {};
				auto count = first + added;
				SetCount(vars, generator, count);
				auto income = count ? generator.GetIncomePerPayout(vars) : 0.0;
				auto interval = economy.TimePerPayout(generator, vars);
				if(!added) table.Interval = interval;
				if(interval != table.Interval) throw std::invalid_argument("A* requires fixed effective payout intervals.");
				if(!std::isfinite(income) || income < 0 || (!table.Income.empty() && income < table.Income.back()))
					throw std::invalid_argument("A* requires finite nondecreasing own-count income.");
				table.Income.push_back(income);
				auto cost = added == options.MaxActions ? target : generator.Costs.empty() ? 0.0 : generator.Costs.at(resource).Evaluate(vars);
				if(!std::isfinite(cost) || cost < 0) throw std::invalid_argument("A* requires finite nonnegative costs.");
				table.Cost.push_back(cost);
				// A purchase costing the goal balance cannot occur before the balance goal.
				if(cost >= target) break;
			}
			tables.push_back(std::move(table));
		}
		return tables;
	}

	BaseTime LowerBound(const std::vector<Table>& tables, const SimulationState& state, const std::string& resource,
		double target, size_t remainingActions, BaseTime horizon, std::stop_token token) {
		std::vector<size_t> counts, limits;
		std::vector<long double> spent(tables.size());
		bool synchronized = true;
		long double gross = state.Resources.GetBalance(resource), elapsed = 0;
		auto interval = tables.front().Interval;
		for(size_t i = 0; i < tables.size(); ++i) {
			auto count = state.Generators[i].Count - tables[i].Start;
			counts.push_back(count);
			limits.push_back(count + std::min(remainingActions, tables[i].Income.size() - 1 - count));
			if(tables[i].Interval != interval || state.Generators[i].PayoutElapsed != ZeroTime) synchronized = false;
		}
		// A full payout prepaid plus continuous income dominates any fixed payout phase.
		if(!synchronized)
			for(size_t i = 0; i < counts.size(); ++i) gross += tables[i].Income[counts[i]];
		// Bias affordability/production optimistically and round the bound down.
		auto cushion = static_cast<long double>(target) * 1e-10L + 1e-10L;
		gross += cushion;
		while(gross < target && elapsed < horizon.count()) {
			if(token.stop_requested()) return ZeroTime;
			bool bought = false;
			long double production = 0, next = target;
			for(size_t i = 0; i < counts.size(); ++i) {
				auto& table = tables[i];
				// Each tier spends only its own wallet; gross receipts ignore all purchases.
				while(counts[i] < limits[i] && table.Cost[counts[i]] + spent[i] <= gross + cushion) {
					if(token.stop_requested()) return ZeroTime;
					spent[i] += table.Cost[counts[i]];
					auto before = table.Income[counts[i]++];
					if(!synchronized) gross += table.Income[counts[i]] - before;
					bought = true;
					if(gross >= target) break;
				}
				production += synchronized ? table.Income[counts[i]] : table.Income[counts[i]] / static_cast<long double>(table.Interval.count());
				if(counts[i] < limits[i]) next = std::min(next, spent[i] + table.Cost[counts[i]]);
			}
			if(gross >= target) break;
			if(!synchronized && bought) continue;
			if(production <= 0) return horizon;
			if(synchronized) {
				gross += production + cushion;
				elapsed += interval.count();
			} else {
				elapsed += std::max(0.0L, next - gross) / (production * (1 + 1e-10L));
				gross = next + cushion;
			}
		}
		return BaseTime{static_cast<BaseTime::rep>(std::max(0.0L, std::min(elapsed, static_cast<long double>(horizon.count())) - 1))};
	}

	class Choice : public SimulationStrategy {
	public:
		explicit Choice(std::optional<size_t> choice) : m_Choice(choice) {}
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate> candidates) override {
			if(m_Choice && std::none_of(candidates.begin(), candidates.end(), [&](auto& candidate) { return candidate.GeneratorIndex == *m_Choice; }))
				return std::optional<size_t>{};
			return m_Choice;
		}
	private:
		std::optional<size_t> m_Choice;
	};

	class Replay : public SimulationStrategy {
	public:
		std::vector<size_t> Sequence;
		size_t Position{};
		std::expected<std::optional<size_t>, std::string> Choose(const EventStrategyContext&, std::span<const PurchaseCandidate>) override {
			return Position < Sequence.size() ? std::optional{Sequence[Position++]} : std::nullopt;
		}
	};

	struct Node {
		SimulationState State;
		BaseTime Elapsed{}, Bound{};
		size_t Actions{}, Events{}, Parent{}, Purchase{};
	};
	struct Entry {
		BaseTime Bound;
		size_t Id;
		bool operator>(const Entry& other) const { return Bound != other.Bound ? Bound > other.Bound : Id > other.Id; }
	};
	using Key = std::vector<std::uint64_t>;
	struct KeyHash {
		size_t operator()(const Key& key) const {
			size_t hash = 0;
			for(auto value : key) hash ^= std::hash<std::uint64_t>{}(value) + 0x9e3779b9 + (hash << 6) + (hash >> 2);
			return hash;
		}
	};
	Key StateKey(const Node& node, const std::string& resource, bool restricted) {
		auto balance = node.State.Resources.GetBalance(resource);
		Key key{std::bit_cast<std::uint64_t>(balance == 0 ? 0.0 : balance), node.Actions, node.Events};
		if(restricted) key.push_back(node.Purchase);
		for(auto& generator : node.State.Generators) {
			key.push_back(generator.Count);
			key.push_back(static_cast<std::uint64_t>(generator.PayoutElapsed.count()));
		}
		return key;
	}
}

namespace GE {
	std::expected<EventSimulationResult, std::string> RunAStar(const Economy& economy, SimulationState start,
		const SimulationOptions& options, AStarExecution execution, std::stop_token stopToken) {
		if(economy.Click) return std::unexpected("A* does not support click mechanics.");
		if(economy.ProducesGenerators()) return std::unexpected("A* does not support generators that produce generators.");
		if(economy.Prestige || start.PrestigeLevel) return std::unexpected("A* does not support prestige; use Milestone Hybrid.");
		if(!std::isfinite(execution.Seconds) || execution.Seconds <= 0 || execution.Seconds > 86400 || !execution.MaxNodes)
			return std::unexpected("A* requires a positive node limit and a time budget in (0, 86400] seconds.");
		if(options.MaxActions > 100000) return std::unexpected("A* supports at most 100,000 purchase actions.");
		if(execution.Neighbors != 0 && execution.Neighbors != 2 && execution.Neighbors != 3)
			return std::unexpected("A* neighbors must be 0 (all), 2 (last/next), or 3 (previous/last/next).");
		if(auto valid = ValidateOpportunist(economy, options); !valid) return std::unexpected(valid.error());
		auto started = Clock::now();
		auto expires = started + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(execution.Seconds));
		std::stop_source stop;
		std::stop_callback forward(stopToken, [&] { stop.request_stop(); });
		std::jthread timer([&](std::stop_token token) {
			std::mutex mutex;
			std::condition_variable_any wake;
			std::unique_lock lock(mutex);
			wake.wait_until(lock, token, expires, [] { return false; });
			if(!token.stop_requested()) stop.request_stop();
		});
		auto token = stop.get_token();
		auto best = RunEventSimulation(economy, start, options, StrategyKind::Opportunist, 0, 1, token);
		if(!best) return std::unexpected(best.error());
		AStarStats stats{.Neighbors = execution.Neighbors};
		auto finish = [&](std::string reason, bool optimal = false) -> std::expected<EventSimulationResult, std::string> {
			if(stopToken.stop_requested()) return EventSimulationResult{.Stop = SimulationStop::Cancelled};
			stats.Stop = optimal && execution.Neighbors ? "Restricted search complete" : std::move(reason);
			stats.Optimal = optimal && !execution.Neighbors;
			stats.SearchSeconds = std::chrono::duration<double>(Clock::now() - started).count();
			best->AStar = stats;
			return std::move(*best);
		};
		if(token.stop_requested()) return finish("Time limit");
		auto resource = options.Targets.empty() ? options.Resource : options.Targets.begin()->first;
		auto target = options.Targets.empty() ? options.Target : options.Targets.begin()->second;
		if(best->Stop == SimulationStop::ObjectiveReached && best->Elapsed == ZeroTime) return finish("Optimal", true);
		try {
			auto tables = Tables(economy, start, options, resource, target, token);
			if(token.stop_requested()) return finish("Time limit");
			auto bound = [&](const Node& node) {
				return node.Elapsed + (execution.UseHeuristic
					? LowerBound(tables, node.State, resource, target, options.MaxActions - node.Actions, options.TimeLimit - node.Elapsed, token) : ZeroTime);
			};
			std::vector<Node> nodes;
			Node root{.State = start};
			root.Bound = bound(root);
			stats.InitialLowerBound = stats.LowerBound = root.Bound;
			nodes.push_back(std::move(root));
			std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> frontier;
			frontier.push({nodes.front().Bound, 0});
			std::unordered_map<Key, size_t, KeyHash> visited;
			visited.emplace(StateKey(nodes.front(), resource, execution.Neighbors != 0), 0);
			stats.Stored = stats.PeakFrontier = 1;
			auto improve = [&](size_t id, const EventSimulationResult& tail) -> std::expected<void, std::string> {
				if(tail.Stop != SimulationStop::ObjectiveReached) return {};
				auto time = nodes[id].Elapsed + tail.Elapsed;
				if(best->Stop == SimulationStop::ObjectiveReached && time >= best->Elapsed) return {};
				Replay replay;
				for(auto current = id; current != 0; current = nodes[current].Parent) replay.Sequence.push_back(nodes[current].Purchase);
				std::reverse(replay.Sequence.begin(), replay.Sequence.end());
				for(auto& action : tail.Actions) replay.Sequence.push_back(action.GeneratorIndex);
				auto result = RunEventSimulation(economy, start, options, replay, token);
				if(!result) return std::unexpected(result.error());
				if(result->Stop == SimulationStop::ObjectiveReached) best = std::move(result);
				return {};
			};
			while(!frontier.empty()) {
				if(token.stop_requested()) return finish("Time limit");
				auto entry = frontier.top();
				frontier.pop();
				auto node = nodes[entry.Id];
				if(visited.at(StateKey(node, resource, execution.Neighbors != 0)) != entry.Id) { ++stats.Duplicates; continue; }
				stats.LowerBound = entry.Bound;
				if(best->Stop == SimulationStop::ObjectiveReached && entry.Bound >= best->Elapsed) {
					stats.LowerBound = best->Elapsed;
					return finish("Optimal", true);
				}
				++stats.Expanded;
				auto remaining = options;
				remaining.TimeLimit -= node.Elapsed;
				remaining.MaxActions -= node.Actions;
				remaining.MaxEvents -= node.Events;
				if(remaining.TimeLimit <= ZeroTime || !remaining.MaxActions || !remaining.MaxEvents) continue;
				if(best->Stop == SimulationStop::ObjectiveReached) remaining.TimeLimit = std::min(remaining.TimeLimit, best->Elapsed - node.Elapsed);
				Choice wait(std::nullopt);
				auto tail = RunEventSimulation(economy, node.State, remaining, wait, token);
				if(!tail) return std::unexpected(tail.error());
				if(auto updated = improve(entry.Id, *tail); !updated) return std::unexpected(updated.error());
				for(size_t i = 0; i < economy.Generators.size(); ++i) {
					if(token.stop_requested()) return finish("Time limit");
					if(node.Actions && execution.Neighbors) {
						auto first = execution.Neighbors == 3 && node.Purchase ? node.Purchase - 1 : node.Purchase;
						if(i < first || i > node.Purchase + 1) continue;
					}
					auto index = node.State.Generators[i].Count - tables[i].Start;
					if(index + 1 >= tables[i].Income.size()) continue;
					auto branchOptions = remaining;
					branchOptions.MaxActions = 1;
					Choice buy(i);
					auto branch = RunEventSimulation(economy, node.State, branchOptions, buy, token);
					if(!branch) return std::unexpected(branch.error());
					++stats.Generated;
					if(auto updated = improve(entry.Id, *branch); !updated) return std::unexpected(updated.error());
					if(branch->Actions.empty() || branch->Stop == SimulationStop::ObjectiveReached) continue;
					Node child{.State = std::move(branch->FinalState), .Elapsed = node.Elapsed + branch->Elapsed,
						.Actions = node.Actions + 1, .Events = node.Events + branch->Events, .Parent = entry.Id, .Purchase = i};
					if(child.Elapsed >= options.TimeLimit || child.Actions >= options.MaxActions || child.Events >= options.MaxEvents) continue;
					child.Bound = bound(child);
					if(best->Stop == SimulationStop::ObjectiveReached && child.Bound >= best->Elapsed) { ++stats.Pruned; continue; }
					auto key = StateKey(child, resource, execution.Neighbors != 0);
					auto found = visited.find(key);
					if(found != visited.end() && nodes[found->second].Elapsed <= child.Elapsed) { ++stats.Duplicates; continue; }
					if(nodes.size() >= execution.MaxNodes) return finish("Node limit");
					auto id = nodes.size();
					visited[std::move(key)] = id;
					frontier.push({child.Bound, id});
					nodes.push_back(std::move(child));
					stats.Stored = nodes.size();
					stats.PeakFrontier = std::max(stats.PeakFrontier, frontier.size());
				}
				if(!frontier.empty()) stats.LowerBound = std::min(entry.Bound, frontier.top().Bound);
			}
			if(token.stop_requested()) return finish("Time limit");
			if(best->Stop == SimulationStop::ObjectiveReached) {
				stats.LowerBound = best->Elapsed;
				return finish("Optimal", true);
			}
			return finish("Exhausted");
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot search economy with A*: ") + error.what());
		}
	}
}
