project(EconomyHeadless LANGUAGES CXX)

add_executable(${PROJECT_NAME}
	src/Main.cpp
	src/Session.cpp
	src/FileStore.cpp
	src/Analysis.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE inc)
target_link_libraries(${PROJECT_NAME} PRIVATE EconomyAnalysis EconomyEditor Rpc)
enable_project_clang_tidy(${PROJECT_NAME})
