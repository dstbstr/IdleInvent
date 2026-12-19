#include <EconomyTool/Ui/Screens/Screens.h>

#include <imgui.h>

namespace EconomyTool::Ui::Screens::Landing {
	void Render() {
		ImGui::TextUnformatted("Economy Tool");
		ImGui::Separator();
		ImGui::TextWrapped("Design and explore incremental game economies.");
		ImGui::Spacing();
		ImGui::TextUnformatted("Workspace");
		if(ImGui::Button("Generators", ImVec2{180, 60})) {
			SetActive(Screen::Generators);
		}
		ImGui::SameLine();
		if(ImGui::Button("Simulation", ImVec2{180, 60})) {
			SetActive(Screen::Simulation);
		}
		ImGui::Spacing();
		ImGui::TextDisabled("Simulation is coming later.");
	}
}
