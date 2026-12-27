project(EconomyToolTest)

add_executable(${PROJECT_NAME}
	src/EconomyDesign.test.cpp
	src/EconomyTemplates.test.cpp
	src/EconomyFiles.test.cpp
	src/ScenarioFiles.test.cpp
	src/PlaylistFiles.test.cpp
	src/Editor.test.cpp
	src/ThresholdPlot.test.cpp
	src/SimulationRun.test.cpp
	src/ManualSession.test.cpp
	src/FormatAmount.test.cpp
	src/ResourcePicker.test.cpp
	src/GrowthCurve.test.cpp
	src/Fitness.test.cpp
	src/FitnessFiles.test.cpp
	src/Generation.test.cpp
	src/GenerationPresets.test.cpp
	src/UiState.test.cpp
	../EconomyTool/src/Ui/ThresholdPlot.cpp
	../EconomyTool/src/Ui/ManualSession.cpp
	../EconomyTool/src/Ui/ResourcePicker.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE ../EconomyTool/inc)
target_link_libraries(${PROJECT_NAME} PRIVATE EconomyAnalysis EconomyEditor gtest_main imgui nlohmann_json::nlohmann_json)
if(MSVC)
	target_compile_options(${PROJECT_NAME} PRIVATE /EHsc)
endif()

include(GoogleTest)
gtest_discover_tests(${PROJECT_NAME})
