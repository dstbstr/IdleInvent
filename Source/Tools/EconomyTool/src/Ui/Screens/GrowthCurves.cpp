#include <EconomyTool/GrowthCurve.h>
#include <EconomyTool/Ui/Screens/Screens.h>

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace {
	struct Workspace {
		EconomyTool::GrowthCurvePair Curves;
		EconomyTool::PurchasePacing Pacing;
		std::mt19937_64 Random{std::random_device{}()};
		std::string ShuffleError;
		bool LogScale{false};
		bool Fit{true};

		Workspace() { Shuffle(); }

		void Shuffle() {
			auto curves = EconomyTool::ShuffleGrowthCurves(Pacing, Random, Curves.Left.Family, Curves.Right.Family);
			ShuffleError = curves ? "" : curves.error();
			if(curves) {
				Curves = *curves;
				Fit = true;
			}
		}
	};

	bool RenderParameters(const char* label, EconomyTool::GrowthCurve& curve) {
		using EconomyTool::GrowthFamily;
		static constexpr const char* names[]{"Constant", "Logarithmic", "Fractional power", "Linear", "Polynomial", "Exponential"};
		ImGui::PushID(label);
		ImGui::SeparatorText(label);
		auto custom = curve.Expression.has_value();
		auto changed = ImGui::Checkbox("Custom equation", &custom);
		if(changed) {
			if(custom) {
				auto generated = curve.Generate();
				curve.Expression = generated ? generated->GetExpression() : "";
			} else curve.Expression.reset();
		}
		if(custom) {
			std::vector<char> buffer(std::max(size_t{4096}, curve.Expression->size() + 1), '\0');
			std::copy(curve.Expression->begin(), curve.Expression->end(), buffer.begin());
			if(ImGui::InputTextMultiline("Equation", buffer.data(), buffer.size(), {-1, 3 * ImGui::GetTextLineHeight()})) {
				curve.Expression = buffer.data();
				changed = true;
			}
			ImGui::TextDisabled("Switching back restores component values.");
		} else {
			auto family = static_cast<int>(curve.Family);
			if(ImGui::Combo("Family", &family, names, static_cast<int>(std::size(names)))) {
				curve.Family = static_cast<GrowthFamily>(family);
				if(curve.Family == GrowthFamily::Logarithmic && curve.Shift < 1) curve.Shift = 1;
				changed = true;
			}
			changed |= ImGui::InputDouble("Scale", &curve.Scale, 0, 0, "%.6g");
			if(curve.Family == GrowthFamily::Polynomial) changed |= ImGui::InputInt("Degree", &curve.Degree, 0);
			if(curve.Family == GrowthFamily::FractionalPower) changed |= ImGui::InputDouble("Power", &curve.Power, 0, 0, "%.6g");
			if(curve.Family == GrowthFamily::Exponential) changed |= ImGui::InputDouble("Base", &curve.Base, 0, 0, "%.6g");
			if(curve.Family != GrowthFamily::Constant) changed |= ImGui::InputDouble("X shift", &curve.Shift, 0, 0, "%.6g");
			changed |= ImGui::InputDouble("Offset", &curve.Offset, 0, 0, "%.6g");
			if(ImGui::SmallButton("Round coefficients to 3 decimals")) {
				for(auto* value : {&curve.Scale, &curve.Offset, &curve.Base, &curve.Power, &curve.Shift})
					*value = std::round(*value * 1000) / 1000;
				changed = true;
			}
			ImGui::TextDisabled("Rounding can change pacing or zero small coefficients.");
		}
		auto generated = curve.Generate();
		if(!generated) ImGui::TextWrapped("%s", generated.error().c_str());
		else {
			if(!custom) ImGui::TextWrapped("%s", generated->GetExpression().c_str());
			if(ImGui::SmallButton("Copy equation")) ImGui::SetClipboardText(generated->GetExpression().c_str());
		}
		ImGui::PopID();
		return changed;
	}

	std::string PlotCurve(const char* label, const EconomyTool::GrowthCurve& parameters, const std::array<double, 501>& x) {
		auto curve = parameters.Generate();
		if(!curve) return {};
		std::array<double, 501> y;
		Math::VarMap vars;
		try {
			for(size_t i = 0; i < x.size(); ++i) {
				vars["x"] = x[i];
				y[i] = curve->Evaluate(vars);
			}
		} catch(const std::logic_error& error) {
			return error.what();
		}
		ImPlot::PlotLine(label, x.data(), y.data(), static_cast<int>(x.size()));
		return {};
	}
}

namespace EconomyTool::Ui::Screens::GrowthCurves {
	void Render() {
		static Workspace state;
		ImGui::TextUnformatted("Growth curves");
		ImGui::TextWrapped("Shuffle targets waits that decrease to the turnaround, then increase. It needs rising income and a faster-growing cost family. No economy is modified.");
		state.Fit |= ImGui::InputInt("Purchase horizon", &state.Pacing.Horizon, 0);
		state.Fit |= ImGui::InputDouble("Turnaround (%)", &state.Pacing.TurnaroundPercent, 0, 0, "%.2f");
		state.Fit |= ImGui::InputDouble("Initial wait (s)", &state.Pacing.InitialWait, 0, 0, "%.6g");
		state.Fit |= ImGui::InputDouble("Minimum wait (s)", &state.Pacing.MinimumWait, 0, 0, "%.6g");
		state.Fit |= ImGui::InputDouble("Baseline income (/s)", &state.Pacing.BaselineIncome, 0, 0, "%.6g");
		if(ImGui::Button("Shuffle both")) state.Shuffle();
		if(!state.ShuffleError.empty()) ImGui::TextWrapped("Shuffle failed (curves unchanged): %s", state.ShuffleError.c_str());
		ImGui::TextWrapped("Target minimum near purchase %.2f. Targets apply when shuffling; manual edits are unconstrained.", state.Pacing.TurnaroundOwned() + 1);
		if(ImGui::BeginTable("Curve parameters", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
			ImGui::TableNextColumn();
			state.Fit |= RenderParameters("Left", state.Curves.Left);
			ImGui::TableNextColumn();
			state.Fit |= RenderParameters("Right", state.Curves.Right);
			ImGui::EndTable();
		}
		state.Fit |= ImGui::Checkbox("Symmetric log Y", &state.LogScale);
		ImGui::SameLine();
		state.Fit |= ImGui::Button("Fit curves");
		if(state.Pacing.Horizon <= 0) { ImGui::TextUnformatted("Purchase horizon must be positive."); return; }
		std::array<double, 501> x;
		for(size_t i = 0; i < x.size(); ++i) x[i] = static_cast<double>(i) * state.Pacing.Horizon / (x.size() - 1);
		auto plotSize = ImVec2{-3 * ImGui::GetFontSize(), 300};
		if(state.Fit) ImPlot::SetNextAxesToFit();
		if(ImPlot::BeginPlot("Growth comparison", plotSize)) {
			ImPlot::SetupAxes("Count (x)", "Amount");
			ImPlot::SetupAxisScale(ImAxis_Y1, state.LogScale ? ImPlotScale_SymLog : ImPlotScale_Linear);
			auto leftError = PlotCurve("Left", state.Curves.Left, x);
			auto rightError = PlotCurve("Right", state.Curves.Right, x);
			ImPlot::EndPlot();
			if(!leftError.empty()) ImGui::TextWrapped("Cannot plot left curve: %s", leftError.c_str());
			if(!rightError.empty()) ImGui::TextWrapped("Cannot plot right curve: %s", rightError.c_str());
		}
		ImGui::SeparatorText("Purchase pacing");
		ImGui::TextWrapped("Left = total income/sec; right = next cost. At x owned, wait = cost(x) / (baseline + income(x)), then buy immediately. Each purchase spends the full balance; income is not multiplied by count.");
		ImGui::TextDisabled("Waits are not clamped. Horizons above 501 purchases are sampled.");
		if(!std::isfinite(state.Pacing.MinimumWait) || state.Pacing.MinimumWait <= 0 || !std::isfinite(state.Pacing.TurnaroundPercent)
			|| state.Pacing.TurnaroundPercent <= 0 || state.Pacing.TurnaroundPercent >= 100) {
			ImGui::TextUnformatted("Minimum wait must be positive and turnaround strictly between 0% and 100%.");
			return;
		}
		auto waits = SamplePurchaseTimes(state.Curves, state.Pacing.Horizon, state.Pacing.BaselineIncome);
		if(!waits) {
			ImGui::TextWrapped("Cannot plot purchase times: %s", waits.error().c_str());
			return;
		}
		std::array<double, 501> purchases{}, seconds{};
		for(size_t i = 0; i < waits->size(); ++i) {
			purchases[i] = (*waits)[i].Purchase;
			seconds[i] = (*waits)[i].Seconds;
		}
		if(state.Fit) ImPlot::SetNextAxesToFit();
		if(ImPlot::BeginPlot("Time between purchases", plotSize)) {
			ImPlot::SetupAxes("Purchase number (starts at 1)", "Wait (seconds)");
			ImPlot::SetupAxisScale(ImAxis_Y1, state.LogScale ? ImPlotScale_SymLog : ImPlotScale_Linear);
			ImPlot::PlotLine("Wait", purchases.data(), seconds.data(), static_cast<int>(waits->size()));
			ImPlot::PlotScatter("Purchases", purchases.data(), seconds.data(), static_cast<int>(waits->size()));
			ImPlot::PlotInfLines("Minimum wait target", &state.Pacing.MinimumWait, 1, {ImPlotProp_Flags, ImPlotInfLinesFlags_Horizontal});
			auto targetPurchase = state.Pacing.TurnaroundOwned() + 1;
			ImPlot::PlotInfLines("Turnaround target", &targetPurchase, 1);
			ImPlot::EndPlot();
			state.Fit = false;
		}
	}
}
