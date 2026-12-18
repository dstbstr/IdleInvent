#include "Iduel/Ui/Screens/IduelScreens.h"
#include "Iduel/Economy/Generator.h"
#include "Iduel/Economy/GeneratorMarshaller.h"
#include "Iduel/Economy/EconomyState.h"
#include "Iduel/Simulation/Simulation.h"
#include "Iduel/Simulation/ParticipantState.h"
#include "Iduel/Simulation/IStrategy.h"
#include "Iduel/Curve.h"

#include "DesignPatterns/ServiceLocator.h"
#include "Manage/TickManager.h"
#include "Platform/Platform.h"
#include "Utilities/Handle.h"
#include "Ui/UiUtil.h"

#include <imgui.h>
#include <implot.h>

#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
	using namespace Iduel;

	constexpr int DataSize = 1000;
    std::vector<ScopedHandle> TickHandles;
    Platform* g_Platform = nullptr;

    // economies
    std::map<size_t, std::string> SavedEconomies;
    std::optional<size_t> CurrentEconomyId;
    std::string EconomyName{"Untitled"};
    std::string FileError;
    bool RefreshEconomies{true};

    // Simulation
    int RandomPlayers = 3;
    f64 TargetAmount = 10'000.0;
    int SimulationDurationSeconds = 10;
	std::string ResourceTarget{ "Gumballs" };

    enum struct SimulationMode { MaxWealth, MaxIncome, MinTime };
	int SelectedMode = static_cast<int>(SimulationMode::MaxWealth);

    struct CurveEditState {
        std::string Draft;
        std::optional<std::string> ErrorMessage;
    };

    static constexpr std::array<f64, DataSize> XVals = [] {
        std::array<f64, DataSize> arr{};
        for (int i = 0; i < DataSize; i++) {
            arr[i] = static_cast<f64>(i);
        }
        return arr;
    }();

	struct GeneratorPlot {
		Generator Gen{
            .Thresholds = {{10}, {25}, {50}, {100}, {200}, {300}, {400}, {500}}
        };
		bool Dirty{true};
        CurveEditState IncomeState{Gen.Income.GetExpression(), std::nullopt};
		std::map<std::string, CurveEditState> CostStates{};
		std::array<f64, DataSize> IncomeData{};
		std::map<std::string, std::array<f64, DataSize>> CostData{};

		void Generate(Math::VarMap vars) {
			if (!Dirty) return;
			for (int i = 0; i < DataSize; i++) {
                SetCount(vars, Gen, i);
                IncomeData[i] = Gen.GetIncomePerSecond(vars);
				for (const auto& [name, curve] : Gen.Costs) {
					CostData[name][i] = curve.Evaluate(vars);
				}
			}
			Dirty = false;
		}
	};
    std::vector<GeneratorPlot> GenPlots{};

    struct ComparisonRun {
        std::vector<Generator> Generators{};
        std::vector<std::unique_ptr<IStrategy>> Strategies{};
        std::unique_ptr<Simulation> Sim;
        BaseTime Elapsed{ZeroTime};
        Objective Target{ .WinMetric{ObjectiveMetric::Wealth}, .MetricLimit{TargetAmount} };
		std::map<BaseTime, std::vector<Wallet>> ParticipantWallets{};
        bool Finished{false};
        bool FitRequested{true};

        ComparisonRun(size_t randCount) {
            if (GenPlots.empty()) return;

			auto mode = static_cast<SimulationMode>(SelectedMode);
            switch(mode) {
                using enum SimulationMode;
			    case MaxWealth:
                    Target = { .WinMetric{ ObjectiveMetric::Wealth }, .TimeLimit{OneSecond * SimulationDurationSeconds} };
				    break;
			    case MaxIncome:
				    Target = { .WinMetric{ ObjectiveMetric::Income }, .TimeLimit{ OneSecond * SimulationDurationSeconds } };
				    break;
			    case MinTime:
				    Target = { .WinMetric{ ObjectiveMetric::Wealth }, .MetricLimit{ TargetAmount } };
				    break;
            }
			Target.ResourceName = ResourceTarget;

            for (const auto& genPlot : GenPlots) {
                Generators.push_back(genPlot.Gen);
            }

            std::vector<size_t> genCounts(Generators.size(), 0);
            genCounts[0] = 1;
            std::vector<ParticipantState> participants{};
            std::vector<EconomyState> economies{};
            std::vector<ParticipantBinding> bindings{};

            Strategies.push_back(std::make_unique<NoPurchasesStrategy>());
            Strategies.push_back(std::make_unique<GreedyStrategy>());
            Strategies.push_back(std::make_unique<SingleLookaheadStrategy>());
            for (size_t i = 0; i < randCount; i++) {
                Strategies.push_back(std::make_unique<RandomStrategy>());
            }

            for (size_t i = 0; i < Strategies.size(); i++) {
                participants.push_back({
                    .Strategy = Strategies[i].get(),
                    .Wallet = {}
                    });
                economies.push_back({
                    .GenCounts = genCounts,
                    .Generators = Generators,
                    .PayoutElapsed = std::vector<BaseTime>(Generators.size(), ZeroTime),
                    });
                bindings.push_back({ i, i });
            }

            Sim = std::make_unique<Simulation>( economies, participants, bindings, Target );
            ParticipantWallets[ZeroTime] = std::vector<Wallet>(participants.size(), {});
        }

        void Tick(BaseTime elapsed) {
            if(!Sim || Finished || elapsed <= ZeroTime) return;

            // running at 5x speed
            for(size_t i = 0; i < 5; i++) {
                Sim->Tick(OneSecond);
                Elapsed += OneSecond;
                for(const auto& p : Sim->GetParticipants()) {
					ParticipantWallets[Elapsed].push_back(p.Wallet);
				}

                if(Sim->IsFinished()) {
					Finished = true;
                    FitRequested = true;
					break;
				}
            }
        }
    };

	std::optional<ComparisonRun> CurrentRun{};

    void RenderIncomeAnchors(GeneratorPlot& plot, size_t index, const ImVec4& color, Math::VarMap vars) {
        ImGui::PushID(static_cast<int>(index));

        for(size_t i = 0; i < plot.Gen.Thresholds.size(); i++) {
            auto& threshold = plot.Gen.Thresholds[i];
            auto x = static_cast<f64>(threshold.Index);
            SetCount(vars, plot.Gen, threshold.Index);
            auto seconds = static_cast<f64>(plot.Gen.GetTimePerPayout(vars).count()) / static_cast<f64>(OneSecond.count());
			auto y = plot.Gen.GetIncomePerPayout(vars) / seconds;
            if(!std::isfinite(y) || y <= 0.0) continue;

            auto oldY = y;
            if(ImPlot::DragPoint(static_cast<int>(i), &x, &y, color, 5.f, ImPlotDragToolFlags_Delayed)) {
                auto mul = threshold.IncomeMultiplier * (y / oldY);
                if(std::isfinite(mul) && mul > 0.0 && mul != threshold.IncomeMultiplier) {
					threshold.IncomeMultiplier = mul;
					plot.Dirty = true;
				}
            }
        }

        ImGui::PopID();
    }

    void RenderGeneratorGraph(GeneratorPlot& gen, size_t index, const Math::VarMap& vars) {
        auto label = gen.Gen.Name + "###Generator" + std::to_string(index);
        auto t = GenPlots.size() > 1
            ? static_cast<f32>(index) / static_cast<f32>(GenPlots.size() - 1)
            : 0.5f;
        auto color = ImPlot::SampleColormap(t, ImPlotColormap_Viridis);
        RenderIncomeAnchors(gen, index, color, vars);
        gen.Generate(vars);

        ImPlotSpec incomeStyle, costStyle;
        incomeStyle.LineColor = color;
        incomeStyle.LineWeight = 3.f;
        costStyle.LineColor = color;
        costStyle.LineWeight = 1.f;

        ImPlot::PlotLine(label.c_str(), XVals.data(), gen.IncomeData.data(), DataSize, incomeStyle);
		for (const auto& [name, data] : gen.CostData) {
			auto costLabel = name + "###Cost" + std::to_string(index) + "_" + name;
			ImPlot::PlotLine(costLabel.c_str(), XVals.data(), data.data(), DataSize, costStyle);
		}
    }

    void RenderComparisonPlot() {
        if(!CurrentRun || CurrentRun->ParticipantWallets.empty()) return;

        auto& run = *CurrentRun;
        std::vector<f64> times;
		std::vector<std::vector<Wallet>> wallets(run.Strategies.size());

        for(const auto& [time, balances] : run.ParticipantWallets) {
            times.push_back(static_cast<f64>(time.count()) / static_cast<f64>(OneSecond.count()));
            for(size_t i = 0; i < balances.size(); i++) {
                wallets[i].push_back(balances[i]);
            }
        }

        ImGui::PushFont(GetFont(FontSizes::H3));
        ImPlot::PushStyleVar(ImPlotStyleVar_LegendInnerPadding, ImVec2{4.f, 4.f});
        ImPlot::PushStyleVar(ImPlotStyleVar_LegendSpacing, ImVec2{4.f, 0.f});

        if(ImGui::Button("Fit Chart")) {
            run.FitRequested = true;
            ImPlot::SetNextAxesToFit();
        }
        if(run.FitRequested) ImPlot::SetNextAxesToFit();

        if(ImPlot::BeginPlot("Strategy Comparison")) {
            run.FitRequested = false;
            ImPlot::SetupAxes("Seconds", "Wallet");

            std::vector<f64> times;
            std::vector<std::map<std::string, std::vector<f64>>> series(run.Strategies.size());

            for(const auto& [time, wallets] : run.ParticipantWallets) {
                for(size_t i = 0; i < wallets.size(); i++) {
                    for(auto it = wallets[i].cbegin(); it != wallets[i].cend(); ++it) {
                        series.at(i).try_emplace(it->first);
                    }
                }
            }

            for(const auto& [time, wallets] : run.ParticipantWallets) {
				times.push_back(static_cast<f64>(time.count()) / static_cast<f64>(OneSecond.count()));
				for (size_t i = 0; i < wallets.size(); i++) {
					for(auto& [resource, values] : series[i]) {
						values.push_back(wallets.at(i).GetBalance(resource));
					}
				}
			}
            for(size_t i = 0; i < series.size(); i++) {
                for(const auto& [resource, values] : series[i]) {
					auto label = run.Strategies[i]->GetName() + " - " + resource + "###Strategy" + std::to_string(i) + "_" + resource;

					ImPlot::PlotLine(label.c_str(), times.data(), values.data(), static_cast<int>(times.size()));
                }
            }

            if(run.Target.MetricLimit.has_value() && run.Target.WinMetric == ObjectiveMetric::Wealth) {
			    std::array<f64, 2> targetTimes{ 0.0, times.back() };
				auto y = run.Target.MetricLimit.value();
		        std::array<f64, 2> targetValues{y, y};
			    ImPlot::PlotLine("Target", targetTimes.data(), targetValues.data(), 2);
            }
            if(run.Target.TimeLimit.has_value()) {
				auto deadlineSeconds = static_cast<f64>(run.Target.TimeLimit.value().count()) / static_cast<f64>(OneSecond.count());
                std::array<f64, 2> x {deadlineSeconds, deadlineSeconds };
                f64 max = 0.0;
                for(const auto& participant : series) {
                    for(const auto& [resource, values] : participant) {
						max = std::max(max, *std::max_element(values.begin(), values.end()));
                    }
                }
				std::array<f64, 2> y{ 0.0, max };
				ImPlot::PlotLine("Time Limit", x.data(), y.data(), 2);
            }

            ImPlot::EndPlot();
        }

        ImGui::PopFont();
        ImPlot::PopStyleVar(2);
    }

    void RenderIncomeCostPlot() {
        ImGui::Text("Cost vs Income");
        if (ImPlot::BeginPlot("Cost vs Income Plot")) {
            ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_SymLog);
			auto vars = Math::VarMap{ { "x", 0.0 } };
            for (size_t i = 0; i < GenPlots.size(); i++) {
                RenderGeneratorGraph(GenPlots[i], i, vars);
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
        if(ImGui::InputText("##Curve", buf.data(), 64)) {
            editState.Draft = buf.data();
            auto vars = Math::VarMap{};
            SetCount(vars, gen, 0);
            
            if(auto result = Math::TryEval(editState.Draft, vars); !result) {
				editState.ErrorMessage = result.error();
			} 
			
            SetCount(vars, gen, DataSize);
            if( auto result = Math::TryEval(editState.Draft, vars); !result) {
                editState.ErrorMessage = result.error();
            } else {
				editState.ErrorMessage.reset();
                curve.SetExpression(editState.Draft);
                changed = true;
            }
        }
        if(editState.ErrorMessage != std::nullopt) {
			ImGui::TextColored(ImVec4{ 1.f, 0.f, 0.f, 1.f }, "%s", editState.ErrorMessage->c_str());
		}

        ImGui::PopID();
        return changed;
    }

    void RenderSimulationControls() {
		auto mode = static_cast<SimulationMode>(SelectedMode);
        std::array<char, 64> buf{};
		ResourceTarget.copy(buf.data(), buf.size() - 1);
        if(ImGui::InputText("Resource", buf.data(), buf.size())) {
			ResourceTarget = buf.data();
        }

		if (ImGui::BeginTable("SimulationMode", 3, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
		    if(ImGui::Selectable("Max Wealth", mode == SimulationMode::MaxWealth)) {
			    SelectedMode = static_cast<int>(SimulationMode::MaxWealth);
            }
            ImGui::TableNextColumn();
		    if (ImGui::Selectable("Max Income", mode == SimulationMode::MaxIncome)) {
			    SelectedMode = static_cast<int>(SimulationMode::MaxIncome);
            }
            ImGui::TableNextColumn();
		    if (ImGui::Selectable("Min Time", mode == SimulationMode::MinTime)) {
			    SelectedMode = static_cast<int>(SimulationMode::MinTime);
            }
            ImGui::EndTable();
        }
		mode = static_cast<SimulationMode>(SelectedMode);

        if(mode == SimulationMode::MinTime) {
            ImGui::InputDouble("Target Amount", &TargetAmount, 0.0, 0.0, "%.2f");
        } else {
            ImGui::InputInt("Duration (seconds)", &SimulationDurationSeconds, 0);
        }
        ImGui::InputInt("Random Players", &RandomPlayers, 0);
        ImGui::BeginDisabled(CurrentRun.has_value());
        if (ImGui::Button("Run Simulation")) {
            CurrentRun = ComparisonRun{ static_cast<size_t>(RandomPlayers) };
        }
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!CurrentRun.has_value());
        if (ImGui::Button("Reset Simulation")) {
            CurrentRun = std::nullopt;
        }
        ImGui::EndDisabled();

    }

    void RenderControls() {
        if(ImGui::BeginTable("Generators", 3, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.f);
            ImGui::TableSetupColumn("Income", ImGuiTableColumnFlags_WidthStretch, 2.f);
            ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthStretch, 2.f);
            ImGui::TableHeadersRow();
            for(size_t i = 0; i < GenPlots.size(); i++) {
                auto& plot = GenPlots[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                std::array<char, 64> name{};
                plot.Gen.Name.copy(name.data(), name.size() - 1);
                ImGui::SetNextItemWidth(-1.f);
                if(ImGui::InputText("##Name", name.data(), name.size())) {
					plot.Gen.Name = name.data();
				}

                ImGui::TableSetColumnIndex(1);
				plot.Dirty |= RenderCurveControls("Income", plot.Gen, plot.Gen.Income, plot.IncomeState);
                ImGui::TableSetColumnIndex(2);
				for (auto& [costName, costCurve] : plot.Gen.Costs) {
					auto& costState = plot.CostStates[costName];
					plot.Dirty |= RenderCurveControls(costName.c_str(), plot.Gen, costCurve, costState);
				}

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

		auto vars = Math::VarMap{ { "x", 0.0 } };
        for(auto& plot : GenPlots) {
            plot.Generate(vars);
        }

        if (ImGui::Button("Add Generator")) {
            auto z = GenPlots.size();
            GenPlots.push_back({});
			GenPlots.back().Gen.Name = "Gen" + std::to_string(z + 1);
            GenPlots.back().Generate(vars);
        }

        ImGui::SeparatorText("Simulation");
        RenderSimulationControls();
    }

    void TickComparison(BaseTime elapsed) {
		if (!CurrentRun.has_value()) return;
		CurrentRun->Tick(elapsed);
	}

    std::vector<size_t> FindSavedEconomies() {
		using namespace std::string_view_literals;

        auto dir = g_Platform->GetRootPath() / "economies";
		std::filesystem::create_directories(dir);
        std::vector<size_t> result;

		for (const auto& entry : std::filesystem::directory_iterator(dir)) {
            if(entry.is_regular_file() && entry.path().extension() == ".txt") {
				auto name = entry.path().stem().string();
                if(!name.starts_with("economy_")) continue;
                auto id = Constexpr::TryFromString<size_t>(name.substr("economy_"sv.size()));
                if(id.has_value()) result.push_back(id.value());
            }
        }

        return result;
    }

    void WriteSavedEconomy(const GeneratorFile& file, size_t econIndex) {
		auto dir = g_Platform->GetRootPath() / "economies";
        std::filesystem::create_directories(dir);
        auto path = dir / ("economy_" + std::to_string(econIndex) + ".txt");
		auto stream = std::ofstream(path);
		if (!stream) throw std::runtime_error("Failed to open file for writing: " + path.string());
		SerializeGenerators(file, stream);
        stream.close();
        
		if (!stream) throw std::runtime_error("Failed to write to file: " + path.string());
	}

	GeneratorFile ReadSavedEconomy(size_t econIndex) {
        auto dir = g_Platform->GetRootPath() / "economies";
        auto path = dir / ("economy_" + std::to_string(econIndex) + ".txt");
        auto file = std::ifstream(path);

        if(file.is_open()) {
            return DeserializeGenerators(file);
        }

		throw std::runtime_error("Failed to open economy file: " + path.string());
    }

    void RenderEconomyFiles() {
        ImGui::SeparatorText("Economies");

        try {
            if(RefreshEconomies) {
                auto ids = FindSavedEconomies();
                SavedEconomies.clear();
                for(auto id : ids) {
                    SavedEconomies[id] = "Unreadable economy";
                    try {
						SavedEconomies[id] = ReadSavedEconomy(id).Name;
                    } catch(const std::exception& err) {
                        FileError = err.what();
                    }
                }
                RefreshEconomies = false;
            }

            std::array<char, 128> name{};
            EconomyName.copy(name.data(), name.size() - 1);
			if (ImGui::InputText("Economy name", name.data(), name.size())) {
				EconomyName = name.data();
			}

            if(ImGui::Button("New")) {
                CurrentRun.reset();
                CurrentEconomyId.reset();
				EconomyName = "Untitled";
                GenPlots.clear();
                FileError.clear();
            }
            ImGui::SameLine();

            if(ImGui::Button("Save")) {
                GeneratorFile file{.Name = EconomyName};
				file.Generators.reserve(GenPlots.size());
                for(const auto& plot : GenPlots) {
					file.Generators.push_back(plot.Gen);
				}

				auto nextId = SavedEconomies.empty() ? size_t{ 1 } : SavedEconomies.rbegin()->first + 1;
				auto id = CurrentEconomyId.value_or(nextId);
				WriteSavedEconomy(file, id);

                CurrentEconomyId = id;
				SavedEconomies[id] = EconomyName;
                FileError.clear();
            }

            for(const auto& [id, name] : SavedEconomies) {
                auto key = std::to_string(id);
                ImGui::PushID(key.c_str());
				auto load = ImGui::Button(name.empty() ? "(Unnamed)" : name.c_str());
                ImGui::PopID();

                if(load) {
                    auto file = ReadSavedEconomy(id);
                    std::vector<GeneratorPlot> plots;
                    plots.reserve(file.Generators.size());
					auto vars = Math::VarMap{ { "x", 0.0 } };
                    for(auto& gen : file.Generators) {
                        GeneratorPlot plot{.Gen = std::move(gen)};
                        plot.Generate(vars);
                        plots.push_back(std::move(plot));
                    }

                    CurrentRun.reset();
                    ResourceTarget = file.Generators[0].Name;
                    GenPlots = std::move(plots);
                    EconomyName = std::move(file.Name);
                    CurrentEconomyId = id;
                    FileError.clear();
                }
			}
        }
        catch (const std::exception& err) {
            FileError = err.what();
            RefreshEconomies = false;
        }

        if(!FileError.empty()) {
            ImGui::TextWrapped("%s", FileError.c_str());
        }
    }
}

namespace Iduel::IduelUi::Screens::Editor {
    bool Initialize() {
        GenPlots.reserve(8);
        GenPlots.push_back({});
		auto& gen = GenPlots.back().Gen;
        gen.Income.SetExpression("2x^2");
        gen.Name = "Gen1";
		gen.Costs.emplace(gen.Name, Curve{ "1.1 ^ x" });
        ResourceTarget = gen.Name;
        auto& plot = GenPlots.back();
        plot.IncomeState.Draft = plot.Gen.Income.GetExpression();
		for (const auto& [name, curve] : plot.Gen.Costs) {
			plot.CostStates[name].Draft = curve.GetExpression();
		}
	
		auto vars = Math::VarMap{ { "x", 0.0 } };
        for (auto& generator : GenPlots) {
            generator.Generate(vars);
        }

		TickManager::Get().Register(TickHandles, TickComparison);

		auto& services = ServiceLocator::Get();
        g_Platform = &services.GetRequired<Platform>();
        return true;
    }

    void ShutDown() {
        g_Platform = nullptr;
        TickHandles.clear();
    }

    void Render() {
		RenderEconomyFiles();
        RenderIncomeCostPlot();
        RenderControls();
        RenderComparisonPlot();
    }
}