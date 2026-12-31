cmake_minimum_required(VERSION 3.25)
# Standalone entry point (cmake -S Engine/Editor): configure the root foundation build, which adds this
# directory back as a subdirectory with a different binary dir. (GameEngine_SOURCE_DIR cannot be the guard:
# project() caches it, so a re-configure would skip this branch.)
if(CMAKE_CURRENT_BINARY_DIR STREQUAL CMAKE_BINARY_DIR)
    project(GameEngineEditor LANGUAGES C CXX)
    # CTest reads CTestTestfile.cmake from the top binary dir, which only exists when testing is enabled here.
    enable_testing()
    if(NOT WIN32 OR NOT MSVC)
        message(FATAL_ERROR "The M2 desktop adapter currently supports Windows/MSVC only")
    endif()
    set(GAMEENGINE_RESOURCES_DIR "" CACHE PATH "Existing read-only dependency sources")
    set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Local staging" FORCE)
    set(GAMEENGINE_BUILD_EDITOR ON CACHE BOOL "" FORCE)
    add_subdirectory(../.. foundation)
    return()
endif()
if(NOT WIN32 OR NOT MSVC)
    message(STATUS "Engine/Editor skipped: the M2 desktop adapter currently supports Windows/MSVC only")
    return()
endif()
# Filament, ImGui's core, the materials and the renderer: shared with the Android game (Milestone 8).
include(GameEngineSceneRenderer)
gameengine_add_scene_renderer()
# GLFW comes from the root (cmake/GameEngineEditorDependencies.cmake) as the `glfw` target.
set(IMGUI_ROOT "${GAMEENGINE_RESOURCES_DIR}/imgui")
add_library(editor_imgui STATIC
    "${IMGUI_ROOT}/backends/imgui_impl_glfw.cpp"
    "${GAMEENGINE_RESOURCES_DIR}/box3d/extern/imguizmo/ImGuizmo.cpp"
    "${GAMEENGINE_RESOURCES_DIR}/ImGuiColorTextEdit/TextEditor.cpp") # The Script Editor's widget (Milestone 6).
target_include_directories(editor_imgui SYSTEM PUBLIC "${IMGUI_ROOT}" "${IMGUI_ROOT}/backends"
    "${GAMEENGINE_RESOURCES_DIR}/box3d/extern/imguizmo" "${GAMEENGINE_RESOURCES_DIR}/ImGuiColorTextEdit")
target_link_libraries(editor_imgui PUBLIC gameengine_imgui_core glfw)

add_library(engine_editor_session STATIC src/EditorSession.cpp src/EditorObjects.cpp src/InteractionView.cpp src/EditorCommands.cpp src/EditorPrefs.cpp src/PropertyTables.cpp src/CameraController.cpp src/FuzzyMatch.cpp src/HierarchyRows.cpp src/ScriptProfileView.cpp src/ScriptCheckView.cpp src/ScriptDebugView.cpp src/ConsoleRegistry.cpp src/Feedback.cpp src/GizmoEntry.cpp src/RecentProjects.cpp src/tick_fiber.cpp
    src/RemoteTools.cpp src/McpServer.cpp) # The MCP bridge's tools and pipe (Milestone 10).
target_include_directories(engine_editor_session PUBLIC include)
target_include_directories(engine_editor_session SYSTEM PRIVATE "${GAMEENGINE_RESOURCES_DIR}/glm")
# Play mode simulates physics, so the editor needs the physics bridge (GAMEENGINE_WITH_PHYSICS=ON).
if(NOT TARGET engine::physics_scene)
    message(FATAL_ERROR "Engine/Editor requires engine::physics_scene; configure with GAMEENGINE_WITH_PHYSICS=ON")
endif()
if(NOT TARGET engine::assets)
    message(FATAL_ERROR "Engine/Editor requires engine::assets")
endif()
# engine/renderer/ResourceRegistry.hpp is header-only, so the renderer library itself stays free of the asset module.
if(NOT TARGET engine::animation)
    message(FATAL_ERROR "Engine/Editor requires engine::animation; configure with GAMEENGINE_WITH_ANIMATION=ON")
endif()
if(NOT TARGET engine::runtime OR NOT TARGET engine::package)
    message(FATAL_ERROR "Engine/Editor requires engine::runtime and engine::package; configure with scripting and animation on")
endif()
# Package Project (Milestone 7) is engine::package's.
target_link_libraries(engine_editor_session PUBLIC engine::runtime engine::package engine::renderer engine::physics_scene engine::assets engine::gameplay engine::effects engine::animation engine::scripting engine::script_world engine::script_debug)
# The MCP bridge (Milestone 10): JSON, the tool table and the pipe; the guide's texts; game_state is the headless runner's state JSON.
target_link_libraries(engine_editor_session PUBLIC engine::remote engine::guide engine_player_core)
if(WIN32)
    target_link_libraries(engine_editor_session PRIVATE shell32 ole32) # The Recycle Bin (delete_scene); Documents (default_projects_folder).
endif()
# /bigobj: EditorSession.cpp has more sections than an object file holds without it when little is inlined (RelWithDebInfo, Debug).
target_compile_options(engine_editor_session PRIVATE /W4 /WX /permissive- /utf-8 /bigobj)
add_executable(engine_editor_tests tests/EditorTests.cpp)
target_link_libraries(engine_editor_tests PRIVATE engine_editor_session)
target_include_directories(engine_editor_tests SYSTEM PRIVATE "${GAMEENGINE_RESOURCES_DIR}/glm")
target_compile_options(engine_editor_tests PRIVATE /W4 /WX /permissive- /utf-8)
get_filename_component(ENGINE_TEST_SAMPLES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Samples" ABSOLUTE)
target_compile_definitions(engine_editor_tests PRIVATE ENGINE_TEST_SAMPLES_DIR="${ENGINE_TEST_SAMPLES_DIR}")
add_test(NAME engine.editor.acceptance COMMAND engine_editor_tests)
set_tests_properties(engine.editor.acceptance PROPERTIES TIMEOUT 300)
add_executable(engine_editor src/Main.cpp src/RenderTest.cpp
    src/ui/EditorUI.cpp src/ui/HierarchyPanel.cpp src/ui/InspectorPanel.cpp src/ui/LightingPanel.cpp
    src/ui/MaterialPanel.cpp src/ui/EffectPanel.cpp src/ui/ScriptPanel.cpp src/ui/AnimationPanel.cpp src/ui/HordePanel.cpp src/ui/InteractionsPanel.cpp src/ui/ScriptProfilePanel.cpp src/ui/ScriptDebugPanel.cpp src/ui/ViewportPanel.cpp src/ui/AssetPanel.cpp src/ui/CommandUI.cpp src/ui/FileDialog.cpp src/ui/WorkflowPanels.cpp src/ui/FeedbackPanels.cpp src/ui/ProjectPanel.cpp src/ui/PackagePanel.cpp src/ui/LauncherPanel.cpp)
# The HUD, the game's input and the run logs are the standalone player's too (Engine/Player, Milestone 7).
target_link_libraries(engine_editor PRIVATE engine_editor_session engine_desktop_renderer editor_imgui engine_play_frontend comdlg32)
target_include_directories(engine_editor SYSTEM PRIVATE "${GAMEENGINE_RESOURCES_DIR}/glm")
# Like the materials, the sample is found by an absolute path, so the editor runs from its build tree.
get_filename_component(ENGINE_SAMPLES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Samples" ABSOLUTE)
get_filename_component(ENGINE_TEMPLATES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Templates" ABSOLUTE)
target_compile_definitions(engine_editor PRIVATE ENGINE_TEMPLATES_DIR="${ENGINE_TEMPLATES_DIR}")
target_compile_definitions(engine_editor PRIVATE EDITOR_MATERIAL_DIR="${MATERIAL_DIR}" ENGINE_SAMPLES_DIR="${ENGINE_SAMPLES_DIR}"
    ENGINE_RESOURCES_DIR="${GAMEENGINE_RESOURCES_DIR}") # The render test draws a skinned model from the dependency tree when it is there.
target_compile_options(engine_editor PRIVATE /W4 /permissive- /utf-8)
option(ENGINE_EDITOR_GPU_TESTS "Register visible desktop GPU smoke test (requires interactive desktop)" OFF)
if(ENGINE_EDITOR_GPU_TESTS)
    add_test(NAME engine.editor.gpu COMMAND engine_editor --smoke)
    set_tests_properties(engine.editor.gpu PROPERTIES TIMEOUT 120 LABELS "gpu;desktop")
    add_test(NAME engine.editor.render COMMAND engine_editor --render-test "${CMAKE_CURRENT_BINARY_DIR}/render-test")
    set_tests_properties(engine.editor.render PROPERTIES TIMEOUT 240 LABELS "gpu;desktop")
endif()
