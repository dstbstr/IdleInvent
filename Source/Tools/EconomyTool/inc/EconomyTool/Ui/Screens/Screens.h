#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace EconomyTool::Ui {
	enum class Screen { Economies, Scenarios, Run, Results, GrowthCurves };

	namespace Screens {
		bool Initialize();
		void Render();
		void ShutDown();
		void SetActive(Screen screen);
		Screen GetActive();

		namespace GrowthCurves {
			void Render();
		}
		namespace Generators {
			void Render();
			bool HasUnsavedChanges();
			const std::string& Error();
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
