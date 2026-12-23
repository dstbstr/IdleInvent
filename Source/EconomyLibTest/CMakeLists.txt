project(EconomyLibTest)

add_executable(${PROJECT_NAME})

target_link_libraries(${PROJECT_NAME} PRIVATE
  EconomyLib

  gtest
  gmock
)

target_include_directories(${PROJECT_NAME} PUBLIC
	inc
)

# Enable precompiled headers for build performance
target_precompile_headers(${PROJECT_NAME} PRIVATE inc/pch.h)

include(GoogleTest)
gtest_discover_tests(${PROJECT_NAME})

set_source_files_properties(src/Economy/Extraction.test.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

target_sources(${PROJECT_NAME} PRIVATE
  src/Main.cpp
  src/Economy/Extraction.test.cpp
  src/Economy/GeneratorMarshaller.test.cpp
  src/Simulation/DeterministicSimulation.test.cpp
  src/Simulation/EventSimulation.test.cpp
  src/Simulation/AStar.test.cpp
  src/Simulation/HillClimb.test.cpp
)
