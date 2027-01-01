#include <EconomyTool/GenerationPresets.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <fstream>

using namespace EconomyTool;
using nlohmann::json;

namespace {
	class GenerationPresetsTest : public ::testing::Test {
	protected:
		std::filesystem::path Root;
		void SetUp() override {
			Root = std::filesystem::temp_directory_path() / ("GenerationPresets_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			std::filesystem::create_directories(Root);
		}
		void TearDown() override { std::filesystem::remove_all(Root); }
	};
}

TEST_F(GenerationPresetsTest, RoundTripsSearchControlsWithoutChangingExperimentScope) {
	GenerationSettings preset;
	ApplyGenerationPreset(preset, {{"starts", 16}, {"variations", 9}, {"keep", 2}, {"finalists", 5}, {"mutation_percent", 40},
		{"strategy", "hybrid"}, {"lookahead_depth", 3}, {"optimizer", "forward_pass"}, {"optimizer_passes", 7},
		{"optimizer_seconds", 15}, {"optimizer_restarts", 3}, {"max_passes", 100}, {"stalled_passes", 50}, {"search_seconds", 180}, {"workers", 4}});
	auto values = DescribeGenerationPreset(preset);
	preset.Seed = 123;
	preset.VaryIncome = preset.VaryShapes = preset.VaryIntervals = true;
	preset.VaryCosts = preset.ShareIncomeFamily = preset.ShareCostFamily = false;
	preset.MinimumIntervalSeconds = 0.2;
	preset.MaximumIntervalSeconds = 5;
	GenerationPresets store(Root / "presets.json");
	EXPECT_TRUE(store.Load().empty());
	store.Save({{"Broad search", preset}});
	auto loaded = GenerationPresets(Root / "presets.json").Load();
	EXPECT_EQ(DescribeGenerationPreset(loaded.at("Broad search")), values);
	EXPECT_EQ(loaded.at("Broad search").Seed, 0u);
	auto settings = preset;
	settings.Starts = 1;
	ApplyGenerationPreset(settings, DescribeGenerationPreset(loaded.at("Broad search")));
	EXPECT_EQ(settings, preset);
	EXPECT_FALSE(std::filesystem::exists(Root / "presets.json.tmp"));
	ApplyGenerationPreset(preset, {{"strategy", "astar"}});
	store.Save({{"A* reference", preset}});
	EXPECT_EQ(store.Load().at("A* reference").Strategy, GE::StrategyKind::AStar);
	ApplyGenerationPreset(preset, {{"strategy", "milestone_hybrid"}, {"lookahead_depth", 1}});
	store.Save({{"Milestone reference", preset}});
	EXPECT_EQ(store.Load().at("Milestone reference").Strategy, GE::StrategyKind::MilestoneHybrid);
	ApplyGenerationPreset(preset, {{"strategy", "prestige_cycles"}, {"lookahead_depth", 1}});
	store.Save({{"Cycle reference", preset}});
	EXPECT_EQ(store.Load().at("Cycle reference").Strategy, GE::StrategyKind::PrestigeCycles);
	ApplyGenerationPreset(preset, {{"optimizer", "grouped_pass"}});
	store.Save({{"Grouped", preset}});
	EXPECT_EQ(store.Load().at("Grouped").OptimizerMode, GE::HillClimbMode::GroupedPass);
}

TEST_F(GenerationPresetsTest, RejectsInvalidOrScopeFieldsAndProtectsSavedPresets) {
	GenerationPresets store(Root / "presets.json");
	std::map<std::string, GenerationSettings> original{{"Quick", {}}};
	store.Save(original);
	for(auto values : {json{{"keep", 0}}, json{{"starts", 2.5}}, json{{"workers", 99999999999ull}},
		json{{"optimizer", "bad"}}, json{{"optimizer_restarts", -1}}, json{{"strategy", "bad"}}, json{{"search_seconds", -1}},
		json{{"vary_costs", false}}, json{{"distinct", true}}, json{{"seed", 42}}}) {
		auto settings = GenerationSettings{};
		EXPECT_THROW(ApplyGenerationPreset(settings, values), std::exception);
		EXPECT_EQ(settings, GenerationSettings{});
	}

	EXPECT_THROW(store.Save({{" ", {}}}), std::invalid_argument);
	auto invalid = original;
	invalid.at("Quick").Keep = 0;
	EXPECT_THROW(store.Save(invalid), std::invalid_argument);
	EXPECT_EQ(store.Load(), original);
	std::ofstream(Root / "presets.json.tmp") << "occupied";
	EXPECT_THROW(store.Save(original), std::runtime_error);
	EXPECT_TRUE(std::filesystem::exists(Root / "presets.json.tmp"));
	EXPECT_EQ(store.Load(), original);
	for(auto text : {"bad json", R"({"version":2,"presets":{}})", R"({"version":1,"presets":{"Bad":{"keep":0}}})"}) {
		std::ofstream(Root / "presets.json", std::ios::trunc) << text;
		EXPECT_THROW(store.Load(), std::exception);
	}

}

TEST_F(GenerationPresetsTest, OlderPresetsKeepTheLegacyPipeline) {
	std::ofstream(Root / "presets.json") << R"({"version":1,"presets":{"Old":{"strategy":"opportunist","intelligent_finalists":true}}})";
	auto old = GenerationPresets(Root / "presets.json").Load().at("Old");
	EXPECT_FALSE(old.DeferredOptimization);
	EXPECT_TRUE(old.IntelligentFinalists);
	EXPECT_EQ(old.Strategy, GE::StrategyKind::Opportunist);
	auto current = GenerationSettings{};
	EXPECT_TRUE(current.DeferredOptimization);
	EXPECT_EQ(current.Strategy, GE::StrategyKind::ExtendedOpportunist);
	auto values = DescribeGenerationPreset(current);
	EXPECT_TRUE(values["deferred_optimization"].get<bool>());
	EXPECT_EQ(values["strategy"], "extended_opportunist");
}

TEST_F(GenerationPresetsTest, ParticleSwarmPresetRoundTripsWithoutEnablingItForOlderPresets) {
	GenerationSettings settings;
	ApplyGenerationPreset(settings, {{"particle_swarm", true}, {"swarm_bound_factor", 100}, {"starts", 16}, {"max_passes", 25}});
	GenerationPresets store(Root / "presets.json");
	store.Save({{"Swarm", settings}});
	EXPECT_EQ(store.Load().at("Swarm"), settings);
	EXPECT_FALSE(GenerationSettings{}.ParticleSwarm);
	EXPECT_THROW(ApplyGenerationPreset(settings, {{"particle_swarm", "yes"}}), std::invalid_argument);
}
