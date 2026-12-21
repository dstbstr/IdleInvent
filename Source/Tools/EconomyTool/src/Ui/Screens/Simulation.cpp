#include <EconomyTool/Ui/Screens/Screens.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ManualSession.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <EconomyTool/Ui/SimulationRun.h>

#include <GE/Economy/GeneratorMarshaller.h>
#include <DesignPatterns/ServiceLocator.h>
#include <Platform/Platform.h>
#include <imgui.h>
#include <implot.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
	using namespace EconomyTool::Ui;

	struct Workspace {
		EconomyFiles Files{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies"};
		ScenarioFiles ScenarioStore{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies"};
		std::map<size_t, EconomyEntry> Saved;
		std::optional<size_t> Selected;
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
		bool ObjectiveLogScale{false};
		bool PacingLogScale{false};
		bool RunCompleted{false};
	};

	Workspace& GetWorkspace() {
		static Workspace state;
		return state;
	}

	void Refresh(Workspace& state) {
		try {
			state.Saved = state.Files.List();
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
		state.SelectedScenario.reset();
		state.SavedScenario.reset();
		state.CreatingScenario = false;
		state.ScenarioName.clear();
		state.Inputs = {};
		state.Runs.clear();
		state.RunIds.clear();
		state.UnreadableRuns.clear();
		state.OpponentSelection.reset();
		state.Opponent.reset();
		state.RunCompleted = false;
	}

	bool Load(Workspace& state, size_t id) {
		try {
			auto economy = state.Files.Load(id);
			auto scenarios = state.ScenarioStore.ListScenarios(id);
			ResetScenario(state);
			state.Economy = std::move(economy);
			state.Scenarios = std::move(scenarios);
			state.Selected = id;
			state.Error.clear();
			return true;
		} catch(const std::exception& error) { state.Error = error.what(); return false; }
	}

	bool LoadScenario(Workspace& state, size_t id) {
		try {
			auto& entry = state.Scenarios.at(id);
			if(!entry.Value) throw std::runtime_error("Cannot load scenario: " + entry.Error);
			std::ostringstream current, snapshot;
			GE::SerializeGenerators(*state.Economy, current);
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
			state.SavedScenario = *entry.Value;
			state.CreatingScenario = false;
			state.ScenarioName = entry.Value->Name;
			state.Inputs = entry.Value->Inputs;
			state.Runs = std::move(runs);
			state.RunIds = std::move(ids);
			state.UnreadableRuns = std::move(errors);
			state.OpponentSelection.reset();
			state.Opponent.reset();
			state.RunCompleted = false;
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
				state.OpponentSelection.reset();
			}
			state.Error = std::move(warning);
		} catch(const std::exception& error) { state.Error = error.what(); }
	}

	void SaveRun(Workspace& state, size_t index) {
		try {
			state.RunIds[index] = state.ScenarioStore.SaveRun(*state.Selected, *state.SelectedScenario, state.Runs[index]);
			state.Error.clear();
		} catch(const std::exception& error) { state.Error = std::string("Could not save run; retry from Results: ") + error.what(); }
	}

	void ReceiveResult(Workspace& state, BackgroundSimulationResult completed) {
		if(!completed) state.Error = completed.error();
		else if(*completed) {
			state.Runs.push_back(std::move(**completed));
			state.RunIds.push_back(std::nullopt);
			SaveRun(state, state.Runs.size() - 1);
			state.RunCompleted = true;
			if(state.ManualReplaying) { state.Manual.reset(); state.Opponent.reset(); }
		} else state.Status = state.ManualReplaying ? "Replay cancelled; retry to save the human run." : "Simulation cancelled; no completed result.";
		state.ManualReplaying = false;
	}

	void FinishManual(Workspace& state) {
		state.ManualFinished = true;
		try {
			HumanRun human{.Purchases = state.Manual->Actions(), .Elapsed = state.Manual->Elapsed(), .Stop = state.Manual->Stop()};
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
		case GE::SimulationStop::EventLimit: return "Event limit reached";
		case GE::SimulationStop::Cancelled: return "Cancelled";
		}
		return "Unknown";
	}

	const char* GoalName(GE::SimulationGoal goal) {
		switch(goal) {
		case GE::SimulationGoal::TimeLimit: return "Time limit";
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
		auto income = first->Inputs.Goal == GE::SimulationGoal::ResourceIncome;
		auto duration = ZeroTime;
		for(const auto& run : runs) if(run.Selected) duration = std::max(duration, run.Result.Elapsed);
		auto objectiveScaleChanged = ImGui::Checkbox("Log Y##Objective", &state.ObjectiveLogScale);
		if(objectiveScaleChanged) ImPlot::SetNextAxisToFit(ImAxis_Y1);
		if(state.ObjectiveLogScale) ImGui::TextDisabled("Log scale omits zero values and zero targets.");
		if(ImPlot::BeginPlot("Objective", ImVec2{-1, 260})) {
			ImPlot::SetupAxes("Elapsed time (s)", income ? "Income per second" : "Balance");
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
			ImPlot::PlotInfLines("Time limit", &limit, 1);
			ImPlot::EndPlot();
		}
		auto pacingScaleChanged = ImGui::Checkbox("Log Y##Pacing", &state.PacingLogScale);
		if(pacingScaleChanged) ImPlot::SetNextAxisToFit(ImAxis_Y1);
		if(state.PacingLogScale) ImGui::TextDisabled("Log scale omits zero waits.");
		if(ImPlot::BeginPlot("Purchase pacing", ImVec2{-1, 260})) {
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
			ImGui::InputDouble("Time limit (seconds)", &state.Inputs.TimeLimitSeconds);
			ImGui::InputInt("Action limit", &state.Inputs.MaxActions, 0);
			ImGui::InputInt("Event limit", &state.Inputs.MaxEvents, 0);
			ImGui::TextDisabled("Times use millisecond precision; event limit is at most 1,000,000.");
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
			if(state.Inputs.Goal == GE::SimulationGoal::TimeLimit) ImGui::TextDisabled("Time-limit runs plot selected resources; target amounts do not affect when they stop.");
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
				ImGui::Text("Neighbors better than pass start: %zu", progress->Improvements);
				if(progress->BestChangePosition) ImGui::Text("Best change: position %zu (zero-based)", *progress->BestChangePosition);
				else ImGui::TextUnformatted("Best change: none");
			}
		}
	}

	bool RenderLiveStats(Workspace& state, const ManualSession& session) {
		ImGui::Text("Elapsed: %.3f s", Seconds(session.Elapsed()));
		ImGui::Text("Purchases: %zu", session.Actions().size());
		if(session.Stop()) ImGui::Text("%s", StopName(*session.Stop()));
		ImGui::SeparatorText("Resources");
		auto rates = session.IncomeRates();
		if(!rates) { state.Error = rates.error(); return false; }
		for(const auto& [resource, rate] : *rates)
			ImGui::Text("%s: %.6g (+%.6g/s)", resource.c_str(), session.State().Resources.GetBalance(resource), rate);
		return true;
	}

	void RenderPlayer(Workspace& state) {
		auto& manual = *state.Manual;
		ImGui::SeparatorText("You");
		if(!RenderLiveStats(state, manual)) { state.ManualFinished = true; return; }
		if(manual.Stop() && state.Opponent) ImGui::TextWrapped("Your run is complete. Watch the opponent or finish and save.");
		ImGui::SeparatorText("Generators");
		for(size_t i = 0; i < state.Economy->Generators.size(); ++i) {
			ImGui::PushID(static_cast<int>(i));
			auto costs = manual.Costs(i);
			if(!costs) { state.Error = costs.error(); state.ManualFinished = true; ImGui::PopID(); break; }
			bool affordable = true;
			for(const auto& [resource, cost] : *costs) if(manual.State().Resources.GetBalance(resource) < cost) affordable = false;
			ImGui::BeginDisabled(!affordable || manual.Stop().has_value() || state.ManualFinished);
			if(ImGui::Button(state.Economy->Generators[i].Name.c_str())) {
				auto purchased = manual.Purchase(i);
				if(!purchased) { state.Error = purchased.error(); state.ManualFinished = true; }
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::Text("Owned: %zu", manual.State().Generators[i].Count);
			for(const auto& [resource, cost] : *costs) { ImGui::SameLine(); ImGui::Text("%s: %.6g", resource.c_str(), cost); }
			ImGui::PopID();
		}
		ImGui::BeginDisabled(state.ManualFinished);
		if(ImGui::Button("Finish and save")) FinishManual(state);
		ImGui::EndDisabled();
	}

	void RenderOpponent(Workspace& state) {
		auto& opponent = *state.Opponent;
		ImGui::SeparatorText(state.OpponentLabel.c_str());
		if(!RenderLiveStats(state, opponent.Session())) return;
		ImGui::SeparatorText("Generators");
		for(size_t i = 0; i < state.Economy->Generators.size(); ++i)
			ImGui::Text("%s: %zu", state.Economy->Generators[i].Name.c_str(), opponent.Session().State().Generators[i].Count);
		ImGui::SeparatorText("Purchases");
		if(ImGui::BeginChild("Opponent purchases", ImVec2{0, 180}, ImGuiChildFlags_Borders)) {
			auto follow = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
			for(size_t i = 0; i < opponent.CompletedPurchases(); ++i) {
				auto& action = opponent.Actions()[i];
				ImGui::Text("%zu. %s (%.3f s)", i + 1, state.Economy->Generators[action.GeneratorIndex].Name.c_str(), Seconds(action.Elapsed));
			}
			if(follow && opponent.CompletedPurchases()) ImGui::SetScrollHereY(1.0f);
		}
		ImGui::EndChild();
	}

	void RenderManual(Workspace& state) {
		ImGui::SeparatorText("Objective");
		if(state.Inputs.Goal == GE::SimulationGoal::TimeLimit) ImGui::Text("Run until %.3f s", state.Inputs.TimeLimitSeconds);
		else {
			ImGui::TextUnformatted(state.Inputs.Goal == GE::SimulationGoal::ResourceBalance ? "Reach all resource balances:" : "Reach all resource income rates:");
			for(const auto& [resource, target] : state.Inputs.Targets)
				ImGui::Text("%s: %.6g%s", resource.c_str(), target, state.Inputs.Goal == GE::SimulationGoal::ResourceIncome ? "/s" : "");
			ImGui::Text("Time limit: %.3f s", state.Inputs.TimeLimitSeconds);
		}
		if(state.ManualFinished) {
			ImGui::TextWrapped("The purchase sequence is finished. Replay uses the earliest affordable purchase times.");
			if(!state.Worker.Running()) {
				if(ImGui::Button("Retry replay and save")) FinishManual(state);
				ImGui::SameLine();
				if(ImGui::Button("Discard human run")) ImGui::OpenPopup("Discard human run?");
				if(ImGui::BeginPopupModal("Discard human run?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
					ImGui::TextUnformatted("Discard this purchase sequence? This cannot be undone.");
					if(ImGui::Button("Discard")) { state.Manual.reset(); state.Opponent.reset(); state.Error.clear(); ImGui::CloseCurrentPopup(); }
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
			if(state.Inputs.Strategy == GE::StrategyKind::Lookahead) {
				ImGui::InputInt("Lookahead depth (1-3)", &state.Inputs.LookaheadDepth, 0);
				ImGui::TextWrapped("Lookahead compares stopping with up to this many purchases. Time-limit runs maximize the sum of selected income rates; resource goals prefer earlier completion, then normalized progress. Tied purchases are selected by seed and preferred to stopping.");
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
		ImGui::BeginDisabled(state.Worker.Running());
		ImGui::SeparatorText("Runs");
		ImGui::InputInt("Optimizer batch size", &state.HillClimbBatchSize, 0);
		auto hardwareThreads = std::thread::hardware_concurrency();
		size_t workers = hardwareThreads > 2 ? hardwareThreads - 2 : 1;
		ImGui::TextDisabled("Optimizer workers: %zu (up to available candidates)", workers);
		if(state.HillClimbBatchSize <= 0) ImGui::TextUnformatted("Optimizer batch size must be positive.");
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
			ImGui::Checkbox("##Plot run", &run.Selected);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Include this run in the plots");
			ImGui::SameLine();
			auto converged = run.HillClimb && run.HillClimb->Converged;
			ImGui::BeginDisabled(converged || state.HillClimbBatchSize <= 0 || ScenarioDirty(state));
			if(ImGui::Button("Optimize")) {
				try {
					state.Worker.StartHillClimb(run, {.Workers = workers, .BatchSize = static_cast<size_t>(state.HillClimbBatchSize)});
					state.Started = std::chrono::steady_clock::now();
					state.Error.clear();
					state.Status.clear();
				} catch(const std::exception& error) { state.Error = std::string("Cannot start optimization: ") + error.what(); }
			}
			if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
				auto tooltip = converged ? "This run has reached a local optimum" : state.HillClimbBatchSize <= 0 ? "Enter a positive batch size" : "Hill climb from this purchase sequence until a local optimum is reached";
				ImGui::SetTooltip("%s", tooltip);
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if(ImGui::CollapsingHeader(label.c_str())) {
				ImGui::Text("%s, %.3f s simulated, %zu purchases", StopName(run.Result.Stop), Seconds(run.Result.Elapsed), run.Result.Actions.size());
				ImGui::Text("Processing time: %.3f s", std::chrono::duration<double>(run.ProcessingTime).count());
				if(run.HillClimb) {
					ImGui::Text("%s; %zu passes completed; %zu neighbors evaluated", run.HillClimb->Converged ? "Local optimum reached" : "Hill climb interrupted", run.HillClimb->CompletedPasses, run.HillClimb->Evaluations);
					ImGui::Text("Workers: %zu; batch size: %zu", run.HillClimb->Execution.Workers, run.HillClimb->Execution.BatchSize);
				}
				if(ImGui::TreeNode("Run details")) {
					ImGui::Text("Objective: %s", GoalName(run.Options.Goal));
					for(const auto& [resource, target] : run.Options.Targets) {
						if(run.Options.Goal == GE::SimulationGoal::TimeLimit) ImGui::Text("Plot resource: %s", resource.c_str());
						else ImGui::Text("Target %s: %.6g", resource.c_str(), target);
					}
					ImGui::Text("Time limit: %.3f s; action limit: %zu; event limit: %zu", Seconds(run.Options.TimeLimit), run.Options.MaxActions, run.Options.MaxEvents);
					if(run.Human) {
						ImGui::Text("Human play: %.3f s; %zu purchases; %s", Seconds(run.Human->Elapsed), run.Human->Purchases.size(), run.Human->Stop ? StopName(*run.Human->Stop) : "Finished early");
						if(!run.HillClimb && run.Result.Actions.size() < run.Human->Purchases.size()) ImGui::TextWrapped("The replay ended before completing the recorded purchase sequence.");
					} else ImGui::Text("%s: %s", run.HillClimb ? "Original strategy" : "Strategy", StrategyLabel(run.Inputs).c_str());
					for(size_t g = 0; g < run.Economy.Generators.size(); ++g)
						ImGui::Text("%s: start %d (%.3f s progress), final %zu", run.Economy.Generators[g].Name.c_str(), run.Inputs.Generators[g].Count, run.Inputs.Generators[g].PayoutElapsedSeconds, run.Result.FinalState.Generators[g].Count);
					for(const auto& [name, balance] : run.Inputs.Balances) ImGui::Text("Starting %s: %.6g", name.c_str(), balance);
					for(const auto& [name, balance] : run.Result.FinalState.Resources) ImGui::Text("Final %s: %.6g", name.c_str(), balance);
					ImGui::TreePop();
				}
				if(run.Human && ImGui::TreeNode("Recorded human purchases")) {
					ImGuiListClipper clipper;
					clipper.Begin(static_cast<int>(run.Human->Purchases.size()));
					while(clipper.Step()) for(int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
						ImGui::Text("%d. %s", row + 1, run.Economy.Generators[run.Human->Purchases[row]].Name.c_str());
					ImGui::TreePop();
				}
				if(ImGui::TreeNode("Purchase sequence")) {
					ImGuiListClipper clipper;
					clipper.Begin(static_cast<int>(run.Result.Actions.size()));
					while(clipper.Step()) for(int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
						auto& action = run.Result.Actions[row];
						auto previous = row == 0 ? ZeroTime : run.Result.Actions[row - 1].Elapsed;
						ImGui::Text("%s at %.3f s (wait %.3f s)", run.Economy.Generators[action.GeneratorIndex].Name.c_str(), Seconds(action.Elapsed), Seconds(action.Elapsed - previous));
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
}

namespace EconomyTool::Ui::Screens::Simulation {
	bool Running() { return GetWorkspace().Worker.Running() || GetWorkspace().Manual.has_value(); }
	bool CanEditEconomies() { return !ScenarioDirty(GetWorkspace()) && !HasUnsavedRuns(GetWorkspace()); }
	std::optional<size_t> SelectedEconomy() { return GetWorkspace().Selected; }

	static void SelectFirstScenario(Workspace& state) {
		for(const auto& [id, entry] : state.Scenarios) {
			if(entry.Value) { LoadScenario(state, id); return; }
		}
	}

	void EconomySaved(size_t id) {
		auto& state = GetWorkspace();
		auto previous = state.Selected == id ? state.SelectedScenario : std::nullopt;
		Refresh(state);
		if(!Load(state, id)) {
			ResetScenario(state);
			state.Selected.reset();
			state.Economy.reset();
			state.Scenarios.clear();
			return;
		}
		if(previous && state.Scenarios.contains(*previous)) LoadScenario(state, *previous);
		else SelectFirstScenario(state);
	}

	static void ShutDownWorkspace(Workspace& state) {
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
			HumanRun human{.Purchases = state.Manual->Actions(), .Elapsed = state.Manual->Elapsed(), .Stop = state.Manual->Stop()};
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
	}

	void ShutDown() { ShutDownWorkspace(GetWorkspace()); }

	static Workspace& Update() {
		auto& state = GetWorkspace();
		static bool initialized = false;
		if(!initialized) { Refresh(state); initialized = true; }
		if(auto completed = state.Worker.Poll()) ReceiveResult(state, std::move(*completed));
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
		auto economyName = state.Economy ? state.Economy->Name.c_str() : "<none>";
		if(ImGui::BeginCombo("Economy", economyName)) {
			for(const auto& [id, entry] : state.Saved) {
				ImGui::PushID(std::to_string(id).c_str());
				auto name = entry.Error.empty() ? (entry.Name.empty() ? "(Unnamed)" : entry.Name.c_str()) : "(Unreadable)";
				if(ImGui::Selectable(name, state.Selected == id) && state.Selected != id) {
					if(Load(state, id)) {
						if(!Generators::SelectEconomy(id)) state.Error = "Could not load the economy editor.";
						else SelectFirstScenario(state);
					}
				}
				if(!entry.Error.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry.Error.c_str());
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		auto scenarioName = state.SelectedScenario ? state.ScenarioName.c_str() : "<none>";
		ImGui::BeginDisabled(!state.Economy);
		if(ImGui::BeginCombo("Scenario", scenarioName)) {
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
		ImGui::EndDisabled();
		if(blocked && !Running()) ImGui::TextDisabled("Save or discard edits and save unsaved runs before switching.");
		if(Screens::GetActive() != Screen::Economies) {
			if(Generators::HasUnsavedChanges()) ImGui::TextWrapped("The economy has unsaved changes. Scenarios and runs use the last saved economy.");
			if(!Generators::Error().empty()) ImGui::TextWrapped("%s", Generators::Error().c_str());
		}
		if(!state.Error.empty()) ImGui::TextWrapped("%s", state.Error.c_str());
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
}
