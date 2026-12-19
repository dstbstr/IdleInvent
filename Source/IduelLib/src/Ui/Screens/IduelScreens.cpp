#include "Iduel/Ui/Screens/IduelScreens.h"
#include <Instrumentation/Logging.h>

namespace {
    using namespace Iduel::IduelUi;
#define IDUEL_SCREEN(_Name) Ui::ScreenDefinition<Screen>{ \
	.Id = Screen::_Name, \
	.Initialize = Screens::_Name::Initialize, \
	.ShutDown = Screens::_Name::ShutDown, \
	.Render = Screens::_Name::Render \
}

    constexpr std::array Definitions {
		IDUEL_SCREEN(Start),
		IDUEL_SCREEN(Match),
		IDUEL_SCREEN(Review),
		IDUEL_SCREEN(Editor),
		IDUEL_SCREEN(EconEditor),
		IDUEL_SCREEN(SimEditor)
    };
#undef IDUEL_SCREEN

    Ui::ScreenManager<Screen> Manager{Definitions};
} // namespace

namespace Iduel::IduelUi {
	Ui::ScreenManager<Screen>& GetScreenManager() {
		return Manager;
	}

	void ChangeScreen(Screen screen) {
		GetScreenManager().SetActiveScreen(screen);
	}
} // namespace Iduel::IduelUi
