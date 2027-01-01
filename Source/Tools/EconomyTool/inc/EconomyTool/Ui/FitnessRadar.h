#pragma once

#include <EconomyTool/Fitness.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <span>
#include <utility>

namespace EconomyTool::Ui {
	inline ImU32 RadarColor(size_t index, int alpha = 255) {
		constexpr std::array<std::array<int, 3>, 6> colors{{{110, 235, 160}, {240, 170, 80}, {110, 170, 255},
			{235, 110, 180}, {220, 220, 100}, {170, 130, 240}}};
		auto& color = colors[index % colors.size()];
		return IM_COL32(color[0], color[1], color[2], alpha);
	}

	inline void TimeUnitCombo(const char* id, double& seconds) {
		constexpr std::array units{std::pair{"per minute", 60.0}, std::pair{"per hour", 3600.0}, std::pair{"per day", 86400.0}};
		auto found = std::ranges::find(units, seconds, &std::pair<const char*, double>::second);
		if(ImGui::BeginCombo(id, found != units.end() ? found->first : std::format("per {:g} s", seconds).c_str())) {
			for(auto& [label, value] : units)
				if(ImGui::Selectable(label, seconds == value)) seconds = value;
			ImGui::EndCombo();
		}
	}

	// Axes come from the first profile's weighted metrics; all profiles must share the same targets.
	inline void RenderFitnessRadar(std::span<const FitnessProfile* const> profiles) {
		std::array names{"Waits", "Streaks", "Completion", "Optimization gain", "Final wait", "Acceleration", "Maximum wait", "Phase balance",
			"Prestige count", "Cycle pacing", "Purchase pace", "Forced wait", "Strategic wait", "Opening clicks", "Post-opening clicks", "Final-third clicks", "Opening cost", "Final tier unlock"};
		static_assert(names.size() == std::tuple_size_v<decltype(FitnessProfile::Measurements)>);
		if(profiles.empty()) return;
		std::array<size_t, names.size()> axes{};
		size_t count = 0;
		for(size_t i = 0; i < names.size(); ++i)
			if(profiles.front()->Measurements[i].WeightFraction > 0) axes[count++] = i;
		ImGui::SeparatorText("Metric strengths");
		if(ImGui::IsItemHovered()) ImGui::SetTooltip("Unweighted fit: 0 at center, 1 at boundary. Disabled metrics are omitted; area is not the score.");
		if(count < 3) { ImGui::TextDisabled("Enable at least three available metrics to show the radar chart."); return; }
		auto font = ImGui::GetFontSize();
		auto width = std::min(ImGui::GetContentRegionAvail().x - 3 * font, 38 * font);
		if(width < 20 * font) { ImGui::TextDisabled("More horizontal space is needed for the radar chart."); return; }
		auto height = 22 * font;
		auto origin = ImGui::GetCursorScreenPos();
		auto center = ImVec2{origin.x + width / 2, origin.y + height / 2};
		auto radius = std::min(width / 2 - 8 * font, 7.5f * font);
		ImGui::Dummy(ImVec2{width, height});
		auto* draw = ImGui::GetWindowDrawList();
		std::array<ImVec2, names.size()> boundary{}, directions{};
		for(size_t i = 0; i < count; ++i) {
			auto angle = -std::numbers::pi_v<float> / 2 + 2 * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(count);
			directions[i] = {std::cos(angle), std::sin(angle)};
			boundary[i] = {center.x + radius * directions[i].x, center.y + radius * directions[i].y};
		}
		for(size_t i = 0; i < count; ++i)
			draw->AddTriangleFilled(center, boundary[i], boundary[(i + 1) % count], IM_COL32(110, 150, 200, 28));
		for(int ring = 1; ring <= 4; ++ring) {
			auto scale = static_cast<float>(ring) / 4;
			for(size_t i = 0; i < count; ++i) {
				auto next = (i + 1) % count;
				draw->AddLine({center.x + radius * scale * directions[i].x, center.y + radius * scale * directions[i].y},
					{center.x + radius * scale * directions[next].x, center.y + radius * scale * directions[next].y}, IM_COL32(150, 170, 190, 100));
			}
		}
		for(size_t i = 0; i < count; ++i) draw->AddLine(center, boundary[i], IM_COL32(150, 170, 190, 100));
		auto single = profiles.size() == 1;
		for(size_t p = 0; p < profiles.size(); ++p) {
			std::array<ImVec2, names.size()> values{};
			for(size_t i = 0; i < count; ++i) {
				auto strength = static_cast<float>(1 - profiles[p]->Measurements[axes[i]].Penalty.value_or(1));
				values[i] = {center.x + radius * strength * directions[i].x, center.y + radius * strength * directions[i].y};
			}
			for(size_t i = 0; i < count; ++i) {
				auto next = (i + 1) % count;
				if(single) draw->AddTriangleFilled(center, values[i], values[next], RadarColor(p, 80));
				draw->AddLine(values[i], values[next], RadarColor(p), 2);
				draw->AddCircleFilled(values[i], 3, RadarColor(p));
			}
		}
		for(size_t i = 0; i < count; ++i) {
			auto label = single ? std::format("{}\n{:.2f}", names[axes[i]], 1 - profiles.front()->Measurements[axes[i]].Penalty.value_or(1))
				: std::string(names[axes[i]]);
			auto size = ImGui::CalcTextSize(label.c_str());
			auto position = ImVec2{boundary[i].x + directions[i].x * font, boundary[i].y + directions[i].y * font};
			position.x -= directions[i].x > 0.1f ? 0 : directions[i].x < -0.1f ? size.x : size.x / 2;
			position.y -= directions[i].y > 0.1f ? 0 : directions[i].y < -0.1f ? size.y : size.y / 2;
			draw->AddText(position, ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
		}
	}

	inline void RenderFitnessRadar(const FitnessProfile& profile) {
		std::array profiles{&profile};
		RenderFitnessRadar(std::span<const FitnessProfile* const>(profiles));
	}
}