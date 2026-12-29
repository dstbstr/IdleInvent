#include <EconomyTool/Ui/UiState.h>
#include <gtest/gtest.h>

#include <chrono>
#include <fstream>

using namespace EconomyTool::Ui;

namespace {
	class UiStateTest : public ::testing::Test {
	protected:
		std::filesystem::path Root;
		void SetUp() override {
			Root = std::filesystem::temp_directory_path() / ("EconomyUiState_" +
				std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			std::filesystem::create_directories(Root);
		}
		void TearDown() override { std::filesystem::remove_all(Root); }
	};
}

TEST_F(UiStateTest, RestoresAllSelectionsAndTabsAcrossInstances) {
	auto path = Root / "settings" / "ui_state.json";
	UiStateFile store(path);
	EXPECT_EQ(store.Load(), UiState{});
	UiState state{4, 80, 1};
	for(auto tab : {Screen::Economies, Screen::Scenarios, Screen::Run, Screen::Results,
		Screen::GrowthCurves, Screen::Fitness, Screen::Generation, Screen::Playlists, Screen::DesignEconomy}) {
		state.Tab = tab;
		store.Save(state);
		EXPECT_EQ(UiStateFile(path).Load(), state);
	}
	for(auto mode : {BuyMode::One, BuyMode::Next, BuyMode::Max}) {
		state.Play = {mode, mode != BuyMode::Max};
		store.Save(state);
		EXPECT_EQ(store.Load(), state);
	}
	std::ofstream(path, std::ios::trunc) << R"({"version":1,"economy_id":null,"variation_id":null,"scenario_id":null,"tab":"run"})";
	EXPECT_EQ(store.Load().Play, PlaySettings{});
	state.Variation.reset();
	state.Scenario.reset();
	store.Save(state);
	EXPECT_EQ(UiStateFile(path).Load(), state);
	store.Save({});
	EXPECT_EQ(store.Load(), UiState{});
	EXPECT_FALSE(std::filesystem::exists(path.string() + ".tmp"));
}

TEST_F(UiStateTest, RejectsMalformedStateAndInvalidSelections) {
	UiStateFile store(Root / "ui_state.json");
	for(auto text : {
		"not json",
		R"({"version":2,"economy_id":4,"variation_id":null,"scenario_id":1,"tab":"run"})",
		R"({"version":1,"economy_id":-1,"variation_id":null,"scenario_id":null,"tab":"run"})",
		R"({"version":1,"economy_id":4.5,"variation_id":null,"scenario_id":null,"tab":"run"})",
		R"({"version":1,"economy_id":null,"variation_id":80,"scenario_id":1,"tab":"run"})",
		R"({"version":1,"economy_id":4,"variation_id":80,"scenario_id":1,"tab":"unknown"})"}) {
		std::ofstream(Root / "ui_state.json", std::ios::trunc) << text;
		EXPECT_THROW(store.Load(), std::exception) << text;
	}
	UiState state{4, 80, 1, Screen::Results};
	store.Save(state);
	EXPECT_THROW(store.Save(UiState{std::nullopt, 80, 1}), std::invalid_argument);
	EXPECT_THROW(store.Save(UiState{4, 80, 1, static_cast<Screen>(99)}), std::invalid_argument);
	EXPECT_EQ(store.Load(), state);
}

TEST_F(UiStateTest, FailedSavePreservesPreviousStateAndExistingTemporaryFile) {
	UiStateFile store(Root / "ui_state.json");
	UiState previous{4, 80, 1, Screen::Run};
	store.Save(previous);
	std::ofstream(Root / "ui_state.json.tmp") << "existing";
	EXPECT_THROW(store.Save(UiState{4, 81, 1, Screen::Results}), std::runtime_error);
	EXPECT_EQ(store.Load(), previous);
	std::string contents;
	std::ifstream(Root / "ui_state.json.tmp") >> contents;
	EXPECT_EQ(contents, "existing");
}
