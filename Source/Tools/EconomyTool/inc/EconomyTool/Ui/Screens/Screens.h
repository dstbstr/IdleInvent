#pragma once

namespace EconomyTool::Ui {
	enum class Screen { Economies, Simulation };

	namespace Screens {
		bool Initialize();
		void Render();
		void ShutDown();
		void SetActive(Screen screen);
		Screen GetActive();

		namespace Generators { void Render(); }
		namespace Simulation { void Render(); }
	}
}
