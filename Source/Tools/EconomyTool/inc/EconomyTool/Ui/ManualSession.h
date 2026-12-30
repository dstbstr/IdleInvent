#pragma once

#include <GE/Simulation/EventSimulation.h>

namespace EconomyTool::Ui {
	enum class BuyMode { One, Next, Max };
	struct PlaySettings {
		BuyMode Buying{BuyMode::Max};
		bool ShowIncomePerSecond{};
		bool operator==(const PlaySettings&) const = default;
	};
	struct BuyPlan {
		size_t Count{};
		std::map<std::string, double> Costs;
		bool Affordable{};
	};

	class ManualSession {
	public:
		static std::expected<ManualSession, std::string> Create(GE::Economy economy, GE::SimulationState start, GE::SimulationOptions options, bool automatedClicking = false);
		// Wall-play time must be monotonic; simulated time stops at the first limit or goal.
		std::expected<void, std::string> Advance(BaseTime totalElapsed);
		// Purchases occur at the current simulated time and fail after the session stops.
		std::expected<bool, std::string> Purchase(size_t generatorIndex);
		std::expected<bool, std::string> Prestige();
		std::expected<bool, std::string> Click();
		std::expected<bool, std::string> UpgradeClick();
		// Action indices are generators, then generator count + 1 for click upgrades.
		// Next buys up to the next milestone; Max buys all that's affordable, or shows the cost of one.
		std::expected<BuyPlan, std::string> Plan(size_t actionIndex, BuyMode mode) const;
		std::expected<void, std::string> Buy(size_t actionIndex, BuyMode mode);
		const GE::SimulationState& State() const { return m_State; }
		BaseTime Elapsed() const { return m_Elapsed; }
		std::optional<GE::SimulationStop> Stop() const { return m_Stop; }
		const std::vector<size_t>& Actions() const { return m_Actions; }
		size_t ClickCount() const { return m_ClickCount; }
		std::expected<std::map<std::string, double>, std::string> Costs(size_t generatorIndex) const;
		std::expected<std::map<std::string, double>, std::string> IncomeRates() const;
		// Current target amounts, counting income the way automated runs do (3 clicks per second).
		std::expected<std::map<std::string, double>, std::string> Score() const;
		struct PayoutProgress { BaseTime Elapsed; BaseTime Interval; };
		std::expected<PayoutProgress, std::string> Payout(size_t generatorIndex) const;
		std::expected<std::map<std::string, double>, std::string> PurchaseIncomeGain(size_t generatorIndex, size_t quantity = 1) const;
		// Change in the amounts paid by one payout of every generator.
		std::expected<std::map<std::string, double>, std::string> PurchasePayoutGain(size_t generatorIndex, size_t quantity = 1) const;

	private:
		std::expected<bool, std::string> PerformAction(size_t actionIndex);
		std::expected<std::map<std::string, double>, std::string> IncomeRates(std::optional<size_t> purchase, bool perPayout = false, size_t quantity = 1) const;
		std::expected<std::map<std::string, double>, std::string> PurchaseGain(size_t generatorIndex, bool perPayout, size_t quantity) const;
		// Output of one generator alone, with additional purchases.
		std::expected<double, std::string> Production(size_t generatorIndex, size_t additional, bool perPayout) const;
		ManualSession(GE::Economy economy, GE::SimulationState start, GE::SimulationOptions options);
		GE::Economy m_Economy;
		GE::SimulationState m_State;
		GE::SimulationOptions m_Options;
		BaseTime m_Elapsed{};
		BaseTime m_LastWallElapsed{};
		size_t m_Events{};
		std::optional<GE::SimulationStop> m_Stop;
		std::vector<size_t> m_Actions;
		size_t m_ClickCount{};
	};

	class ReplaySession {
	public:
		static std::expected<ReplaySession, std::string> Create(GE::Economy economy, GE::SimulationState start, GE::SimulationOptions options, GE::EventSimulationResult result);
		std::expected<void, std::string> Advance(BaseTime elapsed);
		const ManualSession& Session() const { return m_Session; }
		const std::vector<GE::SimulationAction>& Actions() const { return m_Actions; }
		size_t CompletedPurchases() const { return m_Next; }
	private:
		ReplaySession(ManualSession session, GE::EventSimulationResult result);
		ManualSession m_Session;
		std::vector<GE::SimulationAction> m_Actions;
		BaseTime m_End{};
		GE::SimulationStop m_Stop{};
		size_t m_Next{};
	};
}
