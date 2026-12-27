#include <EconomyTool/Ui/PlaylistFiles.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>

using namespace EconomyTool::Ui;
namespace fs = std::filesystem;

namespace {
	class PlaylistFilesTest : public ::testing::Test {
	protected:
		fs::path Root;
		Scenario Example{"Starter", {.Name = "Example", .Generators = {
			{.Name = "Farm", .OutputResource = "food", .Income = GE::Curve{"x"}, .Costs = {{"food", GE::Curve{"2 + x"}}}}}},
			{.Goal = GE::SimulationGoal::ResourceBalance, .TimeLimitSeconds = 10, .Generators = {{1, 0}}, .Targets = {{"food", 3}}}};

		void SetUp() override {
			Root = fs::temp_directory_path() / ("EconomyPlaylist_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			ASSERT_TRUE(fs::create_directory(Root));
			EconomyFiles economies(Root);
			ASSERT_TRUE(economies.Save(1, Example.Economy, false).Committed);
			ASSERT_TRUE(economies.Save(1, Example.Economy, false, 2).Committed);
			ScenarioFiles(Root).CreateScenario(1, Example);
			ScenarioFiles(Root, 2).CreateScenario(1, Example);
		}
		void TearDown() override { fs::remove_all(Root); }

		size_t SaveHuman(const std::string& name, const PlaylistItem& item) {
			auto run = ReplayHuman(Example.Economy, Example.Inputs, {{}, OneSecond * 3, {}, PlaylistSource{name, item.Id}});
			if(!run) throw std::runtime_error(run.error());
			return ScenarioFiles(Root, item.Target.VariationId).SaveRun(item.Target.EconomyId, item.Target.ScenarioId, *run);
		}
	};
}

TEST_F(PlaylistFilesTest, PersistsDuplicatesAndShufflesOnlyUnstartedItemsWithoutReusingIds) {
	PlaylistFiles files(Root);
	EXPECT_TRUE(files.Load().empty());
	std::vector<PlaylistTarget> targets(6, {1, {}, 1});
	targets[2].VariationId = 2;
	files.Add(targets);
	auto before = files.Load();
	ASSERT_EQ(before.size(), 6u);
	EXPECT_NE(before[0].Id, before[1].Id);
	EXPECT_EQ(before[0].Target, before[1].Target);
	auto started = files.Begin();
	files.Shuffle(42);
	auto shuffled = PlaylistFiles(Root).Load();
	EXPECT_EQ(shuffled.front(), started);
	EXPECT_NE(shuffled[1].Id, before[1].Id);
	std::vector<size_t> originalIds, shuffledIds;
	for(auto& item : before) originalIds.push_back(item.Id);
	for(auto& item : shuffled) shuffledIds.push_back(item.Id);
	std::sort(shuffledIds.begin(), shuffledIds.end());
	EXPECT_EQ(originalIds, shuffledIds);
	for(auto& item : shuffled) files.Remove(item.Id);
	EXPECT_TRUE(files.Load().empty());
	EXPECT_THROW(files.Begin(), std::invalid_argument);
	files.Add({{1, {}, 1}});
	EXPECT_GT(files.Load().front().Id, before.back().Id);
}

TEST_F(PlaylistFilesTest, RequiresMatchingFeedbackAndRecoversAfterQueueWriteFailureWithoutReplaying) {
	PlaylistFiles files(Root);
	files.Add({{1, 2, 1}, {1, 2, 1}});
	auto item = files.Begin();
	EXPECT_FALSE(files.Progress(item).RunId);
	auto runId = SaveHuman("Study", item);
	auto progress = PlaylistFiles(Root).Progress(item);
	EXPECT_EQ(progress.RunId, runId);
	EXPECT_FALSE(progress.AssessmentId);
	EXPECT_THROW(files.Complete(item.Id, 1), std::invalid_argument);
	EXPECT_EQ(files.Load().size(), 2u);
	ScenarioFiles scenarios(Root, 2);
	auto unrelated = ReplayHuman(Example.Economy, Example.Inputs, {{}, OneSecond * 3, {}});
	ASSERT_TRUE(unrelated);
	auto unrelatedId = scenarios.SaveRun(1, 1, *unrelated);
	auto wrong = scenarios.SaveFeedback(1, 1, unrelatedId, {0.5, 0.5, 0.5, 0.5});
	EXPECT_THROW(files.Complete(item.Id, wrong), std::invalid_argument);
	auto assessmentId = scenarios.SaveFeedback(1, 1, runId, {0.4, 0.6, 0.5, 0.5});
	auto saved = scenarios.ListFeedback(1).at(assessmentId);
	ASSERT_TRUE(saved.Value) << saved.Error;
	EXPECT_EQ(saved.Value->Run.Human->Playlist, (PlaylistSource{"Study", item.Id}));
	std::ofstream(Root / "playlists.json.tmp") << "existing";
	EXPECT_THROW(files.Complete(item.Id, assessmentId), std::runtime_error);
	EXPECT_EQ(files.Load().front(), item);
	progress = PlaylistFiles(Root).Progress(item);
	EXPECT_EQ(progress.RunId, runId);
	EXPECT_EQ(progress.AssessmentId, assessmentId);
	ASSERT_TRUE(fs::remove(Root / "playlists.json.tmp"));
	scenarios.DeleteScenario(1, 1);
	EXPECT_TRUE(files.Complete(item.Id, assessmentId));
	EXPECT_FALSE(files.Complete(item.Id, assessmentId));
	auto remaining = files.Load();
	ASSERT_EQ(remaining.size(), 1u);
	EXPECT_NE(remaining.front().Id, item.Id);
	EXPECT_FALSE(remaining.front().Started);
	EXPECT_FALSE(files.Progress(remaining.front()).AssessmentId);
	EXPECT_EQ(scenarios.ListFeedback(1).size(), 2u);
}

TEST_F(PlaylistFilesTest, InvalidTargetsAndFailedWritesLeaveTheQueueUnchanged) {
	PlaylistFiles files(Root);
	files.Add({{1, {}, 1}});
	auto before = files.Load();
	EXPECT_THROW(files.Add({}), std::invalid_argument);
	EXPECT_THROW(files.Add({{1, {}, 1}, {1, {}, 999}}), std::invalid_argument);
	EXPECT_THROW(files.Add({{1, 0, 1}}), std::invalid_argument);
	EXPECT_THROW(files.Remove(999), std::invalid_argument);
	std::ofstream(Root / "playlists.json.tmp") << "existing";
	EXPECT_THROW(files.Add({{1, 2, 1}}), std::runtime_error);
	EXPECT_EQ(files.Load(), before);
	std::string contents;
	std::ifstream(Root / "playlists.json.tmp") >> contents;
	EXPECT_EQ(contents, "existing");
	fs::remove(Root / "playlists.json.tmp");
	ScenarioFiles(Root).DeleteScenario(1, 1);
	EXPECT_THROW(files.Begin(), std::invalid_argument);
	EXPECT_EQ(files.Load(), before);
	std::ofstream(Root / "playlists.json") << "malformed";
	EXPECT_THROW(files.Add({{1, 2, 1}}), std::exception);
	std::ifstream(Root / "playlists.json") >> contents;
	EXPECT_EQ(contents, "malformed");
}

TEST_F(PlaylistFilesTest, AddingMissingCandidatesPreservesStartedGamesAndIsRepeatableAndAtomic) {
	PlaylistFiles files(Root);
	files.Add({{1, {}, 1}});
	auto started = files.Begin();
	std::vector<PlaylistTarget> candidates{{1, 2, 1}, {1, {}, 1}, {1, 2, 1}};
	files.AddMissing(candidates);
	auto queued = files.Load();
	ASSERT_EQ(queued.size(), 2u);
	EXPECT_EQ(queued.front(), started);
	EXPECT_EQ(queued.back().Target, candidates.front());
	files.AddMissing(candidates);
	EXPECT_EQ(files.Load(), queued);
	files.AddMissing({});
	EXPECT_EQ(files.Load(), queued);
	EXPECT_THROW(files.AddMissing({{1, {}, 999}, {1, 2, 999}}), std::invalid_argument);
	EXPECT_EQ(files.Load(), queued);
}

TEST_F(PlaylistFilesTest, MergesLegacyQueuesAndPreservesStartedEntryFeedbackLinks) {
	using Json = nlohmann::json;
	auto entry = [](size_t id, bool started) {
		return Json{{"item_id", id}, {"economy_id", 1}, {"variation_id", nullptr}, {"scenario_id", 1}, {"started", started}};
	};
	Json original{{"version", 1}, {"next_id", 6}, {"playlists", {
		{"A", Json::array({entry(1, false), entry(2, false)})},
		{"B", Json::array({entry(3, true), entry(4, false), entry(5, false)})}}}};
	auto path = Root / "playlists.json";
	std::ofstream(path) << original.dump();
	PlaylistFiles files(Root);
	auto loaded = files.Load();
	ASSERT_EQ(loaded.size(), 5u);
	EXPECT_EQ(loaded[0].Id, 3u);
	EXPECT_EQ(loaded[1].Id, 1u);
	EXPECT_EQ(loaded[2].Id, 2u);
	EXPECT_EQ(loaded[3].Id, 4u);
	auto runId = SaveHuman("B", loaded.front());
	EXPECT_EQ(files.Progress(loaded.front()).RunId, runId);
	Json untouched;
	{ std::ifstream input(path); input >> untouched; }
	EXPECT_EQ(untouched, original);
	files.Add({{1, 2, 1}});
	auto migrated = files.Load();
	ASSERT_EQ(migrated.size(), 6u);
	EXPECT_EQ(migrated.back().Id, 6u);
	EXPECT_TRUE(std::equal(loaded.begin(), loaded.end(), migrated.begin()));
	files.Shuffle(42);
	EXPECT_EQ(files.Load().front(), loaded.front());
	auto assessmentId = ScenarioFiles(Root).SaveFeedback(1, 1, runId, {0.5, 0.5, 0.5, 0.5});
	EXPECT_TRUE(files.Complete(3, assessmentId));
	EXPECT_EQ(files.Load().size(), 5u);
}
