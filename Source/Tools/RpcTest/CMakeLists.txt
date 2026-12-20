project(RpcTest LANGUAGES CXX)

add_executable(${PROJECT_NAME} src/Server.test.cpp)
target_link_libraries(${PROJECT_NAME} PRIVATE Rpc gtest_main)

include(GoogleTest)
gtest_discover_tests(${PROJECT_NAME})
