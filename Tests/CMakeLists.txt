add_library(engine_test_framework STATIC
	Framework/include/engine/test/test.h
	Framework/src/test_main.cpp
)
target_include_directories(engine_test_framework PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Framework/include")
gameengine_target_defaults(engine_test_framework)
set_target_properties(engine_test_framework PROPERTIES FOLDER "Tests")

if(GAMEENGINE_WITH_PHYSICS)
	gameengine_add_test_executable(physics_tests
		LABELS physics unit
		SOURCES Physics/physics_world_tests.cpp Physics/joint_tests.cpp
		LIBRARIES engine::physics)
endif()

# Real Box3D world against Codex's real Scene/CommandBus; no mocks.
if(TARGET engine::physics_scene)
	gameengine_add_test_executable(physics_scene_tests
		LABELS physics integration
		SOURCES Physics/scene_physics_tests.cpp Physics/ragdoll_scene_tests.cpp Physics/model_collider_tests.cpp
			Physics/instance_collision_tests.cpp
		LIBRARIES engine::physics_scene
		SERIAL_CASES a_tick_of_twenty_thousand_static_boxes_meets_its_time destroying_twenty_thousand_mesh_bodies_costs_their_number
			the_ground_plan_of_twenty_thousand_pieces_is_made_in_time
			twenty_thousand_pieces_collide_within_their_times)
endif()

# The game without a window: real Scene, CommandBus and Box3D, and the sample's real scene file.
if(TARGET engine::gameplay)
	gameengine_add_test_executable(gameplay_tests
		LABELS gameplay integration
		SOURCES Gameplay/gameplay_tests.cpp
		LIBRARIES engine::gameplay
		SERIAL_CASES a_horde_level_of_twenty_thousand_pieces_is_ready_in_time)
	target_compile_definitions(gameplay_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	# Milestone 6: the sample's scripted behaviors against the C++ ones, and its scripted vault.
	if(TARGET engine::script_world)
		target_sources(gameplay_tests PRIVATE Gameplay/scripted_behavior_tests.cpp)
		target_link_libraries(gameplay_tests PRIVATE engine::script_world)
	endif()
	# Milestone 10: the character mover on Box3D's mover queries, in levels built from scene commands.
	gameengine_add_test_executable(character_mover_tests
		LABELS gameplay physics integration
		SOURCES Gameplay/character_mover_tests.cpp
		LIBRARIES engine::gameplay)
	# Milestone 14, slice 2b: what characters do with things, step by step, and whatever interrupts it.
	gameengine_add_test_executable(interaction_tests
		LABELS gameplay physics integration
		SOURCES Gameplay/interaction_tests.cpp Gameplay/interaction_choice_tests.cpp Gameplay/interaction_hands_tests.cpp Gameplay/interaction_memory_tests.cpp Gameplay/interaction_event_tests.cpp Gameplay/interaction_reload_tests.cpp
		LIBRARIES engine::gameplay
		SERIAL_CASES three_hundred_things_cost_less_than_a_fifth_of_a_millisecond_a_tick choosing_among_three_hundred_things_costs_less_than_a_fifth_of_a_millisecond
			no_room_for_what_is_held_costs_less_than_a_fifth_of_a_millisecond_a_tick)
	# Milestone 10, slice 6: game-defined input (Game.project bindings, devices to actions and axes, a synthetic gamepad).
	if(TARGET engine::runtime)
		gameengine_add_test_executable(input_tests
			LABELS gameplay unit
			SOURCES Gameplay/input_tests.cpp
			LIBRARIES engine::gameplay engine::runtime)
		target_compile_definitions(input_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
		# Milestone 11, slice 10: the phone's touch controls on Windows (touch lines, layouts, fingers to an InputMap).
		gameengine_add_test_executable(touch_controls_tests
			LABELS gameplay unit
			SOURCES Gameplay/touch_controls_tests.cpp
			LIBRARIES engine::gameplay engine::runtime)
		target_compile_definitions(touch_controls_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\""
			"GAMEENGINE_TEST_TEMPLATES_DIR=\"${CMAKE_SOURCE_DIR}/Templates\"")
	endif()
	# Milestone 10: the third-person camera's orbit and spring arm in a level of walls and a low ceiling.
	gameengine_add_test_executable(third_person_camera_tests
		LABELS gameplay physics integration
		SOURCES Gameplay/third_person_camera_tests.cpp
		LIBRARIES engine::gameplay)
endif()

# ozz-animation as the engine builds it, and Engine/Animation on it.
if(TARGET engine::animation)
	gameengine_add_test_executable(animation_tests
		LABELS animation unit
		SOURCES Animation/ozz_smoke_tests.cpp Animation/animation_tests.cpp Animation/action_layer_tests.cpp
		LIBRARIES gameengine::ozz engine::animation)
	set(GAMEENGINE_TEST_MANNEQUIN "${PROJECT_SOURCE_DIR}/Templates/ThirdPerson/Project/Assets/models/Mannequin.glb")
	target_compile_definitions(animation_tests PRIVATE "GAMEENGINE_TEST_RESOURCES_DIR=\"${GAMEENGINE_RESOURCES_DIR}\""
		"GAMEENGINE_TEST_MANNEQUIN=\"${GAMEENGINE_TEST_MANNEQUIN}\"")
endif()

# Lua and sol2 as the engine builds them, and Engine/Scripting on them.
if(TARGET engine::scripting)
	gameengine_add_test_executable(scripting_tests
		LABELS scripting unit
		SOURCES Scripting/lua_smoke_tests.cpp Scripting/script_runtime_tests.cpp
		LIBRARIES gameengine::sol2 engine::scripting
		SERIAL_CASES a_runaway_script_is_stopped_even_if_it_catches_the_error the_default_budget_stops_a_loop_quickly
			a_pathological_pattern_is_stopped_like_a_loop unbounded_library_loops_are_stopped
			copies_comparisons_and_parsing_of_long_strings_are_stopped)
	# Milestone 13, trial 0b: Lua and sol2 on a Windows fiber, for the debugger still to be decided. No engine code.
	if(WIN32)
		gameengine_add_test_executable(fiber_trial_tests
			LABELS scripting unit
			SOURCES Scripting/fiber_trial_tests.cpp
			LIBRARIES gameengine::sol2)
	endif()
	# docs/lua/engine.lua, the LuaLS stubs, against the live bindings (Milestone 10): reads the source tree, so not on a device.
	if(NOT CMAKE_CROSSCOMPILING)
		gameengine_add_test_executable(script_stub_tests
			LABELS scripting unit
			SOURCES Scripting/script_stub_tests.cpp
			LIBRARIES engine::scripting engine::script_check engine::guide)
		target_compile_definitions(script_stub_tests PRIVATE "GAMEENGINE_TEST_LUA_STUBS=\"${CMAKE_SOURCE_DIR}/docs/lua/engine.lua\""
			"GAMEENGINE_TEST_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
		# The script checker (Milestone 13), against Lua's own compiler: reads the source tree and, where it is there, the
		# Lua team's test suite in resources/lua/testes.
		gameengine_add_test_executable(script_check_tests
			LABELS scripting unit
			SOURCES Scripting/script_check_tests.cpp
			LIBRARIES engine::script_check gameengine::sol2
			SERIAL_CASES a_script_is_checked_in_time)
		target_compile_definitions(script_check_tests PRIVATE "GAMEENGINE_TEST_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\""
			"GAMEENGINE_TEST_RESOURCES_DIR=\"${GAMEENGINE_RESOURCES_DIR}\"")
		# The programs that must not hold it.
		set(_players "")
		foreach(program engine_player dead_signal)
			if(TARGET ${program})
				string(APPEND _players "\"$<TARGET_FILE:${program}>\",")
				add_dependencies(script_check_tests ${program})
			endif()
		endforeach()
		target_compile_definitions(script_check_tests PRIVATE "GAMEENGINE_TEST_THIS_PROGRAM=\"$<TARGET_FILE:script_check_tests>\""
			"GAMEENGINE_TEST_PLAYERS=${_players}")
	endif()
endif()
# Scripts in a running world: the real scene, Box3D and game.
if(TARGET engine::script_world)
	gameengine_add_test_executable(script_world_tests
		LABELS scripting gameplay integration
		SOURCES Scripting/script_world_tests.cpp Scripting/script_interaction_tests.cpp
		LIBRARIES engine::script_world engine::script_debug)
	# The script debugger (Milestone 13): the runtime alone, and a running world.
	gameengine_add_test_executable(script_debug_tests
		LABELS scripting gameplay integration
		SOURCES Scripting/script_debug_tests.cpp
		LIBRARIES engine::script_world engine::script_debug gameengine::lua)
	if(NOT CMAKE_CROSSCOMPILING)
		# The programs that must not hold it, as for the checker above.
		foreach(program engine_player dead_signal)
			if(TARGET ${program})
				add_dependencies(script_debug_tests ${program})
			endif()
		endforeach()
		target_compile_definitions(script_debug_tests PRIVATE "GAMEENGINE_TEST_THIS_PROGRAM=\"$<TARGET_FILE:script_debug_tests>\""
			"GAMEENGINE_TEST_PLAYERS=${_players}")
	endif()
	# What scripts cost, without a window: a tool that prints times, not a test (Milestone 6, slice 6).
	add_executable(script_benchmark Performance/script_benchmark.cpp)
	target_link_libraries(script_benchmark PRIVATE engine::script_world engine::script_debug)
	gameengine_target_defaults(script_benchmark)
	target_compile_definitions(script_benchmark PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	set_target_properties(script_benchmark PROPERTIES FOLDER "Tests")
endif()

# The game's runtime without an editor (Milestone 7): the sample played from its folder, and project settings.
if(TARGET engine::runtime)
	gameengine_add_test_executable(runtime_tests
		LABELS runtime integration
		SOURCES Runtime/runtime_tests.cpp Runtime/vertex_animation_tests.cpp Runtime/interpolation_tests.cpp Runtime/graph_feed_tests.cpp
		LIBRARIES engine::runtime)
	target_compile_definitions(runtime_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"" "GAMEENGINE_TEMPLATES_DIR=\"${CMAKE_SOURCE_DIR}/Templates\"")
endif()
# What tests decode compressed textures with (Milestone 14, slice 6a): the Android Open Source Project's ASTC decoder, one file
# in Filament's checkout. No program that is shipped links it.
if(TARGET engine::package)
	set(_astc_decoder "${GAMEENGINE_RESOURCES_DIR}/filament/third_party/basisu/encoder/3rdparty")
	add_library(gameengine_texture_decoder STATIC "${_astc_decoder}/android_astc_decomp.cpp")
	target_include_directories(gameengine_texture_decoder SYSTEM PUBLIC "${_astc_decoder}")
	target_compile_options(gameengine_texture_decoder PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
	set_target_properties(gameengine_texture_decoder PROPERTIES FOLDER "ThirdParty")
endif()
# Cooking and packaging a game (Milestone 7). The package folder's tests use the player kit the build puts beside them.
if(TARGET engine::package)
	gameengine_add_test_executable(package_tests
		LABELS package integration
		SOURCES Package/package_tests.cpp Package/package_folder_tests.cpp Package/texture_cook_tests.cpp
		SERIAL_CASES stopping_does_not_wait_for_a_picture_to_be_done
		LIBRARIES engine::package engine::runtime engine::remote gameengine_texture_decoder)
	target_compile_definitions(package_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\""
		"GAMEENGINE_TEST_RESOURCES_DIR=\"${GAMEENGINE_RESOURCES_DIR}\"")
	if(TARGET player_kit)
		add_dependencies(package_tests player_kit)
		target_compile_definitions(package_tests PRIVATE GAMEENGINE_HAVE_PLAYER_KIT=1)
	endif()
	if(TARGET gameengine_texture_encoders)
		target_compile_definitions(package_tests PRIVATE GAMEENGINE_TEST_HAS_TEXTURE_ENCODERS=1)
		if(NOT CMAKE_CROSSCOMPILING)
			# The programs that must not hold an encoder.
			set(_players "")
			foreach(program engine_player dead_signal)
				if(TARGET ${program})
					string(APPEND _players "\"$<TARGET_FILE:${program}>\",")
					add_dependencies(package_tests ${program})
				endif()
			endforeach()
			target_compile_definitions(package_tests PRIVATE "GAMEENGINE_TEST_THIS_PROGRAM=\"$<TARGET_FILE:package_tests>\""
				"GAMEENGINE_TEST_PLAYERS=${_players}")
		endif()
		# What compressing costs and what it does to pictures: a tool that prints, not a test.
		add_executable(texture_cook_report Performance/texture_cook_report.cpp)
		target_link_libraries(texture_cook_report PRIVATE engine::package engine::runtime gameengine_texture_decoder)
		gameengine_target_defaults(texture_cook_report)
		set_target_properties(texture_cook_report PROPERTIES FOLDER "Tests")
	endif()
endif()
# The standalone player without its window (Milestone 7): its settings, its log, packs, and the screens and run.
if(TARGET engine_player_core)
	set(player_test_sources Player/player_tests.cpp)
	if(TARGET engine_player)
		list(APPEND player_test_sources Player/hidden_perf_run_tests.cpp) # Starts engine_player.exe --hidden (Milestone 12).
		set(player_gpu_cases GPU_CASES a_hidden_timed_run_draws_1080p_and_shows_no_window a_hidden_run_times_the_pictures_asked_for
			a_pack_for_phones_is_refused_where_it_would_be_drawn)
	endif()
	gameengine_add_test_executable(player_tests
		LABELS player integration
		SOURCES ${player_test_sources}
		LIBRARIES engine_player_core engine_play_hud engine::package
		${player_gpu_cases})
	if(TARGET engine_player)
		target_include_directories(player_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Remote")
		target_compile_definitions(player_tests PRIVATE "ENGINE_PLAYER_EXE=\"$<TARGET_FILE:engine_player>\"")
		add_dependencies(player_tests engine_player)
	endif()
	target_compile_definitions(player_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	# The headless runner in-process (Milestone 10, slice 1): the sample twice with recorded input, the input format.
	gameengine_add_test_executable(headless_tests
		LABELS player integration
		SOURCES Player/headless_tests.cpp
		LIBRARIES engine_player_core)
	target_compile_definitions(headless_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"" "GAMEENGINE_TESTS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\""
		"GAMEENGINE_DOCS_DIR=\"${CMAKE_SOURCE_DIR}/docs\"")
	if(MSVC)
		# Milestone 12: the three games' JSON against what an MSVC build gave before the milestone's changes. Only there:
		# another compiler and C library may round physics and trigonometry differently in the last digit.
		target_compile_definitions(headless_tests PRIVATE "GAMEENGINE_REFERENCE_JSON_DIR=\"${CMAKE_SOURCE_DIR}/docs/evidence/m12-baseline/reference_json\"")
	endif()
	# Script tests (Milestone 14, slice T1): the files' format, every check and mistake, and the tests the projects ship. The
	# package library is there to show that a pack holds none.
	if(TARGET engine::package)
		gameengine_add_test_executable(script_test_tests
			LABELS player scripting integration
			SOURCES Player/script_test_tests.cpp
			LIBRARIES engine_player_core engine::package)
		target_compile_definitions(script_test_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	endif()
	if(TARGET engine_player)
		add_test(NAME engine.player.script_test_command_line
			COMMAND "${CMAKE_COMMAND}" "-DPLAYER=$<TARGET_FILE:engine_player>" "-DPROJECT=${CMAKE_SOURCE_DIR}/Samples/PhysicsShooter"
				"-DFOLDER=${CMAKE_CURRENT_BINARY_DIR}/script-test-command-line" -P "${CMAKE_CURRENT_SOURCE_DIR}/Player/script_test_command_line_test.cmake")
		set_tests_properties(engine.player.script_test_command_line PROPERTIES TIMEOUT 120 LABELS "player;scripting;integration")
	endif()
	# The interaction proof against its gate (Milestone 14, slice 1c), on object files since slice 2c.
	if(TARGET engine_player)
		gameengine_add_test_executable(interaction_proof_tests
			LABELS player gameplay animation integration
			SOURCES Player/interaction_proof_tests.cpp
			LIBRARIES engine_player_core)
		target_compile_definitions(interaction_proof_tests PRIVATE "GAMEENGINE_PROOF_PROJECT=\"${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/interaction-proof\"")
		add_dependencies(interaction_proof_tests interaction_proof_project)
	endif()
	# How interactions look, on the proof's room and mannequin with object files (Milestone 14, slice 2b).
	if(TARGET engine_player)
		gameengine_add_test_executable(interaction_figure_tests
			LABELS player gameplay animation integration
			SOURCES Player/interaction_figure_tests.cpp
			LIBRARIES engine_player_core
			SERIAL_CASES what_two_figures_cost)
		target_compile_definitions(interaction_figure_tests PRIVATE "GAMEENGINE_PROOF_PROJECT=\"${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/interaction-proof\""
			"GAMEENGINE_MANNEQUIN_FILE=\"${CMAKE_SOURCE_DIR}/docs/evidence/m14-objects/Objects/mannequin.object\"")
		add_dependencies(interaction_figure_tests interaction_proof_project)
		foreach(program headless_tests script_test_tests) # They play the same room.
			if(TARGET ${program})
				target_compile_definitions(${program} PRIVATE "GAMEENGINE_PROOF_PROJECT=\"${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/interaction-proof\""
					"GAMEENGINE_MANNEQUIN_FILE=\"${CMAKE_SOURCE_DIR}/docs/evidence/m14-objects/Objects/mannequin.object\"")
				add_dependencies(${program} interaction_proof_project)
			endif()
		endforeach()
	endif()
	# engine_player --headless from a command line: the same JSON twice, from a file and from stdout, with and without
	# --capture (a window that is never shown), the PNG's header, and errors on stderr with a non-zero exit code.
	if(TARGET engine_player)
		add_test(NAME engine.player.headless_command_line
			COMMAND "${CMAKE_COMMAND}" "-DPLAYER=$<TARGET_FILE:engine_player>" "-DPROJECT=${CMAKE_SOURCE_DIR}/Samples/PhysicsShooter"
				"-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/Player/headless_input.txt" "-DFOLDER=${CMAKE_CURRENT_BINARY_DIR}/headless-command-line"
				-P "${CMAKE_CURRENT_SOURCE_DIR}/Player/headless_command_line_test.cmake")
		set_tests_properties(engine.player.headless_command_line PROPERTIES TIMEOUT 180 LABELS "player;integration;gpu") # --capture draws.
		add_test(NAME engine.player.interaction_proof_command_line
			COMMAND "${CMAKE_COMMAND}" "-DPLAYER=$<TARGET_FILE:engine_player>" "-DFOLDER=${CMAKE_CURRENT_BINARY_DIR}/interaction-proof-command-line"
				-P "${CMAKE_CURRENT_SOURCE_DIR}/Player/interaction_proof_command_line_test.cmake")
		set_tests_properties(engine.player.interaction_proof_command_line PROPERTIES TIMEOUT 120 LABELS "player;integration")
	endif()
endif()
# JSON and PNG for programs outside the engine (Milestone 10); PNGs are decoded again with the asset importer. From slice
# 2 the MCP bridge's JSON reader, JSON-RPC, tool table and pipe, and engine_mcp.exe run as a child with no window.
if(TARGET engine::remote AND TARGET engine::assets)
	set(remote_test_sources Remote/remote_tests.cpp)
	if(TARGET engine_mcp)
		list(APPEND remote_test_sources Remote/remote_mcp_tests.cpp)
	endif()
	gameengine_add_test_executable(remote_tests
		LABELS unit
		SOURCES ${remote_test_sources}
		LIBRARIES engine::remote engine::assets)
	if(TARGET engine_mcp)
		target_compile_definitions(remote_tests PRIVATE "ENGINE_MCP_EXE=\"$<TARGET_FILE:engine_mcp>\"")
		add_dependencies(remote_tests engine_mcp)
	endif()
endif()

if(TARGET engine::horde)
	gameengine_add_test_executable(horde_tests
		LABELS horde unit
		SOURCES Horde/horde_tests.cpp Horde/horde_navigation_tests.cpp
		LIBRARIES engine::horde
		SERIAL_CASES no_navigation_step_takes_two_milliseconds an_agent_costs_the_same_among_four_thousand
			a_level_of_twenty_thousand_pieces_is_built_in_time)
endif()

if(TARGET engine::effects)
	gameengine_add_test_executable(effects_tests
		LABELS effects unit
		SOURCES Effects/particle_tests.cpp
		LIBRARIES engine::effects)
endif()

if(TARGET engine::networking)
	gameengine_add_test_executable(networking_tests
		LABELS networking unit
		SOURCES
			Networking/serialization_tests.cpp
			Networking/loopback_transport_tests.cpp
			Networking/connection_manager_tests.cpp
			Networking/replication_tests.cpp
		LIBRARIES engine::networking)
endif()

# Dead Signal's rules, headless (Milestone 8, slice 4).
if(TARGET dead_signal_net)
	gameengine_add_test_executable(dead_signal_tests
		LABELS dead_signal unit
		SOURCES DeadSignal/sim_tests.cpp DeadSignal/session_tests.cpp
		LIBRARIES dead_signal_net)
endif()

# Real UDP on 127.0.0.1 through GameNetworkingSockets. Serial: each test opens real sockets.
if(TARGET engine::networking_gns)
	gameengine_add_test_executable(networking_gns_tests
		LABELS networking gns
		SOURCES Networking/gns_transport_tests.cpp Networking/replication_gns_tests.cpp
		LIBRARIES engine::networking_gns)
endif()

# The editor's foundation without a window. The editor builds on Windows/MSVC only, so its session library may not exist.
if(TARGET engine_editor_session)
	gameengine_add_test_executable(editor_ux_tests
		LABELS editor unit
		SOURCES Editor/editor_ux_tests.cpp
		LIBRARIES engine_editor_session
		SERIAL_CASES editing_twenty_thousand_pieces_meets_its_times structural_edits_of_twenty_thousand_pieces_meet_their_times
			opening_and_saving_twenty_thousand_pieces_meets_its_times)
	target_compile_definitions(editor_ux_tests PRIVATE "GAMEENGINE_TEST_DOCS_DIR=\"${CMAKE_SOURCE_DIR}/docs\"")
	gameengine_add_test_executable(editor_viewport_tests
		LABELS editor unit
		SOURCES Editor/editor_viewport_tests.cpp
		LIBRARIES engine_editor_session)
	target_compile_definitions(editor_viewport_tests PRIVATE "GAMEENGINE_TEST_ASSETS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/Assets\"")
	# Interactive objects (Milestone 14, slice 5a), on the interaction proof's room.
	if(TARGET interaction_proof_project)
		gameengine_add_test_executable(editor_interaction_tests
			TIMEOUT 300
			LABELS editor gameplay unit
			SOURCES Editor/editor_interaction_tests.cpp
			LIBRARIES engine_editor_session
			GPU_CASES a_chair_is_made_and_fitted_by_clicks_in_the_hidden_editor)
		target_compile_definitions(editor_interaction_tests PRIVATE "GAMEENGINE_PROOF_PROJECT=\"${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/interaction-proof\"")
		add_dependencies(editor_interaction_tests interaction_proof_project)
		target_include_directories(editor_interaction_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Remote")
		if(TARGET engine_editor)
			target_compile_definitions(editor_interaction_tests PRIVATE "ENGINE_EDITOR_EXE=\"$<TARGET_FILE:engine_editor>\"")
			add_dependencies(editor_interaction_tests engine_editor)
		endif()
	endif()
	gameengine_add_test_executable(editor_instances_tests
		LABELS editor unit
		SOURCES Editor/editor_instances_tests.cpp
		LIBRARIES engine_editor_session
		SERIAL_CASES an_instance_of_twenty_thousand_is_dragged_within_its_time)
	gameengine_add_test_executable(editor_workflow_tests
		LABELS editor unit
		SOURCES Editor/editor_workflow_tests.cpp
		LIBRARIES engine_editor_session)
	gameengine_add_test_executable(editor_feedback_tests
		LABELS editor unit
		SOURCES Editor/editor_feedback_tests.cpp
		LIBRARIES engine_editor_session)
	target_include_directories(editor_feedback_tests SYSTEM PRIVATE "${GAMEENGINE_RESOURCES_DIR}/glm")
	gameengine_add_test_executable(editor_panels_tests
		LABELS editor unit
		SOURCES Editor/editor_panels_tests.cpp
		LIBRARIES engine_editor_session)
	gameengine_add_test_executable(editor_effects_tests
		LABELS editor effects unit
		SOURCES Editor/editor_effects_tests.cpp
		LIBRARIES engine_editor_session)
	gameengine_add_test_executable(editor_animation_tests
		LABELS editor animation unit
		SOURCES Editor/editor_animation_tests.cpp
		LIBRARIES engine_editor_session)
	gameengine_add_test_executable(editor_ragdoll_tests
		LABELS editor physics unit
		SOURCES Editor/editor_ragdoll_tests.cpp
		LIBRARIES engine_editor_session)
	target_compile_definitions(editor_ragdoll_tests PRIVATE "GAMEENGINE_TEST_RESOURCES_DIR=\"${GAMEENGINE_RESOURCES_DIR}\"")
	target_include_directories(editor_ragdoll_tests SYSTEM PRIVATE "${GAMEENGINE_RESOURCES_DIR}/glm")
	gameengine_add_test_executable(editor_asset_path_tests
		LABELS editor assets unit
		SOURCES Editor/editor_asset_path_tests.cpp
		LIBRARIES engine_editor_session)
	gameengine_add_test_executable(editor_script_tests
		LABELS editor scripting unit
		SOURCES Editor/editor_script_tests.cpp
		LIBRARIES engine_editor_session
		SERIAL_CASES the_script_performance_panel_makes_its_rows_in_time)
	target_compile_definitions(editor_script_tests PRIVATE "GAMEENGINE_TEST_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
	# Stopping a run in a script (Milestone 13, slice 3c); the last two cases start the real editor with --hidden.
	gameengine_add_test_executable(editor_debug_tests
		TIMEOUT 180
		LABELS editor scripting integration
		SOURCES Editor/editor_debug_tests.cpp
		LIBRARIES engine_editor_session
		SERIAL_CASES time_stopped_is_in_no_measurement
		GPU_CASES a_hidden_editor_closed_while_stopped_ends_cleanly a_debugging_session_by_clicks_and_keys_keeps_unsaved_text)
	target_include_directories(editor_debug_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Remote")
	target_compile_definitions(editor_debug_tests PRIVATE "GAMEENGINE_TEST_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	if(TARGET engine_editor)
		target_compile_definitions(editor_debug_tests PRIVATE "ENGINE_EDITOR_EXE=\"$<TARGET_FILE:engine_editor>\"")
		add_dependencies(editor_debug_tests engine_editor)
	endif()
	# The MCP bridge's editor end (Milestone 10, slices 2 and 3): every tool on the sample's scenes with no window, the
	# pipe and discovery file, engine_mcp.exe talking to it end to end, and to the real editor started with --hidden.
	if(TARGET engine_mcp)
		# 180 s: relay_drives_a_hidden_editor_end_to_end waits up to 90 s for the editor and 120 s for the relay (Milestone 11).
		gameengine_add_test_executable(editor_remote_tests
			TIMEOUT 180
			LABELS editor integration
			SOURCES Editor/editor_remote_tests.cpp Editor/editor_remote_interaction_tests.cpp
			LIBRARIES engine_editor_session
			SERIAL_CASES a_page_of_twenty_thousand_entities_meets_its_time scripts_leave_under_a_tenth_of_their_time_unexplained
			GPU_CASES relay_drives_a_hidden_editor_end_to_end an_agent_debugs_a_script_in_a_hidden_editor
				the_users_breakpoint_reached_by_an_agents_step_opens_the_debugger previews_and_the_hud_are_seen_through_a_hidden_editor)
		target_include_directories(editor_remote_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Remote")
		target_compile_definitions(editor_remote_tests PRIVATE "GAMEENGINE_TEST_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\""
			"ENGINE_MCP_EXE=\"$<TARGET_FILE:engine_mcp>\"" "GAMEENGINE_PROOF_PROJECT=\"${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/interaction-proof\"")
		add_dependencies(editor_remote_tests engine_mcp interaction_proof_project)
		if(TARGET engine_editor)
			target_compile_definitions(editor_remote_tests PRIVATE "ENGINE_EDITOR_EXE=\"$<TARGET_FILE:engine_editor>\"")
			add_dependencies(editor_remote_tests engine_editor)
		endif()
	endif()
	# Engine limits fixed before Milestone 12 (docs/evidence/m12-limits/LIMITS.md, issues 1 and 2): hierarchies of any
	# depth headless, and the real editor started with --hidden on a deep chain and on 2,400 animated Mannequins.
	gameengine_add_test_executable(editor_limits_tests
		TIMEOUT 600
		LABELS editor integration
		SOURCES Editor/editor_limits_tests.cpp
		LIBRARIES engine_editor_session
		GPU_CASES the_hidden_editor_draws_a_hierarchy_5000_deep a_timed_editing_run_drags_and_times_the_panels
			a_timed_run_records_script_costs_only_when_asked the_hidden_editor_lists_a_scripts_findings_and_package_prints_them
			the_hidden_editor_draws_a_deep_chain_in_folders_nested_deep the_hidden_editor_draws_only_the_rows_in_sight
			the_hidden_editor_scrolls_its_hierarchy_to_a_far_row_being_renamed the_hidden_editor_says_when_far_colliders_are_left_out
			the_hidden_editor_draws_2400_animated_mannequins)
	target_include_directories(editor_limits_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Remote")
	target_compile_definitions(editor_limits_tests PRIVATE "GAMEENGINE_TEST_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	if(TARGET engine_editor)
		target_compile_definitions(editor_limits_tests PRIVATE "ENGINE_EDITOR_EXE=\"$<TARGET_FILE:engine_editor>\"")
		add_dependencies(editor_limits_tests engine_editor)
	endif()
	gameengine_add_test_executable(editor_shooter_tests
		LABELS editor gameplay unit
		SOURCES Editor/editor_shooter_tests.cpp
		LIBRARIES engine_editor_session)
	target_compile_definitions(editor_shooter_tests PRIVATE "GAMEENGINE_TEST_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	# project_starter_tests.cpp (Milestone 14, slice T2) runs the commands of a new project's AGENTS.md as they stand there, and
	# engine_mcp and a hidden editor as its .mcp.json and guide start them.
	set(template_gpu_cases "")
	if(TARGET player_kit AND TARGET engine_editor AND TARGET engine_mcp) # Only then are the programs started.
		set(template_gpu_cases GPU_CASES a_blank_project_s_guide_works_as_written a_physics_shooter_project_s_guide_works_as_written
			a_horde_project_s_guide_works_as_written a_third_person_project_s_guide_works_as_written
			a_script_put_on_by_hand_plays_and_the_guide_s_check_shows_its_mistakes
			a_new_project_s_mcp_json_reaches_the_editor_its_guide_starts)
	endif()
	gameengine_add_test_executable(project_template_tests
		TIMEOUT 180
		LABELS editor unit
		SOURCES Editor/project_template_tests.cpp Editor/project_starter_tests.cpp Editor/room_template_tests.cpp
		LIBRARIES engine_editor_session engine_play_hud
		${template_gpu_cases})
	target_include_directories(project_template_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Remote")
	target_compile_definitions(project_template_tests PRIVATE "GAMEENGINE_TEST_TEMPLATES_DIR=\"${CMAKE_SOURCE_DIR}/Templates\""
		"GAMEENGINE_TEST_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
	if(TARGET player_kit)
		add_dependencies(project_template_tests player_kit)
		target_compile_definitions(project_template_tests PRIVATE GAMEENGINE_HAVE_PLAYER_KIT=1)
		if(TARGET engine_editor AND TARGET engine_mcp)
			add_dependencies(project_template_tests engine_editor engine_mcp)
			target_compile_definitions(project_template_tests PRIVATE GAMEENGINE_HAVE_PROGRAMS=1)
		endif()
	endif()
	# Everything the MCP tool `guide` answers (Milestone 14, slice T3): its names against what exists, its examples run, through
	# engine_mcp and a hidden editor where they are calls.
	if(TARGET player_kit AND TARGET engine_editor AND TARGET engine_mcp)
		gameengine_add_test_executable(agent_guide_tests
			TIMEOUT 180
			LABELS editor scripting unit
			SOURCES Editor/agent_guide_tests.cpp
			LIBRARIES engine_editor_session engine::guide
			GPU_CASES one_call_of_every_tool_works_as_the_guide_shows_it the_topics_examples_work_as_written)
		target_include_directories(agent_guide_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Remote")
		target_compile_definitions(agent_guide_tests PRIVATE "GAMEENGINE_TEST_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
		add_dependencies(agent_guide_tests player_kit engine_editor engine_mcp)
	endif()
	gameengine_add_test_executable(editor_scene_file_tests
		LABELS editor unit
		SOURCES Editor/editor_scene_file_tests.cpp
		LIBRARIES engine_editor_session)
	gameengine_add_test_executable(editor_package_tests
		LABELS editor unit
		SOURCES Editor/editor_package_tests.cpp
		LIBRARIES engine_editor_session)
	target_compile_definitions(editor_package_tests PRIVATE "GAMEENGINE_TEST_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	if(TARGET player_kit)
		add_dependencies(editor_package_tests player_kit)
		target_compile_definitions(editor_package_tests PRIVATE GAMEENGINE_HAVE_PLAYER_KIT=1)
	endif()
	# engine_editor --package <project> <folder>: the sample packaged from a command line, twice into one folder, and
	# refused for a folder with someone's files in it (Milestone 7, slice 4).
	if(TARGET engine_editor AND TARGET player_kit)
		add_test(NAME engine.editor.package_command_line
			COMMAND "${CMAKE_COMMAND}" "-DEDITOR=$<TARGET_FILE:engine_editor>" "-DPROJECT=${CMAKE_SOURCE_DIR}/Samples/PhysicsShooter"
				"-DFOLDER=${CMAKE_CURRENT_BINARY_DIR}/package-command-line" -P "${CMAKE_CURRENT_SOURCE_DIR}/Editor/package_command_line_test.cmake")
		set_tests_properties(engine.editor.package_command_line PROPERTIES TIMEOUT 120 LABELS "editor;package;integration")
	endif()
	target_compile_definitions(editor_panels_tests PRIVATE "GAMEENGINE_TEST_ASSETS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/Assets\"")
	# The same run in the editor's Play and in the player, scene loads included (Milestone 7, slice 5): both hosts, the
	# cook and the pack.
	if(TARGET engine_player_core AND TARGET engine::package)
		gameengine_add_test_executable(play_parity_tests
			LABELS editor player integration
			SOURCES Integration/play_parity_tests.cpp
			LIBRARIES engine_editor_session engine_player_core engine::package)
		target_compile_definitions(play_parity_tests PRIVATE "GAMEENGINE_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
		if(TARGET engine_player) # Things used in both hosts (Milestone 14, slice 2b), in the interaction proof's room.
			target_compile_definitions(play_parity_tests PRIVATE "GAMEENGINE_PROOF_PROJECT=\"${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/interaction-proof\""
				"GAMEENGINE_MANNEQUIN_FILE=\"${CMAKE_SOURCE_DIR}/docs/evidence/m14-objects/Objects/mannequin.object\"")
			add_dependencies(play_parity_tests interaction_proof_project)
		endif()
	endif()
endif()

# Instance sets through the real renderer, in a window that is never shown (Milestone 12, slice 2b).
if(WIN32 AND TARGET engine_desktop_renderer)
	gameengine_add_test_executable(instanced_drawing_tests
		LABELS renderer integration
		SOURCES Renderer/instanced_drawing_tests.cpp Renderer/packed_texture_tests.cpp
		LIBRARIES engine_desktop_renderer engine::assets gameengine_imgui_core
		GPU_CASES ALL)
	if(TARGET engine_play_hud) # What a phone shows when its game cannot start.
		target_link_libraries(instanced_drawing_tests PRIVATE engine_play_hud)
		target_compile_definitions(instanced_drawing_tests PRIVATE GAMEENGINE_TEST_HAS_PLAY_HUD=1)
	endif()
	if(TARGET engine::package AND TARGET gameengine_texture_encoders) # Compressed textures (Milestone 14, slice 6b).
		target_link_libraries(instanced_drawing_tests PRIVATE engine::package engine::remote)
		target_compile_definitions(instanced_drawing_tests PRIVATE GAMEENGINE_TEST_HAS_TEXTURE_ENCODERS=1)
	endif()
	target_include_directories(instanced_drawing_tests SYSTEM PRIVATE "${ENGINE_DEPENDENCY_ROOT}/glm")
	target_compile_definitions(instanced_drawing_tests PRIVATE "GAMEENGINE_TEST_MATERIALS_DIR=\"${CMAKE_BINARY_DIR}/Engine/Editor/materials\""
		"GAMEENGINE_TEST_MODELS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/Renderer/models\"")
	# Not a test: pictures of hands on grips and mirrored clips, for somebody to look at (Milestone 14, slice 1b).
	if(TARGET engine::animation AND TARGET engine::remote)
		add_executable(action_stills Renderer/action_stills.cpp)
		target_link_libraries(action_stills PRIVATE engine_desktop_renderer engine::animation engine::remote gameengine_imgui_core)
		target_include_directories(action_stills SYSTEM PRIVATE "${ENGINE_DEPENDENCY_ROOT}/glm")
		target_compile_definitions(action_stills PRIVATE "GAMEENGINE_TEST_MATERIALS_DIR=\"${CMAKE_BINARY_DIR}/Engine/Editor/materials\""
			"GAMEENGINE_TEST_MANNEQUIN=\"${GAMEENGINE_TEST_MANNEQUIN}\"")
		gameengine_target_defaults(action_stills)
		set_target_properties(action_stills PROPERTIES FOLDER "Tests")
	endif()
	# Not a test either: pictures of the interaction proof as it plays (slice 1c).
	if(TARGET engine_player_core)
		add_executable(proof_stills Renderer/proof_stills.cpp)
		target_link_libraries(proof_stills PRIVATE engine_desktop_renderer engine_player_core engine::remote gameengine_imgui_core)
		target_include_directories(proof_stills SYSTEM PRIVATE "${ENGINE_DEPENDENCY_ROOT}/glm")
		target_compile_definitions(proof_stills PRIVATE "GAMEENGINE_TEST_MATERIALS_DIR=\"${CMAKE_BINARY_DIR}/Engine/Editor/materials\"")
		gameengine_target_defaults(proof_stills)
		set_target_properties(proof_stills PROPERTIES FOLDER "Tests")
		add_dependencies(proof_stills interaction_proof_project)
	endif()
endif()

if(TARGET engine::online_services)
	gameengine_add_test_executable(online_services_tests
		LABELS online unit
		SOURCES OnlineServices/null_online_service_tests.cpp
		LIBRARIES engine::online_services)
endif()

if(TARGET engine::assets)
	gameengine_add_test_executable(asset_tests
		LABELS assets unit
		SOURCES Assets/asset_tests.cpp Assets/skin_tests.cpp Assets/virtual_path_tests.cpp Assets/content_pack_tests.cpp
			Assets/mesh_level_tests.cpp Assets/block_texture_tests.cpp Assets/packed_texture_tests.cpp
		LIBRARIES engine::assets
		SERIAL_CASES levels_of_long_slanting_triangles_are_made_in_time)
	# Fixtures are read in place from the source tree; mutating cases copy them to the working directory.
	target_compile_definitions(asset_tests PRIVATE "GAMEENGINE_TEST_ASSETS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/Assets\""
		"GAMEENGINE_TEST_RESOURCES_DIR=\"${GAMEENGINE_RESOURCES_DIR}\"" "GAMEENGINE_TEST_SAMPLES_DIR=\"${CMAKE_SOURCE_DIR}/Samples\"")
	# Object files (Milestone 14, slice 2a); its examples are in docs/evidence/m14-objects/Objects.
	gameengine_add_test_executable(object_file_tests
		LABELS assets unit
		SOURCES Assets/object_file_tests.cpp
		LIBRARIES engine::assets
		SERIAL_CASES five_hundred_object_files_are_read_in_time)
	target_compile_definitions(object_file_tests PRIVATE "GAMEENGINE_TEST_ASSETS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/Assets\"")
endif()

if(TARGET engine::physics_scene AND TARGET engine::assets AND TARGET engine::renderer)
	gameengine_add_test_executable(systems_smoke_tests
		LABELS integration smoke
		SOURCES Integration/systems_smoke_tests.cpp
		LIBRARIES engine::physics_scene engine::assets engine::renderer)
	target_compile_definitions(systems_smoke_tests PRIVATE "GAMEENGINE_TEST_ASSETS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/Assets\"")
endif()

# Headless: links GLFW and runs ImGui through its null backend. Not a GUI test.
if(TARGET gameengine::imgui)
	# ImGui's null platform/renderer backend: third-party code, so it keeps its own flags (no engine warnings).
	add_library(gameengine_imgui_null STATIC EXCLUDE_FROM_ALL "${GAMEENGINE_IMGUI_DIR}/backends/imgui_impl_null.cpp")
	target_link_libraries(gameengine_imgui_null PUBLIC gameengine::imgui)
	set_target_properties(gameengine_imgui_null PROPERTIES FOLDER "ThirdParty")
	gameengine_add_test_executable(editor_dependency_smoke
		LABELS editor smoke
		SOURCES Editor/editor_dependency_smoke.cpp
		LIBRARIES gameengine_imgui_null gameengine::imgui_text_edit)
endif()
