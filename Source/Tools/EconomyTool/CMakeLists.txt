project(EconomyTool LANGUAGES CXX)

if(NOT TARGET EconomyEditor)
	add_subdirectory(../EconomyEditor EconomyEditor)
endif()

add_library(EconomyAnalysis
	src/Diversity.cpp
	src/EconomyDesign.cpp
	src/EconomyTemplates.cpp
	src/GrowthCurve.cpp
	src/Fitness.cpp
	src/FitnessFiles.cpp
	src/Generation.cpp
	src/GenerationPresets.cpp
	src/Ui/EconomyFiles.cpp
	src/Ui/ScenarioFiles.cpp
	src/Ui/PlaylistFiles.cpp
	src/Ui/SimulationRun.cpp
	src/Ui/UiState.cpp
)
target_include_directories(EconomyAnalysis PUBLIC inc)
target_link_libraries(EconomyAnalysis PUBLIC EconomyLib nlohmann_json::nlohmann_json)
if(MSVC)
	target_compile_options(EconomyAnalysis PUBLIC /EHsc)
endif()
enable_project_clang_tidy(EconomyAnalysis)

add_executable(EconomyRankingExperiment EXCLUDE_FROM_ALL
	../../../experiments/raw/ranking/methods/ranking-pilot.cpp
)
target_link_libraries(EconomyRankingExperiment PRIVATE EconomyAnalysis)
target_compile_definitions(EconomyRankingExperiment PRIVATE _CRT_SECURE_NO_WARNINGS)

add_executable(EconomyDiversityExperiment EXCLUDE_FROM_ALL
	../../../experiments/raw/diversity/methods/diversity.cpp
)
target_link_libraries(EconomyDiversityExperiment PRIVATE EconomyAnalysis)

add_executable(${PROJECT_NAME})

target_link_libraries(${PROJECT_NAME} PRIVATE
	EconomyAnalysis
	EconomyEditor
	EconomyLib
	nlohmann_json::nlohmann_json
	Engine
	IdlePlatform
	IdleUi
	implot
	dwmapi
)
target_include_directories(${PROJECT_NAME} PRIVATE inc ../../../Resources/EconomyTool)
if(MSVC)
	target_compile_options(${PROJECT_NAME} PRIVATE /EHsc)
endif()
enable_project_clang_tidy(${PROJECT_NAME})

target_sources(${PROJECT_NAME} PRIVATE
	../../../Resources/EconomyTool/EconomyTool.rc
	src/Main.cpp
	src/Ui/Ui.cpp
	src/Ui/ThresholdPlot.cpp
	src/Ui/ManualSession.cpp
	src/Ui/ResourcePicker.cpp
	src/Ui/Screens/Screens.cpp
	src/Ui/Screens/DesignEconomy.cpp
	src/Ui/Screens/Generators.cpp
	src/Ui/Screens/GrowthCurves.cpp
	src/Ui/Screens/Simulation.cpp
)
