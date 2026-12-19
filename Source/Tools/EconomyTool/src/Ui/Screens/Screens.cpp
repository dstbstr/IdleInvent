#include <EconomyTool/Ui/Screens/Screens.h>
#include <Ui/ScreenManager.h>

#include <array>

namespace {
	using namespace EconomyTool::Ui;

	constexpr std::array Definitions{
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Landing, .Render = Screens::Landing::Render},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Generators, .Render = Screens::Generators::Render},
		::Ui::ScreenDefinition<Screen>{.Id = Screen::Simulation, .Render = Screens::Simulation::Render}
	};
	::Ui::ScreenManager<Screen> Manager{Definitions};
}

namespace EconomyTool::Ui::Screens {
	bool Initialize() {
		Manager.SetActiveScreen(Screen::Landing);
		return Manager.Initialize();
	}

	void Render() { Manager.Render(); }
	void ShutDown() { Manager.ShutDown(); }
	void SetActive(Screen screen) { Manager.SetActiveScreen(screen); }
	Screen GetActive() { return Manager.GetActiveScreen(); }
}
