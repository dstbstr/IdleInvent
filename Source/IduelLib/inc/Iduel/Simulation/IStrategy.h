#pragma once

#include "Iduel/Economy/Generator.h"
#include "Iduel/Simulation/Objective.h"

#include <optional>
#include <variant>

namespace Iduel {
    struct EconomyState;
    struct ParticipantState;

    struct StrategyContext {
        Objective Goal;
        BaseTime Elapsed;
    };

    struct Purchase {
        size_t GeneratorIndex{};
        size_t Count{ 1 };
    };

    struct IStrategy {
        virtual ~IStrategy() = default;
        IStrategy() = default;
        IStrategy(const IStrategy&) = delete;

        virtual std::optional<Purchase> ChoosePurchase(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) = 0;
        virtual std::string GetName() const = 0;
    };

    struct NoPurchasesStrategy : public IStrategy {
		std::optional<Purchase> ChoosePurchase(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) override {
			return std::nullopt;
		}
		std::string GetName() const override { return "No Purchases"; }
    };

    struct GreedyStrategy : public IStrategy {
		std::optional<Purchase> ChoosePurchase(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) override;

		std::string GetName() const override { return "Greedy"; }
	};

    struct SingleLookaheadStrategy : public IStrategy {
		std::optional<Purchase> ChoosePurchase(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) override;

		std::string GetName() const override { return "Single Lookahead"; }
    };

	struct RandomStrategy : public IStrategy {
		std::optional<Purchase> ChoosePurchase(const EconomyState& economy, const ParticipantState& participant, const StrategyContext& context) override;

		std::string GetName() const override { return "Random"; }
    private:
        size_t m_NextGenIndex{0};
	};
}