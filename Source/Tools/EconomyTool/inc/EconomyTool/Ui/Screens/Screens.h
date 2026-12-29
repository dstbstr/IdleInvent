#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace EconomyTool::Ui {
	struct PlaySettings;
	enum class Screen { Economies, Scenarios, Run, Results, GrowthCurves, Fitness, Generation, Playlists, DesignEconomy };

	namespace Screens {
		bool Initialize();
		void Render();
		void ShutDown();
		void SetActive(Screen screen);
		Screen GetActive();
		bool CanRefresh();
		void RequestRefresh();
		bool RefreshRequested();

		namespace GrowthCurves {
			void Render();
		}
		namespace DesignEconomy {
			void Render();
			bool Running();
			void ShutDown();
		}
		namespace Generators {
			void Render();
			bool HasUnsavedChanges();
			const std::string& Error();
			bool SelectEconomy(size_t id, std::optional<size_t> variation = {});
		}
		namespace Simulation {
			void RenderSelection();
			PlaySettings& Settings();
			std::optional<size_t> SelectedEconomy();
			std::optional<size_t> SelectedVariation();
			std::optional<size_t> SelectedScenario();
			void RestoreSelection(std::optional<size_t> economy, std::optional<size_t> variation, std::optional<size_t> scenario);
			void EconomySaved(size_t id, std::optional<size_t> variation = {});
			bool PlayCandidate(size_t economy, std::optional<size_t> variation, size_t scenario);
			bool PlayPlaylist();
			void RenderScenarios();
			void RenderRun();
			void RenderResults();
			void RenderFitness();
			void RenderGeneration();
			void RenderPlaylists();
			bool Running();
			bool CanEditEconomies();
			bool CanRefresh();
			void RefreshCurrent(Screen screen);
			void ShutDown();
		}
	}
}
