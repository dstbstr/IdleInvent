#include <EconomyTool/Ui/Screens/Screens.h>
#include <EconomyTool/Fitness.h>
#include <EconomyTool/FitnessFiles.h>
#include <EconomyTool/Generation.h>
#include <EconomyTool/GenerationPresets.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ManualSession.h>
#include <EconomyTool/Ui/FormatAmount.h>
#include <EconomyTool/Ui/ThresholdProgress.h>
#include <EconomyTool/Ui/GenerationDiagnostics.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <EconomyTool/Ui/PlaylistFiles.h>
#include <EconomyTool/Ui/SimulationRun.h>

#include <GE/Economy/GeneratorMarshaller.h>
#include <DesignPatterns/ServiceLocator.h>
#include <Platform/Platform.h>
#include <Ui/Widgets/DotSlider.h>
#include <imgui.h>
#include <EconomyTool/Ui/FitnessRadar.h>
#include <implot.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
	using namespace EconomyTool::Ui;

	const char* ActionName(const GE::Economy& economy, size_t index) {
		if(index == economy.Generators.size()) return "Prestige";
		if(index == economy.Generators.size() + 1) return "Click upgrade";
		return economy.Generators.at(index).Name.c_str();
	}

	void RenderThresholdProgress(const char* label, std::span<const GE::CurveThreshold> thresholds, double owned, bool& shown, float height) {
		auto next = NextThresholdProgress(thresholds, owned);
		if(!next) return;
		if(shown) ImGui::SameLine();
		shown = true;
		ImGui::ProgressBar(static_cast<float>(next->Fraction), ImVec2{120, height}, "");
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s: %.0f/%d (x%.3g)", label, owned, next->Next, next->Multiplier);
	}

	void RenderMilestone(const std::string& label, double fraction) {
		ImGui::ProgressBar(static_cast<float>(fraction), ImVec2{120, 0}, "");
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", label.c_str());
	}

	void RenderClickMilestones(const GE::ClickRule& click, double level) {
		auto income = NextThresholdProgress(click.IncomeThresholds, level);
		auto cost = NextThresholdProgress(click.CostThresholds, level);
		auto render = [&](const ThresholdProgress& next, const std::string& effect) {
			RenderMilestone(std::format("Click milestone {:.0f}/{} ({})", level, next.Next, effect), next.Fraction);
		};
		if(income && cost && income->Next == cost->Next)
			render(*income, std::format("income x{:.3g}, upgrade cost x{:.3g}", income->Multiplier, cost->Multiplier));
		else {
			if(income) render(*income, std::format("income x{:.3g}", income->Multiplier));
			if(income && cost) ImGui::SameLine();
			if(cost) render(*cost, std::format("upgrade cost x{:.3g}", cost->Multiplier));
		}
	}

	void RenderGlobalMilestone(std::span<const GE::Generator> generators, double minimumOwned) {
		auto next = NextGlobalMilestone(generators, minimumOwned);
		if(!next) return;
		std::string effect;
		auto add = [&](const char* name, double minimum, double maximum) {
			if(minimum == 1 && maximum == 1) return;
			if(!effect.empty()) effect += ", ";
			effect += minimum == maximum ? std::format("{} x{:.3g}", name, minimum) : std::format("{} x{:.3g}-{:.3g}", name, minimum, maximum);
		};
		add("income", next->MinIncome, next->MaxIncome);
		add("speed", next->MinSpeed, next->MaxSpeed);
		RenderMilestone(std::format("All generators {:.0f}/{} ({})\nApplies once every generator type owns at least {}.", minimumOwned, next->Next, effect, next->Next), next->Fraction);
	}

	struct Workspace {
		EconomyFiles Files{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies"};
		ScenarioFiles ScenarioStore{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies"};
		std::map<size_t, EconomyEntry> Saved;
		std::optional<size_t> Selected;
		std::map<size_t, EconomyEntry> Variations;
		std::optional<size_t> Variation;
		std::optional<GE::Economy> Economy;
		std::map<size_t, ScenarioEntry> Scenarios;
		std::optional<size_t> SelectedScenario;
		std::optional<Scenario> SavedScenario;
		std::optional<size_t> PendingDeleteScenario;
		bool CreatingScenario{false};
		std::string ScenarioName;
		SimulationInputs Inputs;
		std::vector<SimulationRun> Runs;
		std::vector<std::optional<size_t>> RunIds;
		std::map<size_t, std::string> UnreadableRuns;
		std::optional<size_t> PendingDeleteRun;
		std::optional<size_t> PendingDeleteUnreadableRun;
		std::map<size_t, PlaytestAssessmentEntry> Feedback;
		std::optional<size_t> FeedbackRun;
		std::optional<EconomyTool::HumanTimeComparison> FeedbackTime;
		PlaytestFeedback FeedbackDraft;
		std::string FeedbackError;
		bool OpenFeedback{false};
		std::optional<size_t> FeedbackAssessment;
		PlaylistFiles PlaylistStore{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies"};
		std::vector<PlaylistItem> Playlist;
		std::map<size_t, std::string> PlaylistLabels;
		std::string PlaylistError;
		bool CompletedPlaylist{false};
		PlaySettings Play;
		bool PlaylistsLoaded{false}, PlaylistsLoadAttempted{false};
		std::optional<PlaylistSource> ManualPlaylist;
		std::string Error;
		std::string Status;
		BackgroundSimulation Worker;
		std::chrono::steady_clock::time_point Started;
		std::optional<ManualSession> Manual;
		std::optional<size_t> OpponentSelection;
		std::optional<ReplaySession> Opponent;
		std::string OpponentLabel;
		std::chrono::steady_clock::time_point ManualStarted;
		bool ManualFinished{false};
		bool ManualReplaying{false};
		int HillClimbBatchSize{static_cast<int>(GE::HillClimbExecution{}.BatchSize)};
		int OptimizerChoice{2}, OptimizerPasses{0};
		int OptimizerRestarts{0};
		std::uint64_t OptimizerSeed{0};
		bool ObjectiveLogScale{false};
		bool PacingLogScale{false};
		bool RunCompleted{false};
		EconomyTool::FitnessTargets FitnessSettings;
		EconomyTool::FitnessFiles FitnessStore{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "fitness_profiles.json"};
		std::map<std::string, EconomyTool::FitnessTargets> FitnessProfiles;
		std::string FitnessName;
		std::string SavedFitnessName;
		EconomyTool::FitnessTargets SavedFitnessSettings;
		std::string FitnessError;
		bool FitnessLoaded{false};
		bool FitnessLoadAttempted{false};
		std::optional<size_t> FitnessRun;
		std::optional<size_t> FitnessComparison;
		EconomyTool::BackgroundGeneration GenerationWorker;
		std::optional<EconomyTool::GenerationResult> Generated;
		std::vector<EconomyTool::SavedGenerationCandidate> GeneratedIds;
		std::vector<std::string> GenerationSaveErrors;
		std::string GenerationScenarioName;
		std::optional<size_t> GenerationEconomyId;
		std::string GenerationError;
	};

	Workspace& GetWorkspace() {
		static Workspace state;
		return state;
	}

	void Refresh(Workspace& state) {
		try {
			state.Saved = state.Files.List();
			if(state.Selected) state.Variations = state.Files.ListVariations(*state.Selected);
			state.Error.clear();
		} catch(const std::exception& error) { state.Error = error.what(); }
	}

	bool HasUnsavedRuns(const Workspace& state) {
		return std::any_of(state.RunIds.begin(), state.RunIds.end(), [](const auto& id) { return !id; });
	}

	bool ScenarioDirty(const Workspace& state) {
		return state.CreatingScenario || (state.SavedScenario && (state.ScenarioName != state.SavedScenario->Name ||
			!SameScenarioSettings(state.Inputs, state.SavedScenario->Inputs)));
	}

	void ResetScenario(Workspace& state) {
		if(state.Economy && state.SavedScenario && state.SavedScenario->LegacyPrestigeSnapshot) state.Economy->Prestige.reset();
		state.SelectedScenario.reset();
		state.SavedScenario.reset();
		state.CreatingScenario = false;
		state.ScenarioName.clear();
		state.Inputs = {};
		state.Runs.clear();
		state.RunIds.clear();
		state.UnreadableRuns.clear();
		state.FitnessRun.reset();
		state.FitnessComparison.reset();
		state.OpponentSelection.reset();
		state.Opponent.reset();
		state.RunCompleted = false;
		state.FeedbackRun.reset();
		state.FeedbackDraft = {};
		state.OpenFeedback = false;
		state.FeedbackAssessment.reset();
		state.CompletedPlaylist = false;
	}

	bool Load(Workspace& state, size_t id, std::optional<size_t> variation = {}) {
		try {
			auto economy = state.Files.Load(id, variation);
			auto variations = state.Files.ListVariations(id);
			auto root = ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies";
			ScenarioFiles store(root, variation);
			auto scenarios = store.ListScenarios(id);
			auto feedback = store.ListFeedback(id);
			ResetScenario(state);
			state.Economy = std::move(economy);
			state.Scenarios = std::move(scenarios);
			state.ScenarioStore = std::move(store);
			state.Feedback = std::move(feedback);
			state.FeedbackError.clear();
			state.Selected = id;
			state.Variation = variation;
			state.Variations = std::move(variations);
			state.Error.clear();
			return true;
		} catch(const std::exception& error) { state.Error = error.what(); return false; }
	}

	bool LoadScenario(Workspace& state, size_t id) {
		try {
			auto& entry = state.Scenarios.at(id);
			if(!entry.Value) throw std::runtime_error("Cannot load scenario: " + entry.Error);
			std::ostringstream current, snapshot;
			auto economy = *state.Economy;
			if(state.SavedScenario && state.SavedScenario->LegacyPrestigeSnapshot) economy.Prestige.reset();
			if(entry.Value->LegacyPrestigeSnapshot && !economy.Prestige) economy.Prestige = entry.Value->Economy.Prestige;
			GE::SerializeGenerators(economy, current);
			GE::SerializeGenerators(entry.Value->Economy, snapshot);
			if(current.str() != snapshot.str()) throw std::runtime_error("Scenario economy no longer matches the saved economy.");
			auto savedRuns = state.ScenarioStore.ListRuns(*state.Selected, id);
			std::vector<SimulationRun> runs;
			std::vector<std::optional<size_t>> ids;
			std::map<size_t, std::string> errors;
			for(auto& [runId, saved] : savedRuns) {
				if(saved.Value) { runs.push_back(std::move(*saved.Value)); ids.push_back(runId); }
				else errors.emplace(runId, saved.Error);
			}
			state.SelectedScenario = id;
			state.Economy = std::move(economy);
			state.SavedScenario = *entry.Value;
			state.CreatingScenario = false;
			state.ScenarioName = entry.Value->Name;
			state.Inputs = entry.Value->Inputs;
			state.Runs = std::move(runs);
			state.RunIds = std::move(ids);
			state.UnreadableRuns = std::move(errors);
			state.FitnessRun.reset();
			state.FitnessComparison.reset();
			state.OpponentSelection.reset();
			state.Opponent.reset();
			state.RunCompleted = false;
			state.CompletedPlaylist = false;
			state.Error.clear();
			return true;
		} catch(const std::exception& error) { state.Error = error.what(); return false; }
	}

	void NewScenario(Workspace& state) {
		ResetScenario(state);
		state.CreatingScenario = true;
		state.ScenarioName = "New scenario";
		state.Inputs.Generators.resize(state.Economy->Generators.size());
		for(const auto& generator : state.Economy->Generators) {
			if(!generator.OutputResource.empty()) state.Inputs.Balances[generator.OutputResource] = 0;
			for(const auto& [resource, curve] : generator.Costs) if(!resource.empty()) state.Inputs.Balances[resource] = 0;
		}
	}

	void SaveScenario(Workspace& state) {
		try {
			if(state.ScenarioName.empty()) throw std::runtime_error("Enter a scenario name.");
			Scenario scenario{state.ScenarioName, *state.Economy, state.Inputs};
			scenario.LegacyPrestigeSnapshot = state.SavedScenario && state.SavedScenario->LegacyPrestigeSnapshot;
			auto changed = state.SavedScenario && !SameScenarioSettings(state.SavedScenario->Inputs, state.Inputs);
			auto id = state.SelectedScenario;
			std::string warning;
			if(id) {
				auto outcome = state.ScenarioStore.SaveScenario(*state.Selected, *id, scenario);
				if(!outcome.Committed) throw std::runtime_error("Scenario save did not commit.");
				warning = std::move(outcome.Warning);
			} else id = state.ScenarioStore.CreateScenario(*state.Selected, scenario);
			state.SelectedScenario = id;
			state.CreatingScenario = false;
			state.Scenarios[*id] = ScenarioEntry{.Value = scenario};
			state.SavedScenario = std::move(scenario);
			if(changed) {
				state.Runs.clear();
				state.RunIds.clear();
				state.UnreadableRuns.clear();
				state.FitnessRun.reset();
				state.FitnessComparison.reset();
				state.OpponentSelection.reset();
			}
			state.Error = std::move(warning);
		} catch(const std::exception& error) { state.Error = error.what(); }
	}

	void BeginFeedback(Workspace& state, size_t index) {
		state.FeedbackRun = index;
		std::vector<SimulationRun> benchmarks;
		for(size_t i = 0; i < state.Runs.size(); ++i)
			if(state.RunIds[i]) benchmarks.push_back(state.Runs[i]);
		state.FeedbackTime = EconomyTool::CompareHumanTime(state.Runs[index], benchmarks);
		state.FeedbackDraft = {0.5, 0.5, 0.5, 0.5};
		state.FeedbackError.clear();
		state.OpenFeedback = true;
		state.FeedbackAssessment.reset();
	}

	void RefreshPlaylists(Workspace& state) {
		state.PlaylistsLoadAttempted = true;
		try {
			auto lists = state.PlaylistStore.Load();
			std::map<size_t, std::string> labels;
			for(auto& item : lists) {
				try {
					auto scenario = state.PlaylistStore.Resolve(item.Target);
					labels[item.Id] = scenario.Economy.Name + " / " + scenario.Name;
				} catch(const std::exception& error) { labels[item.Id] = std::string("Unavailable: ") + error.what(); }
			}
			state.Playlist = std::move(lists);
			state.PlaylistLabels = std::move(labels);
			state.PlaylistsLoaded = true;
			state.PlaylistError.clear();
		} catch(const std::exception& error) {
			state.PlaylistError = error.what();
			state.PlaylistsLoaded = false;
		}
	}

	void RefreshFeedback(Workspace& state) {
		try {
			state.Feedback = state.ScenarioStore.ListFeedback(*state.Selected);
			state.FeedbackError.clear();
		} catch(const std::exception& error) { state.FeedbackError = error.what(); }
	}

	void StartPlaylist(Workspace& state) {
		try {
			if(state.Worker.Running() || state.GenerationWorker.Running() || state.Manual || state.FeedbackRun ||
				ScenarioDirty(state) || HasUnsavedRuns(state) || Screens::Generators::HasUnsavedChanges())
				throw std::invalid_argument("Finish the current activity and save or discard edits before starting a playlist.");
			auto lists = state.PlaylistStore.Load();
			if(lists.empty()) throw std::invalid_argument("Playlist is empty.");
			auto item = lists.front();
			auto progress = state.PlaylistStore.Progress(item);
			if(progress.AssessmentId) {
				if(Load(state, item.Target.EconomyId, item.Target.VariationId)) {
					LoadScenario(state, item.Target.ScenarioId);
					Screens::Generators::SelectEconomy(item.Target.EconomyId, item.Target.VariationId);
				}
				state.PlaylistStore.Complete(item.Id, *progress.AssessmentId);
				state.CompletedPlaylist = true;
				RefreshPlaylists(state);
				state.Status = "Recovered the saved assessment; the completed item has been removed.";
				return;
			}
			if(!Load(state, item.Target.EconomyId, item.Target.VariationId) || !LoadScenario(state, item.Target.ScenarioId))
				throw std::runtime_error(state.Error);
			if(!Screens::Generators::SelectEconomy(item.Target.EconomyId, item.Target.VariationId))
				throw std::runtime_error("Could not select the playlist economy.");
			state.CompletedPlaylist = false;
			if(progress.RunId) {
				auto run = std::find(state.RunIds.begin(), state.RunIds.end(), progress.RunId);
				if(run == state.RunIds.end()) throw std::runtime_error("Playlist human run could not be loaded.");
				BeginFeedback(state, static_cast<size_t>(run - state.RunIds.begin()));
				Screens::SetActive(Screen::Run);
				state.Status = "The human run is already saved. Rate it to complete this item.";
			} else {
				auto prepared = PrepareSimulation(*state.Economy, state.Inputs);
				if(!prepared) throw std::invalid_argument(prepared.error());
				auto session = ManualSession::Create(*state.Economy, prepared->first, prepared->second);
				if(!session) throw std::invalid_argument(session.error());
				auto started = state.PlaylistStore.Begin();
				if(started.Id != item.Id) throw std::runtime_error("Playlist changed; refresh and try again.");
				state.ManualPlaylist = PlaylistSource{"Playlist", item.Id};
				state.Manual = std::move(*session);
				state.ManualStarted = std::chrono::steady_clock::now();
				state.ManualFinished = false;
				state.RunCompleted = false;
				state.Error.clear();
				state.Status.clear();
				Screens::SetActive(Screen::Run);
			}
			RefreshPlaylists(state);
		} catch(const std::exception& error) { state.PlaylistError = error.what(); }
	}

	void RenderPlaylistCompletion(Workspace& state) {
		if(!state.CompletedPlaylist) return;
		ImGui::SeparatorText("Playlist item complete");
		ImGui::TextUnformatted("Run and feedback saved.");
		ImGui::BeginDisabled(state.Playlist.empty() || Screens::Simulation::Running() || ScenarioDirty(state)
			|| HasUnsavedRuns(state) || Screens::Generators::HasUnsavedChanges());
		if(ImGui::Button("Next game")) StartPlaylist(state);
		ImGui::EndDisabled();
		ImGui::SameLine();
		if(ImGui::Button("View playlist")) Screens::SetActive(Screen::Playlists);
		if(state.Playlist.empty()) ImGui::TextDisabled("Playlist complete.");
		if(!state.PlaylistError.empty()) ImGui::TextWrapped("%s", state.PlaylistError.c_str());
	}

	bool SubmitFeedback(Workspace& state) {
		try {
			auto index = state.FeedbackRun.value();
			if(!state.FeedbackAssessment)
				state.FeedbackAssessment = state.ScenarioStore.SaveFeedback(*state.Selected, *state.SelectedScenario, state.RunIds.at(index).value(), state.FeedbackDraft);
			auto id = *state.FeedbackAssessment;
			auto& human = state.Runs.at(index).Human;
			if(human && human->Playlist) {
				auto& source = *human->Playlist;
				if(state.PlaylistStore.Complete(source.ItemId, id)) {
					state.CompletedPlaylist = true;
					RefreshPlaylists(state);
					Screens::SetActive(Screen::Run);
				}
			}
			state.FeedbackRun.reset();
			state.FeedbackAssessment.reset();
			state.FeedbackDraft = {};
			state.Status = "Playtest assessment " + std::to_string(id) + " saved.";
			RefreshFeedback(state);
			return true;
		} catch(const std::exception& error) { state.FeedbackError = error.what(); return false; }
	}

	void RenderFeedbackRatings(PlaytestFeedback& feedback, bool readOnly = false) {
		auto rating = [&](const char* label, const char* left, const char* right, std::optional<double>& value, bool centered = false) {
			ImGui::PushID(label);
			auto header = centered ? std::format("{} ({} -> About right -> {})", label, left, right)
				: std::format("{} ({} -> {})", label, left, right);
			ImGui::SeparatorText(header.c_str());
			if(value) {
				auto position = static_cast<float>(*value);
				ImGui::BeginDisabled(readOnly);
				::Ui::DotSlider("##Rating", position, "", "", centered ? 1 : 0);
				ImGui::EndDisabled();
				if(!readOnly && position != static_cast<float>(*value)) value = position;
			} else ImGui::TextDisabled("Unanswered");
			ImGui::PopID();
		};
		rating("Fun", "Not enjoyable", "Very enjoyable", feedback.Fun);
		rating("Pacing satisfaction", "Very dissatisfied", "Very satisfied", feedback.PacingSatisfaction);
		rating("Difficulty", "Much too easy", "Much too difficult", feedback.Difficulty, true);
		rating("Pacing speed", "Much too slow", "Much too fast", feedback.PacingSpeed, true);
	}

	void RenderFeedbackEditor(Workspace& state) {
		if(state.OpenFeedback) {
			ImGui::OpenPopup("Rate your playthrough");
			state.OpenFeedback = false;
		}
		ImGui::SetNextWindowSize({std::min(760.0f, ImGui::GetMainViewport()->WorkSize.x - 40), 0}, ImGuiCond_Appearing);
		if(!ImGui::BeginPopupModal("Rate your playthrough", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
		if(state.FeedbackRun) {
			ImGui::Text("Scenario %zu, human run %zu", *state.SelectedScenario, *state.RunIds.at(*state.FeedbackRun));
			auto& played = state.Runs.at(*state.FeedbackRun);
			if(played.Options.Goal == GE::SimulationGoal::TimeLimit) {
				if(auto percent = PercentOfBest(played, state.Runs)) {
					ImGui::Text("Score: %.3g%% of best AI", *percent);
					if(played.Human && played.Human->Score.empty()) {
						ImGui::SameLine();
						ImGui::TextDisabled("(from replay)");
					}
					ImGui::TextDisabled("Best saved AI/optimized run, not a proven optimum; above 100%% beats it.");
				} else ImGui::TextDisabled("Score unavailable: requires a saved AI or optimized run.");
			} else if(state.FeedbackTime) {
				auto& time = *state.FeedbackTime;
				ImGui::Text("%.0f%% of best-found pace | Your time: %.2f s | Best found: %.2f s",
					time.PacePercent, time.HumanSeconds, time.BestSeconds);
				ImGui::TextDisabled("Best saved AI/optimized time, not a proven optimum; above 100%% beats it.");
			} else {
				ImGui::TextDisabled("Time comparison unavailable: requires a completed goal and a matching saved benchmark.");
			}
			ImGui::TextWrapped("Drag each dot to rate your experience. Saving accepts unchanged middle positions. Each submission is saved separately.");
			auto& draft = state.FeedbackDraft;
			ImGui::BeginDisabled(state.FeedbackAssessment.has_value());
			std::vector<char> participant(std::max(size_t{256}, draft.Participant.size() + 256));
			std::copy(draft.Participant.begin(), draft.Participant.end(), participant.begin());
			if(ImGui::InputText("Participant alias (optional)", participant.data(), participant.size())) draft.Participant = participant.data();
			RenderFeedbackRatings(draft);
			ImGui::SeparatorText("Notes");
			std::vector<char> notes(std::max(size_t{4096}, draft.Notes.size() + 1024));
			std::copy(draft.Notes.begin(), draft.Notes.end(), notes.begin());
			if(ImGui::InputTextMultiline("##Playtest notes", notes.data(), notes.size(), {-1, 4 * ImGui::GetTextLineHeight()}, ImGuiInputTextFlags_WordWrap)) draft.Notes = notes.data();
			ImGui::TextWrapped("For example: early waits felt long, or the last generator wasn't needed.");
			ImGui::EndDisabled();
			if(state.FeedbackAssessment) ImGui::TextWrapped("Feedback is saved. Retry to update the playlist; no second assessment will be created.");
			if(!state.FeedbackError.empty()) ImGui::TextWrapped("%s", state.FeedbackError.c_str());
			if(ImGui::Button("Save assessment") && SubmitFeedback(state)) ImGui::CloseCurrentPopup();
			ImGui::SameLine();
			if(ImGui::Button("Discard / skip")) {
				state.FeedbackRun.reset();
				state.FeedbackDraft = {};
				state.FeedbackAssessment.reset();
				state.FeedbackError.clear();
				ImGui::CloseCurrentPopup();
			}
		} else ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}

	void RenderFeedbackHistory(Workspace& state) {
		if(!ImGui::CollapsingHeader("Playtest feedback (this economy / variation)")) return;
		ImGui::TextWrapped("Subjective ratings, separate from fitness. The middle means about right for difficulty and speed. Each assessment retains its original playthrough snapshot, even if source runs are removed or IDs reused.");
		if(!state.FeedbackError.empty()) ImGui::TextWrapped("%s", state.FeedbackError.c_str());
		if(state.Feedback.empty()) ImGui::TextDisabled("No assessments yet. Play a scenario, or rate a saved human run below.");
		for(auto& [id, entry] : state.Feedback) {
			ImGui::PushID(std::to_string(id).c_str());
			if(!entry.Value) ImGui::TextWrapped("Assessment %zu could not be read: %s", id, entry.Error.c_str());
			else {
				auto& assessment = *entry.Value;
				auto& feedback = assessment.Feedback;
				auto label = std::to_string(id) + ": " + assessment.RecordedAt + " - " + (feedback.Participant.empty() ? "Anonymous" : feedback.Participant);
				if(ImGui::TreeNode("Assessment", "%s", label.c_str())) {
					ImGui::Text("Source scenario %zu, human run %zu; %.3f s played", assessment.ScenarioId, assessment.RunId,
						std::chrono::duration<double>(assessment.Run.Human->Elapsed).count());
					RenderFeedbackRatings(feedback, true);
					if(!feedback.Notes.empty()) ImGui::TextWrapped("%s", feedback.Notes.c_str());
					ImGui::TreePop();
				}
			}
			ImGui::PopID();
		}
	}

	void SaveRun(Workspace& state, size_t index) {
		try {
			state.RunIds[index] = state.ScenarioStore.SaveRun(*state.Selected, *state.SelectedScenario, state.Runs[index]);
			state.Error.clear();
			if(state.Runs[index].Human && !state.Runs[index].HillClimb) BeginFeedback(state, index);
		} catch(const std::exception& error) { state.Error = std::string("Could not save run; retry from Results: ") + error.what(); }
	}

	void SaveGenerated(Workspace& state) {
		if(!state.Generated) return;
		auto root = ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies";
		for(size_t i = 0; i < state.Generated->Candidates.size(); ++i) {
			try {
				if(!state.GenerationEconomyId) throw std::logic_error("Generated candidates have no parent economy.");
				EconomyTool::SaveGenerationCandidate(root, *state.GenerationEconomyId, state.GenerationScenarioName, state.Generated->Candidates[i], state.GeneratedIds[i]);
				state.GenerationSaveErrors[i].clear();
			} catch(const std::exception& error) { state.GenerationSaveErrors[i] = error.what(); }
		}
		Refresh(state);
	}

	void ReceiveGeneration(Workspace& state, std::expected<EconomyTool::GenerationResult, std::string> result) {
		if(!result) { state.GenerationError = result.error(); return; }
		state.Generated = std::move(*result);
		state.GeneratedIds.assign(state.Generated->Candidates.size(), {});
		state.GenerationSaveErrors.assign(state.Generated->Candidates.size(), {});
		SaveGenerated(state);
	}

	void ReceiveResult(Workspace& state, BackgroundSimulationResult completed) {
		if(!completed) state.Error = completed.error();
		else if(*completed) {
			state.Runs.push_back(std::move(**completed));
			state.RunIds.push_back(std::nullopt);
			SaveRun(state, state.Runs.size() - 1);
			state.RunCompleted = true;
			if(state.ManualReplaying) { state.Manual.reset(); state.Opponent.reset(); state.ManualPlaylist.reset(); }
		} else state.Status = state.ManualReplaying ? "Replay cancelled; retry to save the human run." : "Simulation cancelled; no completed result.";
		state.ManualReplaying = false;
	}

	void FinishManual(Workspace& state) {
		state.ManualFinished = true;
		try {
			HumanRun human{.Purchases = state.Manual->Actions(), .Elapsed = state.Manual->Elapsed(), .Stop = state.Manual->Stop(), .Playlist = state.ManualPlaylist};
			if(state.Economy->Click) human.ClickCount = state.Manual->ClickCount();
			if(auto score = state.Manual->Score()) human.Score = std::move(*score);
			state.Worker.StartHumanReplay(*state.Economy, state.Inputs, std::move(human));
			state.ManualReplaying = true;
			state.Started = std::chrono::steady_clock::now();
			state.Error.clear();
			state.Status.clear();
		} catch(const std::exception& error) { state.Error = std::string("Cannot replay human run: ") + error.what(); }
	}

	const char* StopName(GE::SimulationStop stop) {
		switch(stop) {
		case GE::SimulationStop::ObjectiveReached: return "Objective reached";
		case GE::SimulationStop::TimeLimit: return "Time limit reached";
		case GE::SimulationStop::ActionLimit: return "Action limit reached";
		case GE::SimulationStop::EventLimit: return "Stopped after too many payouts";
		case GE::SimulationStop::Cancelled: return "Cancelled";
		}
		return "Unknown";
	}

	const char* GoalName(const GE::SimulationOptions& options) {
		switch(options.Goal) {
		case GE::SimulationGoal::TimeLimit: return options.Maximize == GE::TimeLimitMeasure::Balance ? "Most balance in time limit" : "Most income at time limit";
		case GE::SimulationGoal::ResourceBalance: return "Resource balance";
		case GE::SimulationGoal::ResourceIncome: return "Resource income per second";
		}
		return "Unknown";
	}

	std::string StrategyLabel(const SimulationInputs& inputs) {
		switch(inputs.Strategy) {
		case GE::StrategyKind::Greedy: return "Greedy, seed " + std::to_string(inputs.Seed);
		case GE::StrategyKind::Random: return "Random, seed " + std::to_string(inputs.Seed);
		case GE::StrategyKind::Lookahead: return "Lookahead, depth " + std::to_string(inputs.LookaheadDepth) + ", seed " + std::to_string(inputs.Seed);
		case GE::StrategyKind::Opportunist: return "Opportunist";
		case GE::StrategyKind::ExtendedOpportunist: return "Extended Opportunist";
		case GE::StrategyKind::Hybrid: return "Hybrid, depth " + std::to_string(inputs.LookaheadDepth) + ", seed " + std::to_string(inputs.Seed);
		case GE::StrategyKind::MilestoneHybrid: return "Milestone Hybrid, depth " + std::to_string(inputs.LookaheadDepth) + ", seed " + std::to_string(inputs.Seed);
		case GE::StrategyKind::PrestigeCycles: return "Prestige Cycles, depth " + std::to_string(inputs.LookaheadDepth) + ", seed " + std::to_string(inputs.Seed);
		case GE::StrategyKind::AStar: return "A* 2-choice";
		}
		return "Unknown";
	}

	std::string RunLabel(const Workspace& state, size_t index) {
		return EconomyTool::Ui::RunLabel(state.Runs[index], state.RunIds[index], index);
	}

	double Seconds(BaseTime value) { return static_cast<double>(value.count()) / OneSecond.count(); }

	void PlotSeries(const std::string& label, const std::vector<double>& x, const std::vector<double>& y, bool stairs, bool logScale) {
		if(!logScale) {
			if(stairs) ImPlot::PlotStairs(label.c_str(), x.data(), y.data(), static_cast<int>(x.size()));
			else ImPlot::PlotLine(label.c_str(), x.data(), y.data(), static_cast<int>(x.size()));
			return;
		}
		auto draw = [&](size_t start, size_t count) {
			auto xValues = count ? x.data() + start : x.data();
			auto yValues = count ? y.data() + start : y.data();
			ImPlotSpec spec{ImPlotProp_Marker, ImPlotMarker_None};
			if(stairs) ImPlot::PlotStairs(label.c_str(), xValues, yValues, static_cast<int>(count), spec);
			else ImPlot::PlotLine(label.c_str(), xValues, yValues, static_cast<int>(count), spec);
		};
		size_t start = 0;
		bool plotted = false;
		while(start < y.size()) {
			while(start < y.size() && y[start] <= 0) ++start;
			if(start == y.size()) break;
			auto end = start + 1;
			while(end < y.size() && y[end] > 0) ++end;
			draw(start, end - start);
			if(stairs && end < y.size()) {
				std::array segmentX{x[end - 1], x[end]};
				std::array segmentY{y[end - 1], y[end - 1]};
				ImPlot::PlotLine(label.c_str(), segmentX.data(), segmentY.data(), 2);
			} else if(end - start == 1) {
				ImPlot::PlotScatter(label.c_str(), x.data() + start, y.data() + start, 1, {ImPlotProp_Marker, ImPlotMarker_Circle});
			}
			plotted = true;
			start = end;
		}
		if(!plotted) draw(0, 0);
	}

	void PlotRuns(Workspace& state) {
		auto& runs = state.Runs;
		auto first = std::find_if(runs.begin(), runs.end(), [](const auto& run) { return run.Selected; });
		if(first == runs.end()) { ImGui::TextDisabled("Select runs to plot them."); return; }
		auto income = !GE::MeasuresBalance(first->Inputs.Goal, first->Inputs.Maximize);
		auto duration = ZeroTime;
		for(const auto& run : runs) if(run.Selected) duration = std::max(duration, run.Result.Elapsed);
		auto objectiveScaleChanged = ImGui::Checkbox("Log Y##Objective", &state.ObjectiveLogScale);
		if(objectiveScaleChanged) ImPlot::SetNextAxisToFit(ImAxis_Y1);
		if(state.ObjectiveLogScale) ImGui::TextDisabled("Log scale omits zero values and zero targets.");
		if(ImPlot::BeginPlot("Objective", ImVec2{-3 * ImGui::GetFontSize(), 260})) {
			ImPlot::SetupAxes("Elapsed time (s)", income ? "Income per second" : "Balance");
			ImPlot::SetupAxisFormat(ImAxis_Y1, [](double value, char* buffer, int size, void*) {
				auto text = FormatAmount(value);
				auto length = std::min(text.size(), static_cast<size_t>(std::max(0, size - 1)));
				text.copy(buffer, length);
				if(size > 0) buffer[length] = '\0';
				return static_cast<int>(length);
			});
			ImPlot::SetupAxisScale(ImAxis_Y1, state.ObjectiveLogScale ? ImPlotScale_Log10 : ImPlotScale_Linear);
			if(objectiveScaleChanged && state.ObjectiveLogScale) {
				ImPlot::SetupAxisLimits(ImAxis_Y1, 0.1, 10, ImPlotCond_Always);
				ImPlot::SetupAxisLimits(ImAxis_Y1, 0.1, 10);
			}
			for(size_t i = 0; i < runs.size(); ++i) {
				auto& run = runs[i];
				if(!run.Selected) continue;
				for(const auto& [resource, target] : run.Options.Targets) {
					std::vector<double> x, y;
					for(const auto& sample : run.Result.Samples) {
						auto& values = sample.Resources.at(resource);
						x.push_back(Seconds(sample.Elapsed));
						y.push_back(income ? values.Income : values.Balance);
					}
					auto label = ObjectivePlotLabel(run, state.RunIds[i], i, resource);
					PlotSeries(label, x, y, true, state.ObjectiveLogScale);
				}
			}
			if(first->Inputs.Goal != GE::SimulationGoal::TimeLimit) {
				for(const auto& [resource, target] : first->Options.Targets) {
					if(state.ObjectiveLogScale && target <= 0) continue;
					std::array targetX{0.0, Seconds(duration)};
					std::array targetY{target, target};
					ImPlot::PlotLine(("Target " + resource).c_str(), targetX.data(), targetY.data(), static_cast<int>(targetX.size()));
				}
			}
			auto limit = Seconds(first->Options.TimeLimit);
			ImPlot::HideNextItem(true, ImPlotCond_Once);
			ImPlot::PlotInfLines("Time limit", &limit, 1);
			ImPlot::EndPlot();
		}
		auto pacingScaleChanged = ImGui::Checkbox("Log Y##Pacing", &state.PacingLogScale);
		if(pacingScaleChanged) ImPlot::SetNextAxisToFit(ImAxis_Y1);
		if(state.PacingLogScale) ImGui::TextDisabled("Log scale omits zero waits.");
		if(ImPlot::BeginPlot("Purchase pacing", ImVec2{-3 * ImGui::GetFontSize(), 260})) {
			ImPlot::SetupAxes("Purchase number", "Wait (s)");
			ImPlot::SetupAxisScale(ImAxis_Y1, state.PacingLogScale ? ImPlotScale_Log10 : ImPlotScale_Linear);
			if(pacingScaleChanged && state.PacingLogScale) {
				ImPlot::SetupAxisLimits(ImAxis_Y1, 0.1, 10, ImPlotCond_Always);
				ImPlot::SetupAxisLimits(ImAxis_Y1, 0.1, 10);
			}
			for(size_t i = 0; i < runs.size(); ++i) {
				auto& run = runs[i];
				if(!run.Selected || run.Result.Actions.empty()) continue;
				std::vector<double> x, y;
				auto previous = ZeroTime;
				for(const auto& action : run.Result.Actions) {
					x.push_back(static_cast<double>(x.size() + 1));
					y.push_back(Seconds(action.Elapsed - previous));
					previous = action.Elapsed;
				}
				auto label = RunLabel(state, i);
				PlotSeries(label, x, y, false, state.PacingLogScale);
			}
			ImPlot::EndPlot();
		}
	}

	void RenderSettings(Workspace& state) {
		if(!state.Economy) {
			ImGui::TextDisabled("Select a saved economy to configure a scenario.");
			return;
		}
		ImGui::SeparatorText("Scenarios");
		bool confirmDelete = false;
		ImGui::BeginDisabled(ScenarioDirty(state) || HasUnsavedRuns(state));
		if(ImGui::Button("Add scenario")) NewScenario(state);
		ImGui::SameLine();
		ImGui::BeginDisabled(!state.SelectedScenario);
		if(ImGui::Button("Delete scenario")) { state.PendingDeleteScenario = state.SelectedScenario; confirmDelete = true; }
		ImGui::EndDisabled();
		for(const auto& [id, entry] : state.Scenarios) {
			if(entry.Value) continue;
			ImGui::PushID(std::to_string(id).c_str());
			if(ImGui::SmallButton("Delete unreadable scenario")) { state.PendingDeleteScenario = id; confirmDelete = true; }
			ImGui::SameLine();
			ImGui::TextWrapped("Scenario %zu: %s", id, entry.Error.c_str());
			ImGui::PopID();
		}
		ImGui::EndDisabled();
		if(confirmDelete) ImGui::OpenPopup("Delete scenario?");
		if(ImGui::BeginPopupModal("Delete scenario?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::TextUnformatted("Delete this scenario and all its saved runs?");
			if(ImGui::Button("Delete scenario")) {
				try {
					auto id = *state.PendingDeleteScenario;
					state.ScenarioStore.DeleteScenario(*state.Selected, id);
					state.Scenarios.erase(id);
					if(state.SelectedScenario == id) ResetScenario(state);
					state.Error.clear();
				} catch(const std::exception& error) { state.Error = error.what(); }
				state.PendingDeleteScenario.reset();
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if(ImGui::Button("Cancel")) { state.PendingDeleteScenario.reset(); ImGui::CloseCurrentPopup(); }
			ImGui::EndPopup();
		}
		if(state.SelectedScenario || state.CreatingScenario) {
			ImGui::BeginDisabled(HasUnsavedRuns(state));
			ImGui::SeparatorText("Scenario settings");
			ImGui::Text("Economy: %s", state.Economy->Name.c_str());
			std::vector<char> name(std::max(size_t{1024}, state.ScenarioName.size() + 1), '\0');
			std::copy(state.ScenarioName.begin(), state.ScenarioName.end(), name.begin());
			if(ImGui::InputText("Name", name.data(), name.size())) state.ScenarioName = name.data();
			ImGui::BeginDisabled(!ScenarioDirty(state) || HasUnsavedRuns(state));
			if(ImGui::Button("Save scenario")) {
				auto changed = state.SavedScenario && !SameScenarioSettings(state.SavedScenario->Inputs, state.Inputs);
				if(changed && (!state.Runs.empty() || !state.UnreadableRuns.empty())) ImGui::OpenPopup("Save scenario changes?");
				else SaveScenario(state);
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!ScenarioDirty(state));
			if(ImGui::Button("Discard changes")) {
				if(state.SelectedScenario) LoadScenario(state, *state.SelectedScenario);
				else ResetScenario(state);
			}
			ImGui::EndDisabled();
			if(ImGui::BeginPopupModal("Save scenario changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
				ImGui::TextUnformatted("Saving these changes deletes all runs for this scenario.");
				if(ImGui::Button("Save and delete runs")) { SaveScenario(state); ImGui::CloseCurrentPopup(); }
				ImGui::SameLine();
				if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
				ImGui::EndPopup();
			}
			if(!state.SelectedScenario && !state.CreatingScenario) { ImGui::EndDisabled(); return; }
			ImGui::TextDisabled("Saving changed settings deletes this scenario's saved runs; strategy and seed can be compared.");
			ImGui::SeparatorText("Simulation parameters");
			std::array goals{GE::SimulationGoal::TimeLimit, GE::SimulationGoal::ResourceBalance, GE::SimulationGoal::ResourceIncome};
			const char* labels[] = {"Time limit", "Resource balance", "Resource income per second"};
			for(size_t i = 0; i < goals.size(); ++i) {
				if(i) ImGui::SameLine();
				if(ImGui::RadioButton(labels[i], state.Inputs.Goal == goals[i])) state.Inputs.Goal = goals[i];
			}
			if(state.Inputs.Goal == GE::SimulationGoal::TimeLimit) {
				ImGui::TextUnformatted("Maximize:");
				ImGui::SameLine();
				if(ImGui::RadioButton("Balance", state.Inputs.Maximize == GE::TimeLimitMeasure::Balance)) state.Inputs.Maximize = GE::TimeLimitMeasure::Balance;
				ImGui::SameLine();
				if(ImGui::RadioButton("Income per second", state.Inputs.Maximize == GE::TimeLimitMeasure::Income)) state.Inputs.Maximize = GE::TimeLimitMeasure::Income;
			}
			ImGui::InputDouble("Time limit (seconds)", &state.Inputs.TimeLimitSeconds);
			ImGui::InputInt("Action limit", &state.Inputs.MaxActions, 0);
			ImGui::TextDisabled("Times use millisecond precision.");
			if(state.Economy->Prestige) {
				auto& rule = *state.Economy->Prestige;
				ImGui::TextWrapped("Discrete prestige: %s %s (p = level)", rule.Requirement.c_str(), rule.Resource.c_str());
				ImGui::TextWrapped("Reset to starting balances/counts with fresh payout timers. Income becomes %s with bonus %.6g. Elapsed time and limits continue.",
					rule.Compounding ? "x(1 + bonus)^level" : "x(1 + bonus * level)", rule.BonusPerLevel);
			}
			ImGui::SeparatorText("Starting state");
			auto tableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable;
			if(ImGui::BeginTable("Starting generators", 2, tableFlags)) {
				ImGui::TableSetupColumn("Generator", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableSetupColumn("Initial count", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableHeadersRow();
				for(size_t i = 0; i < state.Economy->Generators.size(); ++i) {
					ImGui::PushID(static_cast<int>(i));
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::AlignTextToFramePadding();
					ImGui::TextUnformatted(state.Economy->Generators[i].Name.c_str());
					ImGui::TableNextColumn();
					ImGui::SetNextItemWidth(-1);
					ImGui::InputInt("##Count", &state.Inputs.Generators[i].Count, 0);
					ImGui::PopID();
				}
				ImGui::EndTable();
			}
			if(ImGui::BeginTable("Starting balances", 4, tableFlags)) {
				ImGui::TableSetupColumn("Resource", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableSetupColumn("Initial balance", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableSetupColumn("Target", ImGuiTableColumnFlags_WidthFixed);
				ImGui::TableSetupColumn(state.Inputs.Goal == GE::SimulationGoal::ResourceIncome ? "Target income / second" : "Target balance", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableHeadersRow();
				for(auto& [resource, balance] : state.Inputs.Balances) {
					ImGui::PushID(resource.c_str());
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::AlignTextToFramePadding();
					ImGui::TextUnformatted(resource.c_str());
					ImGui::TableNextColumn();
					ImGui::SetNextItemWidth(-1);
					ImGui::InputDouble("##Balance", &balance);
					ImGui::TableNextColumn();
					bool selected = state.Inputs.Targets.contains(resource);
					if(ImGui::Checkbox("##Target", &selected)) {
						if(selected) state.Inputs.Targets.emplace(resource, 100);
						else state.Inputs.Targets.erase(resource);
					}
					ImGui::TableNextColumn();
					auto amount = selected ? state.Inputs.Targets.at(resource) : 100.0;
					ImGui::BeginDisabled(!selected || state.Inputs.Goal == GE::SimulationGoal::TimeLimit);
					ImGui::SetNextItemWidth(-1);
					if(ImGui::InputDouble("##Target amount", &amount)) state.Inputs.Targets.at(resource) = amount;
					ImGui::EndDisabled();
					ImGui::PopID();
				}
				ImGui::EndTable();
			}
			if(state.Inputs.Goal == GE::SimulationGoal::TimeLimit) ImGui::TextDisabled("Time-limit runs maximize the selected resources; target amounts are ignored.");
			ImGui::EndDisabled();
		} else {
			ImGui::TextDisabled("Select or add a scenario.");
		}
	}

	void RenderProgress(Workspace& state) {
		if(state.Worker.Running()) {
			auto progress = state.Worker.Progress();
			ImGui::TextUnformatted(progress ? "Optimizing..." : "Running simulation...");
			ImGui::SameLine();
			if(ImGui::Button("Cancel")) state.Worker.Cancel();
			auto elapsed = std::chrono::steady_clock::now() - state.Started;
			ImGui::Text("Elapsed: %.1f s", std::chrono::duration<double>(elapsed).count());
			if(progress) {
				ImGui::Text("Pass %zu", progress->CompletedPasses + 1);
				if(progress->Restarts) ImGui::Text("Restart %zu", progress->Restarts);
				auto fraction = progress->BaselineReady && progress->Total ? static_cast<float>(progress->Evaluated) / static_cast<float>(progress->Total) : 0.0f;
				auto label = progress->BaselineReady ? std::to_string(progress->Evaluated) + " / " + std::to_string(progress->Total) + " neighbors" : "Preparing pass baseline...";
				ImGui::ProgressBar(fraction, ImVec2{-1, 0}, "");
				auto min = ImGui::GetItemRectMin();
				auto max = ImGui::GetItemRectMax();
				auto padding = ImGui::GetStyle().FramePadding;
				auto draw = ImGui::GetWindowDrawList();
				draw->PushClipRect(min, max, true);
				draw->AddText(ImVec2{min.x + padding.x, min.y + padding.y}, ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
				draw->PopClipRect();
				ImGui::Text("Improving neighbors: %zu", progress->Improvements);
				if(progress->BestChangePosition) ImGui::Text("Best change: position %zu (zero-based)", *progress->BestChangePosition);
				else ImGui::TextUnformatted("Best change: none");
			}
		}
	}

	void RenderPayoutBar(const ManualSession& session, size_t generator, ImVec2 size) {
		auto payout = session.Payout(generator);
		if(!payout || payout->Interval <= ZeroTime) { ImGui::TextUnformatted("-"); return; }
		auto interval = Seconds(payout->Interval);
		// Very fast payouts would only flash, so stay solid.
		auto fraction = interval < 0.2 ? 1.0 : Seconds(payout->Elapsed) / interval;
		ImGui::ProgressBar(static_cast<float>(fraction), size, "");
	}

	bool RenderLiveStats(Workspace& state, const ManualSession& session, bool automatedClicking = false) {
		auto stats = std::format("Elapsed: {:.0f} s | Purchases: {}", std::ceil(Seconds(session.Elapsed())), session.Actions().size() - session.State().PrestigeLevel);
		if(state.Economy->Prestige) stats += std::format(" | Prestige level: {} (income x{:.6g})", session.State().PrestigeLevel, state.Economy->PrestigeMultiplier(session.State().PrestigeLevel));
		if(session.Stop()) stats += std::format(" | {}", StopName(*session.Stop()));
		ImGui::TextUnformatted(stats.c_str());
		auto rates = session.IncomeRates();
		if(!rates) { state.Error = rates.error(); return false; }
		for(const auto& [resource, rate] : *rates) {
			auto balance = session.State().Resources.GetBalance(resource);
			if(state.Play.ShowIncomePerSecond) {
				ImGui::Text("%s: %s (%s: +%s/s)", resource.c_str(), FormatAmount(balance).c_str(),
					automatedClicking && state.Economy->Click ? "including auto-clicks" : "passive", FormatAmount(rate).c_str());
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Balance: %.15g | Income: %.15g/s", balance, rate);
			} else {
				ImGui::Text("%s: %s", resource.c_str(), FormatAmount(balance).c_str());
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Balance: %.15g", balance);
			}
		}
		if(state.Economy->IncomeTick && !state.Economy->Generators.empty()) {
			ImGui::SameLine();
			RenderPayoutBar(session, 0, ImVec2{200, ImGui::GetTextLineHeight()});
		}
		return true;
	}

	void RenderCosts(const BuyPlan& plan) {
		for(auto& [resource, cost] : plan.Costs) {
			ImGui::Text("x%zu  %s %s", plan.Count, FormatAmount(cost).c_str(), resource.c_str());
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Total cost of %zu: %.15g", plan.Count, cost);
		}
	}

	void RenderBuyModes(BuyMode& mode) {
		constexpr std::array modes{std::pair{"x1", BuyMode::One}, std::pair{"Next", BuyMode::Next}, std::pair{"Max", BuyMode::Max}};
		ImVec2 size{ImGui::CalcTextSize("Next").x + ImGui::GetStyle().FramePadding.x * 6, ImGui::GetFrameHeight()};
		ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, {0.5f, 0.5f});
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
		ImGui::BeginGroup();
		for(auto& [label, value] : modes) {
			if(value != BuyMode::One) ImGui::SameLine();
			if(ImGui::Selectable(label, mode == value, 0, size)) mode = value;
			if(value == BuyMode::Next && ImGui::IsItemHovered()) ImGui::SetTooltip("Buy up to the next milestone.");
		}
		ImGui::EndGroup();
		ImGui::PopStyleVar(2);
		ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
			ImGui::GetColorU32(ImGuiCol_Border), ImGui::GetStyle().FrameRounding);
	}

	void RenderClickUpgradeRow(Workspace& state) {
		auto& manual = *state.Manual;
		auto& click = *state.Economy->Click;
		auto level = manual.State().ClickUpgrades;
		auto values = GE::EvaluateClick(*state.Economy, level, manual.State().PrestigeLevel);
		if(!values) { state.Error = values.error(); state.ManualFinished = true; return; }
		auto action = state.Economy->Generators.size() + 1;
		auto plan = manual.Plan(action, state.Play.Buying);
		if(!plan) { state.Error = plan.error(); state.ManualFinished = true; return; }
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::BeginDisabled(!plan->Affordable || manual.Stop().has_value() || state.ManualFinished);
		if(ImGui::Button("Upgrade click")) {
			if(auto upgraded = manual.Buy(action, state.Play.Buying); !upgraded) { state.Error = upgraded.error(); state.ManualFinished = true; }
		}
		ImGui::EndDisabled();
		ImGui::TableNextColumn();
		ImGui::Text("%zu", level);
		ImGui::TableNextColumn();
		RenderCosts(*plan);
		ImGui::TableNextColumn();
		if(level < std::numeric_limits<size_t>::max()) {
			auto next = GE::EvaluateClick(*state.Economy, level + plan->Count, manual.State().PrestigeLevel);
			if(next) {
				ImGui::Text("+%s %s/click", FormatAmount(next->Income - values->Income).c_str(), click.OutputResource.c_str());
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Income after upgrade: %.15g %s per click", next->Income, click.OutputResource.c_str());
			} else ImGui::TextUnformatted("(preview unavailable)");
		}
		ImGui::TableNextColumn();
		RenderClickMilestones(click, static_cast<double>(level));
	}

	void RenderPlayer(Workspace& state) {
		auto& manual = *state.Manual;
		Math::VarMap counts;
		for(size_t i = 0; i < state.Economy->Generators.size(); ++i)
			counts[state.Economy->Generators[i].Name + "_Count"] = static_cast<double>(manual.State().Generators[i].Count);
		if(state.Opponent) ImGui::SeparatorText("You");
		if(!RenderLiveStats(state, manual)) { state.ManualFinished = true; return; }
		if(manual.Stop() && state.Opponent) ImGui::TextWrapped("Your run is complete. Watch the opponent or finish and save.");
		if(state.Economy->Prestige) {
			auto& rule = *state.Economy->Prestige;
			auto required = GE::PrestigeRequirement(rule, manual.State().PrestigeLevel);
			if(required) {
				ImGui::BeginDisabled(manual.Stop().has_value() || state.ManualFinished || manual.State().Resources.GetBalance(rule.Resource) < *required);
				if(ImGui::Button("Prestige")) {
					auto reset = manual.Prestige();
					if(!reset) state.Error = reset.error();
					for(size_t i = 0; i < state.Economy->Generators.size(); ++i)
						counts[state.Economy->Generators[i].Name + "_Count"] = static_cast<double>(manual.State().Generators[i].Count);
				}
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Reset balances, generators, and payout timers to the scenario start. Keep prestige level and total elapsed time.");
				ImGui::EndDisabled();
				ImGui::SameLine();
				ImGui::AlignTextToFramePadding();
				ImGui::Text("Prestige requires %s %s | Next income multiplier: x%.6g", FormatAmount(*required).c_str(), rule.Resource.c_str(),
					rule.Multiplier(manual.State().PrestigeLevel + 1));
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Required balance: %.15g", *required);
			} else ImGui::TextWrapped("%s", required.error().c_str());
		}
		if(state.Economy->Click) {
			auto values = GE::EvaluateClick(*state.Economy, manual.State().ClickUpgrades, manual.State().PrestigeLevel);
			if(!values) { state.Error = values.error(); state.ManualFinished = true; return; }
			auto width = std::min(200.0f, ImGui::GetContentRegionAvail().x);
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.12f, 0.42f, 0.65f, 1});
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.18f, 0.57f, 0.82f, 1});
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.10f, 0.70f, 0.48f, 1});
			ImGui::BeginDisabled(manual.Stop().has_value() || state.ManualFinished);
			if(ImGui::Button("Click", ImVec2{width, 60})) {
				if(auto clicked = manual.Click(); !clicked) { state.Error = clicked.error(); state.ManualFinished = true; }
			}
			ImGui::EndDisabled();
			ImGui::PopStyleColor(3);
			ImGui::SameLine();
			ImGui::BeginGroup();
			if(!GE::MeasuresBalance(state.Inputs.Goal, state.Inputs.Maximize))
				ImGui::TextWrapped("Manual income objectives count passive generator income only; automated simulations include 3 clicks per second.");
			ImGui::Text("Income: %s %s per click", FormatAmount(values->Income).c_str(), state.Economy->Click->OutputResource.c_str());
			ImGui::Text("Click level: %zu | Total button presses: %zu", manual.State().ClickUpgrades, manual.ClickCount());
			ImGui::EndGroup();
		}
		ImGui::SeparatorText("Upgrades");
		RenderBuyModes(state.Play.Buying);
		ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 4);
		ImGui::Checkbox("Show income per second", &state.Play.ShowIncomePerSecond);
		auto perSecond = state.Play.ShowIncomePerSecond;
		auto separateTimers = !state.Economy->IncomeTick;
		if(ImGui::BeginTable("Upgrades", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit)) {
			// Sized for the widest usual amount so columns don't jump as values change.
			float resourceWidth = 0;
			for(auto& generator : state.Economy->Generators) {
				resourceWidth = std::max(resourceWidth, ImGui::CalcTextSize(generator.OutputResource.c_str()).x);
				for(auto& [resource, curve] : generator.Costs)
					resourceWidth = std::max(resourceWidth, ImGui::CalcTextSize(resource.c_str()).x);
				resourceWidth = std::max(resourceWidth, ImGui::CalcTextSize(generator.Produces.c_str()).x);
			}
			auto chain = state.Economy->ProducesGenerators();
			ImGui::TableSetupColumn("Buy");
			if(chain) ImGui::TableSetupColumn("Owned (bought)", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("888.88M (8888) ").x);
			else ImGui::TableSetupColumn("Owned");
			ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthFixed, resourceWidth + ImGui::CalcTextSize("x8888  888.88M ").x);
			ImGui::TableSetupColumn("Income change", ImGuiTableColumnFlags_WidthFixed,
				resourceWidth + ImGui::CalcTextSize(state.Economy->Click && perSecond ? "+888.88M /click" : "+888.88M /payout").x);
			ImGui::TableSetupColumn(separateTimers ? "Payout / Milestones" : "Milestones");
			ImGui::TableHeadersRow();
			if(state.Economy->Click) RenderClickUpgradeRow(state);
			auto minimum = std::ranges::min(manual.State().Generators, {}, &GE::GeneratorState::Count).Count;
			if(NextGlobalMilestone(state.Economy->Generators, static_cast<double>(minimum))) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn(); ImGui::TextUnformatted("All generators");
				ImGui::TableNextColumn(); ImGui::Text("%zu", minimum);
				ImGui::TableSetColumnIndex(4);
				RenderGlobalMilestone(state.Economy->Generators, static_cast<double>(minimum));
			}
			for(size_t i = 0; i < state.Economy->Generators.size(); ++i) {
				ImGui::PushID(static_cast<int>(i));
				auto plan = manual.Plan(i, state.Play.Buying);
				if(!plan) { state.Error = plan.error(); state.ManualFinished = true; ImGui::PopID(); break; }
				auto gain = perSecond ? manual.PurchaseIncomeGain(i, plan->Count) : manual.PurchasePayoutGain(i, plan->Count);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(!plan->Affordable || manual.Stop().has_value() || state.ManualFinished);
				if(ImGui::Button(state.Economy->Generators[i].Name.c_str())) {
					auto purchased = manual.Buy(i, state.Play.Buying);
					if(!purchased) { state.Error = purchased.error(); state.ManualFinished = true; }
				}
				ImGui::EndDisabled();
				ImGui::TableNextColumn();
				auto& item = manual.State().Generators[i];
				if(chain) {
					ImGui::Text("%s (%zu)", FormatAmount(item.Owned()).c_str(), item.Count);
					if(ImGui::IsItemHovered()) ImGui::SetTooltip("Owned %.15g: %zu bought and %.15g produced. Production uses owned; costs and milestones use bought.",
						item.Owned(), item.Count, item.Produced);
				} else ImGui::Text("%zu", item.Count);
				ImGui::TableNextColumn();
				RenderCosts(*plan);
				ImGui::TableNextColumn();
				if(!gain) {
					ImGui::TextUnformatted("(preview unavailable)");
					if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", gain.error().c_str());
				} else for(const auto& [resource, rate] : *gain) {
					if(rate == 0 && resource != state.Economy->Generators[i].OutputResource) continue;
					ImGui::Text("%s%s %s/%s", rate >= 0 ? "+" : "", FormatAmount(rate).c_str(), resource.c_str(), perSecond ? "s" : "payout");
					if(ImGui::IsItemHovered()) {
						if(resource == state.Economy->Generators[i].Produces) ImGui::SetTooltip("Change in %s produced %s: %+.15g.", resource.c_str(), perSecond ? "per second" : "per payout", rate);
						else if(perSecond) ImGui::SetTooltip("Change in total average income: %+.15g/s, including payout intervals, thresholds, and effects on other generators; not time until the next payout.", rate);
						else ImGui::SetTooltip("Change in the amount paid each payout: %+.15g. Faster payouts are not counted.", rate);
					}
				}
				ImGui::TableNextColumn();
				auto& generator = state.Economy->Generators[i];
				auto owned = static_cast<double>(manual.State().Generators[i].Count);
				std::vector<GE::CurveThreshold> income = generator.Income.Thresholds, speed;
				for(auto& threshold : generator.Thresholds) {
					if(threshold.AllGenerators) continue;
					if(threshold.IncomeMultiplier != 1) income.push_back({threshold.Index, threshold.IncomeMultiplier});
					if(threshold.SpeedMultiplier != 1) speed.push_back({threshold.Index, threshold.SpeedMultiplier});
				}
				// Two half-height bars fit in one row: payout above, milestones below.
				auto barHeight = separateTimers ? (ImGui::GetFrameHeight() - 1) / 2 : 0.0f;
				ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ImGui::GetStyle().ItemSpacing.x, 1});
				if(separateTimers) {
					if(manual.State().Generators[i].Owned() > 0) RenderPayoutBar(manual, i, ImVec2{120, barHeight});
					else ImGui::Dummy(ImVec2{120, barHeight});
				}
				bool shown = false;
				RenderThresholdProgress("Income", income, owned, shown, barHeight);
				RenderThresholdProgress("Speed", speed, owned, shown, barHeight);
				RenderThresholdProgress("Payout interval", generator.PayoutIntervalMultiplier.Thresholds, owned, shown, barHeight);
				for(auto& [resource, curve] : generator.Costs)
					RenderThresholdProgress((resource + " cost").c_str(), curve.Thresholds, owned, shown, barHeight);
				ImGui::PopStyleVar();
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		ImGui::BeginDisabled(state.ManualFinished);
		if(ImGui::Button("Finish and save")) FinishManual(state);
		ImGui::EndDisabled();
	}

	void RenderOpponent(Workspace& state) {
		auto& opponent = *state.Opponent;
		ImGui::SeparatorText(state.OpponentLabel.c_str());
		if(!RenderLiveStats(state, opponent.Session(), true)) return;
		ImGui::SeparatorText("Generators");
		for(size_t i = 0; i < state.Economy->Generators.size(); ++i)
		{
			auto& item = opponent.Session().State().Generators[i];
			if(state.Economy->ProducesGenerators()) ImGui::Text("%s: %s (%zu bought)", state.Economy->Generators[i].Name.c_str(), FormatAmount(item.Owned()).c_str(), item.Count);
			else ImGui::Text("%s: %zu", state.Economy->Generators[i].Name.c_str(), item.Count);
		}
		ImGui::SeparatorText("Actions");
		if(ImGui::BeginChild("Opponent purchases", ImVec2{0, 180}, ImGuiChildFlags_Borders)) {
			auto follow = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
			for(size_t i = 0; i < opponent.CompletedPurchases(); ++i) {
				auto& action = opponent.Actions()[i];
				ImGui::Text("%zu. %s (%.0f s)", i + 1, ActionName(*state.Economy, action.GeneratorIndex), std::ceil(Seconds(action.Elapsed)));
			}
			if(follow && opponent.CompletedPurchases()) ImGui::SetScrollHereY(1.0f);
		}
		ImGui::EndChild();
	}

	void RenderManual(Workspace& state) {
		auto limit = std::ceil(state.Inputs.TimeLimitSeconds);
		auto income = state.Inputs.Goal == GE::SimulationGoal::ResourceIncome;
		std::string objective;
		if(state.Inputs.Goal == GE::SimulationGoal::TimeLimit) {
			auto balance = state.Inputs.Maximize == GE::TimeLimitMeasure::Balance;
			objective = balance ? "Objective: most" : "Objective: highest";
			for(const auto& [resource, target] : state.Inputs.Targets) objective += std::format(" {}{}", resource, balance ? "" : "/s");
			objective += std::format(" after {:.0f} s", limit);
		}
		else {
			objective = income ? "Objective: reach income" : "Objective: reach";
			for(const auto& [resource, target] : state.Inputs.Targets)
				objective += std::format(" {} {}{}", FormatAmount(target), resource, income ? "/s" : "");
			objective += std::format(" (time limit {:.0f} s)", limit);
		}
		ImGui::TextUnformatted(objective.c_str());
		if(state.Inputs.Goal == GE::SimulationGoal::TimeLimit && state.Manual && limit > 0) {
			auto remaining = std::max(0.0, 1.0 - Seconds(state.Manual->Elapsed()) / state.Inputs.TimeLimitSeconds);
			ImGui::ProgressBar(static_cast<float>(remaining), ImVec2{-1, ImGui::GetTextLineHeight() / 2}, "");
		}
		if(state.ManualFinished) {
			ImGui::TextWrapped("The action sequence is finished. Replay uses the earliest affordable action times.");
			if(!state.Worker.Running()) {
				if(ImGui::Button("Retry replay and save")) FinishManual(state);
				ImGui::SameLine();
				if(ImGui::Button("Discard human run")) ImGui::OpenPopup("Discard human run?");
				if(ImGui::BeginPopupModal("Discard human run?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
					ImGui::TextUnformatted("Discard this action sequence? This cannot be undone.");
					if(ImGui::Button("Discard")) { state.Manual.reset(); state.Opponent.reset(); state.ManualPlaylist.reset(); state.Error.clear(); ImGui::CloseCurrentPopup(); }
					ImGui::SameLine();
					if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
					ImGui::EndPopup();
				}
			}
			return;
		}
		if(!state.Opponent) { RenderPlayer(state); return; }
		if(ImGui::BeginTable("Versus", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
			ImGui::TableNextColumn();
			RenderPlayer(state);
			ImGui::TableNextColumn();
			RenderOpponent(state);
			ImGui::EndTable();
		}
	}

	void RenderRun(Workspace& state) {
		ImGui::TextUnformatted("Run");
		ImGui::Separator();
		RenderProgress(state);
		if(state.Manual) { RenderManual(state); return; }
		RenderPlaylistCompletion(state);
		if(state.Manual || state.FeedbackRun) return;
		ImGui::BeginDisabled(state.Worker.Running());
		if(state.Economy && state.SelectedScenario) {
			ImGui::Text("Economy: %s", state.Economy->Name.c_str());
			ImGui::Text("Scenario: %s", state.ScenarioName.c_str());
			if(ScenarioDirty(state)) ImGui::TextDisabled("Save or discard scenario changes before running.");
			ImGui::SeparatorText("Strategy");
			if(ImGui::RadioButton("Greedy", state.Inputs.Strategy == GE::StrategyKind::Greedy)) state.Inputs.Strategy = GE::StrategyKind::Greedy;
			ImGui::SameLine();
			if(ImGui::RadioButton("Random", state.Inputs.Strategy == GE::StrategyKind::Random)) state.Inputs.Strategy = GE::StrategyKind::Random;
			ImGui::SameLine();
			if(ImGui::RadioButton("Lookahead", state.Inputs.Strategy == GE::StrategyKind::Lookahead)) state.Inputs.Strategy = GE::StrategyKind::Lookahead;
			ImGui::SameLine();
			if(ImGui::RadioButton("Opportunist", state.Inputs.Strategy == GE::StrategyKind::Opportunist)) state.Inputs.Strategy = GE::StrategyKind::Opportunist;
			ImGui::SameLine();
			if(ImGui::RadioButton("Hybrid", state.Inputs.Strategy == GE::StrategyKind::Hybrid)) state.Inputs.Strategy = GE::StrategyKind::Hybrid;
			if(ImGui::RadioButton("Milestone Hybrid", state.Inputs.Strategy == GE::StrategyKind::MilestoneHybrid)) state.Inputs.Strategy = GE::StrategyKind::MilestoneHybrid;
			ImGui::SameLine();
			if(ImGui::RadioButton("Prestige Cycles", state.Inputs.Strategy == GE::StrategyKind::PrestigeCycles)) state.Inputs.Strategy = GE::StrategyKind::PrestigeCycles;
			ImGui::SameLine();
			if(ImGui::RadioButton("A* 2-choice", state.Inputs.Strategy == GE::StrategyKind::AStar)) state.Inputs.Strategy = GE::StrategyKind::AStar;
			ImGui::SameLine();
			if(ImGui::RadioButton("Extended Opportunist", state.Inputs.Strategy == GE::StrategyKind::ExtendedOpportunist)) state.Inputs.Strategy = GE::StrategyKind::ExtendedOpportunist;
			if(state.Economy->Prestige) ImGui::TextWrapped("Extended Opportunist, Milestone Hybrid and Prestige Cycles consider resets; A* does not support prestige scenarios.");
			if(state.Inputs.Strategy == GE::StrategyKind::AStar)
				ImGui::TextWrapped("A* 2-choice: 5 seconds / 100,000 stored nodes, including the initial Opportunist run. After the first purchase, searches only the last or next tier and retains the best found path, not a proven global optimum. Requires one balance resource, own-count nondecreasing income and fixed intervals; mixed intervals are supported. Seed is unused.");
			if(state.Inputs.Strategy == GE::StrategyKind::Opportunist)
				ImGui::TextWrapped("Opportunist compares waiting plus income payback against time to the goal. Requires a single balance objective; all generators and costs must use that resource.");
			if(state.Inputs.Strategy == GE::StrategyKind::ExtendedOpportunist)
				ImGui::TextWrapped("Extended Opportunist considers milestone bundles and simulates different numbers of prestige resets. Requires one resource for the goal, prestige, income and costs.");
			if(state.Inputs.Strategy == GE::StrategyKind::Lookahead || state.Inputs.Strategy == GE::StrategyKind::Hybrid || state.Inputs.Strategy == GE::StrategyKind::MilestoneHybrid
				|| state.Inputs.Strategy == GE::StrategyKind::PrestigeCycles) {
				ImGui::InputInt("Lookahead depth (1-3)", &state.Inputs.LookaheadDepth, 0);
				if(state.Inputs.Strategy == GE::StrategyKind::PrestigeCycles)
					ImGui::TextWrapped("Solves each cycle with milestone-aware search at its actual multiplier, compares finishing at every reachable level, and replays the best stitched route. Requires prestige and one balance resource. Shared limits apply; fastest-found prefixes are heuristic, not a proof of optimality. Start at depth 1.");
				else if(state.Inputs.Strategy == GE::StrategyKind::MilestoneHybrid)
					ImGui::TextWrapped("Milestone Hybrid adds next-threshold bundles, the next global milestone (highest tier first), and a route building toward the next prestige and resetting at first eligibility. Commits to the chosen bundle or prestige route; stops at goals/limits. Depth counts bundles/reset actions, followed by Opportunist play; requires one balance resource. Start with depth 1; prestige forecasts are not an optimal multi-reset schedule.");
				else if(state.Inputs.Strategy == GE::StrategyKind::Hybrid)
					ImGui::TextWrapped("Hybrid compares stopping and up to this many planned purchases followed by Opportunist play. Replans after each purchase; requires one balance resource for all income and costs. Deeper searches can be expensive.");
				else ImGui::TextWrapped("Lookahead compares stopping with up to this many purchases. Time-limit runs maximize the sum of selected income rates; resource goals prefer earlier completion, then normalized progress. Tied purchases are selected by seed and preferred to stopping.");
			}
			ImGui::InputScalar("Seed", ImGuiDataType_U64, &state.Inputs.Seed);
			ImGui::TextDisabled("Greedy selects the shortest wait; random selects a reachable purchase and waits.");
			ImGui::SeparatorText("Human play");
			auto opponentLabel = state.OpponentSelection ? RunLabel(state, *state.OpponentSelection) : "None (solo)";
			if(ImGui::BeginCombo("Opponent", opponentLabel.c_str())) {
				if(ImGui::Selectable("None (solo)", !state.OpponentSelection)) state.OpponentSelection.reset();
				for(size_t i = 0; i < state.Runs.size(); ++i) {
					ImGui::PushID(static_cast<int>(i));
					auto label = RunLabel(state, i);
					if(ImGui::Selectable(label.c_str(), state.OpponentSelection == i)) state.OpponentSelection = i;
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			if(state.Runs.empty()) ImGui::TextDisabled("Save or run a strategy to choose an opponent.");
			if(state.Economy->Generators.empty()) ImGui::TextWrapped("Add at least one generator to this economy and save it before running a simulation.");
			if(state.Inputs.Targets.empty()) ImGui::TextDisabled("Select at least one target resource to run and plot.");
			ImGui::BeginDisabled(state.Economy->Generators.empty() || state.Inputs.Targets.empty() || ScenarioDirty(state));
			if(ImGui::Button("Run simulation")) {
				try {
					state.CompletedPlaylist = false;
					state.Worker.Start(*state.Economy, state.Inputs);
					state.Started = std::chrono::steady_clock::now();
					state.RunCompleted = false;
					state.Error.clear();
					state.Status.clear();
				} catch(const std::exception& error) { state.Error = std::string("Cannot start simulation: ") + error.what(); }
			}
			ImGui::SameLine();
			if(ImGui::Button("Play manually")) {
				auto prepared = PrepareSimulation(*state.Economy, state.Inputs);
				if(!prepared) state.Error = prepared.error();
				else {
					state.ManualPlaylist.reset();
					state.CompletedPlaylist = false;
					auto session = ManualSession::Create(*state.Economy, prepared->first, prepared->second);
					std::optional<ReplaySession> opponent;
					std::string error;
					if(!session) error = session.error();
					else if(state.OpponentSelection) {
						auto replay = ReplaySession::Create(*state.Economy, prepared->first, prepared->second, state.Runs[*state.OpponentSelection].Result);
						if(!replay) error = replay.error();
						else if(auto advanced = replay->Advance(ZeroTime); !advanced) error = advanced.error();
						else opponent = std::move(*replay);
					}
					if(!error.empty()) state.Error = "Cannot start human play: " + error;
					else {
						state.OpponentLabel = state.OpponentSelection ? RunLabel(state, *state.OpponentSelection) : "";
						state.Opponent = std::move(opponent);
						state.Manual = std::move(*session);
						state.ManualStarted = std::chrono::steady_clock::now();
						state.ManualFinished = false;
						state.RunCompleted = false;
						state.Error.clear();
						state.Status.clear();
					}
				}
			}
			ImGui::EndDisabled();
			if(state.RunCompleted && ImGui::Button("View results")) Screens::SetActive(Screen::Results);
		} else ImGui::TextDisabled("Choose an economy and configure a scenario first.");
		ImGui::EndDisabled();
	}

	void RenderResults(Workspace& state) {
		ImGui::TextUnformatted("Results");
		ImGui::Separator();
		RenderProgress(state);
		RenderPlaylistCompletion(state);
		if(state.Manual || state.FeedbackRun) return;
		RenderFeedbackHistory(state);
		ImGui::BeginDisabled(state.Worker.Running());
		ImGui::SeparatorText("Runs");
		ImGui::Combo("Optimizer", &state.OptimizerChoice, "Hill climb\0Forward pass\0Grouped pass\0");
		if(state.OptimizerChoice == 2 && ImGui::IsItemHovered()) ImGui::SetTooltip("Changes how many of each item are bought at each moment, from start to end. Suits long games.");
		auto mode = GE::HillClimbModes[state.OptimizerChoice].Mode;
		if(mode != GE::HillClimbMode::BestNeighbor) ImGui::InputInt("Optimizer passes (0 = until converged)", &state.OptimizerPasses, 0);
		else ImGui::InputInt("Optimizer batch size", &state.HillClimbBatchSize, 0);
		ImGui::InputInt("Random restarts (0 = off)", &state.OptimizerRestarts, 0);
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("After local convergence, perturb the best sequence with 2-4 edits. All attempts share the pass limit.");
		if(state.OptimizerRestarts > 0) ImGui::InputScalar("Restart seed", ImGuiDataType_U64, &state.OptimizerSeed);
		auto hardwareThreads = std::thread::hardware_concurrency();
		size_t workers = hardwareThreads > 2 ? hardwareThreads - 2 : 1;
		ImGui::TextDisabled("Optimizer workers: %zu (up to available candidates)", workers);
		auto invalidOptimizer = state.OptimizerRestarts < 0 || (mode != GE::HillClimbMode::BestNeighbor ? state.OptimizerPasses < 0 : state.HillClimbBatchSize <= 0);
		if(invalidOptimizer) ImGui::TextUnformatted("Passes and restarts must be nonnegative; batch size must be positive.");
		if(!state.SelectedScenario) ImGui::TextDisabled("Select a scenario to view its runs.");
		bool confirmDelete = false;
		for(size_t i = 0; i < state.Runs.size(); ++i) {
			auto& run = state.Runs[i];
			ImGui::PushID(static_cast<int>(i));
			if(ImGui::SmallButton("Delete")) { state.PendingDeleteRun = i; confirmDelete = true; }
			ImGui::SameLine();
			if(!state.RunIds[i]) {
				if(ImGui::SmallButton("Retry save")) SaveRun(state, i);
				ImGui::SameLine();
			}
			auto label = RunLabel(state, i);
			if(run.Human && !run.HillClimb)
				if(auto percent = PercentOfBest(run, state.Runs)) label += std::format(" - {:.3g}% of best AI", *percent);
			if(run.Human && !run.HillClimb) {
				ImGui::BeginDisabled(!state.RunIds[i]);
				if(ImGui::SmallButton("Rate playthrough")) BeginFeedback(state, i);
				ImGui::EndDisabled();
				ImGui::SameLine();
			}
			ImGui::Checkbox("##Plot run", &run.Selected);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Include this run in the plots");
			ImGui::SameLine();
			auto converged = run.HillClimb && run.HillClimb->Converged && run.HillClimb->Execution.Mode == mode && state.OptimizerRestarts == 0;
			ImGui::BeginDisabled(converged || invalidOptimizer || ScenarioDirty(state));
			if(ImGui::Button("Optimize")) {
				try {
					state.Worker.StartHillClimb(run, {.Workers = workers, .BatchSize = mode != GE::HillClimbMode::BestNeighbor ? 1 : static_cast<size_t>(state.HillClimbBatchSize),
						.Mode = mode, .MaxPasses = mode != GE::HillClimbMode::BestNeighbor ? static_cast<size_t>(state.OptimizerPasses) : 0,
						.MaxRestarts = static_cast<size_t>(state.OptimizerRestarts), .Seed = state.OptimizerSeed});
					state.Started = std::chrono::steady_clock::now();
					state.Error.clear();
					state.Status.clear();
				} catch(const std::exception& error) { state.Error = std::string("Cannot start optimization: ") + error.what(); }
			}
			if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
				auto tooltip = converged ? "This run has reached a local optimum" : invalidOptimizer ? "Enter valid optimizer settings" : "Optimize this action sequence using the selected method";
				ImGui::SetTooltip("%s", tooltip);
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if(ImGui::CollapsingHeader(label.c_str())) {
				ImGui::Text("%s, %.3f s simulated, %zu actions", StopName(run.Result.Stop), Seconds(run.Result.Elapsed), run.Result.Actions.size());
				if(run.Economy.Prestige) ImGui::Text("Final prestige level: %zu (income x%.6g)", run.Result.FinalState.PrestigeLevel, run.Economy.PrestigeMultiplier(run.Result.FinalState.PrestigeLevel));
				ImGui::Text("Processing time: %.3f s", std::chrono::duration<double>(run.ProcessingTime).count());
				if(run.Result.AStar) {
					auto& stats = *run.Result.AStar;
					ImGui::Text("A*: %s; %s", stats.Stop.c_str(), stats.Optimal ? "Optimal within purchase model" : "Best found; not proven optimal");
					if(stats.Neighbors) ImGui::Text("Restricted neighbors: %zu; lower bound applies only to restricted search", stats.Neighbors);
					ImGui::Text("Expanded: %zu; stored: %zu; peak frontier: %zu", stats.Expanded, stats.Stored, stats.PeakFrontier);
					ImGui::Text("Pruned: %zu; duplicates: %zu; lower bound: %.3f s", stats.Pruned, stats.Duplicates, Seconds(stats.LowerBound));
				}
				if(run.HillClimb) {
					auto& execution = run.HillClimb->Execution;
					auto limited = execution.MaxPasses && run.HillClimb->CompletedPasses >= execution.MaxPasses;
					ImGui::Text("%s; %zu passes completed; %zu neighbors evaluated", run.HillClimb->Converged ? "Local search finished" : limited ? "Pass limit reached" : "Optimization interrupted", run.HillClimb->CompletedPasses, run.HillClimb->Evaluations);
					if(execution.MaxRestarts) ImGui::Text("Restarts: %zu / %zu; seed: %llu", run.HillClimb->Restarts, execution.MaxRestarts, static_cast<unsigned long long>(execution.Seed));
					ImGui::Text("Workers: %zu; %s", execution.Workers, GE::FindHillClimbMode(execution.Mode)->Label);
					if(execution.Mode == GE::HillClimbMode::BestNeighbor) ImGui::Text("Batch size: %zu", execution.BatchSize);
				}
				if(ImGui::TreeNode("Run details")) {
					ImGui::Text("Objective: %s", GoalName(run.Options));
					for(const auto& [resource, target] : run.Options.Targets) {
						if(run.Options.Goal == GE::SimulationGoal::TimeLimit) {
							auto balance = run.Options.Maximize == GE::TimeLimitMeasure::Balance;
							auto& values = run.Result.Samples.back().Resources.at(resource);
							auto value = balance ? values.Balance : values.Income;
							ImGui::Text("Score %s: %s%s", resource.c_str(), FormatAmount(value).c_str(), balance ? "" : "/s");
							if(ImGui::IsItemHovered()) ImGui::SetTooltip("%.15g", value);
						}
						else {
							ImGui::Text("Target %s: %s", resource.c_str(), FormatAmount(target).c_str());
							if(ImGui::IsItemHovered()) ImGui::SetTooltip("%.15g", target);
						}
					}
					ImGui::Text("Time limit: %.3f s; action limit: %zu", Seconds(run.Options.TimeLimit), run.Options.MaxActions);
					if(run.Human) {
						ImGui::Text("Human play: %.3f s; %zu actions; %s", Seconds(run.Human->Elapsed), run.Human->Purchases.size(), run.Human->Stop ? StopName(*run.Human->Stop) : "Finished early");
						if(run.Human->ClickCount) ImGui::Text("Actual clicks: %zu", *run.Human->ClickCount);
						if(run.Economy.Click) ImGui::TextWrapped("Purchase timing and fitness use an earliest-affordable replay at 3 clicks per second, not actual click timing.");
						if(!run.HillClimb && run.Result.Actions.size() < run.Human->Purchases.size()) ImGui::TextWrapped("The replay ended before completing the recorded action sequence.");
					} else ImGui::Text("%s: %s", run.HillClimb ? "Original strategy" : "Strategy", StrategyLabel(run.Inputs).c_str());
					for(size_t g = 0; g < run.Economy.Generators.size(); ++g)
						ImGui::Text("%s: start %d (%.3f s progress), final %zu", run.Economy.Generators[g].Name.c_str(), run.Inputs.Generators[g].Count, run.Inputs.Generators[g].PayoutElapsedSeconds, run.Result.FinalState.Generators[g].Count);
					for(const auto& [name, balance] : run.Inputs.Balances) {
						ImGui::Text("Starting %s: %s", name.c_str(), FormatAmount(balance).c_str());
						if(ImGui::IsItemHovered()) ImGui::SetTooltip("%.15g", balance);
					}
					for(const auto& [name, balance] : run.Result.FinalState.Resources) {
						ImGui::Text("Final %s: %s", name.c_str(), FormatAmount(balance).c_str());
						if(ImGui::IsItemHovered()) ImGui::SetTooltip("%.15g", balance);
					}
					ImGui::TreePop();
				}
				if(run.Human && ImGui::TreeNode("Recorded human actions")) {
					ImGuiListClipper clipper;
					clipper.Begin(static_cast<int>(run.Human->Purchases.size()));
					while(clipper.Step()) for(int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
						ImGui::Text("%d. %s", row + 1, ActionName(run.Economy, run.Human->Purchases[row]));
					ImGui::TreePop();
				}
				if(ImGui::TreeNode("Purchase sequence")) {
					ImGuiListClipper clipper;
					clipper.Begin(static_cast<int>(run.Result.Actions.size()));
					while(clipper.Step()) for(int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
						auto& action = run.Result.Actions[row];
						auto previous = row == 0 ? ZeroTime : run.Result.Actions[row - 1].Elapsed;
						ImGui::Text("%s at %.3f s (wait %.3f s)", ActionName(run.Economy, action.GeneratorIndex), Seconds(action.Elapsed), Seconds(action.Elapsed - previous));
					}
					ImGui::TreePop();
				}
			}
			ImGui::PopID();
		}
		for(const auto& [id, error] : state.UnreadableRuns) {
			ImGui::PushID(std::to_string(id).c_str());
			if(ImGui::SmallButton("Delete unreadable run")) { state.PendingDeleteUnreadableRun = id; confirmDelete = true; }
			ImGui::SameLine();
			ImGui::TextWrapped("Run %zu: %s", id, error.c_str());
			ImGui::PopID();
		}
		if(confirmDelete) ImGui::OpenPopup("Delete run?");
		if(ImGui::BeginPopupModal("Delete run?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::TextUnformatted("Delete this run? This cannot be undone.");
			if(ImGui::Button("Delete run")) {
				try {
					if(state.PendingDeleteRun) {
						auto index = *state.PendingDeleteRun;
						if(state.RunIds[index]) state.ScenarioStore.DeleteRun(*state.Selected, *state.SelectedScenario, *state.RunIds[index]);
						state.Runs.erase(state.Runs.begin() + index);
						state.RunIds.erase(state.RunIds.begin() + index);
						for(auto* selection : {&state.FitnessRun, &state.FitnessComparison}) {
							if(*selection == index) selection->reset();
							else if(*selection && **selection > index) --**selection;
						}
						if(state.OpponentSelection == index) state.OpponentSelection.reset();
						else if(state.OpponentSelection && *state.OpponentSelection > index) --*state.OpponentSelection;
					} else {
						state.ScenarioStore.DeleteRun(*state.Selected, *state.SelectedScenario, *state.PendingDeleteUnreadableRun);
						state.UnreadableRuns.erase(*state.PendingDeleteUnreadableRun);
					}
					state.Error.clear();
				} catch(const std::exception& error) { state.Error = error.what(); }
				state.PendingDeleteRun.reset();
				state.PendingDeleteUnreadableRun.reset();
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if(ImGui::Button("Cancel")) {
				state.PendingDeleteRun.reset();
				state.PendingDeleteUnreadableRun.reset();
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		PlotRuns(state);
		ImGui::EndDisabled();
	}

	void LoadFitnessProfiles(Workspace& state) {
		if(!state.FitnessLoadAttempted) {
			state.FitnessLoadAttempted = true;
			try {
				state.FitnessProfiles = state.FitnessStore.Load();
				state.FitnessLoaded = true;
				state.FitnessError.clear();
			} catch(const std::exception& error) { state.FitnessError = std::string("Profile load failed: ") + error.what(); }
		}
	}

	void RenderFitnessProfiles(Workspace& state) {
		LoadFitnessProfiles(state);
		auto dirty = state.FitnessName != state.SavedFitnessName || state.FitnessSettings != state.SavedFitnessSettings;
		ImGui::BeginDisabled(dirty || !state.FitnessLoaded);
		if(ImGui::BeginCombo("Profile", state.SavedFitnessName.empty() ? "<new>" : state.SavedFitnessName.c_str())) {
			for(auto& [name, targets] : state.FitnessProfiles) {
				if(ImGui::Selectable(name.c_str(), state.SavedFitnessName == name)) {
					state.FitnessName = state.SavedFitnessName = name;
					state.FitnessSettings = state.SavedFitnessSettings = targets;
				}
			}
			ImGui::EndCombo();
		}
		if(ImGui::Button("New profile")) {
			state.FitnessName.clear(); state.SavedFitnessName.clear();
			state.FitnessSettings = state.SavedFitnessSettings = {};
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if(ImGui::Button("Discard edits")) {
			state.FitnessName = state.SavedFitnessName;
			state.FitnessSettings = state.SavedFitnessSettings;
		}
		std::array<char, 256> name{};
		state.FitnessName.copy(name.data(), name.size() - 1);
		if(ImGui::InputText("Profile name", name.data(), name.size())) state.FitnessName = name.data();
		ImGui::BeginDisabled(!state.FitnessLoaded);
		if(ImGui::Button(state.FitnessName == state.SavedFitnessName ? "Save profile" : "Save as new profile")) {
			try {
				if(state.FitnessName != state.SavedFitnessName && state.FitnessProfiles.contains(state.FitnessName))
					throw std::invalid_argument("That profile name already exists. Select it to update it.");
				auto profiles = state.FitnessProfiles;
				profiles[state.FitnessName] = state.FitnessSettings;
				state.FitnessStore.Save(profiles);
				state.FitnessProfiles = std::move(profiles);
				state.SavedFitnessName = state.FitnessName;
				state.SavedFitnessSettings = state.FitnessSettings;
				state.FitnessError.clear();
			} catch(const std::exception& error) { state.FitnessError = std::string("Profile save failed: ") + error.what(); }
		}
		ImGui::EndDisabled();
		if(dirty) { ImGui::SameLine(); ImGui::TextDisabled("Unsaved changes"); }
		if(!state.FitnessError.empty()) ImGui::TextWrapped("%s", state.FitnessError.c_str());
	}


}

namespace EconomyTool::Ui::Screens::Simulation {
	bool Running() { return GetWorkspace().Worker.Running() || GetWorkspace().GenerationWorker.Running() || GetWorkspace().Manual.has_value()
		|| DesignEconomy::Running(); }
	bool CanEditEconomies() { return !ScenarioDirty(GetWorkspace()) && !HasUnsavedRuns(GetWorkspace()); }
	bool CanRefresh() {
		return !Running() && CanEditEconomies() && !Generators::HasUnsavedChanges() && !GetWorkspace().FeedbackRun;
	}

	void RefreshCurrent(Screen screen) {
		if(!CanRefresh()) return;
		auto& state = GetWorkspace();
		Refresh(state);
		if(screen == Screen::Playlists) {
			RefreshPlaylists(state);
			try {
				if(state.Selected) state.Scenarios = state.ScenarioStore.ListScenarios(*state.Selected);
			} catch(const std::exception& error) { state.Error = error.what(); }
			return;
		}
		if(state.Selected) {
			auto id = *state.Selected;
			auto variation = state.Variation;
			auto scenario = state.SelectedScenario;
			if(Load(state, id, variation)) {
				if(!Generators::SelectEconomy(id, variation)) state.Error = "Could not reload the economy editor.";
				else if(scenario && state.Scenarios.contains(*scenario)) LoadScenario(state, *scenario);
			}
		}
		if(screen == Screen::Fitness || screen == Screen::Generation) {
			state.FitnessLoaded = false;
			state.FitnessLoadAttempted = false;
			LoadFitnessProfiles(state);
		}
	}
	std::optional<size_t> SelectedEconomy() { return GetWorkspace().Selected; }
	std::optional<size_t> SelectedVariation() { return GetWorkspace().Variation; }
	std::optional<size_t> SelectedScenario() { return GetWorkspace().SelectedScenario; }
	PlaySettings& Settings() { return GetWorkspace().Play; }

	void RestoreSelection(std::optional<size_t> economy, std::optional<size_t> variation, std::optional<size_t> scenario) {
		if(!economy) return;
		auto& state = GetWorkspace();
		Refresh(state);
		if(!state.Saved.contains(*economy)) return;
		if(!Load(state, *economy, variation)) {
			if(!variation || !Load(state, *economy)) return;
			scenario.reset();
		}
		if(!Generators::SelectEconomy(*economy, state.Variation)) {
			state.Error = "Could not restore the economy editor.";
			return;
		}
		if(scenario) LoadScenario(state, *scenario);
	}

	static void SelectFirstScenario(Workspace& state) {
		for(const auto& [id, entry] : state.Scenarios) {
			if(entry.Value) { LoadScenario(state, id); return; }
		}
	}

	void EconomySaved(size_t id, std::optional<size_t> variation) {
		auto& state = GetWorkspace();
		auto previous = state.Selected == id && state.Variation == variation ? state.SelectedScenario : std::nullopt;
		Refresh(state);
		if(!Load(state, id, variation)) {
			ResetScenario(state);
			state.Selected.reset();
			state.Variation.reset();
			state.Variations.clear();
			state.Economy.reset();
			state.Scenarios.clear();
			return;
		}
		if(previous && state.Scenarios.contains(*previous)) LoadScenario(state, *previous);
		else SelectFirstScenario(state);
	}

	bool PlayCandidate(size_t economy, std::optional<size_t> variation, size_t scenario) {
		if(!CanRefresh()) return false;
		auto& state = GetWorkspace();
		Refresh(state);
		if(!Load(state, economy, variation) || !Generators::SelectEconomy(economy, variation) || !LoadScenario(state, scenario)) return false;
		auto prepared = PrepareSimulation(*state.Economy, state.Inputs);
		if(!prepared) { state.Error = prepared.error(); return false; }
		auto session = ManualSession::Create(*state.Economy, prepared->first, prepared->second);
		if(!session) { state.Error = session.error(); return false; }
		state.ManualPlaylist.reset();
		state.CompletedPlaylist = false;
		state.Opponent.reset();
		state.OpponentSelection.reset();
		state.OpponentLabel.clear();
		state.Manual = std::move(*session);
		state.ManualStarted = std::chrono::steady_clock::now();
		state.ManualFinished = state.RunCompleted = false;
		state.Error.clear();
		state.Status.clear();
		Screens::SetActive(Screen::Run);
		return true;
	}

	bool PlayPlaylist() {
		if(!CanRefresh()) return false;
		auto& state = GetWorkspace();
		StartPlaylist(state);
		return state.PlaylistError.empty();
	}

	static void ShutDownWorkspace(Workspace& state) {
		if(auto completed = state.GenerationWorker.ShutDown()) {
			ReceiveGeneration(state, std::move(*completed));
			if(!state.GenerationError.empty()) MessageBoxA(nullptr, state.GenerationError.c_str(), "Generation failed", MB_OK | MB_ICONERROR | MB_TASKMODAL);
		}
		while(std::any_of(state.GenerationSaveErrors.begin(), state.GenerationSaveErrors.end(), [](auto& error) { return !error.empty(); })) {
			if(MessageBoxA(nullptr, "Some generated candidates could not be fully saved. Retry, or cancel to discard unsaved candidate data and exit.",
				"Candidate save failed", MB_RETRYCANCEL | MB_ICONERROR | MB_TASKMODAL) != IDRETRY) break;
			SaveGenerated(state);
		}
		if(auto completed = state.Worker.ShutDown()) {
			if(!*completed) MessageBoxA(nullptr, completed->error().c_str(), "Simulation failed", MB_OK | MB_ICONERROR | MB_TASKMODAL);
			else ReceiveResult(state, std::move(*completed));
		}
		if(state.Manual) {
			if(!state.ManualFinished) {
				auto elapsed = std::chrono::duration_cast<BaseTime>(std::chrono::steady_clock::now() - state.ManualStarted);
				auto advanced = state.Manual->Advance(elapsed);
				if(!advanced) MessageBoxA(nullptr, advanced.error().c_str(), "Human run failed", MB_OK | MB_ICONERROR | MB_TASKMODAL);
			}
			HumanRun human{.Purchases = state.Manual->Actions(), .Elapsed = state.Manual->Elapsed(), .Stop = state.Manual->Stop(), .Playlist = state.ManualPlaylist};
			if(state.Economy->Click) human.ClickCount = state.Manual->ClickCount();
			if(auto score = state.Manual->Score()) human.Score = std::move(*score);
			while(true) {
				auto replay = ReplayHuman(*state.Economy, state.Inputs, human);
				if(replay) {
					state.Runs.push_back(std::move(*replay));
					state.RunIds.push_back(std::nullopt);
					state.Manual.reset();
					break;
				}
				auto message = replay.error() + "\n\nRetry replay, or cancel to discard this run and exit.";
				if(MessageBoxA(nullptr, message.c_str(), "Unable to replay human run", MB_RETRYCANCEL | MB_ICONERROR | MB_TASKMODAL) != IDRETRY) break;
			}
		}
		for(size_t i = 0; i < state.Runs.size(); ++i) {
			while(!state.RunIds[i]) {
				SaveRun(state, i);
				if(state.RunIds[i]) break;
				auto message = state.Error + "\n\nRetry saving, or cancel to discard this run and exit.";
				if(MessageBoxA(nullptr, message.c_str(), "Unable to save run", MB_RETRYCANCEL | MB_ICONERROR | MB_TASKMODAL) != IDRETRY) break;
			}
		}
		if(state.FeedbackRun && state.FeedbackDraft != PlaytestFeedback{0.5, 0.5, 0.5, 0.5} &&
			MessageBoxA(nullptr, "Save your unfinished playtest assessment before exiting? Choose No to discard it.",
				"Playtest feedback", MB_YESNO | MB_ICONQUESTION | MB_TASKMODAL) == IDYES) {
			while(!SubmitFeedback(state)) {
				auto message = state.FeedbackError + "\n\nRetry saving, or cancel to discard this assessment and exit.";
				if(MessageBoxA(nullptr, message.c_str(), "Unable to save feedback", MB_RETRYCANCEL | MB_ICONERROR | MB_TASKMODAL) != IDRETRY) break;
			}
		}
	}

	void ShutDown() { ShutDownWorkspace(GetWorkspace()); }

	static Workspace& Update() {
		auto& state = GetWorkspace();
		static bool initialized = false;
		if(!initialized) { Refresh(state); initialized = true; }
		if(auto completed = state.Worker.Poll()) ReceiveResult(state, std::move(*completed));
		if(auto completed = state.GenerationWorker.Poll()) ReceiveGeneration(state, std::move(*completed));
		if(state.Manual && !state.ManualFinished && !state.Worker.Running()) {
			auto elapsed = std::chrono::duration_cast<BaseTime>(std::chrono::steady_clock::now() - state.ManualStarted);
			auto advanced = state.Manual->Advance(elapsed);
			if(!advanced) { state.Error = advanced.error(); state.ManualFinished = true; }
			else if(state.Opponent) {
				auto replayed = state.Opponent->Advance(elapsed);
				if(!replayed) { state.Error = "Opponent replay failed: " + replayed.error(); state.ManualFinished = true; }
			} else if(state.Manual->Stop()) FinishManual(state);
		}
		return state;
	}

	static void RenderMessages(const Workspace& state) {
		if(!state.Error.empty()) ImGui::TextWrapped("%s", state.Error.c_str());
		if(!state.Status.empty()) ImGui::TextUnformatted(state.Status.c_str());
	}

	void RenderSelection() {
		auto& state = Update();
		auto blocked = Running() || ScenarioDirty(state) || HasUnsavedRuns(state) || Generators::HasUnsavedChanges();
		ImGui::BeginDisabled(blocked);
		auto select = [&](size_t id, std::optional<size_t> variation) {
			if(Load(state, id, variation)) {
				if(!Generators::SelectEconomy(id, variation)) state.Error = "Could not load the economy editor.";
				else SelectFirstScenario(state);
			}
		};
		if(ImGui::BeginTable("Selection", 3, ImGuiTableFlags_SizingStretchSame)) {
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Economy"); ImGui::SameLine();
			ImGui::SetNextItemWidth(-1);
			auto economyName = state.Selected && state.Saved.contains(*state.Selected) ? state.Saved.at(*state.Selected).Name.c_str() : "<none>";
			if(ImGui::BeginCombo("##Economy", economyName)) {
				for(const auto& [id, entry] : state.Saved) {
					ImGui::PushID(std::to_string(id).c_str());
					auto name = entry.Error.empty() ? (entry.Name.empty() ? "(Unnamed)" : entry.Name.c_str()) : "(Unreadable)";
					if(ImGui::Selectable(name, state.Selected == id) && state.Selected != id) select(id, {});
					if(!entry.Error.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry.Error.c_str());
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Variation"); ImGui::SameLine();
			ImGui::SetNextItemWidth(-1);
			auto variationLabel = [&](size_t id) {
				auto entry = state.Variations.find(id);
				auto name = entry == state.Variations.end() ? std::string{"Unavailable"} : entry->second.Name;
				if(state.Selected && state.Saved.contains(*state.Selected)) {
					auto prefix = state.Saved.at(*state.Selected).Name + " - ";
					if(name.starts_with(prefix)) name.erase(0, prefix.size());
				}
				return std::to_string(id) + ": " + name;
			};
			auto label = state.Variation ? variationLabel(*state.Variation) : "Original";
			ImGui::BeginDisabled(!state.Economy);
			if(ImGui::BeginCombo("##Variation", label.c_str())) {
				if(ImGui::Selectable("Original", !state.Variation) && state.Variation) select(*state.Selected, {});
				std::optional<size_t> selected;
				for(const auto& [id, entry] : state.Variations) {
					auto name = variationLabel(id);
					if(!entry.Error.empty()) name += " (Unreadable)";
					if(ImGui::Selectable(name.c_str(), state.Variation == id) && state.Variation != id) selected = id;
					if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry.Error.empty() ? entry.Name.c_str() : entry.Error.c_str());
				}
				if(selected) select(*state.Selected, selected);
				ImGui::EndCombo();
			}
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", label.c_str());
			ImGui::EndDisabled();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Scenario"); ImGui::SameLine();
			ImGui::SetNextItemWidth(-1);
			auto scenarioName = state.SelectedScenario ? state.ScenarioName.c_str() : "<none>";
			ImGui::BeginDisabled(!state.Economy);
			if(ImGui::BeginCombo("##Scenario", scenarioName)) {
				for(const auto& [id, entry] : state.Scenarios) {
					ImGui::PushID(std::to_string(id).c_str());
					auto name = entry.Value ? entry.Value->Name.c_str() : "(Unreadable)";
					if(ImGui::Selectable(name, state.SelectedScenario == id) && state.SelectedScenario != id) LoadScenario(state, id);
					if(!entry.Error.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry.Error.c_str());
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			ImGui::EndDisabled();
			ImGui::EndTable();
		}
		ImGui::EndDisabled();
		if(blocked && !Running()) ImGui::TextDisabled("Save or discard edits and save unsaved runs before switching.");
		if(Screens::GetActive() != Screen::Economies) {
			if(Generators::HasUnsavedChanges()) ImGui::TextWrapped("The economy has unsaved changes. Scenarios and runs use the last saved economy.");
			if(!Generators::Error().empty()) ImGui::TextWrapped("%s", Generators::Error().c_str());
		}
		if(!state.Error.empty()) ImGui::TextWrapped("%s", state.Error.c_str());
		RenderFeedbackEditor(state);
	}

	void RenderScenarios() {
		auto& state = Update();
		ImGui::TextUnformatted("Scenarios");
		ImGui::Separator();
		ImGui::BeginDisabled(state.Worker.Running());
		RenderSettings(state);
		ImGui::EndDisabled();
		RenderMessages(state);
	}

	void RenderRun() {
		auto& state = Update();
		::RenderRun(state);
		RenderMessages(state);
	}

	void RenderResults() {
		auto& state = Update();
		::RenderResults(state);
		RenderMessages(state);
	}

	void RenderPlaylists() {
		auto& state = Update();
		if(!state.PlaylistsLoadAttempted) RefreshPlaylists(state);
		ImGui::TextUnformatted("Playlist");
		ImGui::Separator();
		RenderPlaylistCompletion(state);
		if(state.Manual || state.FeedbackRun) return;
		ImGui::TextWrapped("Play an item, then rate it to remove it from the queue. Runs and feedback remain saved.");
		auto blocked = Running() || ScenarioDirty(state) || HasUnsavedRuns(state) || Generators::HasUnsavedChanges();
		ImGui::BeginDisabled(blocked);
		if(!state.PlaylistsLoaded) {
			ImGui::TextWrapped("%s", state.PlaylistError.c_str());
			ImGui::EndDisabled();
			return;
		}
		{
			ImGui::BeginDisabled(!state.Selected || !state.SelectedScenario);
			if(ImGui::Button("Add selected scenario")) {
				try {
					state.PlaylistStore.Add({{*state.Selected, state.Variation, *state.SelectedScenario}});
					RefreshPlaylists(state);
				} catch(const std::exception& error) { state.PlaylistError = error.what(); }
			}
			ImGui::EndDisabled();
			ImGui::TextDisabled("Duplicate entries are allowed; adding saves immediately.");
			auto items = state.Playlist;
			ImGui::Text("%zu items queued", items.size());
			ImGui::PushID("Queue controls");
			ImGui::BeginDisabled(items.empty());
			if(ImGui::Button("Play")) StartPlaylist(state);
			ImGui::EndDisabled();
			ImGui::PopID();
			std::optional<size_t> remove;
			if(ImGui::CollapsingHeader("Items")) {
				auto unstarted = std::count_if(items.begin(), items.end(), [](auto& item) { return !item.Started; });
				ImGui::BeginDisabled(unstarted < 2);
				if(ImGui::Button("Shuffle remaining")) {
					try {
						state.PlaylistStore.Shuffle(static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
						RefreshPlaylists(state);
						items = state.Playlist;
					} catch(const std::exception& error) { state.PlaylistError = error.what(); }
				}
				ImGui::EndDisabled();
				for(auto& item : items) {
					ImGui::PushID(std::to_string(item.Id).c_str());
					if(ImGui::SmallButton("Remove")) ImGui::OpenPopup("Remove item?");
					if(ImGui::BeginPopupModal("Remove item?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
						ImGui::TextWrapped("Remove this entry from the queue? Any saved run or assessment will be kept.");
						if(ImGui::Button("Remove entry")) { remove = item.Id; ImGui::CloseCurrentPopup(); }
						ImGui::SameLine();
						if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
						ImGui::EndPopup();
					}
					ImGui::SameLine();
					ImGui::TextWrapped("%s%s", item.Started ? "[In progress] " : "", state.PlaylistLabels[item.Id].c_str());
					auto variation = item.Target.VariationId ? std::to_string(*item.Target.VariationId) : "Original";
					ImGui::TextDisabled("Economy %zu / %s / Scenario %zu (entry %zu)",
						item.Target.EconomyId, variation.c_str(), item.Target.ScenarioId, item.Id);
					ImGui::PopID();
				}
			}
			if(remove) {
				try {
					state.PlaylistStore.Remove(*remove);
					RefreshPlaylists(state);
				} catch(const std::exception& error) { state.PlaylistError = error.what(); }
			}
		}
		ImGui::EndDisabled();
		if(blocked) ImGui::TextDisabled("Finish current work and save or discard edits before changing playlists.");
		if(!state.PlaylistError.empty()) ImGui::TextWrapped("%s", state.PlaylistError.c_str());
		RenderMessages(state);
	}

	void RenderGeneration() {
		struct Settings : EconomyTool::GenerationSettings {
			std::string Profile;
			EconomyTool::GenerationPresets Store{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "generation_presets.json"};
			std::map<std::string, EconomyTool::GenerationSettings> Presets;
			std::string Name, SavedName, Error;
			bool Loaded{false}, LoadAttempted{false}, Editing{false};
		};
		static Settings settings;
		auto& state = Update();
		if(Screens::RefreshRequested()) {
			settings.Loaded = false;
			settings.LoadAttempted = false;
		}
		LoadFitnessProfiles(state);
		ImGui::TextUnformatted("Economy generation");
		ImGui::TextDisabled("Retained candidates are saved as variations; the original is unchanged.");
		auto running = state.GenerationWorker.Running();
		ImGui::BeginDisabled(running);
		ImGui::SeparatorText("Evaluation setup");
		ImGui::Text("Scenario: %s", state.SelectedScenario ? state.ScenarioName.c_str() : "<choose above>");
		if(ScenarioDirty(state)) ImGui::TextDisabled("Scenario has unsaved edits.");
		if(ImGui::BeginCombo("Fitness profile", settings.Profile.empty() ? "<choose saved profile>" : settings.Profile.c_str())) {
			for(auto& [name, targets] : state.FitnessProfiles)
				if(ImGui::Selectable(name.c_str(), settings.Profile == name)) settings.Profile = name;
			ImGui::EndCombo();
		}
		if(!state.FitnessError.empty()) ImGui::TextWrapped("%s", state.FitnessError.c_str());
		if(ImGui::SmallButton("Edit fitness profiles")) Screens::SetActive(Screen::Fitness);
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Uses saved profile values, not unsaved Fitness tab edits.");
		ImGui::InputScalar("Search seed", ImGuiDataType_U64, &settings.Seed);
		if(!settings.LoadAttempted) {
			settings.LoadAttempted = true;
			try {
				settings.Presets = settings.Store.Load();
				if(!settings.Presets.contains(settings.SavedName)) settings.SavedName.clear();
				settings.Loaded = true;
				settings.Error.clear();
			}
			catch(const std::exception& error) { settings.Error = error.what(); }
		}
		ImGui::SeparatorText("Search preset");
		if(ImGui::BeginCombo("Preset", settings.SavedName.empty() ? "<custom>" : settings.SavedName.c_str())) {
			for(auto& [name, preset] : settings.Presets) {
				if(ImGui::Selectable(name.c_str(), settings.SavedName == name)) {
					EconomyTool::ApplyGenerationPreset(settings, EconomyTool::DescribeGenerationPreset(preset));
					settings.Name = settings.SavedName = name;
					settings.Error.clear();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		ImGui::Checkbox("Edit search settings", &settings.Editing);
		auto savedSearch = static_cast<EconomyTool::GenerationSettings>(settings);
		EconomyTool::ApplyGenerationPreset(savedSearch, EconomyTool::DescribeGenerationPreset(
			settings.SavedName.empty() ? EconomyTool::GenerationSettings{} : settings.Presets.at(settings.SavedName)));
		auto presetDirty = savedSearch != static_cast<EconomyTool::GenerationSettings>(settings) || settings.Name != settings.SavedName;
		ImGui::Text("Keep %d; %d starts x %d variations; up to %d passes / %.0f s%s",
			settings.Keep, settings.Starts, settings.Variations, settings.MaxPasses, settings.SearchSeconds,
			presetDirty ? " (unsaved preset edits)" : "");
		ImGui::SeparatorText("Variation");
		ImGui::TextDisabled("Cost curves must outgrow the generator's income family.");
		ImGui::Checkbox("Income", &settings.VaryIncome);
		ImGui::SameLine();
		ImGui::Checkbox("Costs", &settings.VaryCosts);
		ImGui::SameLine();
		ImGui::Checkbox("Payout intervals", &settings.VaryIntervals);
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Vary base intervals without compensating payout amounts; average income changes. Interval curves and thresholds stay fixed.");
		ImGui::Checkbox("Click income", &settings.VaryClickIncome);
		ImGui::SameLine();
		ImGui::Checkbox("Click upgrade costs", &settings.VaryClickCosts);
		ImGui::SameLine();
		ImGui::Checkbox("Click curve families", &settings.VaryClickShapes);
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Let selected click curves change family and growth rate, even without \"Vary curve shapes\".");
		ImGui::Checkbox("Prestige requirement", &settings.VaryPrestigeRequirement);
		ImGui::SameLine();
		ImGui::Checkbox("Prestige income bonus", &settings.VaryPrestigeBonus);
		if(settings.VaryPrestigeRequirement) {
			ImGui::TextDisabled("Required balance = first * growth ^ level (logarithmic sampling)");
			ImGui::InputDouble("Minimum first prestige", &settings.MinimumFirstPrestige, 0, 0, "%.6g");
			ImGui::InputDouble("Maximum first prestige", &settings.MaximumFirstPrestige, 0, 0, "%.6g");
			ImGui::InputDouble("Minimum prestige growth", &settings.MinimumPrestigeGrowth, 0, 0, "%.6g");
			ImGui::InputDouble("Maximum prestige growth", &settings.MaximumPrestigeGrowth, 0, 0, "%.6g");
		}
		if(settings.VaryPrestigeBonus) {
			ImGui::TextDisabled("Income multiplier = 1 + bonus * level");
			ImGui::InputDouble("Minimum prestige bonus", &settings.MinimumPrestigeBonus, 0, 0, "%.6g");
			ImGui::InputDouble("Maximum prestige bonus", &settings.MaximumPrestigeBonus, 0, 0, "%.6g");
		}
		ImGui::Checkbox("Threshold bonuses", &settings.VaryThresholds);
		if(settings.VaryThresholds) {
			ImGui::InputDouble("Minimum income threshold multiplier", &settings.MinimumThresholdMultiplier, 0, 0, "%.2f");
			ImGui::InputDouble("Maximum income threshold multiplier", &settings.MaximumThresholdMultiplier, 0, 0, "%.2f");
			ImGui::Checkbox("Generate cost thresholds", &settings.GenerateCostThresholds);
			if(settings.GenerateCostThresholds) {
				ImGui::InputDouble("Minimum cost threshold multiplier", &settings.MinimumCostThresholdMultiplier, 0, 0, "%.2f");
				ImGui::InputDouble("Maximum cost threshold multiplier", &settings.MaximumCostThresholdMultiplier, 0, 0, "%.2f");
			}
			ImGui::InputDouble("Threshold jitter (%)", &settings.ThresholdJitterPercent, 0, 0, "%.2f");
			ImGui::TextWrapped("Thresholds at 5, 10, 25: independently sampled local income/cost multipliers; global income bonuses fixed at 2x. Interpolate by count, jitter within the range, then sort upward. Cost increases apply to subsequent purchases. Replaces selected thresholds at these counts; other thresholds remain. A* is unsupported.");
		}
		ImGui::BeginDisabled(!settings.VaryIncome && !settings.VaryCosts);
		ImGui::Checkbox("Vary curve shapes", &settings.VaryShapes);
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Also vary logarithmic, fractional-power, linear, polynomial, and exponential families and parameters within the selected scope. Replaces expressions using only x; preserves income at x=1 and cost at x=0 before magnitude changes.");
		if(settings.VaryShapes) {
			ImGui::BeginDisabled(!settings.VaryIncome);
			ImGui::Checkbox("Share income curve family", &settings.ShareIncomeFamily);
			ImGui::EndDisabled();
			ImGui::BeginDisabled(!settings.VaryCosts);
			ImGui::Checkbox("Share cost curve family", &settings.ShareCostFamily);
			ImGui::EndDisabled();
		}
		ImGui::EndDisabled();
		if(settings.VaryIntervals) {
			ImGui::InputDouble("Minimum base interval (s)", &settings.MinimumIntervalSeconds, 0, 0, "%.3f");
			ImGui::InputDouble("Maximum base interval (s)", &settings.MaximumIntervalSeconds, 0, 0, "%.3f");
		}
		ImGui::TextDisabled("Preserve resources, material-cost links, interval curves, and thresholds outside the selected scope.");
		if(settings.Editing) {
			ImGui::SeparatorText("Search breadth");
			ImGui::InputInt("Starting economies", &settings.Starts, 0);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Maximum mutation parents; unfilled slots explore fresh broad starts. The original is retained as a baseline.");
			ImGui::InputInt("Variations per start / pass", &settings.Variations, 0);
			ImGui::InputInt("Candidates to keep", &settings.Keep, 0);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Identical purchase sequences, purchase times, completion times, and stop reasons are always deduplicated.");
			ImGui::InputDouble("Minimum diversity (0 = off)", &settings.MinimumDiversity, 0, 0, "%.3g");
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Candidates and mutation parents must play at least this differently (0-1), so fewer than requested may be kept. Higher-scoring candidates win.");
			ImGui::InputDouble("Mutation size (%)", &settings.MutationPercent, 0, 0, "%.3g");
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Mutate a magnitude or an enabled shape or payout interval. Fresh starts vary all selected parameters over a wider log range; payout intervals are rounded to milliseconds within the configured bounds.");
			ImGui::SeparatorText("Candidate evaluation");
			ImGui::Checkbox("Optimize retained candidates after search", &settings.DeferredOptimization);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Rank during search using screening fitness, then optimize and rescore retained candidates. Final optimization uses a separate time budget per candidate.");
			ImGui::BeginDisabled(settings.DeferredOptimization);
			ImGui::Checkbox("Intelligent finalist benchmark", &settings.IntelligentFinalists);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Re-evaluate finalists with Prestige Cycles when prestige is enabled, otherwise Milestone Hybrid, using the overall search budget before separately time-limited purchase optimization.");
			ImGui::EndDisabled();
			auto strategyChoice = settings.Strategy == GE::StrategyKind::Lookahead ? 1 : settings.Strategy == GE::StrategyKind::Random ? 2
				: settings.Strategy == GE::StrategyKind::Opportunist ? 3 : settings.Strategy == GE::StrategyKind::Hybrid ? 4 : settings.Strategy == GE::StrategyKind::AStar ? 5 : settings.Strategy == GE::StrategyKind::MilestoneHybrid ? 6 : settings.Strategy == GE::StrategyKind::PrestigeCycles ? 7 : settings.Strategy == GE::StrategyKind::ExtendedOpportunist ? 8 : 0;
			ImGui::Combo("Screening strategy", &strategyChoice, "Greedy\0Lookahead\0Random\0Opportunist\0Hybrid\0A* 2-choice\0Milestone Hybrid\0Prestige Cycles\0Extended Opportunist\0");
			if(strategyChoice == 5) ImGui::TextWrapped("A* 2-choice can spend 5 seconds / 100,000 stored nodes per candidate, including Opportunist initialization. Searches last/next-tier purchases; requires monotone own-count income and fixed intervals. Slower than Opportunist screening; no global optimality claim.");
			if(strategyChoice == 1 || strategyChoice == 4 || strategyChoice == 6 || strategyChoice == 7) ImGui::InputInt("Screening lookahead depth (1-3)", &settings.LookaheadDepth, 0);
			if(strategyChoice == 3 || strategyChoice == 4 || strategyChoice == 6 || strategyChoice == 7 || strategyChoice == 8) ImGui::TextDisabled("These strategies require one balance resource for all income and costs.");
			if(strategyChoice == 6) ImGui::TextWrapped("Depth counts committed purchase bundles, including next local/global milestones. Start with depth 1; higher depths multiply branching.");
			if(strategyChoice == 7) ImGui::TextWrapped("Requires prestige. Compares cycle-by-cycle routes ending at different multipliers; fitness does not force the solver to take the target number of resets.");
			settings.Strategy = strategyChoice == 1 ? GE::StrategyKind::Lookahead : strategyChoice == 2 ? GE::StrategyKind::Random
				: strategyChoice == 3 ? GE::StrategyKind::Opportunist : strategyChoice == 4 ? GE::StrategyKind::Hybrid : strategyChoice == 5 ? GE::StrategyKind::AStar
				: strategyChoice == 6 ? GE::StrategyKind::MilestoneHybrid : strategyChoice == 7 ? GE::StrategyKind::PrestigeCycles
				: strategyChoice == 8 ? GE::StrategyKind::ExtendedOpportunist : GE::StrategyKind::Greedy;
			ImGui::InputInt("Finalists per pass (across all starts)", &settings.Finalists, 0);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Top screening scores become mutation parents; in the legacy pipeline they also advance to purchase-sequence optimization.");
			if(ImGui::BeginCombo("Purchase optimizer", GE::FindHillClimbMode(settings.OptimizerMode)->Label)) {
				for(auto& info : GE::HillClimbModes)
					if(ImGui::Selectable(info.Label, settings.OptimizerMode == info.Mode)) settings.OptimizerMode = info.Mode;
				ImGui::EndCombo();
			}
			ImGui::InputInt("Optimizer passes per finalist", &settings.OptimizerPasses, 0);
			ImGui::InputInt("Optimizer restarts (0 = off)", &settings.OptimizerRestarts, 0);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Uses the search seed. All attempts share the finalist's pass and time budgets, including the original economy.");
			ImGui::InputDouble("Optimizer time per finalist (s)", &settings.OptimizerSeconds, 0, 0, "%.3g");
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Equal limits for every finalist; stop at whichever optimizer limit is reached first.");
			ImGui::SeparatorText("Search budget");
			ImGui::InputInt("CPU workers (0 = automatic)", &settings.Workers, 0);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("One shared budget for variations and purchase optimization; capped to available logical processors. Automatic leaves one processor free.");
			ImGui::InputInt("Maximum search passes", &settings.MaxPasses, 0);
			ImGui::InputDouble("Overall time limit (s)", &settings.SearchSeconds, 0, 0, "%.3g");
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Limits search across all starts. Deferred final optimization uses a separate per-candidate limit.");
			ImGui::InputInt("Stop after passes without improvement", &settings.StalledPasses, 0);
			std::array<char, 256> name{};
			settings.Name.copy(name.data(), name.size() - 1);
			if(ImGui::InputText("Preset name", name.data(), name.size())) settings.Name = name.data();
			ImGui::BeginDisabled(!settings.Loaded);
			if(ImGui::Button(settings.Name == settings.SavedName ? "Save preset" : "Save as new preset")) {
				try {
					if(settings.Name != settings.SavedName && settings.Presets.contains(settings.Name))
						throw std::invalid_argument("Preset already exists. Select it to update it.");
					auto presets = settings.Presets;
					EconomyTool::GenerationSettings search;
					EconomyTool::ApplyGenerationPreset(search, EconomyTool::DescribeGenerationPreset(settings));
					presets[settings.Name] = search;
					settings.Store.Save(presets);
					settings.Presets = std::move(presets);
					settings.SavedName = settings.Name;
					settings.Error.clear();
				} catch(const std::exception& error) { settings.Error = error.what(); }
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if(ImGui::Button("Reset search settings")) {
				EconomyTool::ApplyGenerationPreset(settings, EconomyTool::DescribeGenerationPreset(
					settings.SavedName.empty() ? EconomyTool::GenerationSettings{} : settings.Presets.at(settings.SavedName)));
				settings.Name = settings.SavedName;
				settings.Error.clear();
			}
		}
		if(!settings.Error.empty()) ImGui::TextWrapped("%s", settings.Error.c_str());
		auto valid = EconomyTool::ValidateGenerationSettings(settings);
		if(!valid) ImGui::TextWrapped("%s", valid.error().c_str());
		auto unsaved = std::any_of(state.GenerationSaveErrors.begin(), state.GenerationSaveErrors.end(), [](auto& error) { return !error.empty(); });
		ImGui::BeginDisabled(!valid || !state.Economy || !state.SelectedScenario || ScenarioDirty(state) || Generators::HasUnsavedChanges()
			|| !state.FitnessLoaded || !state.FitnessProfiles.contains(settings.Profile) || unsaved);
		if(ImGui::Button("Generate candidates")) {
			try {
				state.GenerationWorker.Start({state.ScenarioName, *state.Economy, state.Inputs}, state.FitnessProfiles.at(settings.Profile), settings);
				state.GenerationScenarioName = state.ScenarioName;
				state.GenerationEconomyId = state.Selected;
				state.GenerationError.clear();
				state.Generated.reset();
				state.GeneratedIds.clear();
				state.GenerationSaveErrors.clear();
			} catch(const std::exception& error) { state.GenerationError = error.what(); }
		}
		ImGui::EndDisabled();
		ImGui::EndDisabled();
		if(running) {
			if(ImGui::Button("Cancel generation (keep completed candidates)")) state.GenerationWorker.Cancel();
			if(auto progress = state.GenerationWorker.Progress()) {
				ImGui::Text("Passes: %zu | Simulated: %zu | Rejected: %zu | Retained: %zu", progress->Passes, progress->Evaluated, progress->Rejected, progress->Kept);
				if(progress->BestScore) ImGui::Text("Best fitness: %.4f", *progress->BestScore);
			}
		}
		if(!state.GenerationError.empty()) ImGui::TextWrapped("%s", state.GenerationError.c_str());
		if(!state.Generated) return;
		auto& result = *state.Generated;
		ImGui::SeparatorText("Generated candidates");
		ImGui::Text("%s | Workers: %zu | Passes: %zu | Simulated: %zu | Rejected: %zu", result.Stop.c_str(), result.Workers, result.Passes, result.Evaluated, result.Rejected);
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Optimizer: %zu evaluations, %zu completed passes.", result.OptimizerEvaluations, result.OptimizerCompletedPasses);
		RenderGenerationDiagnostics(result.Diagnostics, result.Workers);
		if(result.BaselineScore) ImGui::Text(result.DeferredOptimization ? "Original screening fitness: %.4f" : "Original fitness: %.4f", *result.BaselineScore);
		if(result.DeferredOptimization && result.BaselineScore)
			ImGui::TextDisabled("Screening and optimized fitness may use different weights.");
		if(result.DeferredOptimization && result.Stop == "Cancelled" && !result.Candidates.empty())
			ImGui::TextDisabled("Cancelled: candidates show screening fitness and unoptimized runs.");
		if(!result.LastRejection.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("Last rejection: %s", result.LastRejection.c_str());
		if(result.Candidates.empty()) ImGui::TextDisabled("No completed candidates retained.");
		if(unsaved && ImGui::Button("Retry candidate saves")) SaveGenerated(state);
		if(ImGui::BeginTable("Generated economies", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame)) {
			for(auto label : {"Variation", "Fitness", "Completion (s)", "Playtest"}) ImGui::TableSetupColumn(label);
			ImGui::TableHeadersRow();
			for(size_t i = 0; i < result.Candidates.size(); ++i) {
				auto& saved = state.GeneratedIds[i];
				auto& candidate = result.Candidates[i];
				ImGui::PushID(static_cast<int>(i));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				if(saved.VariationId) ImGui::Text("%s %zu", candidate.Scope.c_str(), *saved.VariationId);
				else ImGui::TextUnformatted("Unsaved candidate");
				if(auto& rule = candidate.Source.Economy.Prestige; rule && ImGui::IsItemHovered())
					ImGui::SetTooltip(rule->Compounding ? "Requirement: %s\nIncome: (1 + %.6g) ^ p" : "Requirement: %s\nIncome: 1 + %.6g * p",
						rule->Requirement.c_str(), rule->BonusPerLevel);
				ImGui::TableNextColumn(); ImGui::Text("%.4f", candidate.Fitness.Score);
				ImGui::TableNextColumn(); ImGui::Text("%.2f", std::chrono::duration<double>(candidate.Optimized ? candidate.Optimized->Result.Elapsed : candidate.Source.Result.Elapsed).count());
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(Running() || ScenarioDirty(state) || HasUnsavedRuns(state) || Generators::HasUnsavedChanges()
					|| !state.GenerationSaveErrors[i].empty() || !saved.EconomyId || !saved.VariationId || !saved.ScenarioId);
				if(ImGui::SmallButton("Open run tab")) {
					if(Load(state, *saved.EconomyId, saved.VariationId) && Generators::SelectEconomy(*saved.EconomyId, saved.VariationId) && LoadScenario(state, *saved.ScenarioId)) Screens::SetActive(Screen::Run);
				}
				ImGui::EndDisabled();
				if(!state.GenerationSaveErrors[i].empty()) ImGui::TextWrapped("Save failed: %s", state.GenerationSaveErrors[i].c_str());
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
	}

	void RenderFitness() {
		auto& state = Update();
		ImGui::TextUnformatted("Fitness");
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Named profiles are shared across economies; saved runs are not modified.");
		RenderFitnessProfiles(state);
		state.FitnessComparison.reset();
		if(!state.Runs.empty()) {
			if(!state.FitnessRun) state.FitnessRun = 0;
			if(ImGui::BeginCombo("Scored run", ::RunLabel(state, *state.FitnessRun).c_str())) {
				for(size_t i = 0; i < state.Runs.size(); ++i) {
					ImGui::PushID(static_cast<int>(i));
					if(ImGui::Selectable(::RunLabel(state, i).c_str(), state.FitnessRun == i)) state.FitnessRun = i;
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			auto& run = state.Runs[*state.FitnessRun];
			state.FitnessComparison = EconomyTool::FindFitnessComparison(state.Runs, *state.FitnessRun);
			if(ImGui::BeginTable("Run facts", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame)) {
				for(auto label : {"Objective type", "Objective reached", "Action count"}) ImGui::TableSetupColumn(label);
				ImGui::TableHeadersRow(); ImGui::TableNextRow();
				ImGui::TableNextColumn(); ImGui::TextUnformatted(GoalName(run.Options));
				ImGui::TableNextColumn(); ImGui::TextUnformatted(run.Result.Stop == GE::SimulationStop::ObjectiveReached ? "Yes" : "No");
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", StopName(run.Result.Stop));
				ImGui::TableNextColumn(); ImGui::Text("%zu", run.Result.Actions.size());
				ImGui::EndTable();
			}
			if(state.FitnessComparison) ImGui::Text("%s: %s", run.HillClimb ? "Source" : "Optimized", ::RunLabel(state, *state.FitnessComparison).c_str());
		}
		ImGui::SeparatorText("Targets");
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Ranges have zero penalty inside their bounds. Curves compare RMS relative error in percent. Penalty distance gives 0.5 penalty at that distance/error; weight zero disables a metric.");
		auto percentFinalWait = state.FitnessSettings.FinalWaitUnits == EconomyTool::FinalWaitUnit::CompletionPercent;
		std::array names{"Purchase waits (s)", "Same-generator streaks", "Completion time (s)", "Optimization gain (%)",
			percentFinalWait ? "Final wait (% of runtime)" : "Final wait (s)", "Accelerating stretches (%)",
			state.FitnessSettings.MaximumWaitEraPercent ? "Maximum wait (% of expected era)" : "Maximum wait (s)",
			state.FitnessSettings.EraCount ? "Era duration (% of target)" : "Progression phase (% of equal share)",
			"Prestige resets", "Prestige cycles (% of target)", "Purchase pace", "Longest forced wait (s)", "Longest strategic wait (s)",
			"Opening click income share (%)", "Post-opening click income share (%)",
			"Final-third click income share (%)", "Opening cost (power of ten)", "Final tier unlock (% of runtime)"};
		std::array settings{&state.FitnessSettings.PurchaseWait, &state.FitnessSettings.StreakLength,
			&state.FitnessSettings.CompletionTime, &state.FitnessSettings.OptimizationGain, &state.FitnessSettings.FinalWait,
			&state.FitnessSettings.AcceleratingStretches, &state.FitnessSettings.MaximumWait, &state.FitnessSettings.ProgressionPhase,
			&state.FitnessSettings.PrestigeCount, &state.FitnessSettings.PrestigeCycle, &state.FitnessSettings.PurchaseRate,
			&state.FitnessSettings.ForcedWait, &state.FitnessSettings.StrategicWait, &state.FitnessSettings.OpeningClickShare, &state.FitnessSettings.LaterClickShare,
			&state.FitnessSettings.LateClickShare, &state.FitnessSettings.OpeningCost, &state.FitnessSettings.FinalTierUnlock};
		ImGui::InputDouble("Prestige cycle duration growth", &state.FitnessSettings.PrestigeCycleGrowth, 0, 0, "%.4g");
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("1 gives equal cycles; 1.4 targets each cycle 40%% longer, including the final push.");
		ImGui::InputScalar("First era tier (zero-based)", ImGuiDataType_U64, &state.FitnessSettings.EraFirstTier);
		ImGui::InputScalar("Expected era count (0 = legacy phases)", ImGuiDataType_U64, &state.FitnessSettings.EraCount);
		ImGui::InputDouble("Era duration growth", &state.FitnessSettings.EraGrowth, 0, 0, "%.4g");
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Positive scalar: 1 gives equal eras, 0.75 faster eras, 2 doubling. First-ever unlocks span all prestige cycles. Opening and the following terminal tier are excluded; durations normalize to the observed selected era span.");
		if(ImGui::BeginTable("Fitness targets", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame)) {
			for(auto label : {"Measurement", "Target", "Minimum / expression", "Maximum", "Weight", "Penalty distance"}) ImGui::TableSetupColumn(label);
			ImGui::TableHeadersRow();
			for(size_t i = 0; i < settings.size(); ++i) {
				auto& target = *settings[i];
				ImGui::PushID(static_cast<int>(i));
				ImGui::TableNextRow();
				ImGui::TableNextColumn(); ImGui::TextUnformatted(names[i]);
				if(i == 5 && ImGui::IsItemHovered()) ImGui::SetTooltip("Consecutive strictly decreasing waits on the same generator earn k*k/(k+1) credit for k decreases, divided by all purchase transitions. Flat/increasing waits and generator changes reset the stretch; no purchases gives zero.");
				if(i == 6 && ImGui::IsItemHovered()) ImGui::SetTooltip("Seconds mode includes opening and final waits, with a saving exemption for most-balance goals. Era mode measures the largest gap as a percentage of its expected era duration, excluding opening and the terminal push; resets count as activity.");
				if(i == 7 && ImGui::IsItemHovered()) ImGui::SetTooltip("100 means the expected duration. Explicit eras use first-ever unlocks without restarting after prestige; skipped eras get zero duration. Count zero preserves legacy equal-share phases restarting after prestige. Penalties average across eras.");
				if(i == 8 && ImGui::IsItemHovered()) ImGui::SetTooltip("Number of resets on the scored route, not its income multiplier. Set min=max=4 to target four resets. The solver still minimizes time, not fitness.");
				if(i == 9 && ImGui::IsItemHovered()) ImGui::SetTooltip("100 means the target duration for that cycle. Combine with prestige count to avoid rewarding a run with no resets.");
				if(i == 10 && ImGui::IsItemHovered()) ImGui::SetTooltip("Generator and click upgrades in each tenth of the run up to the last purchase, per chosen time unit. Counts clicks with Buy Max: one per item every two seconds; resets are excluded.");
				if((i == 11 || i == 12) && ImGui::IsItemHovered()) ImGui::SetTooltip("Enable either wait weight to split gaps at the first affordable purchase or prestige. Strategic means an option was available, not necessarily worthwhile.");
				if(i == 16 && ImGui::IsItemHovered()) ImGui::SetTooltip("Cheapest first generator, as a power of ten: 0-3 means 1 to 1,000. Time-limit runs are measured as if rescaled to end at the target.");
				if(i == 17 && ImGui::IsItemHovered()) ImGui::SetTooltip("First-ever unlock of the following terminal tier for explicit eras, otherwise the last generator. Percent of actual runtime, unaffected by prestige rebuilding. Missing unlock gets full penalty; starting ownership unlocks at zero.");
				if(i >= 13 && i < 16 && ImGui::IsItemHovered()) ImGui::SetTooltip("Click income at 3 clicks/s as a share of total income in its output resource. Opening ends at the first higher-tier generator purchase, restarting after prestige; starting with a higher tier skips opening. Post-opening covers the rest of each cycle. Final-third covers the last third of the whole run, regardless of tier or prestige, and can overlap either phase. Shares and range penalties are time-weighted within each phase. Human runs use normalized replay.");
				ImGui::TableNextColumn();
				if(i < 2) {
					auto mode = target.Curve ? 1 : 0;
					ImGui::SetNextItemWidth(-1);
					if(ImGui::Combo("##Target", &mode, "Range\0Curve\0")) {
						if(mode == 1) target.Curve = i == 0 ? "2 + 0.1 * (x - 1)" : "1";
						else target.Curve.reset();
					}
				} else if(i == 4) {
					auto unit = static_cast<int>(state.FitnessSettings.FinalWaitUnits);
					ImGui::SetNextItemWidth(-1);
					if(ImGui::Combo("##Unit", &unit, "Seconds\0% of runtime\0"))
						state.FitnessSettings.FinalWaitUnits = static_cast<EconomyTool::FinalWaitUnit>(unit);
					if(ImGui::IsItemHovered()) ImGui::SetTooltip("Time after the last purchase. Percent uses actual completion time; changing units reinterprets the range and penalty distance.");
				} else if(i == 6) {
					auto unit = state.FitnessSettings.MaximumWaitEraPercent ? 1 : 0;
					ImGui::SetNextItemWidth(-1);
					if(ImGui::Combo("##Unit", &unit, "Seconds\0% of expected era\0"))
						state.FitnessSettings.MaximumWaitEraPercent = unit == 1;
				} else if(i == 10) {
					ImGui::SetNextItemWidth(-1);
					EconomyTool::Ui::TimeUnitCombo("##PaceUnit", state.FitnessSettings.PurchaseRateSeconds);
				} else ImGui::TextUnformatted("Range");
				for(auto value : {&target.Minimum, &target.Maximum, &target.Weight, &target.PenaltyDistance}) {
					ImGui::TableNextColumn();
					ImGui::PushID(value);
					ImGui::SetNextItemWidth(-1);
					if(target.Curve && value == &target.Minimum) {
						std::vector<char> expression(std::max(size_t{512}, target.Curve->size() + 256), '\0');
						target.Curve->copy(expression.data(), expression.size() - 1);
						if(ImGui::InputText("##Expression", expression.data(), expression.size())) target.Curve = expression.data();
					} else if(target.Curve && value == &target.Maximum) ImGui::TextDisabled("x = purchase");
					else ImGui::InputDouble("##Value", value, 0, 0, "%.6g");
					if(target.Curve && ImGui::IsItemHovered()) ImGui::SetTooltip("x is the one-based purchase number (streaks use their first purchase). Targets must be positive. Penalty distance is RMS relative error in percent; that error gives 0.5 penalty.");
					ImGui::PopID();
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if(auto valid = EconomyTool::ValidateFitnessTargets(state.FitnessSettings); !valid) {
			ImGui::TextWrapped("%s", valid.error().c_str());
			return;
		}
		if(state.Runs.empty()) { ImGui::TextDisabled("Select a scenario with runs to preview fitness."); return; }
		auto& run = state.Runs[*state.FitnessRun];
		auto activeSettings = state.FitnessSettings;
		if(!state.FitnessComparison) activeSettings.OptimizationGain.Weight = 0;
		auto result = EconomyTool::EvaluateFitness(run, activeSettings,
			state.FitnessComparison ? &state.Runs[*state.FitnessComparison] : nullptr);
		if(!result) { ImGui::TextWrapped("%s", result.error().c_str()); return; }
		for(size_t metric = 0; metric < 2; ++metric) {
			if(!settings[metric]->Curve) continue;
			GE::Curve curve{*settings[metric]->Curve};
			std::vector<double> x, actual, desired;
			auto previous = ZeroTime;
			size_t purchase = 0;
			for(size_t i = 0; i < run.Result.Actions.size(); ++i) {
				auto& action = run.Result.Actions[i];
				if(action.GeneratorIndex == run.Economy.Generators.size()) { previous = action.Elapsed; continue; }
				++purchase;
				if(metric == 1 && i > 0 && action.GeneratorIndex == run.Result.Actions[i - 1].GeneratorIndex) continue;
				auto target = EconomyTool::EvaluateFitnessCurve(curve, purchase);
				if(!target) { ImGui::TextWrapped("%s", target.error().c_str()); return; }
				x.push_back(static_cast<double>(purchase));
				desired.push_back(*target);
				if(metric == 0) {
					actual.push_back(Seconds(action.Elapsed - previous));
					previous = action.Elapsed;
				} else {
					size_t end = i + 1;
					while(end < run.Result.Actions.size() && run.Result.Actions[end].GeneratorIndex == action.GeneratorIndex) ++end;
					actual.push_back(static_cast<double>(end - i));
				}
			}
			if(ImPlot::BeginPlot(metric == 0 ? "Wait target vs actual" : "Streak target vs actual", ImVec2{-3 * ImGui::GetFontSize(), 220})) {
				ImPlot::SetupAxes("Purchase number", metric == 0 ? "Wait (s)" : "Streak length");
				ImPlot::PlotLine("Target", x.data(), desired.data(), static_cast<int>(x.size()));
				ImPlot::PlotLine("Actual", x.data(), actual.data(), static_cast<int>(x.size()));
				ImPlot::PlotScatter("Actual samples", x.data(), actual.data(), static_cast<int>(x.size()));
				ImPlot::EndPlot();
			}
		}
		ImGui::Text("Fitness: %.4f / 1 (higher is better)", result->Score);
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Sum of weighted metric contributions, up to 1.0.");
		if(ImGui::BeginTable("Fitness measurements", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame)) {
			for(auto label : {"Metric", "Avg", "Min", "Max", "Score"}) ImGui::TableSetupColumn(label);
			ImGui::TableHeadersRow();
			for(size_t i = 0; i < result->Measurements.size(); ++i) {
				if(i == 3 && !state.FitnessComparison) continue;
				auto& metric = result->Measurements[i];
				ImGui::TableNextRow();
				ImGui::TableNextColumn(); ImGui::Text("%s%s", names[i], settings[i]->Weight == 0 ? " (disabled)" : "");
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i == 3 ? "Source time / optimized time minus one, as a percentage."
					: i == 0 ? "Includes the first purchase wait, excludes the final idle tail. Human runs use replay timing; penalties are per wait."
					: i == 1 ? "Maximal same-generator streaks; penalties are per streak."
					: i == 4 ? "Completion minus last action time; the whole run if no actions. Percentage is of actual runtime (zero for an instantaneous run)."
					: i == 5 ? "Length-weighted share of strictly decreasing waits within same-generator stretches. Higher means more sustained acceleration."
					: i == 6 ? "Maximum idle interval in seconds, including the opening wait and final tail."
					: i == 7 ? "Phase shares relative to an equal share. The average is always 100; penalties use each phase separately."
					: i == 8 ? "Number of prestige resets on this route."
					: i == 9 ? "Cycle durations relative to their targets, including the final push."
					: i == 10 ? "Generator and click upgrades per minute of replay time."
					: i == 11 ? "Longest continuous time with no affordable action."
					: i == 12 ? "Longest time waiting while an action was affordable."
					: i == 16 ? "Power of ten of the cheapest first generator cost. Time-limit runs are measured as if rescaled to end at the target."
					: i >= 13 ? "Time-weighted click income share at 3 clicks/s. Range penalties are averaged over time; opening restarts after prestige. Late covers the final third of the run. An absent phase is unavailable, not zero."
					: "Elapsed simulation seconds.");
				for(auto value : {metric.Value, i < 2 || i == 7 || i == 9 || i >= 13 ? metric.Minimum : std::nullopt, i < 2 || i == 7 || i == 9 || i >= 13 ? metric.Maximum : std::nullopt}) {
					ImGui::TableNextColumn();
					if(value) ImGui::Text("%.4g", *value);
				}
				ImGui::TableNextColumn(); ImGui::Text("%.4f", metric.Contribution);
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Maximum contribution: %.4f", metric.WeightFraction);
			}
			ImGui::TableNextRow();
			ImGui::TableNextColumn(); ImGui::TextUnformatted("Total");
			ImGui::TableSetColumnIndex(4); ImGui::Text("%.4f", result->Score);
			ImGui::EndTable();
		}
		if(result->ForcedSeconds) ImGui::Text("Replay: %.1f s forced / %.1f s with an affordable option", *result->ForcedSeconds, *result->StrategicSeconds);
		if(result->ClickPhaseSeconds[0] || result->ClickPhaseSeconds[1])
			ImGui::Text("Click-share replay phases: %.1f s opening / %.1f s later", result->ClickPhaseSeconds[0], result->ClickPhaseSeconds[1]);
		if(!result->PrestigeCycleShares.empty() && ImGui::TreeNode("Prestige cycle time shares (includes final push)")) {
			for(size_t i = 0; i < result->PrestigeCycleShares.size(); ++i)
				ImGui::Text("Income x%.4g%s: %.1f%% (target %.1f%%)", run.Economy.PrestigeMultiplier(i),
					i + 1 == result->PrestigeCycleShares.size() ? " (finish)" : " (to reset)", result->PrestigeCycleShares[i], result->PrestigeCycleTargets[i]);
			ImGui::TreePop();
		}
		if(!result->ProgressionPhaseShares.empty() && ImGui::TreeNode("Progression phase time shares")) {
			for(size_t i = 0; i < result->ProgressionPhaseShares.size(); ++i)
				if(state.FitnessSettings.EraCount)
					ImGui::Text("%s: %.1f s (target %.1f s), maximum gap %.1f%% of target",
						run.Economy.Generators[state.FitnessSettings.EraFirstTier + i].Name.c_str(),
						result->EraActualSeconds[i], result->EraExpectedSeconds[i], result->EraMaximumWaitPercent[i]);
				else ImGui::Text("%s: %.1f%%", run.Economy.Generators[i].Name.c_str(), result->ProgressionPhaseShares[i]);
			ImGui::TreePop();
		}
		RenderFitnessRadar(*result);
	}
}
