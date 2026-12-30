#include <EconomyTool/EconomyDesign.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/PlaylistFiles.h>
#include <EconomyTool/Ui/FitnessRadar.h>
#include <EconomyTool/Ui/FormatAmount.h>
#include <EconomyTool/Ui/GenerationDiagnostics.h>
#include <EconomyTool/Ui/Screens/Screens.h>

#include <DesignPatterns/ServiceLocator.h>
#include <Platform/Platform.h>
#include <imgui.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>

namespace {
	using namespace EconomyTool;
	using namespace EconomyTool::Ui;

	struct Workspace {
		EconomyDesign Settings, Searched;
		std::optional<GE::Economy> StartingPoint;
		std::optional<EconomyDesignSetup> Setup;
		BackgroundGeneration Worker;
		std::optional<GenerationResult> Result;
		SavedDesignEconomy Parent;
		std::vector<SavedGenerationCandidate> Saved;
		std::vector<SavedDesignEconomy> Promoted;
		std::vector<std::string> SaveErrors;
		std::vector<std::string> PromotionErrors;
		std::string Error;
		std::chrono::steady_clock::time_point Started;
	};

	Workspace& GetWorkspace() {
		static Workspace state;
		return state;
	}

	std::filesystem::path Root() {
		return ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies";
	}

	bool Unsaved(const Workspace& state) {
		auto failed = [](auto& errors) { return std::any_of(errors.begin(), errors.end(), [](auto& error) { return !error.empty(); }); };
		return failed(state.SaveErrors) || failed(state.PromotionErrors);
	}

	void SaveCandidates(Workspace& state) {
		if(!state.Result || !state.Setup || state.Result->Candidates.empty()) return;
		try {
			auto parentDesign = state.Searched;
			parentDesign.Name += " - Candidates";
			SaveDesignEconomy(Root(), parentDesign, state.Setup->Scenario.Economy, state.Parent);
			SaveEconomyDesign(EconomyFiles(Root()).Directory(*state.Parent.EconomyId), state.Searched);
			state.Error.clear();
		} catch(const std::exception& error) {
			state.Error = "Candidate collection save failed: " + std::string(error.what());
			for(auto& message : state.SaveErrors) message = state.Error;
			return;
		}
		for(size_t i = 0; i < state.Saved.size(); ++i) {
			try {
				SaveGenerationCandidate(Root(), *state.Parent.EconomyId, state.Searched.Name, state.Result->Candidates[i], state.Saved[i]);
				SaveEconomyDesign(EconomyFiles(Root()).Directory(*state.Parent.EconomyId, state.Saved[i].VariationId), state.Searched);
				state.SaveErrors[i].clear();
			} catch(const std::exception& error) { state.SaveErrors[i] = error.what(); }
		}
		Screens::Simulation::EconomySaved(*state.Parent.EconomyId);
	}

	void Promote(Workspace& state, size_t index) {
		try {
			auto& candidate = state.Result->Candidates[index];
			SaveDesignEconomy(Root(), state.Searched, candidate.Source.Economy, state.Promoted[index], &candidate);
			Screens::Simulation::EconomySaved(*state.Promoted[index].EconomyId);
			state.PromotionErrors[index].clear();
		} catch(const std::exception& error) { state.PromotionErrors[index] = error.what(); }
	}

	void RetrySaves(Workspace& state) {
		SaveCandidates(state);
		for(size_t i = 0; i < state.PromotionErrors.size(); ++i)
			if(!state.PromotionErrors[i].empty()) Promote(state, i);
	}

	void Receive(Workspace& state, std::expected<GenerationResult, std::string> completed) {
		if(!completed) { state.Error = completed.error(); return; }
		state.Result = std::move(*completed);
		state.Saved.assign(state.Result->Candidates.size(), {});
		state.Promoted.assign(state.Result->Candidates.size(), {});
		state.SaveErrors.assign(state.Result->Candidates.size(), {});
		state.PromotionErrors.assign(state.Result->Candidates.size(), {});
		RetrySaves(state);
	}

	void IntentSlider(const char* label, double& value, bool feature = true) {
		ImGui::PushID(label);
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::TableNextColumn();
		ImGui::SetNextItemWidth(-1);
		ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, ImGui::GetFrameHeight() - 4);
		ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, ImGui::GetFrameHeight());
		auto slider = static_cast<float>(value);
		if(ImGui::SliderFloat("##Value", &slider, 0, 100, feature && value == 0 ? "Off" : "")) value = slider;
		ImGui::PopStyleVar(2);
		ImGui::PopID();
	}

	void SearchRow(const char* label) {
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::TableNextColumn();
		ImGui::SetNextItemWidth(-1);
	}
}

namespace EconomyTool::Ui::Screens::DesignEconomy {
	bool Running() { return GetWorkspace().Worker.Running(); }

	void ShutDown() {
		auto& state = GetWorkspace();
		if(auto completed = state.Worker.ShutDown()) Receive(state, std::move(*completed));
		if(!state.Error.empty()) MessageBoxA(nullptr, state.Error.c_str(), "Economy design", MB_OK | MB_ICONERROR | MB_TASKMODAL);
		while(Unsaved(state)) {
			if(MessageBoxA(nullptr, "Some design candidates could not be saved. Retry, or cancel to discard unsaved data and exit.",
				"Candidate save failed", MB_RETRYCANCEL | MB_ICONERROR | MB_TASKMODAL) != IDRETRY) break;
			SaveCandidates(state);
		}
	}

	// Two joined choices drawn as one bordered switch.
	void Toggle(const char* id, bool& second, const char* first, const char* firstHelp, const char* other, const char* otherHelp) {
		ImGui::PushID(id);
		auto padding = ImGui::GetStyle().FramePadding;
		auto width = std::max(ImGui::CalcTextSize(first).x, ImGui::CalcTextSize(other).x) + padding.x * 6;
		ImVec2 size{width, ImGui::GetFrameHeight()};
		ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, {0.5f, 0.5f});
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
		ImGui::BeginGroup();
		if(ImGui::Selectable(first, !second, 0, size)) second = false;
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", firstHelp);
		ImGui::SameLine();
		if(ImGui::Selectable(other, second, 0, size)) second = true;
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", otherHelp);
		ImGui::EndGroup();
		ImGui::PopStyleVar(2);
		ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
			ImGui::GetColorU32(ImGuiCol_Border), ImGui::GetStyle().FrameRounding);
		ImGui::PopID();
	}

	void Render() {
		auto& state = GetWorkspace();
		if(auto completed = state.Worker.Poll()) Receive(state, std::move(*completed));
		auto& settings = state.Settings;
		auto templates = BuiltInEconomyTemplates();
		auto found = std::ranges::find(templates, settings.Template, &EconomyTemplate::Id);
		auto& chosen = found == templates.end() ? templates.front() : *found;
		auto running = Running();
		auto blocked = running || Unsaved(state);
		auto resource = state.StartingPoint ? state.StartingPoint->Generators.front().OutputResource : chosen.Generators.front().OutputResource;
		auto balanceLabel = "Target Wealth (" + resource + ")";
		auto incomeLabel = "Target Income/s (" + resource + ")";
		float labelWidth{};
		for(auto label : {balanceLabel.c_str(), incomeLabel.c_str(), "Play Time Minutes", "Search Time Seconds", "Candidates to Keep", "Progression Consistency"})
			labelWidth = std::max(labelWidth, ImGui::CalcTextSize(label).x);
		labelWidth += ImGui::GetStyle().ItemSpacing.x;
		ImGui::BeginDisabled(blocked);
		ImGui::SeparatorText("Economy");
		if(ImGui::BeginTable("Economy", 3, ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("Template", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Reset", ImGuiTableColumnFlags_WidthFixed,
				ImGui::CalcTextSize("Reset").x + ImGui::GetStyle().FramePadding.x * 2);
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Template");
			ImGui::SetNextItemWidth(-1);
			if(ImGui::BeginCombo("##Template", state.StartingPoint ? state.StartingPoint->Name.c_str() : chosen.Name.c_str())) {
				for(auto& option : templates) {
					if(ImGui::Selectable(option.Name.c_str(), !state.StartingPoint && option.Id == chosen.Id)) {
						// Follow the template's name until the player has typed their own.
						if(settings.Name == "My " + chosen.Name) settings.Name = "My " + option.Name;
						settings.Template = option.Id;
						state.StartingPoint.reset();
					}
					if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", option.Description.c_str());
				}
				ImGui::BeginDisabled(!Simulation::SelectedEconomy() || !Simulation::CanRefresh());
				if(ImGui::Selectable("Use selected economy")) {
					try {
						auto id = *Simulation::SelectedEconomy();
						auto variation = Simulation::SelectedVariation();
						EconomyFiles files(Root());
						auto economy = files.Load(id, variation);
						auto design = LoadEconomyDesign(files.Directory(id, variation));
						if(!design && variation) design = LoadEconomyDesign(files.Directory(id));
						auto updated = design.value_or(settings);
						if(!design) updated.Name = economy.Name;
						if(!design) {
							updated.Prestige = economy.Prestige ? 50 : 0;
							updated.Clicking = economy.Click ? 25 : 0;
							updated.Milestones = std::any_of(economy.Generators.begin(), economy.Generators.end(),
								[](auto& generator) { return !generator.Thresholds.empty(); }) ? 50 : 0;
						}
						auto valid = PrepareEconomyDesign(updated, &economy);
						if(!valid) throw std::invalid_argument(valid.error());
						settings = std::move(updated);
						state.StartingPoint = std::move(economy);
						state.Error.clear();
					} catch(const std::exception& error) { state.Error = error.what(); }
				}
				ImGui::EndDisabled();
				ImGui::EndCombo();
			}
			if(!state.StartingPoint && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", chosen.Description.c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Name");
			ImGui::SetNextItemWidth(-1);
			std::array<char, 256> name{};
			settings.Name.copy(name.data(), name.size() - 1);
			if(ImGui::InputText("##Name", name.data(), name.size())) settings.Name = name.data();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("");
			if(ImGui::Button("Reset")) { settings = {}; state.StartingPoint.reset(); state.Error.clear(); }
			ImGui::EndTable();
		}
		ImGui::SeparatorText("Objective");
		auto timed = settings.Objective == DesignObjective::MostBalance || settings.Objective == DesignObjective::MostIncome;
		auto income = settings.Objective == DesignObjective::ReachIncome || settings.Objective == DesignObjective::MostIncome;
		Toggle("Mode", timed, "Speedrun", "Reach the target as fast as possible.", "Time limit",
			"Get as much as possible before time runs out. Money is scaled so the best play lands on the target.");
		ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 4);
		Toggle("Measure", income, "Wealth", "Score the amount saved.", "Income", "Score the income per second.");
		settings.Objective = timed ? income ? DesignObjective::MostIncome : DesignObjective::MostBalance
			: income ? DesignObjective::ReachIncome : DesignObjective::ReachBalance;
		if(ImGui::BeginTable("Objective", 2, ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, labelWidth);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
			SearchRow(income ? incomeLabel.c_str() : balanceLabel.c_str());
			if(income) ImGui::InputDouble("##IncomeGoal", &settings.IncomeGoal, 0, 0, "%.0f");
			else ImGui::InputDouble("##Goal", &settings.Goal, 0, 0, "%.0f");
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", timed ? "Roughly what the best play ends with." : "The amount that finishes the game.");
			SearchRow("Play Time Minutes");
			auto minutes = settings.PlayTimeMinutes;
			if(ImGui::InputInt("##Duration", &minutes)) settings.SetPlayTime(minutes);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", timed ? "The exact time limit." : "The intended time to reach the target.");
			ImGui::EndTable();
		}
		ImGui::SeparatorText("Experience");
		if(ImGui::BeginTable("Experience", 2, ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, labelWidth);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
			IntentSlider("Prestige", settings.Prestige);
			IntentSlider("Milestones", settings.Milestones);
			IntentSlider("Clicks", settings.Clicking);
			IntentSlider("Forced waiting", settings.Waiting, false);
			IntentSlider("Progression Consistency", settings.ProgressionConsistency);
			SearchRow("Purchase pace");
			auto unitWidth = ImGui::CalcTextSize("per minute").x + ImGui::GetFrameHeight() * 2;
			auto spacing = ImGui::GetStyle().ItemSpacing.x;
			auto width = std::floor((ImGui::GetContentRegionAvail().x - unitWidth - spacing * 2) / 2);
			auto pace = [&](const char* id, const char* format, double& value, double& other, bool isMinimum) {
				auto edited = static_cast<float>(value);
				ImGui::SetNextItemWidth(width);
				if(ImGui::InputFloat(id, &edited, 0, 0, format))
					value = std::clamp(std::round(edited), isMinimum ? 0.0f : 1.0f, 10000.0f);
				// Keep the range ordered only once typing is done, so partial numbers don't drag the other end along.
				if(ImGui::IsItemDeactivatedAfterEdit()) other = isMinimum ? std::max(other, value) : std::min(other, value);
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Purchases the player makes, checked in each tenth of the run. Counts Buy Max clicks: one per item every two seconds.");
			};
			pace("##PaceMinimum", "min %.0f", settings.PaceMinimum, settings.PaceMaximum, true);
			ImGui::SameLine();
			pace("##PaceMaximum", "max %.0f", settings.PaceMaximum, settings.PaceMinimum, false);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(-1);
			TimeUnitCombo("##PaceUnit", settings.PaceSeconds);
			SearchRow("Payout speed");
			auto payout = static_cast<float>(settings.PayoutSeconds);
			if(ImGui::SliderFloat("##PayoutSpeed", &payout, 0.5f, 10, "%.1f s", ImGuiSliderFlags_Logarithmic))
				settings.PayoutSeconds = std::clamp(static_cast<double>(payout), 0.5, 10.0);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Typical time between payouts. The search varies it from half to double. Earnings per second stay the same.");
			SearchRow("Shared income tick");
			ImGui::Checkbox("##SharedTick", &settings.SharedIncomeTick);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("All generators pay together. Global milestones (Milestones above 50%%) speed up the tick. Off: each generator has its own timer.");
			ImGui::EndTable();
		}
		ImGui::SeparatorText("Search");
		if(ImGui::BeginTable("Search", 2, ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, labelWidth);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
			SearchRow("Search Time Seconds");
			ImGui::InputInt("##SearchSeconds", &settings.SearchTimeSeconds);
			SearchRow("Target match");
			auto stopAtMatch = settings.TargetMatch.has_value();
			if(ImGui::Checkbox("##StopAtMatch", &stopAtMatch))
				settings.TargetMatch = stopAtMatch ? std::optional{0.85} : std::nullopt;
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Stop early once every kept candidate reaches this match. Unchecked: stop early only at 100%%.");
			ImGui::SameLine();
			ImGui::BeginDisabled(!stopAtMatch);
			ImGui::SetNextItemWidth(-1);
			auto match = static_cast<float>(settings.TargetMatch.value_or(0.85) * 100);
			if(ImGui::SliderFloat("##TargetMatch", &match, 50, 100, "%.0f%%")) settings.TargetMatch = match / 100.0;
			ImGui::EndDisabled();
			SearchRow("Candidates to Keep");
			ImGui::SliderInt("##Candidates", &settings.Candidates, 1, 5);
			SearchRow("Diversity");
			auto diversity = static_cast<float>(settings.Diversity);
			if(ImGui::SliderFloat("##Diversity", &diversity, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp))
				settings.Diversity = diversity;
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("How different candidates must play from each other (0 = off). High values may lead to longer searches and fewer results.");
			SearchRow("Workers");
			ImGui::InputInt("##Workers", &settings.Workers);
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("0 = Auto (logical processors minus one). Explicit budgets are capped at logical processors.");
			ImGui::EndTable();
		}
		ImGui::Spacing();
		ImGui::BeginDisabled(!Simulation::CanRefresh());
		if(ImGui::Button("Generate candidates", ImVec2{240, 44})) {
			try {
				auto setup = PrepareEconomyDesign(settings, state.StartingPoint ? &*state.StartingPoint : nullptr);
				if(!setup) throw std::invalid_argument(setup.error());
				state.Worker.Start(setup->Scenario, setup->Targets, setup->Search);
				state.Setup = std::move(*setup);
				state.Searched = settings;
				state.Parent = {};
				state.Result.reset();
				state.Saved.clear();
				state.Promoted.clear();
				state.SaveErrors.clear();
				state.PromotionErrors.clear();
				state.Started = std::chrono::steady_clock::now();
				state.Error.clear();
			} catch(const std::exception& error) { state.Error = error.what(); }
		}
		ImGui::EndDisabled();
		ImGui::EndDisabled();
		if(running) {
			if(ImGui::Button("Cancel (keep completed candidates)")) state.Worker.Cancel();
			ImGui::SameLine();
			auto progress = state.Worker.Progress();
			// The search pauses while promising candidates are optimized.
			auto optimizing = progress && progress->Diagnostics.FinalizationQueued > progress->Diagnostics.Finalization.Started;
			ImGui::Text("%s: %.0f s", optimizing ? "Optimizing best candidates" : "Searching",
				std::chrono::duration<double>(std::chrono::steady_clock::now() - state.Started).count());
			if(progress) {
				ImGui::Text("Evaluated: %zu | Rejected: %zu | Kept: %zu", progress->Evaluated, progress->Rejected, progress->Kept);
				if(progress->BestScore) ImGui::Text("Best match: %.1f%%", *progress->BestScore * 100);
				if(!progress->LastRejection.empty()) ImGui::TextWrapped("Last rejection: %s", progress->LastRejection.c_str());
				RenderGenerationDiagnostics(progress->Diagnostics, progress->Workers);
			}
		}
		if(!state.Error.empty()) ImGui::TextWrapped("%s", state.Error.c_str());
		if(Unsaved(state) && ImGui::Button("Retry saves")) RetrySaves(state);
		if(!state.Result) return;
		ImGui::Text("%s | %zu candidates", state.Result->Stop.c_str(), state.Result->Candidates.size());
		if(state.Result->DeferredOptimization && state.Result->Stop == "Cancelled" && !state.Result->Candidates.empty())
			ImGui::TextDisabled("Cancelled: unoptimized candidates show screening matches.");
		RenderGenerationDiagnostics(state.Result->Diagnostics, state.Result->Workers);
		if(state.Result->Candidates.empty()) {
			ImGui::TextWrapped("No completed candidates. %s", state.Result->LastRejection.c_str());
			return;
		}
		ImGui::BeginDisabled(Unsaved(state) || !Simulation::CanRefresh());
		if(ImGui::Button("Play all")) {
			try {
				PlaylistFiles playlist(Root());
				std::vector<PlaylistTarget> targets;
				for(auto& saved : state.Saved) {
					if(!saved.EconomyId || !saved.VariationId || !saved.ScenarioId)
						throw std::runtime_error("Save all candidates before playing.");
					PlaylistTarget target{*saved.EconomyId, saved.VariationId, *saved.ScenarioId};
					targets.push_back(target);
				}
				playlist.AddMissing(targets);
				if(!Simulation::PlayPlaylist()) throw std::runtime_error("Could not start the playlist. Open Playlist to inspect the queue.");
				state.Error.clear();
			} catch(const std::exception& error) { state.Error = error.what(); }
		}
		if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			ImGui::SetTooltip("Queue these candidates once, then play the playlist in order. Existing queued games come first.");
		ImGui::EndDisabled();
		std::optional<size_t> remove;
		if(ImGui::BeginTable("Candidates", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame)) {
			auto searchedTimed = state.Searched.Objective == DesignObjective::MostBalance || state.Searched.Objective == DesignObjective::MostIncome;
			auto resultLabel = state.Searched.Objective == DesignObjective::MostBalance ? "Final wealth"
				: state.Searched.Objective == DesignObjective::MostIncome ? "Final income/s" : "Play time";
			for(auto label : {"Candidate", "Target match", resultLabel, "Actions"}) ImGui::TableSetupColumn(label);
			ImGui::TableHeadersRow();
			for(size_t i = 0; i < state.Result->Candidates.size(); ++i) {
				auto& candidate = state.Result->Candidates[i];
				auto& saved = state.Saved[i];
				ImGui::PushID(static_cast<int>(i));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(RadarColor(i)), "%zu", i + 1);
				ImGui::TableNextColumn();
				ImGui::Text("%.1f%%", candidate.Fitness.Score * 100);
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Evaluation %.3f s: benchmark %.3f s, optimization %.3f s",
					candidate.Timing.TotalSeconds, candidate.Timing.BenchmarkSeconds, candidate.Timing.OptimizationSeconds);
				ImGui::TableNextColumn();
				auto& run = candidate.Optimized ? *candidate.Optimized : candidate.Source;
				if(searchedTimed && !run.Result.Samples.empty() && !run.Inputs.Targets.empty()) {
					auto& values = run.Result.Samples.back().Resources.at(run.Inputs.Targets.begin()->first);
					auto value = state.Searched.Objective == DesignObjective::MostBalance ? values.Balance : values.Income;
					ImGui::TextUnformatted(FormatAmount(value).c_str());
				} else ImGui::Text("%.2f min", std::chrono::duration<double>(run.Result.Elapsed).count() / 60);
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(!saved.ScenarioId || !state.SaveErrors[i].empty() || !Simulation::CanRefresh());
				if(ImGui::SmallButton("Play") && !Simulation::PlayCandidate(*saved.EconomyId, saved.VariationId, *saved.ScenarioId))
					state.Error = "Cannot open this candidate. Save pending edits or runs first.";
				if(ImGui::SmallButton("Use as starting point")) {
					settings = state.Searched;
					state.StartingPoint = candidate.Source.Economy;
					state.Error.clear();
				}
				ImGui::BeginDisabled(state.Promoted[i].SourceRunId && (!candidate.Optimized || state.Promoted[i].OptimizedRunId));
				if(ImGui::SmallButton("Promote")) Promote(state, i);
				ImGui::EndDisabled();
				if(ImGui::SmallButton("Remove")) remove = i;
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("Remove from this table only. Saved economy, runs, feedback, and playlist entries are kept.");
				ImGui::EndDisabled();
				if(state.Promoted[i].EconomyId) ImGui::Text("Economy %zu", *state.Promoted[i].EconomyId);
				if(!state.SaveErrors[i].empty()) ImGui::TextWrapped("Save failed: %s", state.SaveErrors[i].c_str());
				if(!state.PromotionErrors[i].empty()) ImGui::TextWrapped("Promotion failed: %s", state.PromotionErrors[i].c_str());
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		std::vector<const FitnessProfile*> profiles;
		for(auto& candidate : state.Result->Candidates) profiles.push_back(&candidate.Fitness);
		RenderFitnessRadar(std::span<const FitnessProfile* const>(profiles));
		if(remove) {
			auto erase = [&](auto& values) { values.erase(values.begin() + static_cast<std::ptrdiff_t>(*remove)); };
			erase(state.Result->Candidates);
			erase(state.Saved);
			erase(state.Promoted);
			erase(state.SaveErrors);
			erase(state.PromotionErrors);
		}
	}
}
