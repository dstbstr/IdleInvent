#include <EconomyTool/Ui/Ui.h>
#include <EconomyTool/Ui/Screens/Screens.h>
#include <EconomyTool/Ui/UiState.h>
#include <DesignPatterns/ServiceLocator.h>
#include <Platform/Platform.h>

#include <imgui.h>

#include <optional>

namespace {
	using namespace EconomyTool::Ui;

	std::optional<UiStateFile> StateFile;
	UiState ObservedState;
	std::string StateError;

	void SaveState(bool retry = false) {
		UiState current{Screens::Simulation::SelectedEconomy(), Screens::Simulation::SelectedVariation(),
			Screens::Simulation::SelectedScenario(), Screens::GetActive(), Screens::Simulation::Settings()};
		if(!StateFile || (!retry && current == ObservedState)) return;
		ObservedState = current;
		try { StateFile->Save(current); StateError.clear(); }
		catch(const std::exception& error) { StateError = error.what(); }
	}

	bool NavigationItem(const char* label, bool select, bool disabled) {
		ImGui::BeginDisabled(disabled);
		auto active = ImGui::BeginTabItem(label, nullptr, select ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
		if(active) ImGui::EndTabItem();
		ImGui::EndDisabled();
		return active;
	}
}

namespace EconomyTool::Ui {
	bool Initialize() {
		auto& style = ImGui::GetStyle();
		style.FontScaleMain = 1.5f;
		style.Colors[ImGuiCol_Text] = ImVec4{0.95f, 0.97f, 0.95f, 1.0f};
		style.Colors[ImGuiCol_TextDisabled] = ImVec4{0.75f, 0.80f, 0.76f, 1.0f};
		style.Colors[ImGuiCol_WindowBg] = ImVec4{0.05f, 0.07f, 0.06f, 1.0f};
		style.Colors[ImGuiCol_Header] = ImVec4{0.12f, 0.30f, 0.19f, 1.0f};
		style.Colors[ImGuiCol_HeaderHovered] = ImVec4{0.18f, 0.39f, 0.24f, 1.0f};
		style.Colors[ImGuiCol_HeaderActive] = ImVec4{0.22f, 0.46f, 0.28f, 1.0f};
		style.Colors[ImGuiCol_Button] = ImVec4{0.12f, 0.30f, 0.19f, 1.0f};
		style.Colors[ImGuiCol_ButtonHovered] = ImVec4{0.18f, 0.39f, 0.24f, 1.0f};
		style.Colors[ImGuiCol_ButtonActive] = ImVec4{0.22f, 0.46f, 0.28f, 1.0f};
		if(!Screens::Initialize()) return false;
		StateFile.emplace(ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "ui_state.json");
		try {
			ObservedState = StateFile->Load();
			Screens::Simulation::RestoreSelection(ObservedState.Economy, ObservedState.Variation, ObservedState.Scenario);
			Screens::SetActive(ObservedState.Tab);
			Screens::Simulation::Settings() = ObservedState.Play;
		} catch(const std::exception& error) { StateError = error.what(); }
		return true;
	}
	void ShutDown() { Screens::ShutDown(); }

	void Render() {
		auto* viewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos(viewport->WorkPos);
		ImGui::SetNextWindowSize(viewport->WorkSize);
		auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
		if(ImGui::Begin("Economy Tool", nullptr, flags)) {
			Screens::Simulation::RenderSelection();
			static auto lastActive = Screens::GetActive();
			static std::optional<Screen> pending{Screens::GetActive()};
			auto active = Screens::GetActive();
			if(active != lastActive) pending = active;
			auto running = Screens::Simulation::Running();
			std::optional<Screen> selected;
			if(ImGui::BeginTabBar("Navigation")) {
				if(NavigationItem("Design economy", pending == Screen::DesignEconomy, running)) selected = Screen::DesignEconomy;
				if(NavigationItem("Growth curves", pending == Screen::GrowthCurves, running)) selected = Screen::GrowthCurves;
				if(NavigationItem("Economies", pending == Screen::Economies, running || !Screens::Simulation::CanEditEconomies())) selected = Screen::Economies;
				if(NavigationItem("Scenarios", pending == Screen::Scenarios, running)) selected = Screen::Scenarios;
				if(NavigationItem("Run", pending == Screen::Run, running)) selected = Screen::Run;
				if(NavigationItem("Playlist", pending == Screen::Playlists, running)) selected = Screen::Playlists;
				if(NavigationItem("Results", pending == Screen::Results, running)) selected = Screen::Results;
				if(NavigationItem("Fitness", pending == Screen::Fitness, running)) selected = Screen::Fitness;
				if(NavigationItem("Generation", pending == Screen::Generation, running)) selected = Screen::Generation;
				ImGui::EndTabBar();
			}
			if(selected && (!pending || selected == pending)) {
				Screens::SetActive(*selected);
				pending.reset();
			}
			lastActive = Screens::GetActive();
			ImGui::BeginDisabled(!Screens::CanRefresh());
			if(ImGui::Button("Refresh")) Screens::RequestRefresh();
			ImGui::EndDisabled();
			if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				ImGui::SetTooltip(Screens::GetActive() == Screen::GrowthCurves || Screens::GetActive() == Screen::DesignEconomy ? "No saved data to refresh on this tab."
					: "Reload the current tab's saved data. Save or discard economy/scenario edits and finish current work first.");
			ImGui::Separator();
			if(!StateError.empty()) {
				ImGui::TextWrapped("UI state: %s", StateError.c_str());
				if(ImGui::Button("Retry saving UI state")) SaveState(true);
			}
			if(ImGui::BeginChild("Screen", ImVec2{0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
				Screens::Render();
			}
			ImGui::EndChild();
			SaveState();
		}
		ImGui::End();
	}
}
