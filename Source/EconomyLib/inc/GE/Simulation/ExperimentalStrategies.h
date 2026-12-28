#pragma once

#include <GE/Simulation/EventSimulation.h>

namespace GE::Experimental {
	std::expected<EventSimulationResult, std::string> RunPrestigeThresholdOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, std::stop_token token = {});
	std::expected<EventSimulationResult, std::string> RunMilestoneOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, bool prestigeThreshold, std::stop_token token = {});
	std::expected<EventSimulationResult, std::string> RunMilestoneBundleOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, bool prestigeThreshold, std::stop_token token = {});
	std::expected<EventSimulationResult, std::string> RunExtendedBundleOpportunist(
		const Economy& economy, SimulationState state, const SimulationOptions& options, bool prestigeThreshold, std::stop_token token = {});
}
