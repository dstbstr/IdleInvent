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
	const GE::Curve* FindCurve(const GE::Generator& generator, const CurveId& id) {
		if(id.Kind == CurveKind::Income && id.Resource.empty()) return &generator.Income;
		if(id.Kind == CurveKind::Interval && id.Resource.empty()) return &generator.PayoutIntervalMultiplier;
		if(id.Kind == CurveKind::Cost) {
			auto it = generator.Costs.find(id.Resource);
			if(it != generator.Costs.end()) return &it->second;
		}
		return nullptr;
	}
	GE::Curve* Editor::FindMutableCurve(size_t index, const CurveId& id) {
		if(index >= m_Economy.Generators.size()) return nullptr;
		auto& generator = m_Economy.Generators[index];
		if(id.Kind == CurveKind::Income && id.Resource.empty()) return &generator.Income;
		if(id.Kind == CurveKind::Interval && id.Resource.empty()) return &generator.PayoutIntervalMultiplier;
		if(id.Kind == CurveKind::Cost) {
			auto it = generator.Costs.find(id.Resource);
			if(it != generator.Costs.end()) return &it->second;
		}
		return nullptr;
	}
	Editor::Editor(GE::Economy economy) : m_Economy(std::move(economy)) {}
	const GE::Economy& Editor::GetEconomy() const { return m_Economy; }
	bool Editor::IsDirty() const { return m_Dirty; }
	void Editor::MarkSaved() { m_Dirty = false; }
	void Editor::Reset(GE::Economy economy) { m_Economy = std::move(economy); m_Dirty = false; }

	Result Editor::SetEconomyName(std::string name) {
		if(m_Economy.Name != name) { m_Economy.Name = std::move(name); m_Dirty = true; }
		return {};
	}
	Result Editor::SetPrestige(std::optional<GE::PrestigeRule> rule) {
		if(m_Economy.Prestige != rule) { m_Economy.Prestige = std::move(rule); m_Dirty = true; }
		return {};
	}
	Result Editor::SetClick(std::optional<GE::ClickRule> rule) {
		if(m_Economy.Click != rule) { m_Economy.Click = std::move(rule); m_Dirty = true; }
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
		auto name = m_Economy.Generators[index].Name;
		for(auto& generator : m_Economy.Generators) if(generator.Produces == name) generator.Produces.clear();
		m_Economy.Generators.erase(m_Economy.Generators.begin() + index);
		m_Dirty = true;
		return {};
	}
	Result Editor::RenameGenerator(size_t index, std::string name) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		for(size_t i = 0; i < m_Economy.Generators.size(); ++i)
			if(name.empty() || (i != index && m_Economy.Generators[i].Name == name)) return std::unexpected("Generator names must be nonempty and unique.");
		auto& gen = m_Economy.Generators[index];
		if(gen.Name != name) {
			for(auto& generator : m_Economy.Generators) if(generator.Produces == gen.Name) generator.Produces = name;
			gen.Name = std::move(name); m_Dirty = true;
		}
		return {};
	}
	Result Editor::SetOutput(size_t index, std::string resource) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& output = m_Economy.Generators[index].OutputResource;
		if(output != resource) { output = std::move(resource); m_Dirty = true; }
		return {};
	}
	Result Editor::SetProduces(size_t index, std::string generator) {
		if(index >= m_Economy.Generators.size()) return std::unexpected("Generator index is out of range.");
		auto& target = m_Economy.Generators[index];
		if(!generator.empty() && std::none_of(m_Economy.Generators.begin(), m_Economy.Generators.begin() + index, [&](auto& earlier) { return earlier.Name == generator; }))
			return std::unexpected("Generators can only produce earlier generators.");
		if(target.Produces != generator) {
			target.Produces = std::move(generator);
			if(!target.Produces.empty()) target.OutputResource.clear();
			m_Dirty = true;
		}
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
	Result Editor::SetIntervalCurve(size_t index, std::string expression) {
		if(auto valid = ValidateCurve(index, expression); !valid) return valid;
		auto& curve = m_Economy.Generators[index].PayoutIntervalMultiplier;
		if(curve.GetExpression() != expression) {
			try { curve.SetExpression(expression); } catch(const std::logic_error& e) { return std::unexpected(e.what()); }
			m_Dirty = true;
		}
		return {};
	}
	Result Editor::SetIncomeTick(std::optional<BaseTime> interval) {
		if(interval && interval->count() <= 0) return std::unexpected("The shared income tick must be positive.");
		if(m_Economy.IncomeTick != interval) { m_Economy.IncomeTick = interval; m_Dirty = true; }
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
	Result Editor::AddCurveThreshold(size_t index, const CurveId& id, GE::CurveThreshold threshold) {
		auto curve = FindMutableCurve(index, id);
		if(!curve) return std::unexpected("Curve does not exist.");
		if(threshold.Index < 0 || !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0)
			return std::unexpected("Threshold requires a nonnegative count and positive finite multiplier.");
		curve->Thresholds.push_back(threshold);
		m_Dirty = true;
		return {};
	}
	Result Editor::SetCurveThreshold(size_t index, const CurveId& id, size_t thresholdIndex, GE::CurveThreshold threshold) {
		auto curve = FindMutableCurve(index, id);
		if(!curve) return std::unexpected("Curve does not exist.");
		if(thresholdIndex >= curve->Thresholds.size()) return std::unexpected("Threshold index is out of range.");
		if(threshold.Index < 0 || !std::isfinite(threshold.Multiplier) || threshold.Multiplier <= 0)
			return std::unexpected("Threshold requires a nonnegative count and positive finite multiplier.");
		auto& old = curve->Thresholds[thresholdIndex];
		if(old.Index != threshold.Index || old.Multiplier != threshold.Multiplier) { old = threshold; m_Dirty = true; }
		return {};
	}
	Result Editor::RemoveCurveThreshold(size_t index, const CurveId& id, size_t thresholdIndex) {
		auto curve = FindMutableCurve(index, id);
		if(!curve) return std::unexpected("Curve does not exist.");
		if(thresholdIndex >= curve->Thresholds.size()) return std::unexpected("Threshold index is out of range.");
		curve->Thresholds.erase(curve->Thresholds.begin() + thresholdIndex);
		m_Dirty = true;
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
		if(old.Index != threshold.Index || old.IncomeMultiplier != threshold.IncomeMultiplier || old.SpeedMultiplier != threshold.SpeedMultiplier || old.AllGenerators != threshold.AllGenerators) { old = threshold; m_Dirty = true; }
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
