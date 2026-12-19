project(EconomyToolTest)

add_executable(${PROJECT_NAME}
	src/EconomyFiles.test.cpp
	../EconomyTool/src/Ui/EconomyFiles.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE ../EconomyTool/inc)
target_link_libraries(${PROJECT_NAME} PRIVATE EconomyLib gtest_main)

include(GoogleTest)
gtest_discover_tests(${PROJECT_NAME})
