#include <EconomyTool/Fitness.h>
#include <GE/Economy/GeneratorMarshaller.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace {
	bool Completed(const EconomyTool::Ui::SimulationRun& run) {
		return run.Result.Stop == GE::SimulationStop::ObjectiveReached;
	}

	double Penalty(double value, const EconomyTool::FitnessTarget& target) {
		auto distance = value < target.Minimum ? target.Minimum - value : value > target.Maximum ? value - target.Maximum : 0;
		return distance == 0 ? 0 : 1 / (1 + target.PenaltyDistance / distance);
	}
}

namespace EconomyTool {
	bool IsOptimizationOf(const Ui::SimulationRun& optimized, const Ui::SimulationRun& source) {
		if(!optimized.HillClimb || source.HillClimb || !Ui::SameScenarioSettings(optimized.Inputs, source.Inputs)
			|| optimized.Inputs.Strategy != source.Inputs.Strategy || optimized.Inputs.Seed != source.Inputs.Seed
			|| optimized.Inputs.LookaheadDepth != source.Inputs.LookaheadDepth || optimized.Human.has_value() != source.Human.has_value()) return false;
		std::ostringstream economy, original;
		GE::SerializeGenerators(optimized.Economy, economy);
		GE::SerializeGenerators(source.Economy, original);
		if(economy.str() != original.str()) return false;
		if(optimized.Human && (optimized.Human->Purchases != source.Human->Purchases || optimized.Human->Elapsed != source.Human->Elapsed
			|| optimized.Human->Stop != source.Human->Stop)) return false;
		if(!optimized.HillClimb->SourceActions) return optimized.Human.has_value();
		auto& actions = *optimized.HillClimb->SourceActions;
		if(optimized.HillClimb->SourceElapsed != source.Result.Elapsed || actions.size() != source.Result.Actions.size()) return false;
		for(size_t i = 0; i < actions.size(); ++i)
			if(actions[i].GeneratorIndex != source.Result.Actions[i].GeneratorIndex || actions[i].Elapsed != source.Result.Actions[i].Elapsed) return false;
		return true;
	}

	std::optional<size_t> FindFitnessComparison(std::span<const Ui::SimulationRun> runs, size_t index) {
		auto& run = runs[index];
		if(run.Options.Goal == GE::SimulationGoal::TimeLimit) return std::nullopt;
		std::optional<size_t> comparison;
		for(size_t i = 0; i < runs.size(); ++i) {
			auto& candidate = runs[i];
			if(!Completed(candidate) || candidate.Result.Elapsed <= ZeroTime || run.Result.Elapsed <= ZeroTime) continue;
			if(!IsOptimizationOf(candidate, run) && !IsOptimizationOf(run, candidate)) continue;
			if(!comparison || (!run.HillClimb && candidate.Result.Elapsed < runs[*comparison].Result.Elapsed)) comparison = i;
		}
		return comparison;
	}

	std::expected<void, std::string> ValidateFitnessTargets(const FitnessTargets& targets) {
		std::array settings{targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain};
		double maxWeight = 0;
		for(auto& target : settings) {
			if(!std::isfinite(target.Minimum) || !std::isfinite(target.Maximum) || target.Minimum > target.Maximum
				|| !std::isfinite(target.Weight) || target.Weight < 0 || !std::isfinite(target.PenaltyDistance) || target.PenaltyDistance <= 0)
				return std::unexpected("Targets need finite ordered ranges, nonnegative weights, and positive penalty distances.");
			maxWeight = std::max(maxWeight, target.Weight);
		}
		if(maxWeight == 0) return std::unexpected("Give at least one measurement a positive weight.");
		if(targets.PurchaseWait.Minimum < 0 || targets.StreakLength.Minimum < 0 || targets.CompletionTime.Minimum < 0)
			return std::unexpected("Wait, streak and completion ranges must be nonnegative.");
		return {};
	}

	std::expected<FitnessProfile, std::string> EvaluateFitness(const Ui::SimulationRun& run, const FitnessTargets& targets,
		const Ui::SimulationRun* comparison) {
		auto valid = ValidateFitnessTargets(targets);
		if(!valid) return std::unexpected(valid.error());
		std::array settings{targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain};
		double maxWeight = 0;
		for(auto& target : settings) maxWeight = std::max(maxWeight, target.Weight);
		if(!Completed(run)) return std::unexpected("Run is incomplete; no fitness score.");
		if(run.Result.Elapsed < ZeroTime) return std::unexpected("Run has a negative elapsed time.");

		FitnessProfile profile{.Score = 0, .Measurements = {}, .Purchases = run.Result.Actions.size(), .LongestWait = 0, .LongestStreak = 0};
		auto& measures = profile.Measurements;
		double waitSum = 0, waitPenalty = 0, streakSum = 0, streakPenalty = 0;
		size_t streak = 0, streakCount = 0;
		std::optional<size_t> previousGenerator;
		auto previousTime = ZeroTime;
		auto recordRange = [](FitnessMeasurement& metric, double value) {
			metric.Minimum = metric.Minimum ? std::min(*metric.Minimum, value) : value;
			metric.Maximum = metric.Maximum ? std::max(*metric.Maximum, value) : value;
		};
		auto finishStreak = [&] {
			if(streak == 0) return;
			recordRange(measures[1], static_cast<double>(streak));
			streakSum += static_cast<double>(streak);
			streakPenalty += Penalty(static_cast<double>(streak), targets.StreakLength);
			profile.LongestStreak = std::max(profile.LongestStreak, streak);
			++streakCount;
		};
		for(auto& action : run.Result.Actions) {
			if(action.GeneratorIndex >= run.Economy.Generators.size() || action.Elapsed < previousTime || action.Elapsed > run.Result.Elapsed)
				return std::unexpected("Run contains an invalid generator index or purchase timestamp.");
			auto wait = std::chrono::duration<double>(action.Elapsed - previousTime).count();
			waitSum += wait;
			waitPenalty += Penalty(wait, targets.PurchaseWait);
			recordRange(measures[0], wait);
			profile.LongestWait = std::max(profile.LongestWait, wait);
			if(previousGenerator && previousGenerator != action.GeneratorIndex) { finishStreak(); streak = 0; }
			++streak;
			previousGenerator = action.GeneratorIndex;
			previousTime = action.Elapsed;
		}
		finishStreak();
		if(profile.Purchases > 0) {
			auto purchases = static_cast<double>(profile.Purchases);
			auto streaks = static_cast<double>(streakCount);
			measures[0].Value = waitSum / purchases;
			measures[0].Penalty = waitPenalty / purchases;
			measures[1].Value = streakSum / streaks;
			measures[1].Penalty = streakPenalty / streaks;
		}
		auto elapsed = std::chrono::duration<double>(run.Result.Elapsed).count();
		measures[2] = {elapsed, Penalty(elapsed, targets.CompletionTime), elapsed, elapsed};
		if(comparison) {
			if(!IsOptimizationOf(run, *comparison) && !IsOptimizationOf(*comparison, run))
				return std::unexpected("Optimization gain requires a linked source run and its hill-climb result.");
			if(!Completed(*comparison)) return std::unexpected("Comparison run is incomplete; no fitness score.");
			std::ostringstream economy, otherEconomy;
			GE::SerializeGenerators(run.Economy, economy);
			GE::SerializeGenerators(comparison->Economy, otherEconomy);
			if(!Ui::SameScenarioSettings(run.Inputs, comparison->Inputs) || economy.str() != otherEconomy.str())
				return std::unexpected("Comparison requires the same economy and scenario settings.");
			if(run.Options.Goal == GE::SimulationGoal::TimeLimit)
				return std::unexpected("Optimization gain needs a resource objective, not a fixed-duration run.");
			auto baseline = std::chrono::duration<double>(comparison->Result.Elapsed).count();
			if(elapsed <= 0 || baseline <= 0) return std::unexpected("Optimization gain requires positive completion times.");
			auto gain = IsOptimizationOf(run, *comparison) ? 100 * (baseline / elapsed - 1) : 100 * (elapsed / baseline - 1);
			if(!std::isfinite(gain)) return std::unexpected("Optimization gain is not finite.");
			measures[3] = {gain, Penalty(gain, targets.OptimizationGain), gain, gain};
		}
		double totalWeight = 0;
		for(size_t i = 0; i < settings.size(); ++i) {
			if(settings[i].Weight == 0) continue;
			if(!measures[i].Penalty) return std::unexpected(i == 3 ? "Select a comparison run or set optimization gain weight to zero."
				: "Run has no purchases; disable wait and streak weights to score completion time alone.");
			totalWeight += settings[i].Weight / maxWeight;
		}
		for(size_t i = 0; i < settings.size(); ++i) {
			auto& metric = measures[i];
			metric.WeightFraction = (settings[i].Weight / maxWeight) / totalWeight;
			if(metric.WeightFraction == 0) continue;
			metric.Contribution = metric.WeightFraction * (1 - *metric.Penalty);
			profile.Score += metric.Contribution;
		}
		profile.Score = std::clamp(profile.Score, 0.0, 1.0);
		return profile;
	}
}
