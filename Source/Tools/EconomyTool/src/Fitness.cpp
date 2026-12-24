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
	std::expected<double, std::string> EvaluateFitnessCurve(const GE::Curve& curve, size_t purchase) {
		try {
			auto value = curve.Evaluate({{"x", static_cast<double>(purchase)}});
			if(!std::isfinite(value) || value <= 0) return std::unexpected("Fitness curves must produce positive finite targets at purchase " + std::to_string(purchase) + ".");
			return value;
		} catch(const std::exception& error) {
			return std::unexpected("Fitness curve at purchase " + std::to_string(purchase) + ": " + error.what());
		}
	}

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

	std::optional<HumanTimeComparison> CompareHumanTime(const Ui::SimulationRun& run, std::span<const Ui::SimulationRun> benchmarks) {
		if(!run.Human || run.HillClimb || run.Human->Stop != GE::SimulationStop::ObjectiveReached
			|| run.Human->Elapsed <= ZeroTime || run.Inputs.Goal == GE::SimulationGoal::TimeLimit) return std::nullopt;
		std::ostringstream original;
		GE::SerializeGenerators(run.Economy, original);
		std::optional<BaseTime> best;
		for(auto& candidate : benchmarks) {
			if((candidate.Human && !candidate.HillClimb) || !Completed(candidate) || candidate.Result.Elapsed <= ZeroTime
				|| !Ui::SameScenarioSettings(run.Inputs, candidate.Inputs)) continue;
			std::ostringstream economy;
			GE::SerializeGenerators(candidate.Economy, economy);
			if(economy.str() != original.str()) continue;
			if(!best || candidate.Result.Elapsed < *best) best = candidate.Result.Elapsed;
		}
		if(!best) return std::nullopt;
		auto humanSeconds = std::chrono::duration<double>(run.Human->Elapsed).count();
		auto bestSeconds = std::chrono::duration<double>(*best).count();
		return HumanTimeComparison{humanSeconds, bestSeconds, 100 * bestSeconds / humanSeconds};
	}

	std::expected<void, std::string> ValidateFitnessTargets(const FitnessTargets& targets) {
		std::array settings{targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain, targets.FinalWait,
			targets.AcceleratingStretches, targets.MaximumWait, targets.ProgressionPhase};
		double maxWeight = 0;
		for(auto& target : settings) {
			if(!std::isfinite(target.Minimum) || !std::isfinite(target.Maximum) || target.Minimum > target.Maximum
				|| !std::isfinite(target.Weight) || target.Weight < 0 || !std::isfinite(target.PenaltyDistance) || target.PenaltyDistance <= 0)
				return std::unexpected("Targets need finite ordered ranges, nonnegative weights, and positive penalty distances.");
			maxWeight = std::max(maxWeight, target.Weight);
		}
		if(maxWeight == 0) return std::unexpected("Give at least one measurement a positive weight.");
		if(targets.FinalWaitUnits != FinalWaitUnit::Seconds && targets.FinalWaitUnits != FinalWaitUnit::CompletionPercent)
			return std::unexpected("Unknown final wait unit.");
		if(targets.PurchaseWait.Minimum < 0 || targets.StreakLength.Minimum < 0 || targets.CompletionTime.Minimum < 0 || targets.FinalWait.Minimum < 0)
			return std::unexpected("Wait, streak and completion ranges must be nonnegative.");
		if(targets.FinalWaitUnits == FinalWaitUnit::CompletionPercent && targets.FinalWait.Maximum > 100)
			return std::unexpected("Final wait percentage must be between zero and 100.");
		if(targets.AcceleratingStretches.Minimum < 0 || targets.AcceleratingStretches.Maximum > 100 || targets.MaximumWait.Minimum < 0)
			return std::unexpected("Accelerating stretches must be between zero and 100 percent; maximum wait must be nonnegative.");
		if(targets.ProgressionPhase.Minimum < 0)
			return std::unexpected("Progression phase shares must be nonnegative percentages of an equal share.");
		if(targets.CompletionTime.Curve || targets.OptimizationGain.Curve || targets.FinalWait.Curve ||
			targets.AcceleratingStretches.Curve || targets.MaximumWait.Curve || targets.ProgressionPhase.Curve)
			return std::unexpected("Only purchase waits and same-generator streaks support curve targets.");
		for(auto* target : {&targets.PurchaseWait, &targets.StreakLength}) {
			if(!target->Curve) continue;
			try {
				auto value = EvaluateFitnessCurve(GE::Curve{*target->Curve}, 1);
				if(!value) return std::unexpected(value.error());
			} catch(const std::exception& error) {
				return std::unexpected(std::string("Invalid fitness curve: ") + error.what());
			}
		}
		return {};
	}

	std::expected<FitnessProfile, std::string> EvaluateFitness(const Ui::SimulationRun& run, const FitnessTargets& targets,
		const Ui::SimulationRun* comparison) {
		auto valid = ValidateFitnessTargets(targets);
		if(!valid) return std::unexpected(valid.error());
		std::array settings{targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain, targets.FinalWait,
			targets.AcceleratingStretches, targets.MaximumWait, targets.ProgressionPhase};
		double maxWeight = 0;
		for(auto& target : settings) maxWeight = std::max(maxWeight, target.Weight);
		if(!Completed(run)) return std::unexpected("Run is incomplete; no fitness score.");
		if(run.Result.Elapsed < ZeroTime) return std::unexpected("Run has a negative elapsed time.");

		FitnessProfile profile{.Score = 0, .Measurements = {}, .Purchases = run.Result.Actions.size(), .LongestWait = 0, .LongestStreak = 0};
		auto& measures = profile.Measurements;
		double waitSum = 0, waitPenalty = 0, streakSum = 0, streakPenalty = 0;
		size_t streak = 0, streakCount = 0, purchase = 0, streakStart = 1;
		std::array<std::optional<GE::Curve>, 2> curves;
		std::array<double, 2> relativeErrors{};
		for(size_t i = 0; i < curves.size(); ++i)
			if(settings[i].Curve) curves[i].emplace(*settings[i].Curve);
		auto score = [&](size_t metric, double value, size_t index, size_t count) -> std::expected<double, std::string> {
			if(!curves[metric]) return Penalty(value, settings[metric]);
			auto expected = EvaluateFitnessCurve(*curves[metric], index);
			if(!expected) return std::unexpected(expected.error());
			auto samples = static_cast<double>(count);
			auto error = 100 * std::abs(value / *expected - 1);
			relativeErrors[metric] = std::hypot(relativeErrors[metric] * std::sqrt((samples - 1) / samples), error / std::sqrt(samples));
			return 0;
		};
		std::optional<size_t> previousGenerator;
		double previousWait = 0, acceleratingCredit = 0;
		size_t decreasing = 0;
		auto finishAcceleration = [&]() {
			auto length = static_cast<double>(decreasing);
			acceleratingCredit += length * length / (length + 1);
			decreasing = 0;
		};
		auto previousTime = ZeroTime;
		auto recordRange = [](FitnessMeasurement& metric, double value) {
			metric.Minimum = metric.Minimum ? std::min(*metric.Minimum, value) : value;
			metric.Maximum = metric.Maximum ? std::max(*metric.Maximum, value) : value;
		};
		auto finishStreak = [&]() -> std::expected<void, std::string> {
			if(streak == 0) return {};
			auto penalty = score(1, static_cast<double>(streak), streakStart, ++streakCount);
			if(!penalty) return std::unexpected(penalty.error());
			recordRange(measures[1], static_cast<double>(streak));
			streakSum += static_cast<double>(streak);
			streakPenalty += *penalty;
			profile.LongestStreak = std::max(profile.LongestStreak, streak);
			return {};
		};
		for(auto& action : run.Result.Actions) {
			if(action.GeneratorIndex >= run.Economy.Generators.size() || action.Elapsed < previousTime || action.Elapsed > run.Result.Elapsed)
				return std::unexpected("Run contains an invalid generator index or purchase timestamp.");
			auto wait = std::chrono::duration<double>(action.Elapsed - previousTime).count();
			if(previousGenerator == action.GeneratorIndex && wait < previousWait) ++decreasing;
			else finishAcceleration();
			previousWait = wait;
			++purchase;
			auto penalty = score(0, wait, purchase, purchase);
			if(!penalty) return std::unexpected(penalty.error());
			waitSum += wait;
			waitPenalty += *penalty;
			recordRange(measures[0], wait);
			profile.LongestWait = std::max(profile.LongestWait, wait);
			if(previousGenerator && previousGenerator != action.GeneratorIndex) {
				if(auto finished = finishStreak(); !finished) return std::unexpected(finished.error());
				streak = 0;
				streakStart = purchase;
			}
			++streak;
			previousGenerator = action.GeneratorIndex;
			previousTime = action.Elapsed;
		}
		if(auto finished = finishStreak(); !finished) return std::unexpected(finished.error());
		finishAcceleration();
		auto acceleration = profile.Purchases > 1 ? 100 * acceleratingCredit / static_cast<double>(profile.Purchases - 1) : 0;
		measures[5] = {acceleration, Penalty(acceleration, targets.AcceleratingStretches), acceleration, acceleration};
		if(profile.Purchases > 0) {
			auto purchases = static_cast<double>(profile.Purchases);
			auto streaks = static_cast<double>(streakCount);
			measures[0].Value = waitSum / purchases;
			measures[0].Penalty = waitPenalty / purchases;
			measures[1].Value = streakSum / streaks;
			measures[1].Penalty = streakPenalty / streaks;
			for(size_t i = 0; i < curves.size(); ++i)
				if(curves[i]) measures[i].Penalty = relativeErrors[i] == 0 ? 0 : 1 / (1 + settings[i].PenaltyDistance / relativeErrors[i]);
		}
		auto elapsed = std::chrono::duration<double>(run.Result.Elapsed).count();
		if(elapsed > 0 && !run.Economy.Generators.empty()) {
			auto count = run.Economy.Generators.size();
			profile.ProgressionPhaseShares.resize(count);
			size_t phase = 0;
			for(size_t i = 0; i < std::min(count, run.Inputs.Generators.size()); ++i)
				if(run.Inputs.Generators[i].Count > 0) phase = i;
			auto previous = ZeroTime;
			for(auto& action : run.Result.Actions) {
				if(action.GeneratorIndex >= count)
					return std::unexpected("Progression phase purchase references an unknown generator.");
				profile.ProgressionPhaseShares[phase] += std::chrono::duration<double>(action.Elapsed - previous).count();
				phase = std::max(phase, action.GeneratorIndex);
				previous = action.Elapsed;
			}
			profile.ProgressionPhaseShares[phase] += std::chrono::duration<double>(run.Result.Elapsed - previous).count();
			double phasePenalty = 0;
			for(auto& share : profile.ProgressionPhaseShares) {
				share = 100 * share / elapsed;
				auto relative = share * static_cast<double>(count);
				phasePenalty += Penalty(relative, targets.ProgressionPhase);
				recordRange(measures[7], relative);
			}
			measures[7].Value = 100;
			measures[7].Penalty = phasePenalty / static_cast<double>(count);
		}
		measures[2] = {elapsed, Penalty(elapsed, targets.CompletionTime), elapsed, elapsed};
		auto finalWait = std::chrono::duration<double>(run.Result.Elapsed - previousTime).count();
		auto maximumWait = std::max(profile.LongestWait, finalWait);
		measures[6] = {maximumWait, Penalty(maximumWait, targets.MaximumWait), maximumWait, maximumWait};
		if(targets.FinalWaitUnits == FinalWaitUnit::CompletionPercent) finalWait = elapsed == 0 ? 0 : 100 * (finalWait / elapsed);
		measures[4] = {finalWait, Penalty(finalWait, targets.FinalWait), finalWait, finalWait};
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
				: i == 7 ? "Progression phase scoring requires generators and positive elapsed time."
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
