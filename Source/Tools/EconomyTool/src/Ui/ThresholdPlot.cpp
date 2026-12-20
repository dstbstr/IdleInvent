#include <EconomyTool/Ui/ThresholdPlot.h>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace EconomyTool::Ui {
	std::optional<s32> SnapThresholdCount(double count) {
		if(!std::isfinite(count) || count < 0) return std::nullopt;
		auto snapped = std::round(count / 5.0) * 5.0;
		if(snapped > std::numeric_limits<s32>::max()) return std::nullopt;
		return static_cast<s32>(snapped);
	}

	bool ThresholdCountAvailable(const GE::Generator& generator, s32 count, std::optional<size_t> except) {
		if(count < 0) return false;
		for(size_t i = 0; i < generator.Thresholds.size(); ++i)
			if(i != except && generator.Thresholds[i].Index == count) return false;
		return true;
	}

	EconomyEditor::Result MoveThresholdAnchor(EconomyEditor::Editor& editor, size_t generator, size_t threshold, s32 count, double income) {
		auto& economy = editor.GetEconomy();
		if(generator >= economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto copy = economy.Generators[generator];
		if(threshold >= copy.Thresholds.size()) return std::unexpected("Threshold index is out of range.");
		if(!ThresholdCountAvailable(copy, count, threshold)) return std::unexpected("Threshold count is already in use or invalid.");
		if(!std::isfinite(income)) return std::unexpected("Income must be finite.");
		copy.Thresholds[threshold].Index = count;
		Math::VarMap vars;
		for(const auto& item : economy.Generators) vars[item.Name + "_Count"] = 0.0;
		GE::SetCount(vars, copy, count);
		double baseline;
		try {
			baseline = copy.GetIncomePerSecond(vars);
		} catch(const std::logic_error& error) {
			return std::unexpected(error.what());
		}
		if(!std::isfinite(baseline) || (baseline == 0 && income != 0)) return std::unexpected("Cannot adjust an anchor when income is zero or non-finite.");
		auto updated = copy.Thresholds[threshold];
		if(baseline != 0) updated.IncomeMultiplier *= income / baseline;
		return editor.SetThreshold(generator, threshold, updated);
	}
}
