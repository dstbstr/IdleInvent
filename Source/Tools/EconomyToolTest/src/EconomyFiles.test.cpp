#include <EconomyTool/Ui/EconomyFiles.h>

#include <gtest/gtest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using EconomyTool::Ui::EconomyFiles;

namespace {
	class EconomyFilesTest : public ::testing::Test {
	protected:
		void SetUp() override {
			auto name = std::string("EconomyToolTest_") + std::to_string(GetCurrentProcessId()) + "_" + ::testing::UnitTest::GetInstance()->current_test_info()->name();
			auto directory = fs::temp_directory_path() / name;
			ASSERT_TRUE(fs::create_directory(directory));
			Directory = directory;
		}

		void TearDown() override {
			if(Directory.empty()) return;
			for(const auto* name : {"economy_1.txt", "economy_2.txt", "economy_3.txt", "economy_1.txt.tmp", "other.txt"}) {
				std::error_code error;
				fs::remove(Directory / name, error);
				EXPECT_FALSE(error) << error.message();
			}
			std::error_code error;
			fs::remove(Directory, error);
			EXPECT_FALSE(error) << error.message();
		}

		fs::path Directory;
	};

	TEST_F(EconomyFilesTest, SavesListsLoadsAndOverwrites) {
		EconomyFiles files(Directory);
		GE::Economy economy{.Name = "Example", .Generators = {{.Name = "Farm", .OutputResource = "Food"}}};
		auto created = files.Save(1, economy, false);
		EXPECT_TRUE(created.Committed);
		EXPECT_TRUE(created.Warning.empty());
		auto entries = files.List();
		ASSERT_EQ(entries.size(), 1);
		EXPECT_EQ(entries.at(1).Name, "Example");
		auto loaded = files.Load(1);
		ASSERT_EQ(loaded.Generators.size(), 1);
		EXPECT_EQ(loaded.Generators[0].OutputResource, "Food");
		economy.Name = "Updated";
		auto updated = files.Save(1, economy, true);
		EXPECT_TRUE(updated.Committed);
		EXPECT_TRUE(updated.Warning.empty());
		EXPECT_EQ(files.Load(1).Name, "Updated");
	}

	TEST_F(EconomyFilesTest, DoesNotOverwriteUnexpectedFilesOrTemporaryFiles) {
		EconomyFiles files(Directory);
		files.Save(1, GE::Economy{.Name = "Original"}, false);
		EXPECT_THROW(files.Save(1, GE::Economy{.Name = "Replacement"}, false), std::runtime_error);
		EXPECT_EQ(files.Load(1).Name, "Original");
		std::ofstream(Directory / "economy_1.txt.tmp") << "keep";
		EXPECT_THROW(files.Save(1, GE::Economy{.Name = "Replacement"}, true), std::runtime_error);
		EXPECT_EQ(files.Load(1).Name, "Original");
		std::ifstream temporary(Directory / "economy_1.txt.tmp");
		std::string text;
		temporary >> text;
		EXPECT_EQ(text, "keep");
	}

	TEST_F(EconomyFilesTest, ListsReadableAndUnreadableEconomies) {
		EconomyFiles files(Directory);
		files.Save(1, GE::Economy{.Name = "Good"}, false);
		std::ofstream(Directory / "economy_2.txt") << "bad record\n";
		std::ofstream(Directory / "other.txt") << "ignored";
		auto entries = files.List();
		ASSERT_EQ(entries.size(), 2);
		EXPECT_EQ(entries.at(1).Name, "Good");
		EXPECT_TRUE(entries.at(1).Error.empty());
		EXPECT_FALSE(entries.at(2).Error.empty());
		EXPECT_THROW(files.Load(2), std::invalid_argument);
	}
}
