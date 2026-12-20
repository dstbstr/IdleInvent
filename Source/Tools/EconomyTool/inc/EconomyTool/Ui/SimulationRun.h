#pragma once

#include <GE/Simulation/EventSimulation.h>

#include <map>

namespace EconomyTool::Ui {
	struct GeneratorInput {
		int Count{0};
		double PayoutElapsedSeconds{0};
		bool operator==(const GeneratorInput&) const = default;
	};

	struct SimulationInputs {
		GE::SimulationGoal Goal{GE::SimulationGoal::TimeLimit};
		double TimeLimitSeconds{60};
		GE::StrategyKind Strategy{GE::StrategyKind::Greedy};
		std::uint64_t Seed{0};
		int MaxActions{1000};
		int MaxEvents{100000};
		std::map<std::string, double> Balances;
		std::vector<GeneratorInput> Generators;
		std::map<std::string, double> Targets;
	};

	struct SimulationRun {
		GE::Economy Economy;
		SimulationInputs Inputs;
		GE::SimulationOptions Options;
		GE::EventSimulationResult Result;
		bool Selected{true};
	};

	void ClearRunsIfSettingsChanged(const SimulationInputs& previous, const SimulationInputs& current, std::vector<SimulationRun>& runs);
	std::expected<SimulationRun, std::string> RunSimulation(GE::Economy economy, const SimulationInputs& inputs);
}
