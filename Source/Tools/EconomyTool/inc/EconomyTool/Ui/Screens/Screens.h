#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace EconomyTool::Ui {
	enum class Screen { Economies, Scenarios, Run, Results, GrowthCurves, Fitness, Generation };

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
			bool SelectEconomy(size_t id, std::optional<size_t> variation = {});
		}
		namespace Simulation {
			void RenderSelection();
			std::optional<size_t> SelectedEconomy();
			std::optional<size_t> SelectedVariation();
			std::optional<size_t> SelectedScenario();
			void RestoreSelection(std::optional<size_t> economy, std::optional<size_t> variation, std::optional<size_t> scenario);
			void EconomySaved(size_t id, std::optional<size_t> variation = {});
			void RenderScenarios();
			void RenderRun();
			void RenderResults();
			void RenderFitness();
			void RenderGeneration();
			bool Running();
			bool CanEditEconomies();
			void ShutDown();
		}
	}
}
