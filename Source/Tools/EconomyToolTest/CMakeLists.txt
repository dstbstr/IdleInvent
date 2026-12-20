project(EconomyToolTest)

add_executable(${PROJECT_NAME}
	src/EconomyFiles.test.cpp
	src/Editor.test.cpp
	src/ThresholdPlot.test.cpp
	../EconomyTool/src/Ui/EconomyFiles.cpp
	../EconomyTool/src/Ui/ThresholdPlot.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE ../EconomyTool/inc)
target_link_libraries(${PROJECT_NAME} PRIVATE EconomyEditor gtest_main)

include(GoogleTest)
gtest_discover_tests(${PROJECT_NAME})
