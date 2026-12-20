#include <EconomyEditor/Editor.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace {
	using EconomyEditor::Result;

	Result CheckThreshold(const GE::Threshold& threshold) {
		if(threshold.Index < 0) return std::unexpected("Threshold count must be nonnegative.");
		if(!std::isfinite(threshold.IncomeMultiplier) || threshold.IncomeMultiplier <= 0) return std::unexpected("Income multiplier must be finite and positive.");
		if(!std::isfinite(threshold.SpeedMultiplier) || threshold.SpeedMultiplier <= 0) return std::unexpected("Speed multiplier must be finite and positive.");
		return {};
	}
}

namespace EconomyEditor {
	Editor::Editor(GE::Economy economy) : m_Economy(std::move(economy)) {}
	const GE::Economy& Editor::GetEconomy() const { return m_Economy; }
	bool Editor::IsDirty() const { return m_Dirty; }
	void Editor::MarkSaved() { m_Dirty = false; }
	void Editor::Reset(GE::Economy economy) { m_Economy = std::move(economy); m_Dirty = false; }

	Result Editor::SetEconomyName(std::string name) {
		if(m_Economy.Name != name) { m_Economy.Name = std::move(name); m_Dirty = true; }
		return {};
	}
	std::expected<size_t, std::string> Editor::AddGenerator(std::string name) {
		if(name.empty() || std::any_of(m_Economy.Generators.begin(), m_Economy.Generators.end(), [&](const auto& gen) { return gen.Name == name; }))
			return std::unexpected("Generator names must be nonempty and unique.");
		m_Economy.Generators.push_back(GE::Generator{.Name = std::move(name)});
		m_Dirty = true;
		return m_Economy.Generators.size() - 1;
	}
	Result Editor::RemoveGenerator(size_t index) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		m_Economy.Generators.erase(m_Economy.Generators.begin() + index);
		m_Dirty = true;
		return {};
	}
	Result Editor::RenameGenerator(size_t index, std::string name) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		for(size_t i = 0; i < m_Economy.Generators.size(); ++i)
			if(name.empty() || (i != index && m_Economy.Generators[i].Name == name)) return std::unexpected("Generator names must be nonempty and unique.");
		auto& gen = m_Economy.Generators[index];
		if(gen.Name != name) { gen.Name = std::move(name); m_Dirty = true; }
		return {};
	}
	Result Editor::SetOutput(size_t index, std::string resource) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& output = m_Economy.Generators[index].OutputResource;
		if(output != resource) { output = std::move(resource); m_Dirty = true; }
		return {};
	}
	Result Editor::ValidateCurve(size_t index, const std::string& expression) const {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		Math::VarMap vars;
		for(const auto& gen : m_Economy.Generators) vars[gen.Name + "_Count"] = 0.0;
		for(size_t count : {size_t{0}, size_t{1000}}) {
			GE::SetCount(vars, m_Economy.Generators[index], count);
			auto result = Math::TryEval(expression, vars);
			if(!result) return std::unexpected(result.error());
		}
		return {};
	}
	Result Editor::SetIncomeCurve(size_t index, std::string expression) {
		if(auto valid = ValidateCurve(index, expression); !valid) return valid;
		auto& curve = m_Economy.Generators[index].Income;
		if(curve.GetExpression() != expression) {
			try { curve.SetExpression(expression); } catch(const std::logic_error& e) { return std::unexpected(e.what()); }
			m_Dirty = true;
		}
		return {};
	}
	Result Editor::SetPayoutInterval(size_t index, BaseTime interval) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		if(interval.count() <= 0) return std::unexpected("Payout interval must be positive.");
		auto& value = m_Economy.Generators[index].TimePerIncome;
		if(value != interval) { value = interval; m_Dirty = true; }
		return {};
	}
	Result Editor::AddCost(size_t index, std::string resource, std::string expression) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& costs = m_Economy.Generators[index].Costs;
		if(resource.empty() || costs.contains(resource)) return std::unexpected("Cost resource names must be nonempty and unique.");
		if(auto valid = ValidateCurve(index, expression); !valid) return valid;
		try { costs.emplace(std::move(resource), GE::Curve(expression)); } catch(const std::logic_error& e) { return std::unexpected(e.what()); }
		m_Dirty = true;
		return {};
	}
	Result Editor::RemoveCost(size_t index, const std::string& resource) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		if(!m_Economy.Generators[index].Costs.erase(resource)) return std::unexpected("Cost resource does not exist.");
		m_Dirty = true;
		return {};
	}
	Result Editor::RenameCost(size_t index, const std::string& resource, std::string name) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& costs = m_Economy.Generators[index].Costs;
		if(!costs.contains(resource)) return std::unexpected("Cost resource does not exist.");
		if(name.empty() || (name != resource && costs.contains(name))) return std::unexpected("Cost resource names must be nonempty and unique.");
		if(name != resource) { auto node = costs.extract(resource); node.key() = std::move(name); costs.insert(std::move(node)); m_Dirty = true; }
		return {};
	}
	Result Editor::SetCostCurve(size_t index, const std::string& resource, std::string expression) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& costs = m_Economy.Generators[index].Costs;
		auto it = costs.find(resource);
		if(it == costs.end()) return std::unexpected("Cost resource does not exist.");
		if(auto valid = ValidateCurve(index, expression); !valid) return valid;
		if(it->second.GetExpression() != expression) {
			try { it->second.SetExpression(expression); } catch(const std::logic_error& e) { return std::unexpected(e.what()); }
			m_Dirty = true;
		}
		return {};
	}
	Result Editor::AddThreshold(size_t index, GE::Threshold threshold) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		if(auto valid = CheckThreshold(threshold); !valid) return valid;
		m_Economy.Generators[index].Thresholds.push_back(threshold);
		m_Dirty = true;
		return {};
	}
	Result Editor::SetThreshold(size_t index, size_t thresholdIndex, GE::Threshold threshold) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& thresholds = m_Economy.Generators[index].Thresholds;
		if(thresholdIndex >= thresholds.size()) return std::unexpected("Threshold index is out of range.");
		if(auto valid = CheckThreshold(threshold); !valid) return valid;
		auto& old = thresholds[thresholdIndex];
		if(old.Index != threshold.Index || old.IncomeMultiplier != threshold.IncomeMultiplier || old.SpeedMultiplier != threshold.SpeedMultiplier) { old = threshold; m_Dirty = true; }
		return {};
	}
	Result Editor::RemoveThreshold(size_t index, size_t thresholdIndex) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& thresholds = m_Economy.Generators[index].Thresholds;
		if(thresholdIndex >= thresholds.size()) return std::unexpected("Threshold index is out of range.");
		thresholds.erase(thresholds.begin() + thresholdIndex);
		m_Dirty = true;
		return {};
	}
}
