#pragma once

#include <EconomyTool/Generation.h>
#include <imgui.h>
#include <algorithm>

namespace EconomyTool::Ui {
	inline void RenderGenerationDiagnostics(const GenerationDiagnostics& diagnostics, size_t workers) {
		if(!ImGui::CollapsingHeader("Search diagnostics")) return;
		ImGui::Text("Elapsed: %.2f s | Workers: %zu", diagnostics.WallSeconds, workers);
		ImGui::Text("Wall time: screening %.2f s | finalization %.2f s | other %.2f s",
			diagnostics.ScreeningWallSeconds, diagnostics.FinalizationWallSeconds,
			std::max(0.0, diagnostics.WallSeconds - diagnostics.ScreeningWallSeconds - diagnostics.FinalizationWallSeconds));
		ImGui::Text("Forwarded: %zu | Duplicate: %zu | Too similar: %zu | Filtered: %zu",
			diagnostics.Forwarded, diagnostics.Duplicates, diagnostics.TooSimilar, diagnostics.Filtered);
		ImGui::Text("Awaiting selection: %zu", diagnostics.Screening.Completed
			- diagnostics.Forwarded - diagnostics.Duplicates - diagnostics.TooSimilar - diagnostics.Filtered);
		auto& finalized = diagnostics.Finalization;
		auto pending = diagnostics.FinalizationQueued - finalized.Started;
		ImGui::Text("Finalists not started: %zu | Completed/min: %.1f", pending,
			diagnostics.WallSeconds > 0 ? finalized.Completed * 60.0 / diagnostics.WallSeconds : 0);
		if(ImGui::BeginTable("Stages", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders)) {
			for(auto label : {"Stage", "Started", "Completed", "Failed", "Unfinished", "Worker seconds"})
				ImGui::TableSetupColumn(label);
			ImGui::TableHeadersRow();
			auto row = [](const char* name, const GenerationStage& stage) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn(); ImGui::TextUnformatted(name);
				for(auto count : {stage.Started, stage.Completed, stage.Failed, stage.Unfinished}) {
					ImGui::TableNextColumn(); ImGui::Text("%zu", count);
				}
				ImGui::TableNextColumn(); ImGui::Text("%.3f", stage.WorkerSeconds);
			};
			row("Screening", diagnostics.Screening);
			row("Benchmark", diagnostics.Benchmark);
			row("Optimization", diagnostics.Optimization);
			row("Finalization (total)", diagnostics.Finalization);
			ImGui::EndTable();
		}
		ImGui::TextDisabled("Worker seconds sum task durations, not CPU time. Finalization includes benchmark and optimization; baseline included.");
		if(diagnostics.Benchmark.Started && ImGui::TreeNode("Benchmark hotspots")) {
			auto& click = diagnostics.Solver.Click;
			ImGui::Text("Click requests: %zu | Parses: %zu | Evaluations: %zu | Cache hits: %zu",
				click.Requests, click.Parses, click.Evaluations, click.Hits);
			if(ImGui::BeginTable("Solver stages", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders)) {
				for(auto label : {"Operation", "Calls", "Inclusive seconds", "Self seconds"}) ImGui::TableSetupColumn(label);
				ImGui::TableHeadersRow();
				constexpr std::array names{"Decision search", "Plan generation", "Opportunist rollout", "Planned purchases",
					"Wait-only simulation", "Finish at current prestige", "Build prestige cycle", "Sequence replay", "Prestige reset"};
				for(size_t i = 0; i < names.size(); ++i) {
					auto& stage = diagnostics.Solver.Stages[i];
					ImGui::TableNextRow();
					ImGui::TableNextColumn(); ImGui::TextUnformatted(names[i]);
					ImGui::TableNextColumn(); ImGui::Text("%zu", stage.Calls);
					ImGui::TableNextColumn(); ImGui::Text("%.3f", stage.Seconds);
					ImGui::TableNextColumn(); ImGui::Text("%.3f", stage.SelfSeconds);
				}
				ImGui::EndTable();
			}
			ImGui::TextDisabled("Inclusive times overlap. Self times exclude nested profiled operations; unfinished benchmarks included.");
			ImGui::TreePop();
		}
	}
}
