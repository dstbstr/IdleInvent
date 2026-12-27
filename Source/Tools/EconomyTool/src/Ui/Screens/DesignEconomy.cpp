#include <EconomyTool/EconomyTemplates.h>
#include <EconomyTool/Ui/Screens/Screens.h>

#include <imgui.h>

#include <algorithm>
#include <array>

namespace {
	struct Workspace {
		std::array<char, 256> Name{"My Click Academy"};
		double Goal{1000000000};
		int DurationMinutes{5}, SearchSeconds{60};
		float Prestige{50}, Thresholds{75}, Clicking{25}, Waiting{25};
		float TargetMatch{85};
		int Candidates{3};
		bool StopAtMatch{true};
	};

	void IntentSlider(const char* label, float& value, bool feature = true) {
		ImGui::PushID(label);
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::TableNextColumn();
		ImGui::SetNextItemWidth(-1);
		ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, ImGui::GetFrameHeight() - 4);
		ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, ImGui::GetFrameHeight());
		ImGui::SliderFloat("##Value", &value, 0, 100, feature && value == 0 ? "Off" : "");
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
	void Render() {
		static Workspace state;
		auto& academy = BuiltInEconomyTemplates().front();
		float labelWidth{};
		for(auto label : {"Target Balance (clicks)", "Play Time Minutes", "Search Time Seconds", "Candidates to Keep"})
			labelWidth = std::max(labelWidth, ImGui::CalcTextSize(label).x);
		labelWidth += ImGui::GetStyle().ItemSpacing.x;
		ImGui::SeparatorText("Economy");
		if(ImGui::BeginTable("Economy", 3, ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("Template", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Reset", ImGuiTableColumnFlags_WidthFixed,
				ImGui::CalcTextSize("Reset").x + ImGui::GetStyle().FramePadding.x * 2);
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Template");
			ImGui::SetNextItemWidth(-1);
			if(ImGui::BeginCombo("##Template", academy.Name.c_str())) {
				ImGui::Selectable(academy.Name.c_str(), true);
				ImGui::EndCombo();
			}
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", academy.Description.c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Name");
			ImGui::SetNextItemWidth(-1);
			ImGui::InputText("##Name", state.Name.data(), state.Name.size());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("");
			if(ImGui::Button("Reset")) state = Workspace{};
			ImGui::EndTable();
		}
		ImGui::SeparatorText("Experience");
		if(ImGui::BeginTable("Experience", 2, ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, labelWidth);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
			IntentSlider("Prestige", state.Prestige);
			IntentSlider("Milestones", state.Thresholds);
			IntentSlider("Clicks", state.Clicking);
			IntentSlider("Forced waiting", state.Waiting, false);
			ImGui::EndTable();
		}
		ImGui::SeparatorText("Search");
		if(ImGui::BeginTable("Search", 2, ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, labelWidth);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
			SearchRow("Target Balance (clicks)");
			ImGui::InputDouble("##Goal", &state.Goal, 0, 0, "%.0f");
			SearchRow("Play Time Minutes");
			if(ImGui::InputInt("##Duration", &state.DurationMinutes))
				state.DurationMinutes = std::max(1, state.DurationMinutes);
			SearchRow("Search Time Seconds");
			if(ImGui::InputInt("##SearchSeconds", &state.SearchSeconds))
				state.SearchSeconds = std::max(1, state.SearchSeconds);
			SearchRow("Target match");
			ImGui::Checkbox("##StopAtMatch", &state.StopAtMatch);
			ImGui::SameLine();
			ImGui::BeginDisabled(!state.StopAtMatch);
			ImGui::SetNextItemWidth(-1);
			ImGui::SliderFloat("##TargetMatch", &state.TargetMatch, 50, 100, "%.0f%%");
			ImGui::EndDisabled();
			SearchRow("Candidates to Keep");
			ImGui::SliderInt("##Candidates", &state.Candidates, 1, 5);
			ImGui::EndTable();
		}
		ImGui::Spacing();
		ImGui::BeginDisabled();
		ImGui::Button("Generate candidates", ImVec2{240, 44});
		ImGui::EndDisabled();
		ImGui::TextDisabled("Preview only - generation is not connected.");
	}
}
