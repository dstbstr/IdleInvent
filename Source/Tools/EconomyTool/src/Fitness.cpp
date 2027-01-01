#include <EconomyTool/Fitness.h>
#include <GE/Economy/GeneratorMarshaller.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

namespace {
	bool Completed(const EconomyTool::Ui::SimulationRun& run) {
		return run.Result.Stop == GE::SimulationStop::ObjectiveReached;
	}

	double Penalty(double value, const EconomyTool::FitnessTarget& target) {
		auto distance = value < target.Minimum ? target.Minimum - value : value > target.Maximum ? value - target.Maximum : 0;
		return distance == 0 ? 0 : 1 / (1 + target.PenaltyDistance / distance);
	}

	// Falling short of the pace grows to a full penalty when nothing is bought.
	double PacePenalty(double rate, const EconomyTool::FitnessTarget& target) {
		auto shortfall = rate < target.Minimum ? 1 - rate / target.Minimum : 0;
		return std::max(shortfall, Penalty(rate, target));
	}

	struct WaitReplay : GE::SimulationStrategy {
		const GE::EventSimulationResult& Trace;
		BaseTime Forced{}, LongestForced{}, LongestStrategic{};

		explicit WaitReplay(const GE::EventSimulationResult& trace) : Trace(trace) {}

		std::expected<std::optional<size_t>, std::string> Choose(const GE::EventStrategyContext& context,
			std::span<const GE::PurchaseCandidate> candidates) override {
			auto last = context.Actions == Trace.Actions.size();
			auto end = last ? Trace.Elapsed : Trace.Actions[context.Actions].Elapsed;
			auto gap = end - context.Elapsed;
			if(gap < ZeroTime) return std::unexpected("Saved actions do not match replay timing.");
			auto forced = gap;
			for(auto& candidate : candidates)
				if(candidate.Wait) forced = std::min(forced, *candidate.Wait);
			Forced += forced;
			LongestForced = std::max(LongestForced, forced);
			LongestStrategic = std::max(LongestStrategic, gap - forced);
			if(last) return std::nullopt;
			return Trace.Actions[context.Actions].GeneratorIndex;
		}
	};

	std::optional<double> OpeningCost(const EconomyTool::Ui::SimulationRun& run) {
		auto cheapest = std::numeric_limits<double>::infinity();
		Math::VarMap vars{{"x", 0}};
		for(auto& generator : run.Economy.Generators) vars.emplace(generator.Name + "_Count", 0);
		for(auto& generator : run.Economy.Generators)
			for(auto& [resource, cost] : generator.Costs) cheapest = std::min(cheapest, cost.Evaluate(vars));
		auto power = std::log10(cheapest);
		if(run.Options.Goal == GE::SimulationGoal::TimeLimit && run.Inputs.Targets.size() == 1 && !run.Result.Samples.empty()) {
			auto& [resource, target] = *run.Inputs.Targets.begin();
			auto& resources = run.Result.Samples.back().Resources;
			auto final = resources.find(resource);
			if(final == resources.end()) return std::nullopt;
			power += std::log10(target) - std::log10(run.Options.Maximize == GE::TimeLimitMeasure::Balance ? final->second.Balance : final->second.Income);
		}
		return std::isfinite(power) ? std::optional{power} : std::nullopt;
	}

	auto Metrics(const EconomyTool::FitnessTargets& targets) {
		return std::array{targets.PurchaseWait, targets.StreakLength, targets.CompletionTime, targets.OptimizationGain, targets.FinalWait,
			targets.AcceleratingStretches, targets.MaximumWait, targets.ProgressionPhase, targets.PrestigeCount, targets.PrestigeCycle,
			targets.PurchaseRate, targets.ForcedWait, targets.StrategicWait, targets.OpeningClickShare, targets.LaterClickShare,
			targets.LateClickShare, targets.OpeningCost, targets.FinalTierUnlock};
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
			|| optimized.Human->Stop != source.Human->Stop || optimized.Human->ClickCount != source.Human->ClickCount)) return false;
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
		auto settings = Metrics(targets);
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
		if(targets.FinalTierUnlock.Minimum < 0 || targets.FinalTierUnlock.Maximum > 100)
			return std::unexpected("Final tier unlock targets must be between zero and 100 percent.");
		if(!std::isfinite(targets.EraGrowth) || targets.EraGrowth <= 0)
			return std::unexpected("Era growth must be positive and finite.");
		if(targets.MaximumWaitEraPercent && (!targets.EraCount || targets.MaximumWait.Maximum > 100))
			return std::unexpected("Era-relative maximum waits require explicit eras and a range between zero and 100 percent.");
		if(targets.PrestigeCount.Minimum < 0 || targets.PrestigeCount.Maximum != std::floor(targets.PrestigeCount.Maximum)
			|| targets.PrestigeCount.Minimum != std::floor(targets.PrestigeCount.Minimum))
			return std::unexpected("Prestige count targets must be nonnegative whole numbers.");
		if(targets.PrestigeCycle.Minimum < 0 || !std::isfinite(targets.PrestigeCycleGrowth) || targets.PrestigeCycleGrowth < 1)
			return std::unexpected("Cycle shares must be nonnegative and duration growth must be finite and at least 1.");
		if(targets.PurchaseRate.Minimum < 0 || targets.ForcedWait.Minimum < 0 || targets.StrategicWait.Minimum < 0)
			return std::unexpected("Purchase rate and wait ranges must be nonnegative.");
		if(!std::isfinite(targets.PurchaseRateSeconds) || targets.PurchaseRateSeconds <= 0)
			return std::unexpected("Purchase rate time unit must be positive.");
		for(auto& target : {targets.OpeningClickShare, targets.LaterClickShare, targets.LateClickShare})
			if(target.Minimum < 0 || target.Maximum > 100) return std::unexpected("Click income shares must be between zero and 100 percent.");
		if(targets.CompletionTime.Curve || targets.OptimizationGain.Curve || targets.FinalWait.Curve ||
			targets.AcceleratingStretches.Curve || targets.MaximumWait.Curve || targets.ProgressionPhase.Curve
			|| targets.PrestigeCount.Curve || targets.PrestigeCycle.Curve || targets.PurchaseRate.Curve || targets.ForcedWait.Curve || targets.StrategicWait.Curve
			|| targets.OpeningClickShare.Curve || targets.LaterClickShare.Curve || targets.LateClickShare.Curve || targets.OpeningCost.Curve
			|| targets.FinalTierUnlock.Curve)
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
		auto settings = Metrics(targets);
		double maxWeight = 0;
		for(auto& target : settings) maxWeight = std::max(maxWeight, target.Weight);
		if(!Completed(run)) return std::unexpected("Run is incomplete; no fitness score.");
		if(run.Result.Elapsed < ZeroTime) return std::unexpected("Run has a negative elapsed time.");

		FitnessProfile profile{.Score = 0, .Measurements = {}, .Purchases = 0, .LongestWait = 0, .LongestStreak = 0};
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
			if(!run.Economy.ValidAction(action.GeneratorIndex) || action.Elapsed < previousTime || action.Elapsed > run.Result.Elapsed)
				return std::unexpected("Run contains an invalid generator index or purchase timestamp.");
			auto wait = std::chrono::duration<double>(action.Elapsed - previousTime).count();
			profile.LongestWait = std::max(profile.LongestWait, wait);
			if(action.GeneratorIndex == run.Economy.Generators.size()) {
				if(auto finished = finishStreak(); !finished) return std::unexpected(finished.error());
				finishAcceleration();
				streak = 0;
				streakStart = purchase + 1;
				previousGenerator.reset();
				previousTime = action.Elapsed;
				continue;
			}
			++profile.Purchases;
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
			auto tier = run.Economy.Generators.size() - 1;
			if(targets.EraCount) {
				if(targets.EraFirstTier >= run.Economy.Generators.size() ||
					targets.EraCount >= run.Economy.Generators.size() - targets.EraFirstTier)
					return std::unexpected("Explicit eras require a following terminal tier in the economy.");
				tier = targets.EraFirstTier + targets.EraCount;
			}
			std::optional<double> unlock;
			for(size_t i = tier; i < run.Inputs.Generators.size(); ++i)
				if(run.Inputs.Generators[i].Count) { unlock = 0; break; }
			for(auto& action : run.Result.Actions)
				if(action.GeneratorIndex >= tier && action.GeneratorIndex < run.Economy.Generators.size()) {
					if(!unlock) unlock = std::chrono::duration<double>(action.Elapsed).count();
					break;
				}
			auto percent = unlock ? 100 * *unlock / elapsed : 100;
			measures[17] = {percent, unlock ? Penalty(percent, targets.FinalTierUnlock) : 1, percent, percent};
		}
		// The final save-up is scored by the wait metrics, so pace covers the time up to the last purchase.
		auto spending = 0.0;
		for(auto& action : run.Result.Actions)
			if(action.GeneratorIndex != run.Economy.Generators.size()) spending = std::chrono::duration<double>(action.Elapsed).count();
		if(spending > 0) {
			constexpr size_t Slices = 10;
			std::array<double, Slices> decisions{};
			std::map<size_t, BaseTime> clicked;
			for(auto& action : run.Result.Actions) {
				if(action.GeneratorIndex == run.Economy.Generators.size()) { clicked.clear(); continue; }
				// Buy Max covers everything one item allows, so count at most one click per item every two seconds.
				auto [last, first] = clicked.try_emplace(action.GeneratorIndex, action.Elapsed);
				if(!first && action.Elapsed - last->second < OneSecond * 2) continue;
				last->second = action.Elapsed;
				auto position = std::chrono::duration<double>(action.Elapsed).count() / spending;
				++decisions[std::min(Slices - 1, static_cast<size_t>(position * Slices))];
			}
			auto& metric = measures[10];
			metric.Value = metric.Penalty = 0;
			for(auto count : decisions) {
				auto rate = count * Slices * targets.PurchaseRateSeconds / spending;
				*metric.Value += rate / Slices;
				*metric.Penalty += PacePenalty(rate, targets.PurchaseRate) / Slices;
				recordRange(metric, rate);
			}
		} else if(elapsed > 0) measures[10] = {0.0, PacePenalty(0, targets.PurchaseRate), 0.0, 0.0};
		if(targets.OpeningClickShare.Weight || targets.LaterClickShare.Weight || targets.LateClickShare.Weight ||
			(run.Economy.Click && !run.Result.Samples.empty())) {
			if(run.Economy.Click && run.Options.Clicking != GE::ClickMode::ThreePerSecond)
				return std::unexpected("Click share scoring requires a normalized three-clicks-per-second run.");
			auto& samples = run.Result.Samples;
			if(samples.empty() || samples.front().Elapsed != ZeroTime || samples.back().Elapsed != run.Result.Elapsed)
				return std::unexpected("Click share scoring requires samples covering the full run.");
			auto initiallyLater = false;
			for(size_t i = 1; i < run.Inputs.Generators.size(); ++i)
				initiallyLater |= run.Inputs.Generators[i].Count > 0;
			bool later = initiallyLater;
			size_t action = 0, upgrades = 0, prestige = 0;
			double clickRate = 0;
			bool clickDirty = true;
			std::array<double, 2> sums{}, penalties{};
			auto lateStart = std::chrono::duration<double>(run.Result.Elapsed).count() * 2 / 3;
			double lateSum = 0, latePenalty = 0, lateSeconds = 0;
			for(size_t i = 0; i + 1 < samples.size(); ++i) {
				auto& sample = samples[i];
				auto duration = std::chrono::duration<double>(samples[i + 1].Elapsed - sample.Elapsed).count();
				if(duration < 0) return std::unexpected("Click share samples must have nondecreasing timestamps.");
				while(action < run.Result.Actions.size() && run.Result.Actions[action].Elapsed <= sample.Elapsed) {
					auto index = run.Result.Actions[action++].GeneratorIndex;
					if(index == run.Economy.Generators.size()) {
						++prestige;
						upgrades = 0;
						later = initiallyLater;
						clickDirty = true;
					} else if(index == run.Economy.Generators.size() + 1) {
						++upgrades;
						clickDirty = true;
					}
					else if(index > 0) later = true;
				}
				if(duration == 0) continue;
				double share = 0;
				if(run.Economy.Click) {
					if(clickDirty) {
						auto click = GE::EvaluateClick(run.Economy, upgrades, prestige);
						if(!click) return std::unexpected(click.error());
						clickRate = 3 * click->Income;
						clickDirty = false;
					}
					auto resource = sample.Resources.find(run.Economy.Click->OutputResource);
					if(resource == sample.Resources.end() || !std::isfinite(clickRate) || !std::isfinite(resource->second.Income) ||
						resource->second.Income <= 0 || clickRate > resource->second.Income * (1 + 1e-12))
						return std::unexpected("Click share samples must include normalized click income.");
					share = std::clamp(100 * (clickRate / resource->second.Income), 0.0, 100.0);
				}
				auto phase = later ? 1u : 0u;
				sums[phase] += share * duration;
				penalties[phase] += Penalty(share, settings[13 + phase]) * duration;
				profile.ClickPhaseSeconds[phase] += duration;
				recordRange(measures[13 + phase], share);
				auto late = std::chrono::duration<double>(samples[i + 1].Elapsed).count()
					- std::max(lateStart, std::chrono::duration<double>(sample.Elapsed).count());
				if(late <= 0) continue;
				lateSum += share * late;
				latePenalty += Penalty(share, settings[15]) * late;
				lateSeconds += late;
				recordRange(measures[15], share);
			}
			if(lateSeconds > 0) {
				measures[15].Value = lateSum / lateSeconds;
				measures[15].Penalty = latePenalty / lateSeconds;
			}
			for(size_t phase = 0; phase < 2; ++phase) {
				auto duration = profile.ClickPhaseSeconds[phase];
				if(duration == 0) continue;
				measures[13 + phase].Value = sums[phase] / duration;
				measures[13 + phase].Penalty = penalties[phase] / duration;
			}
		}
		if(targets.ForcedWait.Weight || targets.StrategicWait.Weight) {
			auto prepared = Ui::PrepareSimulation(run.Economy, run.Inputs);
			if(!prepared) return std::unexpected(prepared.error());
			WaitReplay waits(run.Result);
			auto replay = GE::RunEventSimulation(run.Economy, std::move(prepared->first), prepared->second, waits);
			if(!replay) return std::unexpected(replay.error());
			if(replay->Elapsed != run.Result.Elapsed || !std::ranges::equal(replay->Actions, run.Result.Actions, {}, &GE::SimulationAction::Elapsed, &GE::SimulationAction::Elapsed))
				return std::unexpected("Wait scoring requires a matching earliest-affordable replay.");
			auto seconds = [](BaseTime time) { return std::chrono::duration<double>(time).count(); };
			profile.ForcedSeconds = seconds(waits.Forced);
			profile.StrategicSeconds = seconds(run.Result.Elapsed - waits.Forced);
			auto forced = seconds(waits.LongestForced), strategic = seconds(waits.LongestStrategic);
			measures[11] = {forced, Penalty(forced, targets.ForcedWait), forced, forced};
			measures[12] = {strategic, Penalty(strategic, targets.StrategicWait), strategic, strategic};
		}
		auto cycleStart = ZeroTime;
		for(auto& action : run.Result.Actions) if(action.GeneratorIndex == run.Economy.Generators.size()) {
			profile.PrestigeCycleShares.push_back(std::chrono::duration<double>(action.Elapsed - cycleStart).count());
			cycleStart = action.Elapsed;
		}
		auto resets = static_cast<double>(profile.PrestigeCycleShares.size());
		measures[8] = {resets, Penalty(resets, targets.PrestigeCount), resets, resets};
		profile.PrestigeCycleShares.push_back(std::chrono::duration<double>(run.Result.Elapsed - cycleStart).count());
		if(elapsed > 0 && run.Economy.Prestige) {
			double cyclePenalty = 0, sum = 0, relativeSum = 0, weight = 1;
			auto count = profile.PrestigeCycleShares.size();
			profile.PrestigeCycleTargets.resize(count);
			for(size_t i = count; i > 0; --i) {
				profile.PrestigeCycleTargets[i - 1] = weight;
				sum += weight;
				weight /= targets.PrestigeCycleGrowth;
			}
			for(size_t i = 0; i < count; ++i) {
				auto& share = profile.PrestigeCycleShares[i];
				share = 100 * share / elapsed;
				auto& expected = profile.PrestigeCycleTargets[i];
				expected *= 100 / sum;
				auto relative = 100 * share / expected;
				if(!std::isfinite(relativeSum + relative)) return std::unexpected("Cycle growth is too large for this many resets.");
				relativeSum += relative;
				cyclePenalty += Penalty(relative, targets.PrestigeCycle);
				recordRange(measures[9], relative);
			}
			measures[9].Value = relativeSum / static_cast<double>(count);
			measures[9].Penalty = cyclePenalty / static_cast<double>(profile.PrestigeCycleShares.size());
		} else profile.PrestigeCycleShares.clear();
		if(targets.EraCount && elapsed > 0) {
			auto count = run.Economy.Generators.size();
			if(targets.EraFirstTier >= count || targets.EraCount >= count - targets.EraFirstTier)
				return std::unexpected("Explicit eras require a following terminal tier in the economy.");
			std::vector<double> unlocks(count, elapsed);
			std::vector<bool> reached(count);
			for(size_t i = 0; i < std::min(count, run.Inputs.Generators.size()); ++i)
				if(run.Inputs.Generators[i].Count) {
					for(size_t j = 0; j <= i; ++j) { unlocks[j] = 0; reached[j] = true; }
				}
			for(auto& action : run.Result.Actions) if(action.GeneratorIndex < count) {
				auto time = std::chrono::duration<double>(action.Elapsed).count();
				for(size_t i = 0; i <= action.GeneratorIndex; ++i)
					if(!reached[i]) { unlocks[i] = time; reached[i] = true; }
			}
			auto first = targets.EraFirstTier;
			auto span = unlocks[first + targets.EraCount] - unlocks[first];
			// Keep skipped or unreached eras in the denominator instead of rewarding fewer unlocks.
			if(span <= 0) span = elapsed;
			auto logGrowth = std::log(targets.EraGrowth);
			auto largest = std::max(0.0, static_cast<double>(targets.EraCount - 1) * logGrowth);
			double sum = 0;
			for(size_t i = 0; i < targets.EraCount; ++i) {
				auto weight = std::exp(static_cast<double>(i) * logGrowth - largest);
				profile.EraExpectedSeconds.push_back(weight);
				sum += weight;
			}
			double relativeSum = 0, phasePenalty = 0, maximumPercent = 0;
			for(size_t i = 0; i < targets.EraCount; ++i) {
				auto start = unlocks[first + i], end = unlocks[first + i + 1];
				auto& expected = profile.EraExpectedSeconds[i];
				expected *= span / sum;
				if(!std::isfinite(expected) || expected <= 0)
					return std::unexpected("Era growth is too extreme for this many eras.");
				auto actual = end - start;
				profile.EraActualSeconds.push_back(actual);
				profile.ProgressionPhaseShares.push_back(100 * actual / span);
				auto relative = 100 * actual / expected;
				if(!std::isfinite(relativeSum + relative))
					return std::unexpected("Era duration ratio is not finite.");
				relativeSum += relative;
				phasePenalty += reached[first + i + 1] ? Penalty(relative, targets.ProgressionPhase) : 1;
				recordRange(measures[7], relative);
				double previous = start, longest = 0;
				for(auto& action : run.Result.Actions) {
					auto time = std::chrono::duration<double>(action.Elapsed).count();
					if(time < start || time > end) continue;
					longest = std::max(longest, time - previous);
					previous = time;
				}
				longest = std::max(longest, end - previous);
				auto percent = 100 * longest / expected;
				if(!std::isfinite(percent)) return std::unexpected("Era wait ratio is not finite.");
				profile.EraMaximumWaitPercent.push_back(percent);
				maximumPercent = std::max(maximumPercent, percent);
			}
			measures[7].Value = relativeSum / static_cast<double>(targets.EraCount);
			measures[7].Penalty = phasePenalty / static_cast<double>(targets.EraCount);
			if(targets.MaximumWaitEraPercent)
				measures[6] = {maximumPercent, Penalty(maximumPercent, targets.MaximumWait), maximumPercent, maximumPercent};
		} else if(elapsed > 0 && !run.Economy.Generators.empty()) {
			auto count = run.Economy.Generators.size();
			profile.ProgressionPhaseShares.resize(count);
			size_t phase = 0;
			for(size_t i = 0; i < std::min(count, run.Inputs.Generators.size()); ++i)
				if(run.Inputs.Generators[i].Count > 0) phase = i;
			auto initialPhase = phase;
			auto previous = ZeroTime;
			for(auto& action : run.Result.Actions) {
				if(!run.Economy.ValidAction(action.GeneratorIndex))
					return std::unexpected("Progression phase purchase references an unknown generator.");
				profile.ProgressionPhaseShares[phase] += std::chrono::duration<double>(action.Elapsed - previous).count();
				if(action.GeneratorIndex == count) phase = initialPhase;
				else if(action.GeneratorIndex < count) phase = std::max(phase, action.GeneratorIndex);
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
		// Saving up at the end of a most-balance time box is deliberate; FinalWait judges it instead.
		auto saving = run.Options.Goal == GE::SimulationGoal::TimeLimit && run.Options.Maximize == GE::TimeLimitMeasure::Balance;
		// Only as much saving as FinalWait asks for is exempt, so runs that stop buying can't hide the stall.
		auto exempt = 0.0;
		if(saving) exempt = !targets.FinalWait.Weight ? finalWait : targets.FinalWaitUnits == FinalWaitUnit::CompletionPercent
			? elapsed * targets.FinalWait.Maximum / 100 : targets.FinalWait.Maximum;
		auto maximumWait = std::max(profile.LongestWait, finalWait - exempt);
		if(!targets.MaximumWaitEraPercent)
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
		if(targets.OpeningCost.Weight)
			if(auto opening = OpeningCost(run)) measures[16] = {*opening, Penalty(*opening, targets.OpeningCost), *opening, *opening};
		double totalWeight = 0;
		for(size_t i = 0; i < settings.size(); ++i) {
			if(settings[i].Weight == 0) continue;
			if(!measures[i].Penalty) return std::unexpected(i == 3 ? "Select a comparison run or set optimization gain weight to zero."
				: i == 7 ? "Progression phase scoring requires generators and positive elapsed time."
				: i == 9 ? "Prestige cycle scoring requires enabled prestige and positive elapsed time."
				: i == 10 ? "Purchase rate requires positive elapsed time."
				: i == 13 ? "Opening click share requires positive time before reaching a higher generator tier."
				: i == 14 ? "Post-opening click share requires positive time after reaching a higher generator tier."
				: i == 15 ? "Final-third click share requires positive elapsed time."
				: i == 16 ? "Opening cost requires a positive first generator cost and final amount."
				: i == 17 ? "Final tier unlock requires generators and positive elapsed time."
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
