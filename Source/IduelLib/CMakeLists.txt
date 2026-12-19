project(IduelLib)

add_library(${PROJECT_NAME})

target_link_libraries(${PROJECT_NAME} PUBLIC
	Engine
	IdlePlatform
	IdleUi
	imgui
	implot
)

target_include_directories(${PROJECT_NAME} PUBLIC inc)
target_precompile_headers(${PROJECT_NAME} PRIVATE inc/pch.h)
enable_project_clang_tidy(${PROJECT_NAME})

target_sources(${PROJECT_NAME} PRIVATE
	src/IduelGame.cpp

	src/Economy/Generator.cpp
	src/Economy/GeneratorMarshaller.cpp

	src/Simulation/IStrategy.cpp
	src/Simulation/Objective.cpp
	src/Simulation/Simulation.cpp
	src/Simulation/SingleLookahead.cpp
 
	src/Ui/IduelLayout.cpp 
	 
	src/Ui/Screens/IduelScreens.cpp 
	src/Ui/Screens/IduelMatchScreen.cpp
	src/Ui/Screens/IduelStartScreen.cpp
	src/Ui/Screens/IduelReviewScreen.cpp
	src/Ui/Screens/IduelEditorScreen.cpp
 "inc/Iduel/Economy/Wallet.h" "src/Ui/Screens/IduelEconEditorScreen.cpp" "src/Ui/Screens/IduelSimEditorScreen.cpp" "inc/Iduel/Ui/Components/EconomyFiles.h" "src/Ui/Components/EconomyFiles.cpp")