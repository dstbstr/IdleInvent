#include <EconomyTool/Ui/SimulationRun.h>

#include <cmath>
#include <limits>

namespace EconomyTool::Ui {
	void ClearRunsIfSettingsChanged(const SimulationInputs& previous, const SimulationInputs& current, std::vector<SimulationRun>& runs) {
		if(previous.Goal != current.Goal || previous.TimeLimitSeconds != current.TimeLimitSeconds ||
			previous.MaxActions != current.MaxActions || previous.MaxEvents != current.MaxEvents ||
			previous.Balances != current.Balances || previous.Generators != current.Generators || previous.Targets != current.Targets)
			runs.clear();
	}

	std::expected<SimulationRun, std::string> RunSimulation(GE::Economy economy, const SimulationInputs& inputs) {
		if(inputs.Targets.empty()) return std::unexpected("Select at least one target resource.");
		if(inputs.MaxActions <= 0 || inputs.MaxEvents <= 0)
			return std::unexpected("Action and event limits must be positive.");
		if(inputs.Generators.size() != economy.Generators.size()) return std::unexpected("Starting state must include every generator.");
		if(inputs.MaxEvents > 1000000) return std::unexpected("The event limit cannot exceed 1,000,000 in the UI.");
		auto toTime = [](double seconds) -> std::expected<BaseTime, std::string> {
			auto milliseconds = seconds * static_cast<double>(OneSecond.count());
			if(!std::isfinite(milliseconds) || milliseconds < 0 || milliseconds >= static_cast<double>(std::numeric_limits<BaseTime::rep>::max()))
				return std::unexpected("Time must be finite, nonnegative, and within range.");
			return BaseTime{static_cast<BaseTime::rep>(milliseconds)};
		};
		auto time = toTime(inputs.TimeLimitSeconds);
		if(!time) return std::unexpected(time.error());
		GE::SimulationState start;
		for(const auto& generator : inputs.Generators) {
			if(generator.Count < 0) return std::unexpected("Generator counts must be nonnegative.");
			auto progress = toTime(generator.PayoutElapsedSeconds);
			if(!progress) return std::unexpected(progress.error());
			start.Generators.push_back({static_cast<size_t>(generator.Count), *progress});
		}
		for(const auto& [resource, value] : inputs.Balances) start.Resources.AddBalance(resource, value);
		GE::SimulationOptions options{.Goal = inputs.Goal, .TimeLimit = *time,
			.MaxActions = static_cast<size_t>(inputs.MaxActions), .MaxEvents = static_cast<size_t>(inputs.MaxEvents), .Targets = inputs.Targets};
		auto result = GE::RunEventSimulation(economy, std::move(start), options, inputs.Strategy, inputs.Seed);
		if(!result) return std::unexpected(result.error());
		return SimulationRun{.Economy = std::move(economy), .Inputs = inputs, .Options = std::move(options), .Result = std::move(*result)};
	}
}
