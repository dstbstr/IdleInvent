#include <EconomyTool/Ui/Screens/Screens.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <EconomyTool/Ui/ScenarioFiles.h>
#include <EconomyTool/Ui/ThresholdPlot.h>
#include <EconomyTool/Ui/ResourcePicker.h>
#include <EconomyEditor/Editor.h>
#include <EconomyTool/EconomyTemplates.h>
#include <GE/Economy/GeneratorMarshaller.h>
#include <GE/Simulation/EventSimulation.h>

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
#include <sstream>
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
		CurveEdit Interval;
		std::map<std::string, CostEdit> Costs;
		std::optional<size_t> SelectedThreshold;
		EconomyEditor::CurveId SelectedCurve;
		std::optional<size_t> SelectedCurveThreshold;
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
		std::optional<size_t> CurrentVariation;
		std::optional<size_t> Selected;
		std::optional<AnchorDrag> Drag;
		std::optional<AnchorDrag> CurveDrag;
		std::string Error;
		bool PlotPressed{false};
		bool PlotDragged{false};
		bool CurvePlotPressed{false};
		bool CurvePlotDragged{false};
		bool ShowLists{true};
		bool PendingNew{false};
		bool PendingRemove{false};
		bool PendingSaveConfirmation{false};
		size_t PendingScenarioCount{};
	};

	Workspace& GetWorkspace() {
		static Workspace state;
		return state;
	}

	bool InputString(const char* label, std::string& value, ImGuiInputTextFlags flags = 0) {
		std::vector<char> buffer(std::max(size_t{1024}, value.size() + 1), '\0');
		std::copy(value.begin(), value.end(), buffer.begin());
		auto changed = ImGui::InputText(label, buffer.data(), buffer.size(), flags);
		if(changed) value = buffer.data();
		return changed;
	}

	GeneratorEdit MakeEdit(const Generator& gen) {
		GeneratorEdit result{.Name = gen.Name, .Income = {.Draft = gen.Income.GetExpression()}, .Interval = {.Draft = gen.PayoutIntervalMultiplier.GetExpression()}};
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
		state.CurveDrag.reset();
		state.PlotPressed = false;
		state.CurvePlotPressed = false;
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

	bool Load(Workspace& state, size_t id, std::optional<size_t> variation = {}) {
		try {
			auto economy = state.Files.Load(id, variation);
			state.Editor.Reset(std::move(economy));
			state.CurrentId = id;
			state.CurrentVariation = variation;
			ResetEdits(state);
			state.Error.clear();
			return true;
		} catch(const std::exception& e) {
			state.Error = e.what();
			return false;
		}
	}

	bool HasInvalidCurves(const Workspace& state) {
		for(const auto& edit : state.Edits) {
			if(!edit.Income.Error.empty() || !edit.Interval.Error.empty()) return true;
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
			auto outcome = state.Files.Save(id, state.Editor.GetEconomy(), state.CurrentId.has_value(), state.CurrentVariation);
			if(!outcome.Committed) throw std::runtime_error("Economy save did not commit.");
			state.CurrentId = id;
			state.Editor.MarkSaved();
			Refresh(state);
			Screens::Simulation::EconomySaved(id, state.CurrentVariation);
			if(!outcome.Warning.empty()) {
				if(!state.Error.empty()) outcome.Warning += "; " + state.Error;
				state.Error = std::move(outcome.Warning);
			}
		} catch(const std::exception& e) {
			state.Error = std::string("Could not save economy: ") + e.what();
		}
	}

	void RequestSave(Workspace& state) {
		try {
			if(state.CurrentId) {
				std::ostringstream edited, saved;
				GE::SerializeGenerators(state.Editor.GetEconomy(), edited);
				bool changed = true;
				try {
					GE::SerializeGenerators(state.Files.Load(*state.CurrentId, state.CurrentVariation), saved);
					changed = edited.str() != saved.str();
				} catch(const std::exception&) {}
				if(changed) {
					auto root = ServiceLocator::Get().GetRequired<Platform>().GetRootPath() / "EconomyTool" / "economies";
					auto scenarios = ScenarioFiles(root, state.CurrentVariation).ListScenarios(*state.CurrentId);
					if(!scenarios.empty()) {
						state.PendingScenarioCount = scenarios.size();
						state.PendingSaveConfirmation = true;
						return;
					}
				}
			}
			Save(state);
		} catch(const std::exception& error) {
			state.Error = std::string("Could not prepare economy save: ") + error.what();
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
		if(ImPlot::BeginPlot("Production and costs", ImVec2{-3 * ImGui::GetFontSize(), 350}, ImPlotFlags_NoMenus)) {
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
			ImPlot::PlotLine(((plotted.Produces.empty() ? plotted.OutputResource : plotted.Produces) + "/s").c_str(), x.data(), income.data(), static_cast<int>(PlotSize));
			for(const auto& [name, data] : costs) {
				ImPlot::PlotLine((name + " cost").c_str(), x.data(), data.data(), static_cast<int>(PlotSize));
			}
			if(ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { state.PlotPressed = hoveredPlot; state.PlotDragged = false; }
			if(state.PlotPressed && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) state.PlotDragged = true;
			std::optional<size_t> remove;
			for(size_t i = 0; i < gen.Thresholds.size(); ++i) {
				auto threshold = plotted.Thresholds[i];
				if(threshold.AllGenerators) continue;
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
				bool clicked = false, held = false;
				auto color = selected == i ? ImVec4{1.0f, 0.85f, 0.2f, 1.0f} : ImVec4{0.3f, 0.9f, 0.5f, 1.0f};
				auto moved = ImPlot::DragPoint(static_cast<int>(i), &anchorX, &anchorY, color, 6.0f, ImPlotDragToolFlags_Delayed, &clicked, nullptr, &held);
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
				state.PlotPressed = false;
			}
			ImPlot::EndPlot();
		}
		if(!anchorError.empty()) ImGui::TextWrapped("Cannot plot a threshold: %s", anchorError.c_str());
	}

	double SegmentDistanceSquared(ImVec2 point, ImVec2 a, ImVec2 b) {
		auto dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
		auto length = dx * dx + dy * dy;
		auto t = length == 0 ? 0.0 : std::clamp(((point.x - a.x) * dx + (point.y - a.y) * dy) / length, 0.0, 1.0);
		auto x = a.x + t * dx - point.x, y = a.y + t * dy - point.y;
		return x * x + y * y;
	}

	std::string CurveLabel(const EconomyEditor::CurveId& id) {
		return id.Kind == EconomyEditor::CurveKind::Income ? std::string("Income per payout") :
			id.Kind == EconomyEditor::CurveKind::Interval ? std::string("Interval multiplier") : id.Resource + " cost";
	}

	void SelectCurve(Workspace& state, size_t index, const Generator& gen) {
		auto& edit = state.Edits[index];
		auto& id = edit.SelectedCurve;
		if(!EconomyEditor::FindCurve(gen, id)) { id = {}; edit.SelectedCurveThreshold.reset(); state.CurveDrag.reset(); }
		auto label = CurveLabel(id);
		if(ImGui::BeginCombo("Curve", label.c_str())) {
			auto choose = [&](const char* name, EconomyEditor::CurveId value) {
				if(ImGui::Selectable(name, id == value)) { id = std::move(value); edit.SelectedCurveThreshold.reset(); state.CurveDrag.reset(); }
			};
			choose("Income per payout", {EconomyEditor::CurveKind::Income});
			choose("Interval multiplier", {EconomyEditor::CurveKind::Interval});
			for(const auto& [name, cost] : gen.Costs) choose((name + " cost").c_str(), {EconomyEditor::CurveKind::Cost, name});
			ImGui::EndCombo();
		}
	}

	void RenderCurvePlot(Workspace& state, size_t index, const Generator& gen, std::optional<EconomyEditor::Editor>& preview) {
		auto& edit = state.Edits[index];
		auto& id = edit.SelectedCurve;
		auto curve = EconomyEditor::FindCurve(gen, id);
		auto label = CurveLabel(id);
		std::array<double, PlotSize> x{}, y{};
		auto vars = Variables(state.Editor.GetEconomy());
		std::string anchorError;
		if(ImPlot::BeginPlot("Curve thresholds", ImVec2{-3 * ImGui::GetFontSize(), 350}, ImPlotFlags_NoMenus)) {
			ImPlot::SetupAxes("Count owned", "Curve value");
			ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_SymLog);
			auto mouse = ImPlot::GetPlotMousePos();
			auto mousePixel = ImGui::GetMousePos();
			auto hovered = ImPlot::IsPlotHovered();
			auto pos = ImPlot::GetPlotPos(), size = ImPlot::GetPlotSize();
			bool inside = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
				mousePixel.x >= pos.x && mousePixel.x <= pos.x + size.x && mousePixel.y >= pos.y && mousePixel.y <= pos.y + size.y;
			auto count = SnapThresholdCount(mouse.x);
			if(state.CurveDrag && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) state.CurveDrag.reset();
			if(state.CurveDrag && (state.CurveDrag->Moved || ImGui::IsMouseDragging(ImGuiMouseButton_Left)) && inside && count) {
				preview.emplace(state.Editor.GetEconomy());
				if(!MoveCurveThresholdAnchor(*preview, index, id, state.CurveDrag->Index, *count, mouse.y)) preview.reset();
			}
			auto& plotted = preview ? preview->GetEconomy().Generators[index] : gen;
			auto plottedCurve = EconomyEditor::FindCurve(plotted, id);
			try {
				for(size_t i = 0; i < PlotSize; ++i) {
					x[i] = static_cast<double>(i);
					SetCount(vars, plotted, i);
					y[i] = plottedCurve->Evaluate(vars);
				}
			} catch(const std::logic_error& error) {
				ImPlot::EndPlot();
				ImGui::TextWrapped("Cannot plot: %s", error.what());
				return;
			}
			ImPlot::PlotLine(label.c_str(), x.data(), y.data(), static_cast<int>(PlotSize));
			bool nearLine = false;
			if(hovered) for(size_t i = 1; i < PlotSize; ++i) {
				if(!std::isfinite(y[i - 1]) || !std::isfinite(y[i])) continue;
				if(SegmentDistanceSquared(mousePixel, ImPlot::PlotToPixels(x[i - 1], y[i - 1]), ImPlot::PlotToPixels(x[i], y[i])) <= 64) { nearLine = true; break; }
			}
			if(ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { state.CurvePlotPressed = hovered && nearLine; state.CurvePlotDragged = false; }
			if(state.CurvePlotPressed && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) state.CurvePlotDragged = true;
			std::optional<size_t> remove;
			bool overAnchor = false;
			for(size_t i = 0; i < curve->Thresholds.size(); ++i) {
				auto threshold = plottedCurve->Thresholds[i];
				auto anchorX = static_cast<double>(threshold.Index);
				SetCount(vars, plotted, threshold.Index);
				double anchorY;
				try { anchorY = plottedCurve->Evaluate(vars); } catch(const std::logic_error& error) { anchorError = error.what(); continue; }
				if(!std::isfinite(anchorY)) { anchorError = "Curve value is not finite."; continue; }
				auto pixel = ImPlot::PlotToPixels(anchorX, anchorY);
				bool hit = inside && std::abs(mousePixel.x - pixel.x) <= 6 && std::abs(mousePixel.y - pixel.y) <= 6;
				bool clicked = false, anchorHovered = false, held = false;
				auto color = edit.SelectedCurveThreshold == i ? ImVec4{1, 0.85f, 0.2f, 1} : ImVec4{0.3f, 0.9f, 0.5f, 1};
				auto moved = ImPlot::DragPoint(static_cast<int>(i), &anchorX, &anchorY, color, 6, ImPlotDragToolFlags_Delayed, &clicked, &anchorHovered, &held);
				overAnchor |= hit || anchorHovered || held;
				if(held && !state.CurveDrag) { state.CurveDrag = AnchorDrag{i, anchorX, anchorY}; edit.SelectedCurveThreshold = i; state.CurvePlotPressed = false; }
				if(held && state.CurveDrag && state.CurveDrag->Index == i && moved) state.CurveDrag->Moved = true;
				if(clicked) edit.SelectedCurveThreshold = i;
				if(!state.CurveDrag && hit && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) remove = i;
			}
			if(state.CurveDrag && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
				auto drag = *state.CurveDrag;
				if(drag.Moved && inside && count) Apply(state, MoveCurveThresholdAnchor(state.Editor, index, id, drag.Index, *count, mouse.y));
				state.CurveDrag.reset(); state.CurvePlotPressed = false;
			}
			if(remove) {
				Apply(state, state.Editor.RemoveCurveThreshold(index, id, *remove));
				edit.SelectedCurveThreshold.reset();
			} else if(state.CurvePlotPressed && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
				if(hovered && !overAnchor && !state.CurvePlotDragged && count && ThresholdCountAvailable(*curve, *count)) {
					auto result = state.Editor.AddCurveThreshold(index, id, {.Index = *count});
					if(result) edit.SelectedCurveThreshold = curve->Thresholds.size() - 1; else state.Error = result.error();
				}
				state.CurvePlotPressed = false;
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
		if(auto tick = state.Editor.GetEconomy().IncomeTick)
			ImGui::TextWrapped("This economy uses a shared %lld ms tick; the per-generator payout interval below is ignored.", static_cast<long long>(tick->count()));
		auto duration = static_cast<int>(gen.TimePerIncome.count());
		if(ImGui::InputInt("Payout interval (ms)", &duration)) Apply(state, state.Editor.SetPayoutInterval(index, BaseTime(duration)));
		if(index > 0 && ImGui::BeginCombo("Produces", gen.Produces.empty() ? "Resource" : gen.Produces.c_str())) {
			if(ImGui::Selectable("Resource", gen.Produces.empty())) Apply(state, state.Editor.SetProduces(index, ""));
			for(size_t i = 0; i < index; ++i) {
				auto& name = state.Editor.GetEconomy().Generators[i].Name;
				if(ImGui::Selectable(name.c_str(), gen.Produces == name)) Apply(state, state.Editor.SetProduces(index, name));
			}
			ImGui::EndCombo();
		}
		EditCurve("Interval multiplier", edit.Interval, [&](const std::string& value) { return state.Editor.SetIntervalCurve(index, value); });

		ImGui::SeparatorText("Resources");
		auto resources = EconomyResources(state.Editor.GetEconomy());
		std::optional<std::string> removeCost;
		std::optional<std::pair<std::string, std::string>> renameCost;
		auto tableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable;
		if(ImGui::BeginTable("Generator resources", 3, tableFlags)) {
			ImGui::TableSetupColumn("Resource", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Curve", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableHeadersRow();
			ImGui::PushID("Output");
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			auto output = gen.OutputResource;
			ImGui::SetNextItemWidth(-1);
			if(!gen.Produces.empty()) ImGui::Text("%s (generator)", gen.Produces.c_str());
			else if(ResourcePicker("##Resource", output, resources, true)) Apply(state, state.Editor.SetOutput(index, std::move(output)));
			ImGui::TableNextColumn();
			ImGui::SetNextItemWidth(-1);
			EditCurve("##Income", edit.Income, [&](const std::string& value) { return state.Editor.SetIncomeCurve(index, value); });
			ImGui::TableNextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted("Output");
			ImGui::PopID();
			for(auto& [name, curve] : gen.Costs) {
				ImGui::PushID(&curve);
				auto& costEdit = edit.Costs.at(name);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-1);
				if(ResourcePicker("##Resource", costEdit.Name, resources) && costEdit.Name != name)
					renameCost = std::pair{name, costEdit.Name};
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-1);
				EditCurve("##Cost", costEdit.Curve, [&](const std::string& value) { return state.Editor.SetCostCurve(index, name, value); });
				ImGui::TableNextColumn();
				if(ImGui::Button("Remove")) removeCost = name;
				ImGui::PopID();
			}
			ImGui::EndTable();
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
				if(edit.SelectedCurve.Kind == EconomyEditor::CurveKind::Cost && edit.SelectedCurve.Resource == renameCost->first)
					edit.SelectedCurve.Resource = renameCost->second;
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

		ImGui::SeparatorText("Curves");
		ImGui::TextWrapped("Click near the selected curve to add a threshold; drag an anchor to move it or right-click to remove it. Counts snap to multiples of 5.");
		ImGui::TextDisabled("Income per second is income per payout divided by the payout interval.");
		SelectCurve(state, index, gen);
		std::optional<EconomyEditor::Editor> preview;
		if(ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize() * 40 && ImGui::BeginTable("Curve plots", 2, ImGuiTableFlags_SizingStretchSame)) {
			ImGui::TableNextColumn();
			RenderCurvePlot(state, index, gen, preview);
			ImGui::TableNextColumn();
			RenderPlot(state, index, preview ? preview->GetEconomy().Generators[index] : gen);
			ImGui::EndTable();
		} else {
			RenderCurvePlot(state, index, gen, preview);
			RenderPlot(state, index, preview ? preview->GetEconomy().Generators[index] : gen);
		}
		if(!gen.Thresholds.empty()) ImGui::TextDisabled("Individual thresholds are shown on the production graph; other generator counts are held at zero.");
		for(auto& threshold : gen.Thresholds)
			if(threshold.AllGenerators) ImGui::Text("All generators at %d: x%.2f income, x%.2f speed", threshold.Index, threshold.IncomeMultiplier, threshold.SpeedMultiplier);
	}

	void RenderPrestige(Workspace& state) {
		auto& economy = state.Editor.GetEconomy();
		if(ImGui::BeginCombo("Prestige type", economy.Prestige ? "Discrete" : "None")) {
			if(ImGui::Selectable("None", !economy.Prestige)) Apply(state, state.Editor.SetPrestige(std::nullopt));
			if(ImGui::Selectable("Discrete", economy.Prestige.has_value()) && !economy.Prestige)
				Apply(state, state.Editor.SetPrestige(GE::PrestigeRule{economy.Generators.empty() ? "" : economy.Generators.front().OutputResource}));
			ImGui::EndCombo();
		}
		if(!economy.Prestige) return;
		auto rule = *economy.Prestige;
		auto changed = ResourcePicker("Prestige resource", rule.Resource, EconomyResources(economy));
		changed |= InputString("Requirement (p = level)", rule.Requirement);
		changed |= ImGui::InputDouble("Income bonus per level", &rule.BonusPerLevel, 0, 0, "%.6g");
		changed |= ImGui::Checkbox("Compounding bonus", &rule.Compounding);
		if(changed) Apply(state, state.Editor.SetPrestige(std::move(rule)));
		ImGui::TextDisabled("Reset at the required balance. Income multiplier: %s.", economy.Prestige->Compounding ? "(1 + bonus) ^ p" : "1 + bonus * p");
	}

	void RenderWorkspace(Workspace& state) {
		ImGui::TextUnformatted("Economies");
		ImGui::Separator();
		if(!state.CurrentId) ImGui::TextDisabled("New economy draft");
		auto economyName = state.Editor.GetEconomy().Name;
		if(InputString("Economy name", economyName)) Apply(state, state.Editor.SetEconomyName(std::move(economyName)));
		if(HasChanges(state)) { ImGui::SameLine(); ImGui::TextUnformatted("(unsaved)"); }
		RenderPrestige(state);
		auto prestige = GE::ValidatePrestige(state.Editor.GetEconomy());
		if(!prestige) ImGui::TextWrapped("%s", prestige.error().c_str());
		auto clickEnabled = state.Editor.GetEconomy().Click.has_value();
		if(ImGui::Checkbox("Enable clicking", &clickEnabled)) {
			auto& economy = state.Editor.GetEconomy();
			auto resource = economy.Generators.empty() ? "" : economy.Generators.front().OutputResource;
			Apply(state, state.Editor.SetClick(clickEnabled ? std::optional{GE::ClickRule{resource, "1 + x", resource}} : std::nullopt));
		}
		if(state.Editor.GetEconomy().Click) {
			auto rule = *state.Editor.GetEconomy().Click;
			auto resources = EconomyResources(state.Editor.GetEconomy());
			auto changed = ResourcePicker("Click output", rule.OutputResource, resources);
			changed |= InputString("Income per click (x = upgrades)", rule.Income);
			changed |= ResourcePicker("Click upgrade resource", rule.CostResource, resources);
			changed |= InputString("Click upgrade cost (x = upgrades)", rule.Cost);
			for(auto [label, thresholds] : {std::pair{"Click income bonuses", &rule.IncomeThresholds}, {"Click cost thresholds", &rule.CostThresholds}}) {
				ImGui::PushID(label);
				if(ImGui::TreeNode(label)) {
					std::optional<size_t> remove;
					for(size_t i = 0; i < thresholds->size(); ++i) {
						ImGui::PushID(static_cast<int>(i));
						auto& threshold = (*thresholds)[i];
						changed |= ImGui::InputInt("Upgrade level", &threshold.Index);
						changed |= ImGui::InputDouble("Multiplier", &threshold.Multiplier);
						if(ImGui::SmallButton("Remove")) remove = i;
						ImGui::PopID();
					}
					if(remove) { thresholds->erase(thresholds->begin() + static_cast<std::ptrdiff_t>(*remove)); changed = true; }
					if(ImGui::SmallButton("Add threshold")) { thresholds->push_back({5, 2}); changed = true; }
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
			if(changed) Apply(state, state.Editor.SetClick(std::move(rule)));
		}
		auto clickValid = state.Editor.GetEconomy().Click ? GE::EvaluateClick(state.Editor.GetEconomy(), 0, 0)
			: std::expected<GE::ClickValues, std::string>{GE::ClickValues{}};
		if(!clickValid) ImGui::TextWrapped("%s", clickValid.error().c_str());
		if(ImGui::Button("New")) {
			state.PendingNew = true;
			if(HasChanges(state)) ImGui::OpenPopup("Discard changes?");
			else { state.Editor.Reset(Economy{.Name = "Untitled"}); state.CurrentId.reset(); state.CurrentVariation.reset(); ResetEdits(state); state.PendingNew = false; }
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(HasChanges(state));
		ImGui::SetNextItemWidth(ImGui::CalcTextSize("New from template    ").x);
		if(ImGui::BeginCombo("##Template", "New from template")) {
			for(auto& item : EconomyTool::BuiltInEconomyTemplates()) {
				if(ImGui::Selectable(item.Name.c_str())) {
					if(auto economy = item.CreateEconomy(item.Name)) {
						economy->Name.clear();
						state.Editor.Reset(std::move(*economy));
						Apply(state, state.Editor.SetEconomyName(item.Name));
						state.CurrentId.reset(); state.CurrentVariation.reset(); ResetEdits(state);
					} else state.Error = economy.error();
				}
				if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s", item.Description.c_str());
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!prestige || !clickValid || HasInvalidCurves(state) || HasPendingNames(state));
		if(ImGui::Button("Save")) RequestSave(state);
		ImGui::EndDisabled();
		ImGui::SameLine();
		auto selectedEconomy = Screens::Simulation::SelectedEconomy();
		ImGui::BeginDisabled(!HasChanges(state) && (state.CurrentId || !selectedEconomy));
		if(ImGui::Button("Discard changes")) {
			if(selectedEconomy) Load(state, *selectedEconomy, Screens::Simulation::SelectedVariation());
			else { state.Editor.Reset(Economy{.Name = "Untitled"}); state.CurrentId.reset(); state.CurrentVariation.reset(); ResetEdits(state); }
		}
		ImGui::EndDisabled();
		if(HasInvalidCurves(state)) ImGui::TextWrapped("Fix invalid curves before saving.");
		if(HasPendingNames(state)) ImGui::TextWrapped("Finish editing the name before saving.");
		if(!state.Error.empty()) ImGui::TextWrapped("%s", state.Error.c_str());
		if(ImGui::Button(state.ShowLists ? "Hide lists" : "Show lists")) state.ShowLists = !state.ShowLists;

		if(ImGui::BeginTable("GeneratorWorkspace", state.ShowLists ? 2 : 1, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
			if(state.ShowLists) ImGui::TableSetupColumn("Lists", ImGuiTableColumnFlags_WidthFixed, 220.0f);
			ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch);
			if(state.ShowLists) {
				ImGui::TableNextColumn();
				if(ImGui::BeginChild("Lists")) {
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
							state.CurveDrag.reset();
							state.PlotPressed = false;
							state.CurvePlotPressed = false;
						} else state.Error = result.error();
					}
					for(size_t i = 0; i < state.Editor.GetEconomy().Generators.size(); ++i) {
						ImGui::PushID(static_cast<int>(i));
						if(ImGui::Selectable(state.Editor.GetEconomy().Generators[i].Name.c_str(), state.Selected == i)) {
							if(state.Selected != i) { state.Drag.reset(); state.CurveDrag.reset(); state.PlotPressed = false; state.CurvePlotPressed = false; }
							state.Selected = i;
						}
						ImGui::PopID();
					}
				}
				ImGui::EndChild();
			}
			ImGui::TableNextColumn();
			if(ImGui::BeginChild("Inspector", ImVec2{0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
				if(state.Selected && *state.Selected < state.Editor.GetEconomy().Generators.size()) RenderGenerator(state, *state.Selected);
				else ImGui::TextDisabled("Select a generator to inspect it.");
			}
			ImGui::EndChild();
			ImGui::EndTable();
		}
		if(state.PendingSaveConfirmation) ImGui::OpenPopup("Delete saved scenarios?");
		if(state.PendingRemove) { ImGui::OpenPopup("Remove generator?"); state.PendingRemove = false; }
		if(ImGui::BeginPopupModal("Delete saved scenarios?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::Text("Saving this changed economy will delete %zu saved scenario%s and their runs.", state.PendingScenarioCount, state.PendingScenarioCount == 1 ? "" : "s");
			if(ImGui::Button("Save and delete scenarios")) {
				state.PendingSaveConfirmation = false;
				Save(state);
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if(ImGui::Button("Cancel")) {
				state.PendingSaveConfirmation = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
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
				if(state.PendingNew) { state.Editor.Reset(Economy{.Name = "Untitled"}); state.CurrentId.reset(); state.CurrentVariation.reset(); ResetEdits(state); }
				state.PendingNew = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if(ImGui::Button("Cancel")) { state.PendingNew = false; ImGui::CloseCurrentPopup(); }
			ImGui::EndPopup();
		}
	}
}

namespace EconomyTool::Ui::Screens::Generators {
	bool HasUnsavedChanges() { return HasChanges(GetWorkspace()); }
	const std::string& Error() { return GetWorkspace().Error; }
	bool SelectEconomy(size_t id, std::optional<size_t> variation) {
		auto& state = GetWorkspace();
		return (state.CurrentId == id && state.CurrentVariation == variation) || Load(state, id, variation);
	}
	void Render() {
		auto& state = GetWorkspace();
		static bool initialized = false;
		if(!initialized) { Refresh(state); initialized = true; }
		RenderWorkspace(state);
	}
}
