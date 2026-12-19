#pragma once

#include "Iduel/Ui/Screens/IduelScreens.h"
#include <imgui.h>


namespace Iduel::IduelUi::Screens::Start {
    bool Initialize() { return true; }
    void ShutDown() {}

    void Render() {
        ImGui::Text("Start Screen");
        if(ImGui::Button("Start")) {
			ChangeScreen(Screen::Match);
        } else if(ImGui::Button("Econ Editor")) {
			ChangeScreen(Screen::EconEditor);
        } else if(ImGui::Button("Sim Editor")) {
            ChangeScreen(Screen::SimEditor);
        } else if(ImGui::Button("Editor")) {
            ChangeScreen(Screen::Editor);
        }
    }
}