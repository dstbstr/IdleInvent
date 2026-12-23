project(EconomyLib)

add_library(${PROJECT_NAME})

target_link_libraries(${PROJECT_NAME} PUBLIC Engine)
target_include_directories(${PROJECT_NAME} PUBLIC inc)
target_precompile_headers(${PROJECT_NAME} PRIVATE inc/pch.h)
enable_project_clang_tidy(${PROJECT_NAME})

target_sources(${PROJECT_NAME} PRIVATE
	src/Economy/Generator.cpp
	src/Economy/GeneratorMarshaller.cpp
	src/Simulation/DeterministicSimulation.cpp
	src/Simulation/EventSimulation.cpp
	src/Simulation/AStar.cpp
	src/Simulation/IStrategy.cpp
	src/Simulation/Objective.cpp
	src/Simulation/Simulation.cpp
	src/Simulation/SingleLookahead.cpp
)
