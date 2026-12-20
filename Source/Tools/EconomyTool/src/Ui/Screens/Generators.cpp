#include <EconomyTool/Ui/Screens/Screens.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ThresholdPlot.h>
#include <EconomyTool/Ui/ResourcePicker.h>
#include <EconomyEditor/Editor.h>

#include <DesignPatterns/ServiceLocator.h>
#include <Platform/Platform.h>
#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
	using namespace GE;
	using namespace EconomyTool::Ui;

	constexpr size_t PlotSize = 1000;

	struct CurveEdit {
		std::string Draft;
		std::string Error;
	};
	struct CostEdit {
		std::string Name;
		CurveEdit Curve;
	};
	struct GeneratorEdit {
		std::string Name;
		CurveEdit Income;
		std::map<std::string, CostEdit> Costs;
		std::optional<size_t> SelectedThreshold;
	};
	struct AnchorDrag {
		size_t Index;
		double X;
		double Y;
		bool ZeroIncome{false};
		bool Moved{false};
	};
	struct Workspace {
		EconomyFiles Files{ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies"};
		EconomyEditor::Editor Editor{Economy{.Name = "Untitled"}};
		std::map<size_t, EconomyEntry> Saved;
		std::vector<GeneratorEdit> Edits;
		std::optional<size_t> CurrentId;
		std::optional<size_t> Selected;
		std::optional<size_t> PendingLoad;
		std::optional<AnchorDrag> Drag;
		std::string Error;
		bool PlotPressed{false};
		bool PlotDragged{false};
		bool PendingNew{false};
		bool PendingRemove{false};
	};

	bool InputString(const char* label, std::string& value, ImGuiInputTextFlags flags = 0) {
		std::vector<char> buffer(std::max(size_t{1024}, value.size() + 1), '\0');
		std::copy(value.begin(), value.end(), buffer.begin());
		auto changed = ImGui::InputText(label, buffer.data(), buffer.size(), flags);
		if(changed) value = buffer.data();
		return changed;
	}

	GeneratorEdit MakeEdit(const Generator& gen) {
		GeneratorEdit result{.Name = gen.Name, .Income = {.Draft = gen.Income.GetExpression()}};
		for(const auto& [name, curve] : gen.Costs) {
			result.Costs[name] = CostEdit{.Name = name, .Curve = {.Draft = curve.GetExpression()}};
		}
		return result;
	}

	void ResetEdits(Workspace& state) {
		state.Edits.clear();
		for(const auto& gen : state.Editor.GetEconomy().Generators) state.Edits.push_back(MakeEdit(gen));
		state.Selected = state.Editor.GetEconomy().Generators.empty() ? std::nullopt : std::optional<size_t>{0};
		state.Drag.reset();
		state.PlotPressed = false;
		state.Editor.MarkSaved();
	}

	void Refresh(Workspace& state) {
		try {
			state.Saved = state.Files.List();
			state.Error.clear();
		} catch(const std::exception& e) {
			state.Error = e.what();
		}
	}

	void Load(Workspace& state, size_t id) {
		try {
			auto economy = state.Files.Load(id);
			state.Editor.Reset(std::move(economy));
			state.CurrentId = id;
			ResetEdits(state);
			state.Error.clear();
		} catch(const std::exception& e) {
			state.Error = e.what();
		}
	}

	bool HasInvalidCurves(const Workspace& state) {
		for(const auto& edit : state.Edits) {
			if(!edit.Income.Error.empty()) return true;
			for(const auto& [name, cost] : edit.Costs) if(!cost.Curve.Error.empty()) return true;
		}
		return false;
	}

	bool HasPendingNames(const Workspace& state) {
		for(size_t i = 0; i < state.Edits.size(); ++i) {
			const auto& edit = state.Edits[i];
			if(edit.Name != state.Editor.GetEconomy().Generators[i].Name) return true;
			for(const auto& [name, cost] : edit.Costs) if(cost.Name != name) return true;
		}
		return false;
	}

	bool HasChanges(const Workspace& state) {
		return state.Editor.IsDirty() || HasInvalidCurves(state) || HasPendingNames(state);
	}

	void Save(Workspace& state) {
		try {
			if(!state.CurrentId && !state.Saved.empty() && state.Saved.rbegin()->first == std::numeric_limits<size_t>::max()) {
				throw std::runtime_error("No economy IDs are available.");
			}
			auto id = state.CurrentId.value_or(state.Saved.empty() ? 1 : state.Saved.rbegin()->first + 1);
			state.Files.Save(id, state.Editor.GetEconomy(), state.CurrentId.has_value());
			state.CurrentId = id;
			state.Saved[id] = EconomyEntry{.Name = state.Editor.GetEconomy().Name};
			state.Editor.MarkSaved();
			state.Error.clear();
		} catch(const std::exception& e) {
			state.Error = e.what();
		}
	}

	Math::VarMap Variables(const Economy& economy) {
		Math::VarMap vars;
		for(const auto& gen : economy.Generators) vars[gen.Name + "_Count"] = 0.0;
		return vars;
	}

	template<typename TApply>
	void EditCurve(const char* label, CurveEdit& edit, TApply apply) {
		if(InputString(label, edit.Draft)) {
			auto result = apply(edit.Draft);
			edit.Error = result ? "" : result.error();
		}
		if(!edit.Error.empty()) ImGui::TextWrapped("Invalid curve: %s", edit.Error.c_str());
	}

	void Apply(Workspace& state, EconomyEditor::Result result) {
		if(!result) state.Error = result.error();
	}

	void RenderPlot(Workspace& state, size_t index, const Generator& gen) {
		std::array<double, PlotSize> x{}, income{};
		std::map<std::string, std::array<double, PlotSize>> costs;
		auto vars = Variables(state.Editor.GetEconomy());
		std::string anchorError;
		auto& selected = state.Edits[index].SelectedThreshold;
		if(ImPlot::BeginPlot("Production and costs", ImVec2{-1, 350}, ImPlotFlags_NoMenus)) {
			ImPlot::SetupAxes("Count owned", "Amount");
			ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_SymLog);
			auto hoveredPlot = ImPlot::IsPlotHovered();
			auto plotPos = ImPlot::GetPlotPos();
			auto plotSize = ImPlot::GetPlotSize();
			auto mousePos = ImGui::GetMousePos();
			bool insidePlot = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
				&& mousePos.x >= plotPos.x && mousePos.x <= plotPos.x + plotSize.x
				&& mousePos.y >= plotPos.y && mousePos.y <= plotPos.y + plotSize.y;
			if(state.Drag && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) state.Drag.reset();
			auto mouse = ImPlot::GetPlotMousePos();
			auto count = SnapThresholdCount(mouse.x);
			auto dragIncome = mouse.y;
			if(state.Drag && state.Drag->ZeroIncome && std::abs(mousePos.y - ImPlot::PlotToPixels(mouse.x, 0).y) <= 1) dragIncome = 0;
			std::optional<EconomyEditor::Editor> preview;
			if(state.Drag && (state.Drag->Moved || ImGui::IsMouseDragging(ImGuiMouseButton_Left)) && insidePlot && count) {
				preview.emplace(state.Editor.GetEconomy());
				if(!MoveThresholdAnchor(*preview, index, state.Drag->Index, *count, dragIncome)) preview.reset();
			}
			auto& plotted = preview ? preview->GetEconomy().Generators[index] : gen;
			try {
				for(size_t i = 0; i < PlotSize; ++i) {
					x[i] = static_cast<double>(i);
					SetCount(vars, plotted, i);
					income[i] = plotted.GetIncomePerSecond(vars);
					for(const auto& [name, curve] : plotted.Costs) costs[name][i] = curve.Evaluate(vars);
				}
			} catch(const std::logic_error& e) {
				ImPlot::EndPlot();
				ImGui::TextWrapped("Cannot plot: %s", e.what());
				return;
			}
			ImPlot::PlotLine((plotted.OutputResource + "/s").c_str(), x.data(), income.data(), static_cast<int>(PlotSize));
			for(const auto& [name, data] : costs) {
				ImPlot::PlotLine((name + " cost").c_str(), x.data(), data.data(), static_cast<int>(PlotSize));
			}
			if(ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { state.PlotPressed = hoveredPlot; state.PlotDragged = false; }
			if(state.PlotPressed && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) state.PlotDragged = true;
			std::optional<size_t> remove;
			bool overAnchor = false;
			for(size_t i = 0; i < gen.Thresholds.size(); ++i) {
				auto threshold = plotted.Thresholds[i];
				auto anchorX = static_cast<double>(threshold.Index);
				SetCount(vars, plotted, threshold.Index);
				double anchorY{};
				try {
					anchorY = plotted.GetIncomePerSecond(vars);
				} catch(const std::logic_error& e) {
					anchorError = e.what();
					continue;
				}
				if(!std::isfinite(anchorY)) continue;
				if(state.Drag && state.Drag->Index == i && (state.Drag->Moved || ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
					anchorX = count ? static_cast<double>(*count) : state.Drag->X;
					anchorY = dragIncome;
				}
				auto pixel = ImPlot::PlotToPixels(anchorX, anchorY);
				bool hit = insidePlot && std::abs(mousePos.x - pixel.x) <= 6 && std::abs(mousePos.y - pixel.y) <= 6;
				bool clicked = false, hovered = false, held = false;
				auto color = selected == i ? ImVec4{1.0f, 0.85f, 0.2f, 1.0f} : ImVec4{0.3f, 0.9f, 0.5f, 1.0f};
				auto moved = ImPlot::DragPoint(static_cast<int>(i), &anchorX, &anchorY, color, 6.0f, ImPlotDragToolFlags_Delayed, &clicked, &hovered, &held);
				overAnchor |= hit || hovered || held;
				if(held && !state.Drag) { state.Drag = AnchorDrag{i, anchorX, anchorY, anchorY == 0}; selected = i; state.PlotPressed = false; }
				if(held && state.Drag && state.Drag->Index == i && moved) { state.Drag->X = anchorX; state.Drag->Y = anchorY; state.Drag->Moved = true; }
				if(clicked) selected = i;
				if(!state.Drag && hit && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) remove = i;
			}
			if(state.Drag && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
				auto drag = *state.Drag;
				if(drag.Moved && insidePlot && count && ThresholdCountAvailable(gen, *count, drag.Index))
					Apply(state, MoveThresholdAnchor(state.Editor, index, drag.Index, *count, dragIncome));
				state.Drag.reset();
				state.PlotPressed = false;
			}
			if(remove) {
				Apply(state, state.Editor.RemoveThreshold(index, *remove));
				if(selected == *remove) selected.reset();
				else if(selected && *selected > *remove) --*selected;
			} else if(state.PlotPressed && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
				if(insidePlot && !overAnchor && !state.PlotDragged && count && ThresholdCountAvailable(gen, *count)) {
					auto result = state.Editor.AddThreshold(index, Threshold{.Index = *count});
					if(result) selected = gen.Thresholds.size() - 1; else state.Error = result.error();
				}
				state.PlotPressed = false;
			}
			ImPlot::EndPlot();
		}
		if(!anchorError.empty()) ImGui::TextWrapped("Cannot plot a threshold: %s", anchorError.c_str());
	}

	void RenderGenerator(Workspace& state, size_t index) {
		auto& gen = state.Editor.GetEconomy().Generators[index];
		auto& edit = state.Edits[index];
		ImGui::SeparatorText("Generator details");
		if(ImGui::Button("Remove generator")) state.PendingRemove = true;
		if(InputString("Name", edit.Name)) {
			auto result = state.Editor.RenameGenerator(index, edit.Name);
			if(result) state.Error.clear(); else state.Error = result.error();
		}
		auto resources = EconomyResources(state.Editor.GetEconomy());
		auto output = gen.OutputResource;
		if(ResourcePicker("Output resource", output, resources, true)) Apply(state, state.Editor.SetOutput(index, std::move(output)));
		EditCurve("Income per payout", edit.Income, [&](const std::string& value) { return state.Editor.SetIncomeCurve(index, value); });
		auto duration = static_cast<int>(gen.TimePerIncome.count());
		if(ImGui::InputInt("Payout interval (ms)", &duration)) Apply(state, state.Editor.SetPayoutInterval(index, BaseTime(duration)));

		ImGui::SeparatorText("Costs");
		std::optional<std::string> removeCost;
		std::optional<std::pair<std::string, std::string>> renameCost;
		for(auto& [name, curve] : gen.Costs) {
			ImGui::PushID(&curve);
			auto& costEdit = edit.Costs.at(name);
			if(ResourcePicker("Resource", costEdit.Name, resources)) {
				if(costEdit.Name != name) renameCost = std::pair{name, costEdit.Name};
			}
			EditCurve("Cost curve", costEdit.Curve, [&](const std::string& value) { return state.Editor.SetCostCurve(index, name, value); });
			if(ImGui::Button("Remove cost")) removeCost = name;
			ImGui::PopID();
		}
		if(removeCost) {
			Apply(state, state.Editor.RemoveCost(index, *removeCost));
			edit.Costs.erase(*removeCost);
		} else if(renameCost) {
			auto result = state.Editor.RenameCost(index, renameCost->first, renameCost->second);
			if(result) {
				auto editNode = edit.Costs.extract(renameCost->first);
				editNode.key() = renameCost->second;
				edit.Costs.insert(std::move(editNode));
				state.Error.clear();
			} else state.Error = result.error();
		}
		if(ImGui::Button("Add cost")) {
			size_t suffix = 1;
			auto name = std::string("Resource");
			while(gen.Costs.contains(name)) name = "Resource" + std::to_string(suffix++);
			if(auto result = state.Editor.AddCost(index, name); result) edit.Costs.emplace(name, CostEdit{.Name = name, .Curve = {.Draft = "1"}});
			else state.Error = result.error();
		}

		ImGui::SeparatorText("Thresholds");
		ImGui::TextWrapped("Click the plot to add a threshold. Drag an anchor to move it; right-click it to remove it. Graph counts snap to multiples of 5.");
		RenderPlot(state, index, gen);
		auto& selected = edit.SelectedThreshold;
		if(selected && *selected >= gen.Thresholds.size()) selected.reset();
		auto label = selected ? std::to_string(gen.Thresholds[*selected].Index) : std::string("Select a threshold");
		if(ImGui::BeginCombo("Threshold", label.c_str())) {
			for(size_t i = 0; i < gen.Thresholds.size(); ++i) {
				ImGui::PushID(static_cast<int>(i));
				auto count = std::to_string(gen.Thresholds[i].Index);
				if(ImGui::Selectable(count.c_str(), selected == i)) selected = i;
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		if(selected) {
			auto threshold = gen.Thresholds[*selected];
			auto count = threshold.Index;
			if(ImGui::InputInt("Count", &count)) {
				if(ThresholdCountAvailable(gen, count, *selected)) { threshold.Index = count; Apply(state, state.Editor.SetThreshold(index, *selected, threshold)); }
				else state.Error = "Threshold count is already in use or invalid.";
				threshold = gen.Thresholds[*selected];
			}
			auto income = threshold.IncomeMultiplier;
			if(ImGui::InputDouble("Income multiplier", &income)) { threshold.IncomeMultiplier = income; Apply(state, state.Editor.SetThreshold(index, *selected, threshold)); threshold = gen.Thresholds[*selected]; }
			auto speed = threshold.SpeedMultiplier;
			if(ImGui::InputDouble("Speed multiplier", &speed)) { threshold.SpeedMultiplier = speed; Apply(state, state.Editor.SetThreshold(index, *selected, threshold)); }
			if(ImGui::Button("Remove threshold")) { Apply(state, state.Editor.RemoveThreshold(index, *selected)); selected.reset(); }
		}
	}

	void RenderWorkspace(Workspace& state) {
		ImGui::TextUnformatted("Generators");
		ImGui::Separator();
		auto economyName = state.Editor.GetEconomy().Name;
		if(InputString("Economy name", economyName)) Apply(state, state.Editor.SetEconomyName(std::move(economyName)));
		if(HasChanges(state)) { ImGui::SameLine(); ImGui::TextUnformatted("(unsaved)"); }
		if(ImGui::Button("New")) {
			state.PendingNew = true;
			state.PendingLoad.reset();
			if(HasChanges(state)) ImGui::OpenPopup("Discard changes?");
			else { state.Editor.Reset(Economy{.Name = "Untitled"}); state.CurrentId.reset(); ResetEdits(state); state.PendingNew = false; }
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(HasInvalidCurves(state) || HasPendingNames(state));
		if(ImGui::Button("Save")) Save(state);
		ImGui::EndDisabled();
		if(HasInvalidCurves(state)) ImGui::TextWrapped("Fix invalid curves before saving.");
		if(HasPendingNames(state)) ImGui::TextWrapped("Finish editing the name before saving.");
		if(!state.Error.empty()) ImGui::TextWrapped("%s", state.Error.c_str());
		bool confirmLoad = false;

		if(ImGui::BeginTable("GeneratorWorkspace", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
			ImGui::TableSetupColumn("Lists", ImGuiTableColumnFlags_WidthFixed, 300.0f);
			ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableNextColumn();
			if(ImGui::BeginChild("Lists")) {
				ImGui::SeparatorText("Saved economies");
				if(ImGui::Button("Refresh")) Refresh(state);
				for(const auto& [id, entry] : state.Saved) {
					ImGui::PushID(std::to_string(id).c_str());
					auto name = entry.Error.empty() ? (entry.Name.empty() ? "(Unnamed)" : entry.Name) : "(Unreadable)";
					if(ImGui::Selectable(name.c_str(), state.CurrentId == id)) {
						if(HasChanges(state)) { state.PendingLoad = id; state.PendingNew = false; confirmLoad = true; }
						else Load(state, id);
					}
					if(!entry.Error.empty()) ImGui::TextWrapped("%s", entry.Error.c_str());
					ImGui::PopID();
				}
				ImGui::SeparatorText("Generators");
				if(ImGui::Button("Add generator")) {
					size_t suffix = 1;
					std::string name;
					do { name = "Gen" + std::to_string(suffix++); } while(std::any_of(state.Editor.GetEconomy().Generators.begin(), state.Editor.GetEconomy().Generators.end(), [&](const Generator& gen) { return gen.Name == name; }));
					auto result = state.Editor.AddGenerator(name);
					if(result) {
						state.Edits.push_back(MakeEdit(state.Editor.GetEconomy().Generators[*result]));
						state.Selected = *result;
						state.Drag.reset();
						state.PlotPressed = false;
					} else state.Error = result.error();
				}
				for(size_t i = 0; i < state.Editor.GetEconomy().Generators.size(); ++i) {
					ImGui::PushID(static_cast<int>(i));
					if(ImGui::Selectable(state.Editor.GetEconomy().Generators[i].Name.c_str(), state.Selected == i)) {
						if(state.Selected != i) { state.Drag.reset(); state.PlotPressed = false; }
						state.Selected = i;
					}
					ImGui::PopID();
				}
			}
			ImGui::EndChild();
			ImGui::TableNextColumn();
			if(ImGui::BeginChild("Inspector")) {
				if(state.Selected && *state.Selected < state.Editor.GetEconomy().Generators.size()) RenderGenerator(state, *state.Selected);
				else ImGui::TextDisabled("Select a generator to inspect it.");
			}
			ImGui::EndChild();
			ImGui::EndTable();
		}
		if(confirmLoad) ImGui::OpenPopup("Discard changes?");
		if(state.PendingRemove) { ImGui::OpenPopup("Remove generator?"); state.PendingRemove = false; }
		if(ImGui::BeginPopupModal("Remove generator?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::TextUnformatted("Remove the selected generator?");
			if(ImGui::Button("Remove")) {
				auto index = *state.Selected;
				Apply(state, state.Editor.RemoveGenerator(index));
				state.Edits.erase(state.Edits.begin() + index);
				state.Selected.reset();
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}
		if(ImGui::BeginPopupModal("Discard changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::TextUnformatted("Discard unsaved changes?");
			if(ImGui::Button("Discard")) {
				if(state.PendingNew) { state.Editor.Reset(Economy{.Name = "Untitled"}); state.CurrentId.reset(); ResetEdits(state); }
				else if(state.PendingLoad) Load(state, *state.PendingLoad);
				state.PendingNew = false;
				state.PendingLoad.reset();
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if(ImGui::Button("Cancel")) { state.PendingNew = false; state.PendingLoad.reset(); ImGui::CloseCurrentPopup(); }
			ImGui::EndPopup();
		}
	}
}

namespace EconomyTool::Ui::Screens::Generators {
	void Render() {
		static Workspace state;
		static bool initialized = false;
		if(!initialized) { Refresh(state); initialized = true; }
		RenderWorkspace(state);
	}
}
