#pragma once

#include <GE/Economy/Economy.h>

#include <expected>
#include <string>

namespace EconomyEditor {
	using Result = std::expected<void, std::string>;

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
		std::expected<size_t, std::string> AddGenerator(std::string name);
		Result RemoveGenerator(size_t index);
		Result RenameGenerator(size_t index, std::string name);
		Result SetOutput(size_t index, std::string resource);
		// Curves are evaluated with other counts at zero and this generator at 0 and 1000.
		Result SetIncomeCurve(size_t index, std::string expression);
		Result SetPayoutInterval(size_t index, BaseTime interval);
		Result AddCost(size_t index, std::string resource, std::string expression = "1");
		Result RemoveCost(size_t index, const std::string& resource);
		Result RenameCost(size_t index, const std::string& resource, std::string name);
		Result SetCostCurve(size_t index, const std::string& resource, std::string expression);
		Result AddThreshold(size_t index, GE::Threshold threshold = {});
		Result SetThreshold(size_t index, size_t thresholdIndex, GE::Threshold threshold);
		Result RemoveThreshold(size_t index, size_t thresholdIndex);

	private:
		Result ValidateCurve(size_t index, const std::string& expression) const;
		GE::Economy m_Economy;
		bool m_Dirty{false};
	};
}
