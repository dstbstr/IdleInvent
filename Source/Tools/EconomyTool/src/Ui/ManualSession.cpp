#include <EconomyTool/Ui/ManualSession.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
	class PauseStrategy : public GE::SimulationStrategy {
	public:
		explicit PauseStrategy(std::optional<size_t> purchase = {}) : m_Purchase(purchase) {}

		std::expected<std::optional<size_t>, std::string> Choose(const GE::EventStrategyContext& context, std::span<const GE::PurchaseCandidate> candidates) override {
			if(m_Purchase && !Bought) {
				auto found = std::find_if(candidates.begin(), candidates.end(), [&](const auto& candidate) {
					return candidate.GeneratorIndex == *m_Purchase && candidate.Wait == ZeroTime;
				});
				if(found != candidates.end()) {
					Bought = true;
					return m_Purchase;
				}
			}
			State = context.State;
			Elapsed = context.Elapsed;
			Events = context.Events;
			Paused = true;
			return std::unexpected("Manual session paused.");
		}

		bool Bought{};
		bool Paused{};
		GE::SimulationState State;
		BaseTime Elapsed{};
		size_t Events{};
	private:
		std::optional<size_t> m_Purchase;
	};

	class WaitStrategy : public GE::SimulationStrategy {
	public:
		std::expected<std::optional<size_t>, std::string> Choose(const GE::EventStrategyContext&, std::span<const GE::PurchaseCandidate>) override {
			return std::optional<size_t>{};
		}
	};
}

namespace EconomyTool::Ui {
	ManualSession::ManualSession(GE::Economy economy, GE::SimulationState start, GE::SimulationOptions options)
		: m_Economy(std::move(economy)), m_State(std::move(start)), m_Options(std::move(options)) {}

	std::expected<ManualSession, std::string> ManualSession::Create(GE::Economy economy, GE::SimulationState start, GE::SimulationOptions options, bool automatedClicking) {
		if(options.Goal != GE::SimulationGoal::TimeLimit && options.Goal != GE::SimulationGoal::ResourceBalance && options.Goal != GE::SimulationGoal::ResourceIncome)
			return std::unexpected("Invalid simulation goal.");
		if(economy.Click) options.Clicking = automatedClicking ? GE::ClickMode::ThreePerSecond : GE::ClickMode::Manual;
		ManualSession session(std::move(economy), std::move(start), std::move(options));
		PauseStrategy pause;
		auto result = GE::RunEventSimulation(session.m_Economy, session.m_State, session.m_Options, pause);
		if(pause.Paused) {
			session.m_State = std::move(pause.State);
			session.m_Events = pause.Events;
		} else if(result) {
			session.m_State = std::move(result->FinalState);
			session.m_Elapsed = result->Elapsed;
			session.m_Events = result->Events;
			session.m_Stop = result->Stop;
		} else return std::unexpected(result.error());
		return session;
	}

	std::expected<void, std::string> ManualSession::Advance(BaseTime totalElapsed) {
		if(totalElapsed < m_LastWallElapsed || totalElapsed < ZeroTime) return std::unexpected("Elapsed time must not decrease.");
		if(m_Stop || totalElapsed == m_Elapsed) { m_LastWallElapsed = totalElapsed; return {}; }
		auto end = std::min(totalElapsed, m_Options.TimeLimit);
		auto options = m_Options;
		options.TimeLimit = end - m_Elapsed;
		options.MaxActions -= m_Actions.size();
		options.MaxEvents -= m_Events;
		WaitStrategy wait;
		auto result = GE::RunEventSimulation(m_Economy, m_State, options, wait);
		if(!result) return std::unexpected(result.error());
		auto elapsed = m_Elapsed + result->Elapsed;
		auto events = m_Events + result->Events;
		std::optional<GE::SimulationStop> stop = result->Stop;
		if(elapsed < m_Options.TimeLimit && elapsed == end &&
			(result->Stop == GE::SimulationStop::TimeLimit || (m_Options.Goal == GE::SimulationGoal::TimeLimit && result->Stop == GE::SimulationStop::ObjectiveReached))) {
			if(m_Actions.size() >= m_Options.MaxActions) stop = GE::SimulationStop::ActionLimit;
			else if(events >= m_Options.MaxEvents) stop = GE::SimulationStop::EventLimit;
			else stop.reset();
		}
		m_State = std::move(result->FinalState);
		m_Elapsed = elapsed;
		m_LastWallElapsed = totalElapsed;
		m_Events = events;
		m_Stop = stop;
		return {};
	}

	std::expected<bool, std::string> ManualSession::Purchase(size_t generatorIndex) {
		if(generatorIndex >= m_Economy.Generators.size()) return std::unexpected("Invalid generator index.");
		return PerformAction(generatorIndex);
	}

	std::expected<bool, std::string> ManualSession::Prestige() {
		if(!m_Economy.Prestige) return std::unexpected("Prestige is not enabled.");
		return PerformAction(m_Economy.Generators.size());
	}

	std::expected<bool, std::string> ManualSession::UpgradeClick() {
		if(!m_Economy.Click) return std::unexpected("Click mechanics are not enabled.");
		return PerformAction(m_Economy.Generators.size() + 1);
	}

	std::expected<bool, std::string> ManualSession::Click() {
		if(!m_Economy.Click || m_Options.Clicking != GE::ClickMode::Manual) return std::unexpected("Manual clicking is not enabled.");
		if(m_Stop) return std::unexpected("The simulation has stopped.");
		if(m_ClickCount == std::numeric_limits<size_t>::max()) return std::unexpected("Click count is too large.");
		auto value = GE::EvaluateClick(m_Economy, m_State.ClickUpgrades, m_State.PrestigeLevel);
		if(!value) return std::unexpected(value.error());
		auto updated = m_State;
		auto& resource = m_Economy.Click->OutputResource;
		if(!std::isfinite(updated.Resources.GetBalance(resource) + value->Income)) return std::unexpected("Click balance became non-finite.");
		updated.Resources.AddBalance(resource, value->Income);
		auto options = m_Options;
		options.TimeLimit -= m_Elapsed;
		options.MaxActions -= m_Actions.size();
		options.MaxEvents -= m_Events;
		PauseStrategy pause;
		auto result = GE::RunEventSimulation(m_Economy, std::move(updated), options, pause);
		if(!result && !pause.Paused) return std::unexpected(result.error());
		if(pause.Paused) {
			m_State = std::move(pause.State);
			m_Events += pause.Events;
		} else {
			if(result->Elapsed != ZeroTime) return std::unexpected("Click unexpectedly advanced time.");
			m_State = std::move(result->FinalState);
			m_Events += result->Events;
			m_Stop = result->Stop;
		}
		++m_ClickCount;
		return true;
	}

	std::expected<bool, std::string> ManualSession::PerformAction(size_t generatorIndex) {
		if(m_Stop) return std::unexpected("The simulation has stopped.");
		auto options = m_Options;
		options.TimeLimit -= m_Elapsed;
		options.MaxActions -= m_Actions.size();
		options.MaxEvents -= m_Events;
		PauseStrategy pause(generatorIndex);
		auto result = GE::RunEventSimulation(m_Economy, m_State, options, pause);
		if(!result && !pause.Paused) return std::unexpected(result.error());
		if(!pause.Bought) {
			if(!pause.Paused) return std::unexpected("Simulation stopped before the purchase.");
			return false;
		}
		if(pause.Paused) {
			if(pause.Elapsed != ZeroTime) return std::unexpected("Purchase unexpectedly advanced time.");
			m_State = std::move(pause.State);
			m_Events += pause.Events;
		} else {
			if(result->Elapsed != ZeroTime || result->Actions.size() != 1) return std::unexpected("Purchase unexpectedly advanced time.");
			m_State = std::move(result->FinalState);
			m_Events += result->Events;
			m_Stop = result->Stop;
		}
		m_Actions.push_back(generatorIndex);
		return true;
	}

	std::expected<BuyPlan, std::string> ManualSession::Plan(size_t actionIndex, BuyMode mode) const {
		auto generators = m_Economy.Generators.size();
		auto clickUpgrade = m_Economy.Click && actionIndex == generators + 1;
		if(actionIndex >= generators && !clickUpgrade) return std::unexpected("Invalid purchase.");
		auto owned = clickUpgrade ? m_State.ClickUpgrades : m_State.Generators[actionIndex].Count;
		std::optional<size_t> milestone;
		auto consider = [&](auto& thresholds) {
			for(auto& threshold : thresholds) {
				if(threshold.Index <= 0) continue;
				auto index = static_cast<size_t>(threshold.Index);
				if(index > owned && (!milestone || index < *milestone)) milestone = index;
			}
		};
		if(clickUpgrade) {
			consider(m_Economy.Click->IncomeThresholds);
			consider(m_Economy.Click->CostThresholds);
		} else {
			auto& generator = m_Economy.Generators[actionIndex];
			consider(generator.Thresholds);
			consider(generator.Income.Thresholds);
			consider(generator.PayoutIntervalMultiplier.Thresholds);
			for(auto& [resource, curve] : generator.Costs) consider(curve.Thresholds);
		}
		if(mode == BuyMode::Next && !milestone) mode = BuyMode::Max;
		auto limit = mode == BuyMode::One ? size_t{1} : mode == BuyMode::Next ? *milestone - owned
			: m_Options.MaxActions - std::min(m_Options.MaxActions, m_Actions.size());
		auto state = m_State;
		std::map<std::string, double> balances;
		BuyPlan plan{.Affordable = true};
		try {
			Math::VarMap vars;
			for(size_t i = 0; i < generators; ++i)
				vars[m_Economy.Generators[i].Name + "_Count"] = static_cast<f64>(state.Generators[i].Count);
			while(plan.Count < std::max(size_t{1}, limit)) {
				std::map<std::string, double> costs;
				if(clickUpgrade) {
					auto values = GE::EvaluateClick(m_Economy, owned + plan.Count, state.PrestigeLevel);
					if(!values) return std::unexpected(values.error());
					costs.emplace(m_Economy.Click->CostResource, values->UpgradeCost);
				} else {
					auto& generator = m_Economy.Generators[actionIndex];
					GE::SetCount(vars, generator, owned + plan.Count);
					for(auto& [resource, curve] : generator.Costs) costs.emplace(resource, curve.Evaluate(vars));
				}
				auto affordable = true;
				for(auto& [resource, cost] : costs) {
					if(!std::isfinite(cost) || cost < 0) return std::unexpected("Purchase costs must be finite and nonnegative.");
					auto& balance = balances.try_emplace(resource, state.Resources.GetBalance(resource)).first->second;
					affordable &= balance >= cost;
				}
				if(!affordable && mode == BuyMode::Max && plan.Count > 0) break;
				plan.Affordable &= affordable;
				for(auto& [resource, cost] : costs) {
					balances.at(resource) -= cost;
					plan.Costs[resource] += cost;
				}
				++plan.Count;
				if(!affordable && mode == BuyMode::Max) break;
			}
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate economy: ") + error.what());
		}
		return plan;
	}

	std::expected<void, std::string> ManualSession::Buy(size_t actionIndex, BuyMode mode) {
		auto plan = Plan(actionIndex, mode);
		if(!plan) return std::unexpected(plan.error());
		if(!plan->Affordable) return {};
		// A purchase can finish the run, which ends the batch.
		for(size_t i = 0; i < plan->Count && !m_Stop; ++i) {
			auto bought = PerformAction(actionIndex);
			if(!bought) return std::unexpected(bought.error());
			if(!*bought) break;
		}
		return {};
	}

	std::expected<std::map<std::string, double>, std::string> ManualSession::IncomeRates() const {
		return IncomeRates(std::nullopt);
	}

	std::expected<std::map<std::string, double>, std::string> ManualSession::Score() const {
		auto balance = m_Options.Maximize == GE::TimeLimitMeasure::Balance;
		std::map<std::string, double> score;
		if(balance) {
			for(auto& [resource, target] : m_Options.Targets) score[resource] = m_State.Resources.GetBalance(resource);
			return score;
		}
		auto rates = IncomeRates();
		if(!rates) return std::unexpected(rates.error());
		if(m_Economy.Click && m_Options.Clicking == GE::ClickMode::Manual) {
			auto click = GE::EvaluateClick(m_Economy, m_State.ClickUpgrades, m_State.PrestigeLevel);
			if(!click) return std::unexpected(click.error());
			(*rates)[m_Economy.Click->OutputResource] += 3 * click->Income;
		}
		for(auto& [resource, target] : m_Options.Targets) score[resource] = rates->at(resource);
		return score;
	}

	std::expected<std::map<std::string, double>, std::string> ManualSession::PurchaseIncomeGain(size_t generatorIndex, size_t quantity) const {
		return PurchaseGain(generatorIndex, false, quantity);
	}

	std::expected<std::map<std::string, double>, std::string> ManualSession::PurchasePayoutGain(size_t generatorIndex, size_t quantity) const {
		return PurchaseGain(generatorIndex, true, quantity);
	}

	std::expected<std::map<std::string, double>, std::string> ManualSession::PurchaseGain(size_t generatorIndex, bool perPayout, size_t quantity) const {
		if(generatorIndex >= m_Economy.Generators.size()) return std::unexpected("Invalid generator index.");
		if(m_State.Generators[generatorIndex].Count > std::numeric_limits<size_t>::max() - quantity)
			return std::unexpected("Generator count is too large.");
		auto before = IncomeRates(std::nullopt, perPayout);
		if(!before) return std::unexpected(before.error());
		auto after = IncomeRates(generatorIndex, perPayout, quantity);
		if(!after) return std::unexpected(after.error());
		for(auto& [resource, rate] : *after) {
			rate -= before->at(resource);
			if(!std::isfinite(rate)) return std::unexpected("Income change must be finite.");
		}
		auto& generator = m_Economy.Generators[generatorIndex];
		if(!generator.Produces.empty()) {
			auto was = Production(generatorIndex, 0, perPayout);
			auto will = Production(generatorIndex, quantity, perPayout);
			if(!was) return std::unexpected(was.error());
			if(!will) return std::unexpected(will.error());
			(*after)[generator.Produces] = *will - *was;
		}
		return after;
	}

	std::expected<double, std::string> ManualSession::Production(size_t generatorIndex, size_t additional, bool perPayout) const {
		try {
			Math::VarMap vars;
			for(size_t i = 0; i < m_Economy.Generators.size(); ++i)
				vars[m_Economy.Generators[i].Name + "_Count"] = static_cast<f64>(m_State.Generators[i].Count + (i == generatorIndex ? additional : 0));
			auto& generator = m_Economy.Generators[generatorIndex];
			auto purchased = m_State.Generators[generatorIndex].Count + additional;
			auto owned = m_State.Generators[generatorIndex].Owned() + static_cast<double>(additional);
			if(owned <= 0) return 0.0;
			GE::SetCount(vars, generator, purchased);
			auto amount = generator.GetIncomePerPayout(vars, owned);
			auto interval = m_Economy.TimePerPayout(generator, vars);
			if(!std::isfinite(amount) || amount < 0 || interval <= ZeroTime) return std::unexpected("Invalid generator production.");
			return perPayout ? amount : amount * static_cast<f64>(OneSecond.count()) / interval.count();
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate economy: ") + error.what());
		}
	}

	std::expected<std::map<std::string, double>, std::string> ManualSession::IncomeRates(std::optional<size_t> purchase, bool perPayout, size_t quantity) const {
		try {
			auto count = [&](size_t i) { return m_State.Generators[i].Count + (purchase == i ? quantity : 0); };
			Math::VarMap vars;
			for(size_t i = 0; i < m_Economy.Generators.size(); ++i)
				vars[m_Economy.Generators[i].Name + "_Count"] = static_cast<f64>(count(i));
			std::map<std::string, double> rates;
			for(auto it = m_State.Resources.cbegin(); it != m_State.Resources.cend(); ++it) rates[it->first] = 0;
			for(const auto& [resource, target] : m_Options.Targets) rates.try_emplace(resource, 0);
			if(m_Economy.Click) {
				rates.try_emplace(m_Economy.Click->OutputResource, 0);
				rates.try_emplace(m_Economy.Click->CostResource, 0);
				if(m_Options.Clicking == GE::ClickMode::ThreePerSecond) {
					auto click = GE::EvaluateClick(m_Economy, m_State.ClickUpgrades, m_State.PrestigeLevel);
					if(!click) return std::unexpected(click.error());
					rates[m_Economy.Click->OutputResource] = 3 * click->Income;
					if(!std::isfinite(rates.at(m_Economy.Click->OutputResource))) return std::unexpected("Income rate must be finite.");
				}
			}
			for(size_t i = 0; i < m_Economy.Generators.size(); ++i) {
				auto& generator = m_Economy.Generators[i];
				if(!generator.Produces.empty()) continue;
				auto& rate = rates[generator.OutputResource];
				auto owned = static_cast<f64>(count(i)) + m_State.Generators[i].Produced;
				if(owned <= 0) continue;
				GE::SetCount(vars, generator, count(i));
				auto payout = generator.GetIncomePerPayout(vars, owned) * m_Economy.PrestigeMultiplier(m_State.PrestigeLevel);
				auto interval = m_Economy.TimePerPayout(generator, vars);
				if(!std::isfinite(payout) || payout < 0 || interval <= ZeroTime) return std::unexpected("Invalid generator production.");
				rate += perPayout ? payout : payout * static_cast<f64>(OneSecond.count()) / interval.count();
				if(!std::isfinite(rate)) return std::unexpected("Income rate must be finite.");
			}
			return rates;
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate economy: ") + error.what());
		}
	}

	std::expected<ManualSession::PayoutProgress, std::string> ManualSession::Payout(size_t generatorIndex) const {
		if(generatorIndex >= m_Economy.Generators.size()) return std::unexpected("Invalid generator index.");
		try {
			Math::VarMap vars;
			for(size_t i = 0; i < m_Economy.Generators.size(); ++i)
				GE::SetCount(vars, m_Economy.Generators[i], m_State.Generators[i].Count);
			auto interval = m_Economy.TimePerPayout(m_Economy.Generators[generatorIndex], vars);
			return PayoutProgress{m_State.Generators[generatorIndex].PayoutElapsed, interval};
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate economy: ") + error.what());
		}
	}

	ReplaySession::ReplaySession(ManualSession session, GE::EventSimulationResult result)
		: m_Session(std::move(session)), m_Actions(std::move(result.Actions)), m_End(result.Elapsed), m_Stop(result.Stop) {}

	std::expected<ReplaySession, std::string> ReplaySession::Create(GE::Economy economy, GE::SimulationState start, GE::SimulationOptions options, GE::EventSimulationResult result) {
		if(result.Stop == GE::SimulationStop::Cancelled || result.Elapsed < ZeroTime || result.Elapsed > options.TimeLimit)
			return std::unexpected("Invalid opponent run duration or stop reason.");
		auto previous = ZeroTime;
		for(const auto& action : result.Actions) {
			if(!economy.ValidAction(action.GeneratorIndex) || action.Elapsed < previous || action.Elapsed > result.Elapsed || action.Elapsed >= options.TimeLimit)
				return std::unexpected("Invalid opponent purchase sequence.");
			previous = action.Elapsed;
		}
		auto session = ManualSession::Create(std::move(economy), std::move(start), std::move(options), true);
		if(!session) return std::unexpected(session.error());
		return ReplaySession(std::move(*session), std::move(result));
	}

	std::expected<void, std::string> ReplaySession::Advance(BaseTime elapsed) {
		while(m_Next < m_Actions.size() && m_Actions[m_Next].Elapsed <= elapsed) {
			auto& action = m_Actions[m_Next];
			auto advanced = m_Session.Advance(action.Elapsed);
			if(!advanced) return std::unexpected(advanced.error());
			if(m_Session.Stop()) return std::unexpected("Opponent stopped before a recorded purchase.");
			auto purchased = action.GeneratorIndex == m_Session.State().Generators.size() ? m_Session.Prestige()
				: action.GeneratorIndex == m_Session.State().Generators.size() + 1 ? m_Session.UpgradeClick()
				: m_Session.Purchase(action.GeneratorIndex);
			if(!purchased) return std::unexpected(purchased.error());
			if(!*purchased) return std::unexpected("Opponent cannot afford a recorded purchase.");
			++m_Next;
		}
		auto advanced = m_Session.Advance(std::min(elapsed, m_End));
		if(!advanced) return std::unexpected(advanced.error());
		if(elapsed >= m_End && (m_Next != m_Actions.size() || m_Session.Elapsed() != m_End || m_Session.Stop() != m_Stop))
			return std::unexpected("Opponent replay does not match the saved run.");
		return {};
	}

	std::expected<std::map<std::string, double>, std::string> ManualSession::Costs(size_t generatorIndex) const {
		if(generatorIndex >= m_Economy.Generators.size()) return std::unexpected("Invalid generator index.");
		try {
			Math::VarMap vars;
			for(size_t i = 0; i < m_Economy.Generators.size(); ++i)
				vars[m_Economy.Generators[i].Name + "_Count"] = static_cast<f64>(m_State.Generators[i].Count);
			auto& generator = m_Economy.Generators[generatorIndex];
			GE::SetCount(vars, generator, m_State.Generators[generatorIndex].Count);
			std::map<std::string, double> costs;
			for(const auto& [resource, curve] : generator.Costs) {
				auto cost = curve.Evaluate(vars);
				if(!std::isfinite(cost) || cost < 0) return std::unexpected("Purchase costs must be finite and nonnegative.");
				costs.emplace(resource, cost);
			}
			return costs;
		} catch(const std::logic_error& error) {
			return std::unexpected(std::string("Cannot evaluate economy: ") + error.what());
		}
	}
}
