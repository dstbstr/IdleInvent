#include <GE/Simulation/DeterministicSimulation.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace GE {
	std::expected<SimulationResult, std::string> RunDeterministicSimulation(const Economy& economy, SimulationStart state, const SimulationOptions& options) {
		if(economy.Click) return std::unexpected("Click mechanics are not yet supported by deterministic simulation.");
		if(economy.Prestige) return std::unexpected("Prestige requires event simulation.");
		if(economy.Generators.size() != 1) return std::unexpected("This simulation requires exactly one generator.");
		if(options.TimeLimit <= ZeroTime || options.MaxActions == 0 || options.MaxEvents == 0) return std::unexpected("Time, action, and event limits must be positive.");
		if(options.Goal != SimulationGoal::TimeLimit && (options.Resource.empty() || !std::isfinite(options.Target) || options.Target < 0))
			return std::unexpected("A resource goal requires a resource and a nonnegative finite target.");
		if(state.PayoutElapsed < ZeroTime || (state.GeneratorCount == 0 && state.PayoutElapsed != ZeroTime))
			return std::unexpected("Payout progress must be nonnegative and zero without a generator.");
		for(const auto& [name, balance] : state.Resources)
			if(!std::isfinite(balance) || balance < 0) return std::unexpected("Starting balances must be finite and nonnegative.");

		auto& generator = economy.Generators[0];
		if(generator.Name.empty() || generator.OutputResource.empty() || generator.TimePerIncome <= ZeroTime)
			return std::unexpected("The generator requires a name, output resource, and positive payout interval.");
		for(const auto& threshold : generator.Thresholds)
			if(threshold.Index < 0 || !std::isfinite(threshold.IncomeMultiplier) || threshold.IncomeMultiplier <= 0 || !std::isfinite(threshold.SpeedMultiplier) || threshold.SpeedMultiplier <= 0)
				return std::unexpected("Generator thresholds must have valid counts and positive finite multipliers.");

		SimulationResult result;
		result.FinalState = std::move(state);
		auto& current = result.FinalState;
		auto elapsed = ZeroTime;
		size_t events = 0;
		try {
			while(true) {
				Math::VarMap vars;
				SetCount(vars, generator, current.GeneratorCount);
				auto interval = generator.GetTimePerPayout(vars);
				if(interval <= ZeroTime) return std::unexpected("The effective payout interval must be positive.");
				auto payout = current.GeneratorCount ? generator.GetIncomePerPayout(vars) : 0.0;
				if(!std::isfinite(payout) || payout < 0) return std::unexpected("Payout must be finite and nonnegative.");
				auto rate = options.Resource == generator.OutputResource ? payout * static_cast<f64>(OneSecond.count()) / static_cast<f64>(interval.count()) : 0.0;
				if(!std::isfinite(rate)) return std::unexpected("Income rate must be finite.");
				auto balance = current.Resources.GetBalance(options.Resource);
				result.Samples.push_back({elapsed, balance, rate});
				if((options.Goal == SimulationGoal::ResourceBalance && balance >= options.Target) ||
					(options.Goal == SimulationGoal::ResourceIncome && rate >= options.Target)) {
					result.Stop = SimulationStop::ObjectiveReached;
					break;
				}
				if(elapsed >= options.TimeLimit) {
					result.Stop = options.Goal == SimulationGoal::TimeLimit ? SimulationStop::ObjectiveReached : SimulationStop::TimeLimit;
					break;
				}
				if(result.Actions.size() >= options.MaxActions) { result.Stop = SimulationStop::ActionLimit; break; }
				if(events >= options.MaxEvents) { result.Stop = SimulationStop::EventLimit; break; }

				if(current.GeneratorCount && current.PayoutElapsed >= interval) {
					current.PayoutElapsed -= interval;
					auto next = current.Resources.GetBalance(generator.OutputResource) + payout;
					if(!std::isfinite(next)) return std::unexpected("Resource balance became non-finite.");
					current.Resources.AddBalance(generator.OutputResource, payout);
					++events;
					continue;
				}

				std::vector<std::pair<std::string, f64>> costs;
				bool affordable = true;
				for(const auto& [name, curve] : generator.Costs) {
					auto cost = curve.Evaluate(vars);
					if(!std::isfinite(cost) || cost < 0) return std::unexpected("Purchase costs must be finite and nonnegative.");
					costs.emplace_back(name, cost);
					if(current.Resources.GetBalance(name) < cost) affordable = false;
				}
				if(affordable) {
					if(current.GeneratorCount == std::numeric_limits<size_t>::max()) return std::unexpected("Generator count is too large.");
					for(const auto& [name, cost] : costs) current.Resources.AddBalance(name, -cost);
					++current.GeneratorCount;
					SetCount(vars, generator, current.GeneratorCount);
					auto nextInterval = generator.GetTimePerPayout(vars);
					if(nextInterval <= ZeroTime) return std::unexpected("The effective payout interval must be positive.");
					current.PayoutElapsed = std::min(current.PayoutElapsed, nextInterval);
					result.Actions.push_back({0, elapsed});
					++events;
					continue;
				}

				auto remaining = options.TimeLimit - elapsed;
				if(!current.GeneratorCount) { elapsed = options.TimeLimit; continue; }
				auto advance = std::min(interval - current.PayoutElapsed, remaining);
				current.PayoutElapsed += advance;
				elapsed += advance;
				// Payouts at the time limit are processed before checking the objective.
				if(current.PayoutElapsed >= interval) {
					current.PayoutElapsed -= interval;
					auto next = current.Resources.GetBalance(generator.OutputResource) + payout;
					if(!std::isfinite(next)) return std::unexpected("Resource balance became non-finite.");
					current.Resources.AddBalance(generator.OutputResource, payout);
					++events;
				}
			}
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate economy: ") + error.what());
		}
		result.Elapsed = elapsed;
		return result;
	}
}
