#include "Iduel/Ui/Screens/IduelScreens.h"
#include "Iduel/Ui/Components/EconomyFiles.h"

#include "GE/Economy/Generator.h"
#include "GE/Economy/EconomyState.h"
#include "GE/Curve.h"
#include "Ui/UiUtil.h"

#include <imgui.h>

#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
    using namespace Iduel;
    using namespace GE;

    constexpr int DataSize = 1000;
    Platform* g_Platform = nullptr;
    Economy CurrentEconomy;
    std::optional<IduelUi::Components::EconomyFiles> EconFiles;
    std::optional<size_t> SelectedGenerator;

    struct CurveEditState {
        std::string Draft;
        std::optional<std::string> ErrorMessage;
    };
    struct CostEditState {
        CurveEditState CurveDraft;
        std::string NameDraft;
    };
    struct GeneratorEditState {
		CurveEditState Income;
		std::map<std::string, CostEditState> Costs;
	};
    std::vector<GeneratorEditState> EditStates{};

    static constexpr std::array<f64, DataSize> XVals = [] {
        std::array<f64, DataSize> arr{};
        for (int i = 0; i < DataSize; i++) {
            arr[i] = static_cast<f64>(i);
        }
        return arr;
        }();

    bool RenderIncomeAnchors(Generator& gen, const ImVec4& color, Math::VarMap vars) {
        ImGui::PushID("Anchors");
        bool changed = false;
        for (size_t i = 0; i < gen.Thresholds.size(); i++) {
            auto& threshold = gen.Thresholds[i];
            auto x = static_cast<f64>(threshold.Index);
            SetCount(vars, gen, threshold.Index);
            auto y = gen.GetIncomePerSecond(vars);
            if (!std::isfinite(y) || y <= 0.0) continue;

            auto oldY = y;
            if (ImPlot::DragPoint(static_cast<int>(i), &x, &y, color, 5.f, ImPlotDragToolFlags_Delayed)) {
                auto mul = threshold.IncomeMultiplier * (y / oldY);
                if (std::isfinite(mul) && mul > 0.0 && mul != threshold.IncomeMultiplier) {
                    threshold.IncomeMultiplier = mul;
                    changed |= true;
                }
            }
        }

        ImGui::PopID();
        return changed;
    }

    void RenderGeneratorInspector(Economy& economy, size_t selected, bool economyChanged) {
        static bool dirty = true;
        static std::array<f64, DataSize> income{};
        static std::map<std::string, std::array<f64, DataSize>> costs{};
        static std::optional<std::string> error;

        dirty |= economyChanged;
        if(economy.Generators.empty()) {
            selected = 0;
            ImGui::TextUnformatted("No generators to inspect.");
            return;
        }

        if(selected >= economy.Generators.size()) {
            selected = 0;
            dirty = true;
        }

        auto& gen = economy.Generators[selected];
        Math::VarMap vars;
        for(const auto& other : economy.Generators) {
            vars[other.Name + "_Count"] = 0.0;
        }
        if(dirty) {
            std::array<f64, DataSize> newIncome{};
            std::map<std::string, std::array<f64, DataSize>> newCosts{};
            try {
                for(int i = 0; i < DataSize; i++) {
                    SetCount(vars, gen, i);
                    newIncome[i] = gen.GetIncomePerSecond(vars);
					for (const auto& [resource, curve] : gen.Costs) {
						newCosts[resource][i] = curve.Evaluate(vars);
                    }
                }

                income = std::move(newIncome);
                costs = std::move(newCosts);
                error.reset();
            } catch(const std::logic_error& err) {
                error = err.what();
            }

            dirty = false;
        }

        if(error) {
            ImGui::TextWrapped("Cannot plot: %s", error->c_str());
            return;
        }

        if(ImPlot::BeginPlot(gen.Name.c_str())) {
			ImPlot::SetupAxes("Count owned", "Income per second");
            ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_SymLog);

            auto color = ImPlot::SampleColormap(0, ImPlotColormap_Viridis);
			dirty |= RenderIncomeAnchors(gen, color, vars);

            ImPlotSpec incomeStyle, costStyle;
            incomeStyle.LineColor = color;
            incomeStyle.LineWeight = 3.f;
            costStyle.LineColor = color;
            costStyle.LineWeight = 1.f;

            ImPlot::PlotLine((gen.OutputResource + "/s").c_str(), XVals.data(), income.data(), DataSize, incomeStyle);
            size_t index = 1;
			for (const auto& [resource, data] : costs) {
                auto t = static_cast<f32>(index++) / static_cast<f32>(costs.size());
				costStyle.LineColor = ImPlot::SampleColormap(t, ImPlotColormap_Viridis);

				ImPlot::PlotLine((resource + " Cost").c_str(), XVals.data(), data.data(), DataSize, costStyle);
			}
            ImPlot::EndPlot();
        }
    }

    bool RenderCurveControls(const char* label, const Generator& gen, Curve& curve, CurveEditState& editState) {
        ImGui::PushID(label);

        std::array<char, 64> buf{};
        editState.Draft.copy(buf.data(), buf.size() - 1);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20.f);
        bool changed = false;
        if (ImGui::InputText("##Curve", buf.data(), 64)) {
            editState.Draft = buf.data();
            auto vars = Math::VarMap{};
            SetCount(vars, gen, 0);

            if (auto result = Math::TryEval(editState.Draft, vars); !result) {
                editState.ErrorMessage = result.error();
            }

            SetCount(vars, gen, DataSize);
            if (auto result = Math::TryEval(editState.Draft, vars); !result) {
                editState.ErrorMessage = result.error();
            }
            else {
                editState.ErrorMessage.reset();
                curve.SetExpression(editState.Draft);
                changed = true;
            }
        }
        if (editState.ErrorMessage != std::nullopt) {
            ImGui::TextColored(ImVec4{ 1.f, 0.f, 0.f, 1.f }, "%s", editState.ErrorMessage->c_str());
        }

        ImGui::PopID();
        return changed;
    }

    bool RenderControls(bool changed) {
        std::optional<std::pair<size_t, std::string>> renameGen;

        for(size_t i = 0; i < CurrentEconomy.Generators.size(); i++) {
            auto& gen = CurrentEconomy.Generators[i];
			auto& editState = EditStates.at(i);

            ImGui::PushID(static_cast<int>(i));
            auto header = gen.Name + "###Generator";

            if(ImGui::CollapsingHeader(header.c_str())) {

                std::array<char, 64> name{};
                gen.Name.copy(name.data(), name.size() - 1);
				auto nameSubmitted = ImGui::InputText("Name", name.data(), name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
				auto nameBlur = ImGui::IsItemDeactivatedAfterEdit();

				if (nameSubmitted || nameBlur) {
                    auto newName = std::string(name.data());
					if (!newName.empty() && newName != gen.Name) {
						renameGen = std::make_pair(i, newName);
                        changed = true;
                    }
				}

                std::array<char, 64> output{};
				gen.OutputResource.copy(output.data(), output.size() - 1);
				if (ImGui::InputText("Output", output.data(), output.size())) {
					gen.OutputResource = output.data();
					changed = true;
				}

                if (ImGui::BeginTable("Generators", 3, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 1.f);
                    ImGui::TableSetupColumn("Curve", ImGuiTableColumnFlags_WidthStretch, 3.f);
					ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthStretch, 1.f);
                    ImGui::TableHeadersRow();
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);

					ImGui::TextUnformatted("Income");
                    ImGui::TableSetColumnIndex(1);
					changed |= RenderCurveControls("Income", gen, gen.Income, editState.Income);
                    ImGui::TableSetColumnIndex(2);
                    if (ImGui::Button("View")) {
                        if (SelectedGenerator != i) {
                            SelectedGenerator = i;
                            changed = true;
                        }
                    }

                    std::optional<std::string> removeCost;
                    std::optional<std::pair<std::string, std::string>> nameChange;

                    for (auto& [costName, costCurve] : gen.Costs) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::PushID(costName.c_str());

                        std::array<char, 64> buf{};
                        auto& costState = editState.Costs.at(costName);
						costState.NameDraft.copy(buf.data(), buf.size() - 1);

						auto submitted = ImGui::InputText("##CostName", buf.data(), buf.size(), ImGuiInputTextFlags_EnterReturnsTrue);
                        auto blur = ImGui::IsItemDeactivatedAfterEdit();
                        costState.NameDraft = buf.data();
                        if(submitted || blur) {
                            if(!costState.NameDraft.empty() && !gen.Costs.contains(costState.NameDraft)) {
							    nameChange = std::make_pair(costName, costState.NameDraft);
                            }
                        }

                        ImGui::TableSetColumnIndex(1);
                        changed |= RenderCurveControls("Cost", gen, costCurve, costState.CurveDraft);

                        ImGui::TableSetColumnIndex(2);
                        ImGui::BeginDisabled(gen.Costs.size() < 2);
                        if (ImGui::Button("Remove")) removeCost = costName;
                        ImGui::EndDisabled();
                        ImGui::PopID();
                    }

                    if (removeCost) {
                        gen.Costs.erase(*removeCost);
                        editState.Costs.erase(*removeCost);
                        changed = true;
                    }
                    if(nameChange) {
						auto [oldName, newName] = *nameChange;
                        if(gen.Costs.contains(oldName) && oldName != newName) {
                            auto costNode = gen.Costs.extract(oldName);
							auto editNode = editState.Costs.extract(oldName);

                            costNode.key() = newName;
                            editNode.key() = newName;

							gen.Costs.insert(std::move(costNode));
                            editState.Costs.insert(std::move(editNode));
                            changed = true;
                        }
                    }

                    ImGui::EndTable();
                }

                if (ImGui::Button("Add Cost")) {
                    gen.Costs["New"] = Curve{};
                    editState.Costs["New"] = CostEditState{ 
                        .CurveDraft = {gen.Costs["New"].GetExpression(), std::nullopt },
						.NameDraft = "New"
                    };
                    changed = true;
                }
            }

            if(renameGen) {
				auto [index, newName] = *renameGen;
				auto oldName = CurrentEconomy.Generators[index].Name;
				auto duplicate = std::find_if(CurrentEconomy.Generators.begin(), CurrentEconomy.Generators.end(), [&](const Generator& g) {
					return g.Name == newName;
				});
				if (duplicate == CurrentEconomy.Generators.end()) {
					CurrentEconomy.Generators[index].Name = newName;
					//for (auto& gen : CurrentEconomy.Generators) {
					//	if (gen.Costs.contains(oldName)) {
					//		auto costNode = gen.Costs.extract(oldName);
					//		costNode.key() = newName;
					//		gen.Costs.insert(std::move(costNode));
					//	}
					//}
					//for (auto& editState : EditStates) {
					//	if (editState.Costs.contains(oldName)) {
					//		auto editNode = editState.Costs.extract(oldName);
					//		editNode.key() = newName;
     //                       editNode.mapped().NameDraft = newName;
					//		editState.Costs.insert(std::move(editNode));
					//	}
					//}
                }
            }
            ImGui::PopID();
        }

        if(ImGui::Button("Add Generator")) {
			Generator newGen{};
			newGen.Name = "Gen" + std::to_string(CurrentEconomy.Generators.size() + 1);
			CurrentEconomy.Generators.push_back(std::move(newGen));
			auto& gen = CurrentEconomy.Generators.back();
            GeneratorEditState edits{};
			edits.Income = CurveEditState{ gen.Income.GetExpression(), std::nullopt };
			for (const auto& [costName, costCurve] : gen.Costs) {
				edits.Costs[costName] = CostEditState{ 
                    .CurveDraft = {costCurve.GetExpression(), std::nullopt },
                    .NameDraft = costName
                };
			}
            EditStates.push_back(edits);

            changed = true;
		}

        return changed;
    }
}

namespace Iduel::IduelUi::Screens::EconEditor {
    bool Initialize() { 
        EconFiles.emplace();
        return true;
    }

    void ShutDown() {
        EconFiles.reset();
    }

    void Render() {
        if(ImGui::Button("Back")) {
            ChangeScreen(Screen::Start);
        }

        bool changed = false;
        if(EconFiles->RenderControls("Economies", CurrentEconomy, false)) {
            EditStates.clear();
			for (const auto& gen : CurrentEconomy.Generators) {
				GeneratorEditState edits{};
				edits.Income = CurveEditState{ gen.Income.GetExpression(), std::nullopt };
				for (const auto& [costName, costCurve] : gen.Costs) {
					edits.Costs[costName] = CostEditState{ 
                        .CurveDraft = {costCurve.GetExpression(), std::nullopt },
                        .NameDraft = costName
                    };
				}
				EditStates.push_back(edits);
			}
            changed = true;
        }

        changed |= RenderControls(changed);
        if(SelectedGenerator && *SelectedGenerator < CurrentEconomy.Generators.size()) {
            RenderGeneratorInspector(CurrentEconomy, *SelectedGenerator, changed);
        }
    }
}