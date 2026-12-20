project(Rpc LANGUAGES CXX)

add_library(${PROJECT_NAME}
	src/Server.cpp
)
target_include_directories(${PROJECT_NAME} PUBLIC inc)
target_link_libraries(${PROJECT_NAME} PUBLIC nlohmann_json::nlohmann_json)
enable_project_clang_tidy(${PROJECT_NAME})
