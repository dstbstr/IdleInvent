project(IdleTools)

if(NOT ANDROID)
	add_subdirectory(Rpc)
endif()

if(WIN32)
	add_subdirectory(Atlas)
	add_subdirectory(EconomyEditor)
	add_subdirectory(EconomyTool)
	add_subdirectory(EconomyHeadless)
endif()