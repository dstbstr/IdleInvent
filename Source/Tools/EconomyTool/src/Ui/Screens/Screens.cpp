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
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Generation, .Render = Screens::Simulation::RenderGeneration}
	};
	::Ui::ScreenManager<Screen> Manager{Definitions};
}

namespace EconomyTool::Ui::Screens {
	bool Initialize() {
		Manager.SetActiveScreen(Screen::Economies);
		return Manager.Initialize();
	}

	void Render() { Manager.Render(); }
	void ShutDown() { Simulation::ShutDown(); Manager.ShutDown(); }
	void SetActive(Screen screen) { Manager.SetActiveScreen(screen); }
	Screen GetActive() { return Manager.GetActiveScreen(); }
}
