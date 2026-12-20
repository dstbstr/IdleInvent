project(EconomyHeadlessTest LANGUAGES CXX)

add_executable(${PROJECT_NAME}
	src/FileStore.test.cpp
	src/Process.test.cpp
	src/Session.test.cpp
	../EconomyHeadless/src/FileStore.cpp
	../EconomyHeadless/src/Session.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE ../EconomyHeadless/inc)
target_link_libraries(${PROJECT_NAME} PRIVATE EconomyEditor Rpc gtest_main)
target_compile_definitions(${PROJECT_NAME} PRIVATE ECONOMY_HEADLESS_PATH="$<TARGET_FILE:EconomyHeadless>")
add_dependencies(${PROJECT_NAME} EconomyHeadless)

include(GoogleTest)
gtest_discover_tests(${PROJECT_NAME})
