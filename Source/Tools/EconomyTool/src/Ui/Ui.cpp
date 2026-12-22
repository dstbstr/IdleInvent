#include <EconomyTool/Ui/Ui.h>
#include <EconomyTool/Ui/Screens/Screens.h>

#include <imgui.h>

#include <optional>

namespace {
	using namespace EconomyTool::Ui;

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
		return Screens::Initialize();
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
			static std::optional<Screen> pending;
			auto active = Screens::GetActive();
			if(active != lastActive) pending = active;
			auto running = Screens::Simulation::Running();
			std::optional<Screen> selected;
			if(ImGui::BeginTabBar("Navigation")) {
				if(NavigationItem("Growth curves", pending == Screen::GrowthCurves, running)) selected = Screen::GrowthCurves;
				if(NavigationItem("Economies", pending == Screen::Economies, running || !Screens::Simulation::CanEditEconomies())) selected = Screen::Economies;
				if(NavigationItem("Scenarios", pending == Screen::Scenarios, running)) selected = Screen::Scenarios;
				if(NavigationItem("Run", pending == Screen::Run, running)) selected = Screen::Run;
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
			ImGui::Separator();
			if(ImGui::BeginChild("Screen", ImVec2{0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
				Screens::Render();
			}
			ImGui::EndChild();
		}
		ImGui::End();
	}
}
