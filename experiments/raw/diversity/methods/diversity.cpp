#include <EconomyTool/Diversity.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>

using namespace EconomyTool::Ui;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {
	constexpr size_t Components = static_cast<size_t>(EconomyTool::DiversityComponent::Count);
	constexpr std::array<const char*, Components> Names{"pacing", "mix", "duration", "income", "waits"};
	using Distances = std::array<double, Components + 1>; // last is the equal-weight mean
	using Profile = EconomyTool::PlaythroughProfile;

	Distances Distance(const Profile& left, const Profile& right) {
		Distances d{};
		auto components = EconomyTool::ComparePlaythroughs(left, right);
		for(size_t i = 0; i < Components; ++i) {
			d[i] = components[i];
			d[Components] += components[i] / Components;
		}
		return d;
	}
	Json ToJson(const Distances& d) {
		Json value{{"total", d[Components]}};
		for(size_t i = 0; i < Components; ++i) value[Names[i]] = d[i];
		return value;
	}

	Json Mean(const std::vector<Distances>& values) {
		Distances mean{};
		for(const auto& value : values)
			for(size_t i = 0; i < mean.size(); ++i) mean[i] += value[i] / values.size();
		auto result = ToJson(mean);
		result["count"] = values.size();
		return result;
	}

	Json Spread(const std::vector<std::pair<size_t, Profile>>& profiles) {
		if(profiles.size() < 2) return {{"candidates", profiles.size()}};
		std::vector<Distances> pairs;
		std::vector<std::pair<double, std::pair<size_t, size_t>>> totals;
		std::vector<double> nearest(profiles.size(), 1);
		for(size_t i = 0; i < profiles.size(); ++i)
			for(size_t j = i + 1; j < profiles.size(); ++j) {
				pairs.push_back(Distance(profiles[i].second, profiles[j].second));
				auto total = pairs.back()[Components];
				totals.push_back({total, {profiles[i].first, profiles[j].first}});
				nearest[i] = std::min(nearest[i], total);
				nearest[j] = std::min(nearest[j], total);
			}
		std::sort(totals.begin(), totals.end());
		double meanNearest = 0;
		for(auto value : nearest) meanNearest += value / nearest.size();
		auto pair = [](const auto& value) { return Json{{"distance", value.first}, {"a", value.second.first}, {"b", value.second.second}}; };
		return {{"candidates", profiles.size()}, {"mean", Mean(pairs)}, {"median", totals[totals.size() / 2].first},
			{"mean_nearest", meanNearest}, {"closest", pair(totals.front())}, {"farthest", pair(totals.back())}};
	}
}

int main(int argc, char** argv) {
	if(argc != 3) return 1;
	EconomyFiles files(argv[1]);
	ScenarioFiles base(argv[1]);
	Json sets = Json::array();
	std::vector<Distances> strategyNoise, humanGap, betweenEconomies;
	std::vector<Profile> timingProfiles;
	double summarizeSeconds = 0;
	size_t summarized = 0;
	auto summarize = [&](const SimulationRun& run) {
		auto started = Clock::now();
		auto profile = EconomyTool::SummarizePlaythrough(run);
		summarizeSeconds += std::chrono::duration<double>(Clock::now() - started).count();
		++summarized;
		return profile;
	};
	for(const auto& [id, entry] : files.List()) {
		auto variations = files.ListVariations(id);
		if(variations.size() < 2) continue;
		std::optional<SimulationInputs> reference;
		for(const auto& [scenarioId, scenario] : base.ListScenarios(id))
			if(scenario.Value && !reference) reference = scenario.Value->Inputs;
		std::vector<std::pair<size_t, Profile>> fresh, saved;
		Json errors = Json::array();
		for(const auto& [variation, unused] : variations) {
			try {
				ScenarioFiles store(argv[1], variation);
				auto scenarios = store.ListScenarios(id);
				for(const auto& [scenarioId, scenario] : scenarios)
					if(scenario.Value && !reference) reference = scenario.Value->Inputs;
				if(!reference) throw std::runtime_error("No scenario.");
				auto economy = files.Load(id, variation);
				auto inputs = *reference;
				inputs.Generators.resize(economy.Generators.size());
				inputs.Strategy = GE::StrategyKind::ExtendedOpportunist;
				auto run = RunSimulation(economy, inputs);
				if(!run) throw std::runtime_error(run.error());
				if(run->Result.Stop != GE::SimulationStop::ObjectiveReached) throw std::runtime_error("Objective not reached.");
				fresh.emplace_back(variation, summarize(*run));
				inputs.Strategy = GE::StrategyKind::Greedy;
				if(auto greedy = RunSimulation(economy, inputs); greedy && greedy->Result.Stop == GE::SimulationStop::ObjectiveReached)
					strategyNoise.push_back(Distance(fresh.back().second, summarize(*greedy)));

				std::optional<SimulationRun> best;
				std::vector<SimulationRun> humans;
				for(const auto& [scenarioId, scenario] : scenarios) {
					std::optional<SimulationRun> scenarioBest;
					std::vector<SimulationRun> scenarioHumans;
					for(auto& [runId, record] : store.ListRuns(id, scenarioId)) {
						if(!record.Value || record.Value->Result.Stop != GE::SimulationStop::ObjectiveReached) continue;
						if(record.Value->Human) scenarioHumans.push_back(*record.Value);
						else if(!scenarioBest || record.Value->Result.Elapsed < scenarioBest->Result.Elapsed) scenarioBest = *record.Value;
					}
					if(!best && scenarioBest) { best = std::move(scenarioBest); humans = std::move(scenarioHumans); }
				}
				if(best) {
					saved.emplace_back(variation, summarize(*best));
					for(const auto& human : humans) humanGap.push_back(Distance(saved.back().second, summarize(human)));
				}
			} catch(const std::exception& error) {
				errors.push_back({{"variation", variation}, {"error", error.what()}});
			}
		}
		if(!fresh.empty()) timingProfiles.push_back(fresh.front().second);
		for(const auto& [variation, profile] : fresh) timingProfiles.push_back(profile);
		sets.push_back({{"economy", id}, {"fresh", Spread(fresh)}, {"saved_best", Spread(saved)}, {"errors", errors}});
	}
	auto pairStarted = Clock::now();
	double checksum = 0;
	size_t pairCount = 0;
	for(size_t repeat = 0; repeat < 20; ++repeat)
		for(size_t i = 0; i < timingProfiles.size(); ++i)
			for(size_t j = i + 1; j < timingProfiles.size(); ++j, ++pairCount)
				checksum += Distance(timingProfiles[i], timingProfiles[j])[Components];
	auto pairSeconds = std::chrono::duration<double>(Clock::now() - pairStarted).count();
	std::ofstream(argv[2]) << Json{{"sets", sets},
		{"same_economy_greedy_vs_extended", Mean(strategyNoise)},
		{"same_economy_human_vs_saved_best", Mean(humanGap)},
		{"cost", {{"summaries", summarized}, {"microseconds_per_summary", summarizeSeconds * 1e6 / std::max<size_t>(1, summarized)},
			{"pairs", pairCount}, {"microseconds_per_pair", pairSeconds * 1e6 / std::max<size_t>(1, pairCount)}, {"checksum", checksum}}}}.dump(2) << '\n';
}
