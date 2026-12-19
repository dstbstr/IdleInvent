#include "Iduel/Ui/Screens/IduelScreens.h"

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


namespace Iduel::IduelUi::Screens::SimEditor {
    bool Initialize() {return true;}

    void ShutDown() {}

    void Render() {
        if (ImGui::Button("Back")) {
            ChangeScreen(Screen::Start);
        }
    }
}