#define PLATFORM_MAIN_WINDOW_SIZE WindowSize{1440, 900}
#include <Platform/PlatformMain.h>

#include <EconomyTool/Ui/Ui.h>
#include <Engine.h>
#include <Game.h>
#include <Instrumentation/Logging.h>
#include <Platform/Graphics.h>
#include <resource.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <dwmapi.h>

#include <format>
#include <memory>
#include <tuple>

namespace {
	class EconomyToolGame : public Game {
	public:
		explicit EconomyToolGame(Platform& platform) : Game(platform) {}

		bool Initialize() override {
			auto window = static_cast<HWND>(GamePlatform.GetWindow());
			if(!SetWindowTextW(window, L"Economy Tool")) {
				Log::Warn(std::format("Failed to set Economy Tool window title: {}", GetLastError()));
			}
			auto instance = GetModuleHandleW(nullptr);
			for(auto [kind, width, height] : {std::tuple{ICON_BIG, SM_CXICON, SM_CYICON}, std::tuple{ICON_SMALL, SM_CXSMICON, SM_CYSMICON}}) {
				auto icon = LoadImageW(instance, MAKEINTRESOURCEW(IDI_ECONOMY_TOOL), IMAGE_ICON, GetSystemMetrics(width), GetSystemMetrics(height), LR_SHARED);
				if(icon) {
					SendMessageW(window, WM_SETICON, kind, reinterpret_cast<LPARAM>(icon));
				} else {
					Log::Warn(std::format("Failed to load Economy Tool window icon: {}", GetLastError()));
				}
			}
			BOOL darkMode = TRUE;
			auto result = DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
			if(FAILED(result)) {
				Log::Warn(std::format("Failed to enable the dark title bar: {}", result));
			}
			return EconomyTool::Ui::Initialize();
		}
		void ShutDown() override { EconomyTool::Ui::ShutDown(); }
		void LoadGame() override {}
		void SaveGame() override {}
		void DeleteGame() override {}
		void Tick(BaseTime) override { Graphics::Render(EconomyTool::Ui::Render); }
	};

	class EconomyToolState : public IGameState {
	public:
		explicit EconomyToolState(Platform& platform)
			: m_Platform(platform), m_Game(platform), m_Engine(platform, m_Game) {}

		bool Initialize() override { return m_Engine.Initialize(); }
		void Run() override {
			while(m_Platform.HandleInput()) {
				m_Engine.Tick();
			}
		}

	private:
		Platform& m_Platform;
		EconomyToolGame m_Game;
		Engine m_Engine;
	};
}

std::unique_ptr<IGameState> GetGameState(Platform& platform) {
	return std::make_unique<EconomyToolState>(platform);
}
