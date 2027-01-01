#pragma once

#include <EconomyTool/Diversity.h>
#include <EconomyTool/Fitness.h>
#include <EconomyTool/GrowthCurve.h>
#include <EconomyTool/Ui/ScenarioFiles.h>

#include <functional>

namespace EconomyTool {
	struct GenerationSettings {
		std::uint64_t Seed{0};
		int Starts{4}, Variations{8}, Keep{1}, Finalists{4};
		bool VaryIncome{false}, VaryCosts{true};
		double MutationPercent{10};
		GE::StrategyKind Strategy{GE::StrategyKind::ExtendedOpportunist};
		int LookaheadDepth{1};
		int MaxPasses{50}, StalledPasses{10}, OptimizerPasses{5};
		double SearchSeconds{60}, OptimizerSeconds{15};
		int Workers{0};
		int OptimizerRestarts{4};
		GE::HillClimbMode OptimizerMode{GE::HillClimbMode::GroupedPass};
		bool VaryShapes{false}, VaryIntervals{false};
		bool ShareIncomeFamily{true}, ShareCostFamily{true};
		double MinimumIntervalSeconds{0.1}, MaximumIntervalSeconds{10};
		// Rescales income with interval changes, so intervals only change pacing.
		bool PreservePayoutIncome{false};
		bool VaryThresholds{false};
		double MinimumThresholdMultiplier{2}, MaximumThresholdMultiplier{5};
		double ThresholdJitterPercent{15};
		bool GenerateCostThresholds{true};
		double MinimumCostThresholdMultiplier{2}, MaximumCostThresholdMultiplier{5};
		bool VaryPrestigeRequirement{false}, VaryPrestigeBonus{false};
		double MinimumFirstPrestige{10}, MaximumFirstPrestige{1000};
		double MinimumPrestigeGrowth{2}, MaximumPrestigeGrowth{100};
		double MinimumPrestigeBonus{0.5}, MaximumPrestigeBonus{3};
		bool VaryClickIncome{false}, VaryClickCosts{false};
		// Varies click curve families even when VaryShapes is off.
		bool VaryClickShapes{false};
		std::optional<double> TargetMatch;
		bool IntelligentFinalists{false};
		bool DeferredOptimization{true};
		// Time limit only: rescales all money so optimized runs end at the target amount. Requires deferred optimization.
		bool CalibrateTarget{false};
		// Minimum playthrough distance between selected candidates; zero removes only identical playthroughs.
		double MinimumDiversity{0.1};
		bool RequireClickPayback{false};
		// Magnitudes only: Starts particles, MaxPasses generations; curve families and other rules stay fixed.
		bool ParticleSwarm{false};
		// Symmetric magnitude bounds: 1/factor to factor times the supplied design.
		double SwarmBoundFactor{10};
		// First generator's income per second must stay below this, after any rescaling to the target.
		std::optional<double> MaximumOpeningIncome;
		// Seconds the first generator may take to earn back its first cost.
		std::optional<double> MaximumOpeningPayback;
		bool VariesPrestige() const { return VaryPrestigeRequirement || VaryPrestigeBonus; }
		bool operator==(const GenerationSettings&) const = default;
	};

	struct GenerationShape {
		GrowthFamily Family{GrowthFamily::Linear};
		double Parameter{1};
		bool operator==(const GenerationShape&) const = default;
	};

	struct CandidateTiming {
		double BenchmarkSeconds{}, OptimizationSeconds{}, TotalSeconds{};
	};

	struct GenerationCandidate {
		std::vector<double> Magnitudes;
		Ui::SimulationRun Source;
		std::optional<Ui::SimulationRun> Optimized;
		FitnessProfile Fitness;
		std::vector<std::optional<GenerationShape>> Shapes;
		std::vector<BaseTime> PayoutIntervals;
		std::string Scope;
		std::vector<double> ThresholdMultipliers;
		CandidateTiming Timing;
		PlaythroughProfile Profile;
		// Shared-tick speed bonus at each all-generator milestone.
		std::vector<double> TickSpeeds;
	};

	struct GenerationStage {
		size_t Started{}, Completed{}, Failed{}, Unfinished{};
		double WorkerSeconds{};
		void Add(const GenerationStage& other) {
			Started += other.Started; Completed += other.Completed; Failed += other.Failed; Unfinished += other.Unfinished;
			WorkerSeconds += other.WorkerSeconds;
		}
	};

	struct GenerationDiagnostics {
		GenerationStage Screening, Benchmark, Optimization, Finalization;
		size_t Forwarded{}, Duplicates{}, Filtered{}, TooSimilar{}, FinalizationQueued{};
		double WallSeconds{};
		double ScreeningWallSeconds{}, FinalizationWallSeconds{};
		GE::SolverProfile Solver;
	};

	struct GenerationResult {
		bool DeferredOptimization{};
		std::optional<double> BaselineScore;
		std::vector<GenerationCandidate> Candidates;
		size_t Passes{}, Evaluated{}, Rejected{};
		size_t Workers{1};
		size_t OptimizerEvaluations{}, OptimizerCompletedPasses{};
		std::string LastRejection;
		std::string Stop;
		GenerationDiagnostics Diagnostics;
		struct Evaluation {
			double Score{};
			CandidateTiming Timing;
		};
		std::vector<Evaluation> Evaluations;
	};

	struct GenerationProgress {
		size_t Passes{}, Evaluated{}, Rejected{}, Kept{};
		std::optional<double> BestScore;
		std::string LastRejection;
		GenerationDiagnostics Diagnostics;
		size_t Workers{1};
	};
	using GenerationProgressCallback = std::function<void(const GenerationProgress&)>;

	std::expected<void, std::string> ValidateGenerationSettings(const GenerationSettings& settings);
	// First click upgrade's payback at three clicks per second, relative to the fastest first generator purchase.
	double ClickPaybackRatio(const GE::Economy& economy);
	// Income per second of a single first generator, before prestige.
	double OpeningIncome(const GE::Economy& economy);
	// Seconds that income takes to cover the first generator's first cost; infinite when it can't.
	double OpeningPayback(const GE::Economy& economy);

	std::expected<GenerationResult, std::string> GenerateEconomies(const Ui::Scenario& scenario, const FitnessTargets& targets,
		const GenerationSettings& settings, std::stop_token token = {}, const GenerationProgressCallback& progress = {});

	struct SavedGenerationCandidate {
		std::optional<size_t> EconomyId, VariationId, ScenarioId, SourceRunId, OptimizedRunId;
	};
	void SaveGenerationCandidate(const std::filesystem::path& root, size_t economyId, const std::string& scenarioName,
		const GenerationCandidate& candidate, SavedGenerationCandidate& saved);

	class BackgroundGeneration {
	public:
		void Start(Ui::Scenario scenario, FitnessTargets targets, GenerationSettings settings);
		bool Running() const;
		void Cancel();
		std::optional<GenerationProgress> Progress() const;
		std::optional<std::expected<GenerationResult, std::string>> Poll();
		std::optional<std::expected<GenerationResult, std::string>> ShutDown();
	private:
		mutable std::mutex m_Mutex;
		std::optional<GenerationProgress> m_Progress;
		std::future<std::expected<GenerationResult, std::string>> m_Result;
		std::jthread m_Thread;
	};
}
