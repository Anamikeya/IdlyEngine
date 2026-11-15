# Dead Signal (Milestone 8): a top-down wave-survival game for one to four players, on Android and Windows.
#   dead_signal_sim    the rules and the arena read from the scene: no graphics, tested on every platform
add_library(dead_signal_sim STATIC
	src/sim/dead_signal_sim.h
	src/sim/dead_signal_sim.cpp
	src/sim/arena_from_scene.h
	src/sim/arena_from_scene.cpp
)
target_include_directories(dead_signal_sim PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/sim")
target_link_libraries(dead_signal_sim PUBLIC engine::networking engine::core)
gameengine_target_defaults(dead_signal_sim)
set_target_properties(dead_signal_sim PROPERTIES FOLDER "Games/DeadSignal")

#   dead_signal_net    a game from one device's side: solo, hosting or joined; and the bot that plays like a person
add_library(dead_signal_net STATIC
	src/net/session.h
	src/net/session.cpp
	src/net/bot.h
	src/net/bot.cpp
)
target_include_directories(dead_signal_net PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/net")
target_link_libraries(dead_signal_net PUBLIC dead_signal_sim engine::networking)
gameengine_target_defaults(dead_signal_net)
set_target_properties(dead_signal_net PROPERTIES FOLDER "Games/DeadSignal")

# Everything below draws: it needs the scene renderer and the HUD (Windows, and Android's Engine/Android).
if(NOT TARGET engine_desktop_renderer OR NOT TARGET engine_play_hud)
	return()
endif()

#   dead_signal_game   the screens and how the game is drawn, the same on a phone and a PC
add_library(dead_signal_game STATIC
	src/game/arena_view.h
	src/game/arena_view.cpp
	src/game/app.h
	src/game/app.cpp
)
target_include_directories(dead_signal_game PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/game")
target_link_libraries(dead_signal_game PUBLIC dead_signal_net engine_play_hud engine::runtime)
gameengine_target_defaults(dead_signal_game)
set_target_properties(dead_signal_game PROPERTIES FOLDER "Games/DeadSignal")

if(WIN32 AND TARGET engine::networking_gns)
	#   dead_signal        the Windows program: a window with keyboard and mouse, or --bots with no window
	add_executable(dead_signal src/windows/main.cpp)
	target_link_libraries(dead_signal PRIVATE dead_signal_game engine::networking_gns engine_desktop_renderer editor_imgui)
	target_compile_definitions(dead_signal PRIVATE "DEAD_SIGNAL_PROJECT_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/project\"")
	target_link_options(dead_signal PRIVATE /ENTRY:wmainCRTStartup)
	gameengine_target_defaults(dead_signal)
	set_target_properties(dead_signal PROPERTIES FOLDER "Games/DeadSignal")
	if(TARGET player_materials)
		add_dependencies(dead_signal player_materials)
	endif()
endif()

if(ANDROID AND TARGET engine::networking_gns AND COMMAND gameengine_add_apk)
	#   dead_signal_android   libdeadsignal.so, the activity; DeadSignal.apk with the game's pack and materials
	add_library(dead_signal_android SHARED src/android/main.cpp)
	target_link_libraries(dead_signal_android PRIVATE dead_signal_game engine::networking_gns engine_android_host engine_desktop_renderer
		gameengine_native_app_glue android nativewindow log EGL GLESv3)
	gameengine_target_defaults(dead_signal_android)
	target_link_options(dead_signal_android PRIVATE "-u" "ANativeActivity_onCreate" "-Wl,-z,max-page-size=16384")
	set_target_properties(dead_signal_android PROPERTIES OUTPUT_NAME deadsignal FOLDER "Games/DeadSignal")
	if(EXISTS "${GAMEENGINE_HOST_BUILD_DIR}/bin/engine_editor.exe")
		gameengine_add_apk(dead_signal_apk NAME DeadSignal LABEL "Dead Signal" PACKAGE "com.gameengine.deadsignal"
			PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/project" LIBRARY dead_signal_android VERSION "0.1")
	endif()
endif()
