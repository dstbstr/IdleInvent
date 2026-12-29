#include <EconomyTool/Diversity.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>

namespace EconomyTool {
	PlaythroughProfile SummarizePlaythrough(const Ui::SimulationRun& run) {
		constexpr auto Bins = PlaythroughBins, Phases = PlaythroughPhases;
		PlaythroughProfile profile;
		const auto& result = run.Result;
		profile.Seconds = std::chrono::duration<double>(result.Elapsed).count();
		for(auto& phase : profile.Mix) phase.assign(run.Economy.Generators.size() + 2, 0);
		auto at = [&](auto elapsed) { return profile.Seconds > 0 ? std::clamp(std::chrono::duration<double>(elapsed).count() / profile.Seconds, 0.0, 1.0) : 0.0; };
		double previous = 0;
		auto wait = [&](double until) {
			for(size_t bin = 0; bin < Bins; ++bin)
				if(previous < (bin + 1.0) / Bins && until > static_cast<double>(bin) / Bins)
					profile.Waits[bin] = std::max(profile.Waits[bin], until - previous);
			previous = until;
		};
		for(const auto& action : result.Actions) {
			auto time = at(action.Elapsed);
			for(size_t bin = 0; bin < Bins; ++bin)
				if(time <= (bin + 1.0) / Bins) profile.Pacing[bin] += 1.0 / result.Actions.size();
			profile.Mix[std::min(Phases - 1, static_cast<size_t>(time * Phases))].at(action.GeneratorIndex) += 1;
			wait(time);
		}
		wait(1);
		for(auto& phase : profile.Mix) {
			auto total = std::accumulate(phase.begin(), phase.end(), 0.0);
			if(total > 0) for(auto& value : phase) value /= total;
		}
		size_t sample = 0;
		double income = 0;
		for(size_t bin = 0; bin < Bins; ++bin) {
			while(sample < result.Samples.size() && at(result.Samples[sample].Elapsed) <= (bin + 1.0) / Bins) {
				const auto& current = result.Samples[sample++];
				auto value = static_cast<double>(current.ResourceIncome);
				if(!run.Inputs.Targets.empty())
					if(auto found = current.Resources.find(run.Inputs.Targets.begin()->first); found != current.Resources.end())
						value = static_cast<double>(found->second.Income);
				income = std::log1p(std::max(0.0, value));
			}
			profile.Income[bin] = income;
		}
		auto peak = *std::max_element(profile.Income.begin(), profile.Income.end());
		if(peak > 0) for(auto& value : profile.Income) value /= peak;
		return profile;
	}

	DiversityComponents ComparePlaythroughs(const PlaythroughProfile& left, const PlaythroughProfile& right) {
		DiversityComponents components{};
		auto component = [&](DiversityComponent name) -> double& { return components[static_cast<size_t>(name)]; };
		for(size_t bin = 0; bin < PlaythroughBins; ++bin) {
			component(DiversityComponent::Pacing) += std::abs(left.Pacing[bin] - right.Pacing[bin]) / PlaythroughBins;
			component(DiversityComponent::Income) += std::abs(left.Income[bin] - right.Income[bin]) / PlaythroughBins;
			component(DiversityComponent::Waits) += std::abs(left.Waits[bin] - right.Waits[bin]) / PlaythroughBins;
		}
		for(size_t phase = 0; phase < PlaythroughPhases; ++phase)
			for(size_t kind = 0; kind < std::max(left.Mix[phase].size(), right.Mix[phase].size()); ++kind) {
				auto a = kind < left.Mix[phase].size() ? left.Mix[phase][kind] : 0;
				auto b = kind < right.Mix[phase].size() ? right.Mix[phase][kind] : 0;
				component(DiversityComponent::Mix) += std::abs(a - b) / (2 * PlaythroughPhases);
			}
		// Saturates when one run takes twice as long as the other.
		if(left.Seconds > 0 && right.Seconds > 0)
			component(DiversityComponent::Duration) = std::min(1.0, std::abs(std::log2(left.Seconds / right.Seconds)));
		return components;
	}

	double PlaythroughDistance(const PlaythroughProfile& left, const PlaythroughProfile& right) {
		auto components = ComparePlaythroughs(left, right);
		return std::accumulate(components.begin(), components.end(), 0.0) / components.size();
	}
}
