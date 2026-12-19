#pragma once

namespace EconomyTool::Ui {
	enum class Screen { Landing, Generators, Simulation };

	namespace Screens {
		bool Initialize();
		void Render();
		void ShutDown();
		void SetActive(Screen screen);
		Screen GetActive();

		namespace Landing { void Render(); }
		namespace Generators { void Render(); }
		namespace Simulation { void Render(); }
	}
}
