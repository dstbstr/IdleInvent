#include <EconomyTool/Ui/Ui.h>
#include <EconomyTool/Ui/Screens/Screens.h>

#include <imgui.h>

namespace {
	using namespace EconomyTool::Ui;

	void NavigationItem(const char* label, Screen screen) {
		if(ImGui::RadioButton(label, Screens::GetActive() == screen)) {
			Screens::SetActive(screen);
		}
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
			NavigationItem("Economies", Screen::Economies);
			ImGui::SameLine();
			NavigationItem("Simulation", Screen::Simulation);
			ImGui::Separator();
			if(ImGui::BeginChild("Screen")) {
				Screens::Render();
			}
			ImGui::EndChild();
		}
		ImGui::End();
	}
}
