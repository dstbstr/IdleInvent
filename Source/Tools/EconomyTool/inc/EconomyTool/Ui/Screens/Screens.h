#pragma once

#include <cstddef>
#include <optional>

namespace EconomyTool::Ui {
	enum class Screen { Economies, Scenarios, Run, Results };

	namespace Screens {
		bool Initialize();
		void Render();
		void ShutDown();
		void SetActive(Screen screen);
		Screen GetActive();

		namespace Generators {
			void Render();
			bool HasUnsavedChanges();
			bool SelectEconomy(size_t id);
		}
		namespace Simulation {
			void RenderSelection();
			std::optional<size_t> SelectedEconomy();
			void EconomySaved(size_t id);
			void RenderScenarios();
			void RenderRun();
			void RenderResults();
			bool Running();
			bool CanEditEconomies();
			void ShutDown();
		}
	}
}
