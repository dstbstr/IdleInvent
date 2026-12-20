#include <EconomyHeadless/FileStore.h>
#include <gtest/gtest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <fstream>

namespace fs = std::filesystem;
using namespace EconomyHeadless;

namespace {
	class FileStoreTest : public ::testing::Test {
	protected:
		fs::path Directory;
		void SetUp() override {
			auto directory = fs::temp_directory_path() / (std::string("EconomyHeadlessTest_") + std::to_string(GetCurrentProcessId()) + "_" + ::testing::UnitTest::GetInstance()->current_test_info()->name());
			ASSERT_TRUE(fs::create_directory(directory));
			Directory = directory;
		}
		void TearDown() override {
			if(Directory.empty()) return;
			for(auto name : {L"economy.txt", L"economy.txt.tmp", L"economy Copy.txt", L"economy Copy (1).txt"}) {
				std::error_code error;
				fs::remove(Directory / name, error);
				EXPECT_FALSE(error) << error.message();
			}
			std::error_code error;
			EXPECT_TRUE(fs::remove(Directory, error));
			EXPECT_FALSE(error) << error.message();
		}
	};

	TEST_F(FileStoreTest, WritesAndReadsWithoutUnexpectedOverwrite) {
		auto path = Directory / L"economy.txt";
		ASSERT_TRUE(WriteEconomy(path, GE::Economy{.Name = "Original"}, false));
		auto loaded = ReadEconomy(path);
		ASSERT_TRUE(loaded);
		EXPECT_EQ(loaded->Name, "Original");
		EXPECT_FALSE(WriteEconomy(path, GE::Economy{.Name = "Changed"}, false));
		EXPECT_EQ(ReadEconomy(path)->Name, "Original");
		ASSERT_TRUE(WriteEconomy(path, GE::Economy{.Name = "Changed"}, true));
		EXPECT_EQ(ReadEconomy(path)->Name, "Changed");
	}

	TEST_F(FileStoreTest, PreservesExistingTemporaryFiles) {
		auto path = Directory / L"economy.txt";
		std::ofstream(path.wstring() + L".tmp") << "keep";
		EXPECT_FALSE(WriteEconomy(path, GE::Economy{.Name = "Test"}, false));
		std::ifstream stream(path.wstring() + L".tmp");
		std::string text;
		stream >> text;
		EXPECT_EQ(text, "keep");
	}

	TEST_F(FileStoreTest, FindsUnusedDuplicateNames) {
		auto path = Directory / L"economy.txt";
		auto first = DuplicatePath(path);
		ASSERT_TRUE(first);
		EXPECT_EQ(first->filename(), L"economy Copy.txt");
		ASSERT_TRUE(WriteEconomy(*first, GE::Economy{}, false));
		auto second = DuplicatePath(path);
		ASSERT_TRUE(second);
		EXPECT_EQ(second->filename(), L"economy Copy (1).txt");
	}
}
