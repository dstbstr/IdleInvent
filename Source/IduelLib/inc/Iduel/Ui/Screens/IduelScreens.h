#pragma once
#include "Platform/NumTypes.h"
#include "Ui/ScreenManager.h"

#include <string>

namespace Iduel::IduelUi {
    enum struct Screen : u8 { Start, Match, Review, Editor, EconEditor, SimEditor, COUNT };

    Ui::ScreenManager<Screen>& GetScreenManager();

#define IDUEL_SCREEN(_Name) namespace _Name { bool Initialize(); void ShutDown(); void Render(); }
    namespace Screens {
        IDUEL_SCREEN(Match);
        IDUEL_SCREEN(Start);
		IDUEL_SCREEN(Review);
        IDUEL_SCREEN(Editor);
		IDUEL_SCREEN(EconEditor);
        IDUEL_SCREEN(SimEditor);
    }
#undef IDUEL_SCREEN

    void ChangeScreen(Screen screen);

} // namespace Iduel::IduelUi
