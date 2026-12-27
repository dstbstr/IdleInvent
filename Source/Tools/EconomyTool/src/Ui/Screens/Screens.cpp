#include <EconomyTool/Ui/Screens/Screens.h>
#include <Ui/ScreenManager.h>

#include <array>

namespace {
	using namespace EconomyTool::Ui;

	constexpr std::array Definitions{
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Economies, .Render = Screens::Generators::Render},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Scenarios, .Render = Screens::Simulation::RenderScenarios},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Run, .Render = Screens::Simulation::RenderRun},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Results, .Render = Screens::Simulation::RenderResults},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::GrowthCurves, .Render = Screens::GrowthCurves::Render},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Fitness, .Render = Screens::Simulation::RenderFitness},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Generation, .Render = Screens::Simulation::RenderGeneration},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Playlists, .Render = Screens::Simulation::RenderPlaylists},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::DesignEconomy, .Render = Screens::DesignEconomy::Render}
	};
	::Ui::ScreenManager<Screen> Manager{Definitions};
	std::optional<Screen> PendingRefresh;
}

namespace EconomyTool::Ui::Screens {
	bool Initialize() {
		Manager.SetActiveScreen(Screen::Economies);
		return Manager.Initialize();
	}

	void Render() {
		if(RefreshRequested()) Simulation::RefreshCurrent(GetActive());
		Manager.Render();
		PendingRefresh.reset();
	}
	bool CanRefresh() { return GetActive() != Screen::GrowthCurves && GetActive() != Screen::DesignEconomy && Simulation::CanRefresh(); }
	void RequestRefresh() { if(CanRefresh()) PendingRefresh = GetActive(); }
	bool RefreshRequested() { return PendingRefresh == GetActive(); }
	void ShutDown() { DesignEconomy::ShutDown(); Simulation::ShutDown(); Manager.ShutDown(); }
	void SetActive(Screen screen) { Manager.SetActiveScreen(screen); }
	Screen GetActive() { return Manager.GetActiveScreen(); }
}
