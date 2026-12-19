project(EconomyTool LANGUAGES CXX)

add_executable(${PROJECT_NAME})

target_link_libraries(${PROJECT_NAME} PRIVATE
	EconomyLib
	Engine
	IdlePlatform
	IdleUi
	implot
	dwmapi
)
target_include_directories(${PROJECT_NAME} PRIVATE inc ../../../Resources/EconomyTool)
enable_project_clang_tidy(${PROJECT_NAME})

target_sources(${PROJECT_NAME} PRIVATE
	../../../Resources/EconomyTool/EconomyTool.rc
	src/Main.cpp
	src/Ui/Ui.cpp
	src/Ui/EconomyFiles.cpp
	src/Ui/Screens/Screens.cpp
	src/Ui/Screens/Landing.cpp
	src/Ui/Screens/Generators.cpp
	src/Ui/Screens/Simulation.cpp
)
