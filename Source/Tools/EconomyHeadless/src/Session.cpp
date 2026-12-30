#include <EconomyHeadless/Session.h>
#include <EconomyHeadless/FileStore.h>
#include <EconomyHeadless/Analysis.h>
#include <GE/Simulation/EventSimulation.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace fs = std::filesystem;

namespace {
	using Rpc::Json;
	using Rpc::Result;

	Result Error(int code, std::string message) {
		return std::unexpected(Rpc::Error{.Code = code, .Message = std::move(message), .Data = std::nullopt});
	}
	Result Invalid(std::string message) { return Error(-32602, std::move(message)); }
	Result Failure(std::string message) { return Error(-32000, std::move(message)); }
	Result Done(EconomyEditor::Result result) {
		if(!result) return Failure(result.error());
		return Json::object();
	}
	std::expected<std::string, std::string> Text(const Json& params, const char* key) {
		auto it = params.find(key);
		if(it == params.end() || !it->is_string()) return std::unexpected(std::string("Expected string parameter: ") + key);
		return it->get<std::string>();
	}
	std::expected<bool, std::string> Option(const Json& params, const char* key) {
		auto it = params.find(key);
		if(it == params.end()) return false;
		if(!it->is_boolean()) return std::unexpected(std::string("Expected boolean parameter: ") + key);
		return it->get<bool>();
	}
	std::expected<size_t, std::string> Index(const Json& params, const char* key) {
		auto it = params.find(key);
		if(it == params.end() || !it->is_number_unsigned()) return std::unexpected(std::string("Expected nonnegative integer parameter: ") + key);
		auto value = it->get<std::uint64_t>();
		if(value > std::numeric_limits<size_t>::max()) return std::unexpected(std::string("Index out of range: ") + key);
		return static_cast<size_t>(value);
	}
	std::expected<fs::path, std::string> ParsePath(const Json& params, const char* key) {
		auto value = Text(params, key);
		if(!value) return std::unexpected(value.error());
		if(value->empty() || value->find('\0') != std::string::npos) return std::unexpected(std::string("Invalid path: ") + key);
		try {
			return EconomyHeadless::ResolvePath(fs::path(std::u8string(value->begin(), value->end())));
		} catch(const fs::filesystem_error& error) {
			return std::unexpected(std::string("Invalid path: ") + error.what());
		}
	}
	std::string ToUtf8(const fs::path& path) {
		auto value = path.u8string();
		return std::string(value.begin(), value.end());
	}
	bool SamePath(const fs::path& left, const fs::path& right) {
		std::error_code error;
		if(fs::equivalent(left, right, error)) return true;
		return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_EQUAL;
	}
	Json DescribeCurve(const GE::Curve& curve) {
		Json thresholds = Json::array();
		for(const auto& item : curve.Thresholds) thresholds.push_back({{"count", item.Index}, {"multiplier", item.Multiplier}});
		return {{"expression", curve.GetExpression()}, {"thresholds", std::move(thresholds)}};
	}
	Json Describe(const GE::Economy& economy) {
		Json generators = Json::array();
		for(const auto& gen : economy.Generators) {
			Json costs = Json::object(), costCurves = Json::object();
			for(const auto& [name, curve] : gen.Costs) { costs[name] = curve.GetExpression(); costCurves[name] = DescribeCurve(curve); }
			Json thresholds = Json::array();
			for(const auto& item : gen.Thresholds) thresholds.push_back({{"count", item.Index}, {"income_multiplier", item.IncomeMultiplier}, {"speed_multiplier", item.SpeedMultiplier}, {"all_generators", item.AllGenerators}});
			generators.push_back({{"name", gen.Name}, {"output_resource", gen.OutputResource}, {"produces", gen.Produces}, {"income", gen.Income.GetExpression()},
				{"payout_interval_ms", gen.TimePerIncome.count()}, {"costs", std::move(costs)}, {"thresholds", std::move(thresholds)},
				{"income_curve", DescribeCurve(gen.Income)}, {"interval_curve", DescribeCurve(gen.PayoutIntervalMultiplier)}, {"cost_curves", std::move(costCurves)}});
		}
		Json result{{"name", economy.Name}, {"generators", std::move(generators)}};
		if(economy.IncomeTick) result["income_tick_milliseconds"] = economy.IncomeTick->count();
		if(economy.Prestige) result["prestige"] = {{"type", "discrete"}, {"resource", economy.Prestige->Resource},
			{"requirement", economy.Prestige->Requirement}, {"bonus_per_level", economy.Prestige->BonusPerLevel}, {"compounding", economy.Prestige->Compounding}};
		if(economy.Click) result["click"] = {{"output_resource", economy.Click->OutputResource}, {"income", economy.Click->Income},
			{"cost_resource", economy.Click->CostResource}, {"cost", economy.Click->Cost}};
		if(economy.Click) for(auto [name, thresholds] : {std::pair{"income_thresholds", &economy.Click->IncomeThresholds}, {"cost_thresholds", &economy.Click->CostThresholds}}) {
			result["click"][name] = Json::array();
			for(auto& threshold : *thresholds) result["click"][name].push_back({{"count", threshold.Index}, {"multiplier", threshold.Multiplier}});
		}
		return result;
	}
	std::expected<size_t, std::string> FindGenerator(const EconomyEditor::Editor& editor, const std::string& name) {
		auto& generators = editor.GetEconomy().Generators;
		auto it = std::find_if(generators.begin(), generators.end(), [&](const auto& gen) { return gen.Name == name; });
		if(it == generators.end()) return std::unexpected("Generator not found: " + name);
		if(std::find_if(it + 1, generators.end(), [&](const auto& gen) { return gen.Name == name; }) != generators.end()) return std::unexpected("Generator name is ambiguous: " + name);
		return static_cast<size_t>(it - generators.begin());
	}
}

namespace EconomyHeadless {
	bool Session::Register(Rpc::Server& server) {
		if(!RegisterAnalysis(server)) return false;
		constexpr std::array methods{
			"economy.new", "economy.open", "economy.close", "economy.inspect", "economy.set_name", "economy.set_prestige", "economy.set_click", "economy.set_income_tick", "economy.save", "economy.save_as", "economy.duplicate",
			"generator.add", "generator.remove", "generator.rename", "generator.set_output", "generator.set_income", "generator.set_interval", "generator.set_interval_curve",
			"cost.add", "cost.remove", "cost.rename", "cost.set_curve", "threshold.add", "threshold.set", "threshold.remove",
			"curve_threshold.add", "curve_threshold.set", "curve_threshold.remove"
		};
		for(auto method : methods) {
			if(!server.Register(method, [this, method](const Json& params) { return Handle(method, params); })) return false;
		}
		return true;
	}

	Result Session::Handle(std::string_view method, const Json& params) {
		if(!params.is_object()) return Invalid("Parameters must be an object");
		if(method == "economy.new" || method == "economy.open" || method == "economy.close") {
			auto force = Option(params, "force");
			if(!force) return Invalid(force.error());
			if(m_Editor && (m_UnsavedNew || m_Editor->IsDirty()) && !*force) return Failure("Unsaved changes; use force to discard them");
			if(method == "economy.close") { m_Editor.reset(); m_Path.reset(); m_UnsavedNew = false; return Json::object(); }
			if(method == "economy.new") {
				auto name = Text(params, "name");
				if(!name) return Invalid(name.error());
				m_Editor.emplace(GE::Economy{.Name = *name}); m_Path.reset(); m_UnsavedNew = true;
				return Json::object();
			}
			auto path = ParsePath(params, "path");
			if(!path) return Invalid(path.error());
			auto economy = ReadEconomy(*path);
			if(!economy) return Failure(economy.error());
			m_Editor.emplace(std::move(*economy)); m_Path = *path; m_UnsavedNew = false;
			return Json{{"path", ToUtf8(*path)}};
		}
		if(method == "economy.duplicate") {
			auto source = ParsePath(params, "source");
			if(!source) return Invalid(source.error());
			GE::Economy economy;
			if(m_Editor && m_Path && SamePath(*source, *m_Path)) economy = m_Editor->GetEconomy();
			else {
				auto loaded = ReadEconomy(*source);
				if(!loaded) return Failure(loaded.error());
				economy = std::move(*loaded);
			}
			std::expected<fs::path, std::string> destination;
			if(params.contains("destination")) {
				destination = ParsePath(params, "destination");
				if(!destination) return Invalid(destination.error());
			} else destination = DuplicatePath(*source);
			if(!destination) return Failure(destination.error());
			if(auto result = WriteEconomy(*destination, economy, false); !result) return Failure(result.error());
			return Json{{"path", ToUtf8(*destination)}};
		}
		if(!m_Editor) return Failure("No economy session is open");
		auto& editor = *m_Editor;
		if(method == "economy.inspect") return Json{{"economy", Describe(editor.GetEconomy())}, {"path", m_Path ? Json(ToUtf8(*m_Path)) : Json(nullptr)}, {"dirty", m_UnsavedNew || editor.IsDirty()}};
		if(method == "economy.set_name") {
			auto name = Text(params, "name");
			if(!name) return Invalid(name.error());
			return Done(editor.SetEconomyName(*name));
		}
		if(method == "economy.set_prestige") {
			auto type = Text(params, "type");
			if(!type) return Invalid(type.error());
			if(*type == "none") return Done(editor.SetPrestige(std::nullopt));
			if(*type != "discrete") return Invalid("Expected prestige type none or discrete.");
			auto resource = Text(params, "resource");
			auto requirement = Text(params, "requirement");
			if(!resource || !requirement) return Invalid("Discrete prestige requires resource and requirement.");
			auto draft = editor.GetEconomy();
			draft.Prestige = GE::PrestigeRule{*resource, *requirement};
			if(params.contains("bonus_per_level")) {
				if(!params.at("bonus_per_level").is_number()) return Invalid("Expected numeric bonus_per_level.");
				draft.Prestige->BonusPerLevel = params.at("bonus_per_level").get<double>();
			}
			if(params.contains("compounding")) {
				if(!params.at("compounding").is_boolean()) return Invalid("Expected boolean compounding.");
				draft.Prestige->Compounding = params.at("compounding").get<bool>();
			}
			if(auto valid = GE::ValidatePrestige(draft); !valid) return Invalid(valid.error());
			return Done(editor.SetPrestige(std::move(draft.Prestige)));
		}
		if(method == "economy.set_income_tick") {
			// Zero restores per-generator intervals.
			auto value = Index(params, "milliseconds");
			if(!value || *value > static_cast<size_t>(std::numeric_limits<BaseTime::rep>::max())) return Invalid("Expected valid milliseconds");
			if(!*value) return Done(editor.SetIncomeTick(std::nullopt));
			return Done(editor.SetIncomeTick(BaseTime(static_cast<BaseTime::rep>(*value))));
		}
		if(method == "economy.set_click") {
			if(params.contains("enabled")) {
				if(!params.at("enabled").is_boolean()) return Invalid("Expected boolean enabled.");
				if(!params.at("enabled").get<bool>()) return Done(editor.SetClick(std::nullopt));
			}
			auto output = Text(params, "output_resource"), income = Text(params, "income");
			auto costResource = Text(params, "cost_resource"), cost = Text(params, "cost");
			if(!output || !income || !costResource || !cost) return Invalid("Clicking requires output_resource, income, cost_resource, and cost.");
			auto draft = editor.GetEconomy();
			draft.Click = GE::ClickRule{*output, *income, *costResource, *cost};
			for(auto [name, thresholds] : {std::pair{"income_thresholds", &draft.Click->IncomeThresholds}, {"cost_thresholds", &draft.Click->CostThresholds}}) {
				if(!params.contains(name)) continue;
				if(!params.at(name).is_array()) return Invalid(std::string("Expected threshold array: ") + name);
				for(auto& threshold : params.at(name)) {
					if(!threshold.is_object() || !threshold.contains("count") || !threshold.at("count").is_number_integer()
						|| threshold.at("count") < 0 || threshold.at("count") > std::numeric_limits<s32>::max()
						|| !threshold.contains("multiplier") || !threshold.at("multiplier").is_number())
						return Invalid("Click thresholds require count and multiplier.");
					thresholds->push_back({threshold.at("count").get<s32>(), threshold.at("multiplier").get<double>()});
				}
			}
			if(auto valid = GE::EvaluateClick(draft, 0, 0); !valid) return Invalid(valid.error());
			return Done(editor.SetClick(std::move(draft.Click)));
		}
		if(method == "economy.save" || method == "economy.save_as") {
			if(auto valid = GE::ValidatePrestige(editor.GetEconomy()); !valid) return Invalid(valid.error());
			if(editor.GetEconomy().Click) if(auto valid = GE::EvaluateClick(editor.GetEconomy(), 0, 0); !valid) return Invalid(valid.error());
			std::optional<fs::path> path = m_Path;
			bool overwrite = true;
			if(method == "economy.save_as") {
				auto resolved = ParsePath(params, "path");
				auto option = Option(params, "overwrite");
				if(!resolved) return Invalid(resolved.error());
				if(!option) return Invalid(option.error());
				path = *resolved; overwrite = *option;
			}
			if(!path) return Failure("Save As requires a path for a new economy");
			if(auto result = WriteEconomy(*path, editor.GetEconomy(), overwrite); !result) return Failure(result.error());
			m_Path = *path; m_UnsavedNew = false; editor.MarkSaved();
			return Json{{"path", ToUtf8(*path)}};
		}
		if(method == "generator.add") {
			auto name = Text(params, "name");
			if(!name) return Invalid(name.error());
			auto result = editor.AddGenerator(*name);
			if(!result) return Failure(result.error());
			return Json{{"index", *result}};
		}
		auto name = Text(params, "generator");
		if(!name) return Invalid(name.error());
		auto index = FindGenerator(editor, *name);
		if(!index) return Failure(index.error());
		if(method == "generator.remove") return Done(editor.RemoveGenerator(*index));
		if(method == "generator.rename" || method == "generator.set_output" || method == "generator.set_income" || method == "generator.set_interval_curve") {
			auto value = Text(params, "value");
			if(!value) return Invalid(value.error());
			if(method == "generator.rename") return Done(editor.RenameGenerator(*index, *value));
			if(method == "generator.set_output") return Done(editor.SetOutput(*index, *value));
			if(method == "generator.set_interval_curve") return Done(editor.SetIntervalCurve(*index, *value));
			return Done(editor.SetIncomeCurve(*index, *value));
		}
		if(method == "generator.set_interval") {
			auto value = Index(params, "milliseconds");
			if(!value || *value > static_cast<size_t>(std::numeric_limits<BaseTime::rep>::max())) return Invalid("Expected valid milliseconds");
			return Done(editor.SetPayoutInterval(*index, BaseTime(static_cast<BaseTime::rep>(*value))));
		}
		if(method.starts_with("cost.")) {
			auto resource = Text(params, "resource");
			if(!resource) return Invalid(resource.error());
			if(method == "cost.remove") return Done(editor.RemoveCost(*index, *resource));
			if(method == "cost.add") {
				if(!params.contains("curve")) return Done(editor.AddCost(*index, *resource));
				auto curve = Text(params, "curve");
				if(!curve) return Invalid(curve.error());
				return Done(editor.AddCost(*index, *resource, *curve));
			}
			auto value = Text(params, "value");
			if(!value) return Invalid(value.error());
			if(method == "cost.rename") return Done(editor.RenameCost(*index, *resource, *value));
			return Done(editor.SetCostCurve(*index, *resource, *value));
		}
		if(method.starts_with("curve_threshold.")) {
			auto kind = Text(params, "curve");
			if(!kind) return Invalid(kind.error());
			EconomyEditor::CurveId curve;
			if(*kind == "income") curve.Kind = EconomyEditor::CurveKind::Income;
			else if(*kind == "interval") curve.Kind = EconomyEditor::CurveKind::Interval;
			else if(*kind == "cost") {
				curve.Kind = EconomyEditor::CurveKind::Cost;
				auto resource = Text(params, "resource");
				if(!resource) return Invalid(resource.error());
				curve.Resource = *resource;
			} else return Invalid("Curve must be income, interval, or cost");
			size_t thresholdIndex = 0;
			if(method != "curve_threshold.add") {
				auto value = Index(params, "index");
				if(!value) return Invalid(value.error());
				thresholdIndex = *value;
			}
			if(method == "curve_threshold.remove") return Done(editor.RemoveCurveThreshold(*index, curve, thresholdIndex));
			auto count = Index(params, "count");
			if(!count || *count > static_cast<size_t>(std::numeric_limits<s32>::max())) return Invalid("Expected valid threshold count");
			if(!params.contains("multiplier") || !params["multiplier"].is_number()) return Invalid("Expected numeric multiplier");
			GE::CurveThreshold threshold{.Index = static_cast<s32>(*count), .Multiplier = params["multiplier"].get<double>()};
			if(method == "curve_threshold.add") return Done(editor.AddCurveThreshold(*index, curve, threshold));
			return Done(editor.SetCurveThreshold(*index, curve, thresholdIndex, threshold));
		}
		if(method.starts_with("threshold.")) {
			size_t thresholdIndex = 0;
			if(method != "threshold.add") {
				auto value = Index(params, "index");
				if(!value) return Invalid(value.error());
				thresholdIndex = *value;
			}
			if(method == "threshold.remove") return Done(editor.RemoveThreshold(*index, thresholdIndex));
			auto count = Index(params, "count");
			if(!count || *count > static_cast<size_t>(std::numeric_limits<s32>::max())) return Invalid("Expected valid threshold count");
			for(auto key : {"income_multiplier", "speed_multiplier"}) if(!params.contains(key) || !params[key].is_number()) return Invalid(std::string("Expected numeric parameter: ") + key);
			GE::Threshold threshold{.Index = static_cast<s32>(*count), .IncomeMultiplier = params["income_multiplier"].get<double>(), .SpeedMultiplier = params["speed_multiplier"].get<double>()};
			if(params.contains("all_generators")) {
				if(!params["all_generators"].is_boolean()) return Invalid("Expected boolean: all_generators");
				threshold.AllGenerators = params["all_generators"].get<bool>();
			}
			if(method == "threshold.add") return Done(editor.AddThreshold(*index, threshold));
			return Done(editor.SetThreshold(*index, thresholdIndex, threshold));
		}
		return Failure("Unsupported method");
	}
}
