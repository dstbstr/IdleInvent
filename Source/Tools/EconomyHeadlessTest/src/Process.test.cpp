#include <Rpc/Server.h>
#include <gtest/gtest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;
using Rpc::Json;

namespace {
	class ProcessTest : public ::testing::Test {
	protected:
		fs::path Directory;

		void SetUp() override {
			auto directory = fs::temp_directory_path() / (std::string("EconomyProcessTest_") + std::to_string(GetCurrentProcessId()));
			ASSERT_TRUE(fs::create_directory(directory));
			Directory = directory;
		}
		void TearDown() override {
			if(Directory.empty()) return;
			for(auto name : {L"input.txt", L"output.txt", L"error.txt", L"economy.txt"}) {
				std::error_code error;
				fs::remove(Directory / name, error);
				EXPECT_FALSE(error) << error.message();
			}
			std::error_code error;
			EXPECT_TRUE(fs::remove(Directory, error));
			EXPECT_FALSE(error) << error.message();
		}
	};

	TEST_F(ProcessTest, ProcessesRequestsAndReloadsSavedChanges) {
		auto text = (Directory / L"economy.txt").u8string();
		std::string path(text.begin(), text.end());
		std::vector<Json> requests = {
			{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "economy.new"}, {"params", {{"name", "Example"}}}},
			{{"jsonrpc", "2.0"}, {"method", "generator.add"}, {"params", {{"name", "Farm"}}}},
			{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "generator.set_output"}, {"params", {{"generator", "Farm"}, {"value", "Food"}}}},
			{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "generator.remove"}, {"params", {{"generator", "Missing"}}}},
			{{"jsonrpc", "2.0"}, {"id", 4}, {"method", "economy.save_as"}, {"params", {{"path", path}}}},
			{{"jsonrpc", "2.0"}, {"id", 5}, {"method", "economy.close"}},
			{{"jsonrpc", "2.0"}, {"id", 6}, {"method", "economy.open"}, {"params", {{"path", path}}}},
			{{"jsonrpc", "2.0"}, {"id", 7}, {"method", "economy.inspect"}},
			{{"jsonrpc", "2.0"}, {"id", 8}, {"method", "fitness.defaults"}},
			{{"jsonrpc", "2.0"}, {"id", 9}, {"method", "growth.shuffle"}, {"params", {{"seed", 42}}}},
			{{"jsonrpc", "2.0"}, {"id", 10}, {"method", "growth.sample"}, {"params", {
				{"left", {{"family", "constant"}}}, {"right", {{"family", "linear"}}}, {"horizon", 3}}}}
		};
		{
			std::ofstream input(Directory / L"input.txt", std::ios::binary);
			ASSERT_TRUE(input);
			for(const auto& request : requests) input << request.dump() << '\n';
			ASSERT_TRUE(input);
		}

		SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
		auto input = CreateFileW((Directory / L"input.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, &attributes, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		auto output = CreateFileW((Directory / L"output.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		auto errors = CreateFileW((Directory / L"error.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if(input == INVALID_HANDLE_VALUE || output == INVALID_HANDLE_VALUE || errors == INVALID_HANDLE_VALUE) {
			if(input != INVALID_HANDLE_VALUE) CloseHandle(input);
			if(output != INVALID_HANDLE_VALUE) CloseHandle(output);
			if(errors != INVALID_HANDLE_VALUE) CloseHandle(errors);
			FAIL() << "Could not open process streams";
		}
		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdInput = input;
		startup.hStdOutput = output;
		startup.hStdError = errors;
		PROCESS_INFORMATION process{};
		auto executable = fs::path(ECONOMY_HEADLESS_PATH).wstring();
		auto started = CreateProcessW(executable.c_str(), nullptr, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
		auto launchError = started ? ERROR_SUCCESS : GetLastError();
		CloseHandle(input);
		CloseHandle(output);
		CloseHandle(errors);
		ASSERT_TRUE(started) << launchError;
		auto wait = WaitForSingleObject(process.hProcess, 10000);
		if(wait == WAIT_TIMEOUT) {
			TerminateProcess(process.hProcess, 1);
			WaitForSingleObject(process.hProcess, INFINITE);
		}
		DWORD exitCode = 1;
		GetExitCodeProcess(process.hProcess, &exitCode);
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
		ASSERT_EQ(wait, WAIT_OBJECT_0);
		ASSERT_EQ(exitCode, 0);

		std::ifstream result(Directory / L"output.txt", std::ios::binary);
		ASSERT_TRUE(result);
		std::vector<Json> responses;
		std::string line;
		while(std::getline(result, line)) responses.push_back(Json::parse(line, nullptr, false));
		ASSERT_EQ(responses.size(), 10);
		for(size_t i = 0; i < responses.size(); ++i) {
			ASSERT_TRUE(responses[i].is_object());
			EXPECT_EQ(responses[i]["id"], i + 1);
			EXPECT_EQ(responses[i]["jsonrpc"], "2.0");
			if(i == 2) EXPECT_TRUE(responses[i].contains("error"));
			else EXPECT_TRUE(responses[i].contains("result"));
		}
		auto session = responses[6]["result"];
		EXPECT_FALSE(session["dirty"].get<bool>());
		ASSERT_EQ(session["economy"]["generators"].size(), 1);
		EXPECT_EQ(session["economy"]["generators"][0]["output_resource"], "Food");
		EXPECT_EQ(responses[7]["result"]["purchase_wait"]["minimum"], 0.5);
		EXPECT_TRUE(responses[8]["result"]["left"]["expression"].is_string());
		EXPECT_EQ(responses[9]["result"]["samples"].size(), 3u);
		std::ifstream diagnostics(Directory / L"error.txt", std::ios::binary);
		ASSERT_TRUE(diagnostics);
		EXPECT_EQ(diagnostics.peek(), std::char_traits<char>::eof());
	}
}
