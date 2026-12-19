#include <EconomyTool/Ui/Screens/Screens.h>

#include <imgui.h>

namespace EconomyTool::Ui::Screens::Simulation {
	void Render() {
		ImGui::TextUnformatted("Simulation");
		ImGui::Separator();
		ImGui::TextDisabled("Simulation is not implemented yet.");
		ImGui::Spacing();
		ImGui::BeginDisabled();
		ImGui::Button("Run simulation");
		ImGui::EndDisabled();
		ImGui::Spacing();
		ImGui::SeparatorText("Results");
		ImGui::TextDisabled("Simulation results will appear here.");
	}
}
