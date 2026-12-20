#include <EconomyTool/Ui/Screens/Screens.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/SimulationRun.h>

#include <GE/Economy/GeneratorMarshaller.h>
#include <DesignPatterns/ServiceLocator.h>
#include <Platform/Platform.h>
#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {
	using namespace EconomyTool::Ui;

	struct Workspace {
		EconomyFiles Files{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies"};
		std::map<size_t, EconomyEntry> Saved;
		std::optional<size_t> Selected;
		std::optional<GE::Economy> Economy;
		SimulationInputs Inputs;
		std::vector<SimulationRun> Runs;
		std::string Error;
		bool CollapseSettings{false};
		bool ObjectiveLogScale{false};
		bool PacingLogScale{false};
	};

	void Refresh(Workspace& state) {
		try {
			state.Saved = state.Files.List();
			state.Error.clear();
		} catch(const std::exception& error) { state.Error = error.what(); }
	}

	void Load(Workspace& state, size_t id) {
		try {
			auto economy = state.Files.Load(id);
			if(state.Economy && !state.Runs.empty()) {
				std::ostringstream previous, current;
				GE::SerializeGenerators(*state.Economy, previous);
				GE::SerializeGenerators(economy, current);
				if(state.Selected != id || previous.str() != current.str()) state.Runs.clear();
			}
			state.Inputs = {};
			state.Inputs.Generators.resize(economy.Generators.size());
			for(const auto& generator : economy.Generators) {
				if(!generator.OutputResource.empty()) state.Inputs.Balances[generator.OutputResource] = 0;
				for(const auto& [resource, curve] : generator.Costs) if(!resource.empty()) state.Inputs.Balances[resource] = 0;
			}
			state.Economy = std::move(economy);
			state.Selected = id;
			state.Error.clear();
		} catch(const std::exception& error) { state.Error = error.what(); }
	}

	const char* StopName(GE::SimulationStop stop) {
		switch(stop) {
		case GE::SimulationStop::ObjectiveReached: return "Objective reached";
		case GE::SimulationStop::TimeLimit: return "Time limit reached";
		case GE::SimulationStop::ActionLimit: return "Action limit reached";
		case GE::SimulationStop::EventLimit: return "Event limit reached";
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
					auto label = "Run " + std::to_string(i + 1) + ": " + resource;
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
				auto label = "Run " + std::to_string(i + 1);
				PlotSeries(label, x, y, false, state.PacingLogScale);
			}
			ImPlot::EndPlot();
		}
	}

	void RenderSettings(Workspace& state) {
		auto previousInputs = state.Inputs;
		ImGui::TextWrapped("Choose a saved economy. Reselect it to reload after saving changes.");
		if(ImGui::Button("Refresh economies")) Refresh(state);
		for(const auto& [id, entry] : state.Saved) {
			ImGui::PushID(std::to_string(id).c_str());
			auto label = entry.Error.empty() ? (entry.Name.empty() ? "(Unnamed)" : entry.Name.c_str()) : "(Unreadable)";
			if(ImGui::Selectable(label, state.Selected == id)) Load(state, id);
			if(!entry.Error.empty()) ImGui::TextWrapped("%s", entry.Error.c_str());
			ImGui::PopID();
		}
		if(state.Economy) {
			ImGui::SeparatorText("Simulation parameters");
			ImGui::Text("Economy: %s", state.Economy->Name.c_str());
			ImGui::TextDisabled("Changing simulation parameters clears existing runs; strategy and seed can be compared.");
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
			ClearRunsIfSettingsChanged(previousInputs, state.Inputs, state.Runs);
		} else {
			ImGui::TextDisabled("Select a saved economy to configure and run a simulation.");
		}
	}

	void RenderWorkspace(Workspace& state) {
		ImGui::TextUnformatted("Simulation");
		ImGui::Separator();
		if(state.CollapseSettings) { ImGui::SetNextItemOpen(false); state.CollapseSettings = false; }
		if(ImGui::CollapsingHeader("Simulation settings", ImGuiTreeNodeFlags_DefaultOpen)) RenderSettings(state);
		if(state.Economy) {
			ImGui::SeparatorText("Strategy");
			if(ImGui::RadioButton("Greedy", state.Inputs.Strategy == GE::StrategyKind::Greedy)) state.Inputs.Strategy = GE::StrategyKind::Greedy;
			ImGui::SameLine();
			if(ImGui::RadioButton("Random", state.Inputs.Strategy == GE::StrategyKind::Random)) state.Inputs.Strategy = GE::StrategyKind::Random;
			ImGui::InputScalar("Seed", ImGuiDataType_U64, &state.Inputs.Seed);
			ImGui::TextDisabled("Greedy selects the shortest wait; random selects a reachable purchase and waits.");
			if(state.Economy->Generators.empty()) ImGui::TextWrapped("Add at least one generator to this economy and save it before running a simulation.");
			if(state.Inputs.Targets.empty()) ImGui::TextDisabled("Select at least one target resource to run and plot.");
			ImGui::BeginDisabled(state.Economy->Generators.empty() || state.Inputs.Targets.empty());
			if(ImGui::Button("Run simulation")) {
				auto run = RunSimulation(*state.Economy, state.Inputs);
				if(run) { state.Runs.push_back(std::move(*run)); state.Error.clear(); state.CollapseSettings = true; }
				else state.Error = run.error();
			}
			ImGui::EndDisabled();
		}
		if(!state.Error.empty()) ImGui::TextWrapped("%s", state.Error.c_str());
		ImGui::SeparatorText("Runs");
		if(ImGui::Button("Clear runs")) state.Runs.clear();
		for(size_t i = 0; i < state.Runs.size(); ++i) {
			auto& run = state.Runs[i];
			ImGui::PushID(static_cast<int>(i));
			auto label = "Run " + std::to_string(i + 1) + ": " + run.Economy.Name + " (" + (run.Inputs.Strategy == GE::StrategyKind::Greedy ? "Greedy" : "Random") + ", seed " + std::to_string(run.Inputs.Seed) + ")";
			ImGui::Checkbox("##Plot run", &run.Selected);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Include this run in the plots");
			ImGui::SameLine();
			if(ImGui::CollapsingHeader(label.c_str())) {
				ImGui::Text("%s, %.3f s, %zu purchases", StopName(run.Result.Stop), Seconds(run.Result.Elapsed), run.Result.Actions.size());
				if(ImGui::TreeNode("Run details")) {
					ImGui::Text("Objective: %s", GoalName(run.Options.Goal));
					for(const auto& [resource, target] : run.Options.Targets) {
						if(run.Options.Goal == GE::SimulationGoal::TimeLimit) ImGui::Text("Plot resource: %s", resource.c_str());
						else ImGui::Text("Target %s: %.6g", resource.c_str(), target);
					}
					ImGui::Text("Time limit: %.3f s; action limit: %zu; event limit: %zu", Seconds(run.Options.TimeLimit), run.Options.MaxActions, run.Options.MaxEvents);
					ImGui::Text("Strategy: %s; seed: %llu", run.Inputs.Strategy == GE::StrategyKind::Greedy ? "Greedy" : "Random", static_cast<unsigned long long>(run.Inputs.Seed));
					for(size_t g = 0; g < run.Economy.Generators.size(); ++g)
						ImGui::Text("%s: start %d (%.3f s progress), final %zu", run.Economy.Generators[g].Name.c_str(), run.Inputs.Generators[g].Count, run.Inputs.Generators[g].PayoutElapsedSeconds, run.Result.FinalState.Generators[g].Count);
					for(const auto& [name, balance] : run.Inputs.Balances) ImGui::Text("Starting %s: %.6g", name.c_str(), balance);
					for(const auto& [name, balance] : run.Result.FinalState.Resources) ImGui::Text("Final %s: %.6g", name.c_str(), balance);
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
		PlotRuns(state);
	}
}

namespace EconomyTool::Ui::Screens::Simulation {
	void Render() {
		static Workspace state;
		static bool initialized = false;
		if(!initialized) { Refresh(state); initialized = true; }
		RenderWorkspace(state);
	}
}
