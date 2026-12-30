#pragma once

#include <GE/Economy/Economy.h>

#include <expected>
#include <string>

namespace EconomyEditor {
	using Result = std::expected<void, std::string>;

	enum class CurveKind { Income, Interval, Cost };
	struct CurveId {
		CurveKind Kind{CurveKind::Income};
		std::string Resource{};
		bool operator==(const CurveId&) const = default;
	};
	const GE::Curve* FindCurve(const GE::Generator& generator, const CurveId& id);

	class Editor {
	public:
		explicit Editor(GE::Economy economy = {});
		const GE::Economy& GetEconomy() const;
		// Dirty means a successful value change occurred since construction, Reset, or MarkSaved.
		bool IsDirty() const;
		void MarkSaved();
		void Reset(GE::Economy economy);

		// Indices refer to the current generator and threshold vectors.
		Result SetEconomyName(std::string name);
		Result SetPrestige(std::optional<GE::PrestigeRule> rule);
		Result SetClick(std::optional<GE::ClickRule> rule);
		Result SetIncomeTick(std::optional<BaseTime> interval);
		std::expected<size_t, std::string> AddGenerator(std::string name);
		Result RemoveGenerator(size_t index);
		Result RenameGenerator(size_t index, std::string name);
		Result SetOutput(size_t index, std::string resource);
		Result SetProduces(size_t index, std::string generator);
		// Curves are evaluated with other counts at zero and this generator at 0 and 1000.
		Result SetIncomeCurve(size_t index, std::string expression);
		Result SetIntervalCurve(size_t index, std::string expression);
		Result SetPayoutInterval(size_t index, BaseTime interval);
		Result AddCurveThreshold(size_t index, const CurveId& curve, GE::CurveThreshold threshold = {});
		Result SetCurveThreshold(size_t index, const CurveId& curve, size_t thresholdIndex, GE::CurveThreshold threshold);
		Result RemoveCurveThreshold(size_t index, const CurveId& curve, size_t thresholdIndex);
		Result AddCost(size_t index, std::string resource, std::string expression = "1");
		Result RemoveCost(size_t index, const std::string& resource);
		Result RenameCost(size_t index, const std::string& resource, std::string name);
		Result SetCostCurve(size_t index, const std::string& resource, std::string expression);
		Result AddThreshold(size_t index, GE::Threshold threshold = {});
		Result SetThreshold(size_t index, size_t thresholdIndex, GE::Threshold threshold);
		Result RemoveThreshold(size_t index, size_t thresholdIndex);

	private:
		Result ValidateCurve(size_t index, const std::string& expression) const;
		GE::Curve* FindMutableCurve(size_t index, const CurveId& id);
		GE::Economy m_Economy;
		bool m_Dirty{false};
	};
}
