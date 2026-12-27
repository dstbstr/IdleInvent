#include <EconomyTool/Ui/ResourcePicker.h>

#include <imgui.h>

#include <algorithm>
#include <vector>

namespace EconomyTool::Ui {
	std::set<std::string> EconomyResources(const GE::Economy& economy) {
		std::set<std::string> resources;
		for(const auto& generator : economy.Generators) {
			if(!generator.OutputResource.empty()) resources.insert(generator.OutputResource);
			for(const auto& [name, curve] : generator.Costs) if(!name.empty()) resources.insert(name);
		}
		if(economy.Click) {
			if(!economy.Click->OutputResource.empty()) resources.insert(economy.Click->OutputResource);
			if(!economy.Click->CostResource.empty()) resources.insert(economy.Click->CostResource);
		}
		return resources;
	}

	bool ResourcePicker(const char* label, std::string& value, const std::set<std::string>& resources, bool allowEmpty) {
		bool changed = false;
		if(ImGui::BeginCombo(label, value.empty() ? "Select a resource" : value.c_str())) {
			static std::string draft;
			if(ImGui::IsWindowAppearing()) draft.clear();
			if(allowEmpty && ImGui::Selectable("(none)", value.empty())) {
				changed = !value.empty();
				value.clear();
			}
			for(const auto& resource : resources) {
				if(ImGui::Selectable(resource.c_str(), resource == value)) {
					changed = resource != value;
					value = resource;
				}
			}
			ImGui::Separator();
			std::vector<char> buffer(std::max(size_t{1024}, draft.size() + 1), '\0');
			std::copy(draft.begin(), draft.end(), buffer.begin());
			if(ImGui::InputText("New resource", buffer.data(), buffer.size())) draft = buffer.data();
			ImGui::BeginDisabled(draft.empty());
			if(ImGui::Button("Use new resource")) {
				changed = draft != value;
				value = draft;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndDisabled();
			ImGui::EndCombo();
		}
		return changed;
	}
}
