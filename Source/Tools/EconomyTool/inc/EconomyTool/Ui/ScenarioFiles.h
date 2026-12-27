#pragma once

#include <EconomyTool/Ui/SaveOutcome.h>
#include <EconomyTool/Ui/SimulationRun.h>

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace EconomyTool::Ui {
	struct Scenario {
		std::string Name;
		GE::Economy Economy;
		SimulationInputs Inputs;
		bool LegacyPrestigeSnapshot{};
	};

	struct ScenarioEntry {
		std::optional<Scenario> Value;
		std::string Error;
	};

	struct SavedRunEntry {
		std::optional<SimulationRun> Value;
		std::string Error;
	};

	struct PlaytestFeedback {
		std::optional<double> Fun, PacingSatisfaction, Difficulty, PacingSpeed;
		std::string Participant, Notes;
		bool operator==(const PlaytestFeedback&) const = default;
	};

	struct PlaytestAssessment {
		size_t ScenarioId{}, RunId{};
		std::string RecordedAt;
		PlaytestFeedback Feedback;
		SimulationRun Run;
	};

	struct PlaytestAssessmentEntry {
		std::optional<PlaytestAssessment> Value;
		std::string Error;
	};

	class ScenarioFiles {
	public:
		explicit ScenarioFiles(std::filesystem::path root, std::optional<size_t> variation = {});
		std::map<size_t, ScenarioEntry> ListScenarios(size_t economyId) const;
		size_t CreateScenario(size_t economyId, const Scenario& scenario) const;
		SaveOutcome SaveScenario(size_t economyId, size_t scenarioId, const Scenario& scenario) const;
		void DeleteScenario(size_t economyId, size_t scenarioId) const;
		std::map<size_t, SavedRunEntry> ListRuns(size_t economyId, size_t scenarioId) const;
		size_t SaveRun(size_t economyId, size_t scenarioId, const SimulationRun& run) const;
		void DeleteRun(size_t economyId, size_t scenarioId, size_t runId) const;
		std::map<size_t, PlaytestAssessmentEntry> ListFeedback(size_t economyId) const;
		size_t SaveFeedback(size_t economyId, size_t scenarioId, size_t runId, const PlaytestFeedback& feedback) const;

	private:
		std::filesystem::path EconomyPath(size_t economyId) const;
		std::filesystem::path ScenarioPath(size_t economyId, size_t scenarioId) const;
		std::filesystem::path RunDirectory(size_t economyId, size_t scenarioId) const;

		std::filesystem::path m_Root;
		std::optional<size_t> m_Variation;
	};
}
