cmake_minimum_required(VERSION 3.25)

project(GameEngine
	VERSION 0.1.0
	DESCRIPTION "Agent-first C++20 game engine"
	LANGUAGES C CXX
)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
	message(FATAL_ERROR "In-source builds are not supported. Use a preset: cmake --preset windows-msvc-debug")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Dynamic CRT (/MD, /MDd) to match engine::core. Any dependency that forces the static CRT must be overridden.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

# Floating point as written, everywhere: clang and GCC otherwise fuse a*b+c into one rounding on CPUs with FMA (every
# arm64 phone), so the same code gives different bits on a phone than on a PC, and C++ differs from the same sum in Lua.
# MSVC does not contract by default. Applies to dependencies too (physics, Lua), so a simulation matches across devices.
if(NOT MSVC)
	add_compile_options(-ffp-contract=off)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

option(GAMEENGINE_BUILD_TESTS "Build engine tests and register them with CTest" ON)
option(GAMEENGINE_WARNINGS_AS_ERRORS "Treat warnings in engine-owned targets as errors" OFF)
option(GAMEENGINE_WITH_PHYSICS "Build the Box3D physics subsystem" ON)
option(GAMEENGINE_WITH_ANIMATION "Build ozz-animation for skeletal animation (needs CMake 3.30)" ON)
option(GAMEENGINE_WITH_SCRIPTING "Build Lua and sol2 for scripts" ON)
option(GAMEENGINE_WITH_GNS "Build the GameNetworkingSockets transport (requires protobuf)" OFF)
option(GAMEENGINE_BUILD_EDITOR "Provide GLFW/ImGui targets and build Engine/Editor when present" ON)

include(GameEngineCompilerOptions)
include(GameEngineDependencies)
if(GAMEENGINE_BUILD_EDITOR)
	include(GameEngineEditorDependencies)
endif()

if(GAMEENGINE_BUILD_TESTS)
	enable_testing()
	include(GameEngineTesting)
endif()

# Codex-owned core. Included only once it exists on this branch.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Core/CMakeLists.txt")
	set(ENGINE_DEPENDENCY_ROOT "${GAMEENGINE_RESOURCES_DIR}" CACHE PATH "Dependency root consumed by engine::core" FORCE)
	add_subdirectory(Engine/Core)
endif()
# JSON and PNG for programs outside the engine (Milestone 10): the headless runner, then the MCP bridge.
if(TARGET engine::core)
	add_subdirectory(Engine/Remote)
endif()

# Include the render snapshot module in the combined build and CTest run.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/CMakeLists.txt")
    add_subdirectory(Engine/Renderer)
endif()

if(GAMEENGINE_WITH_PHYSICS)
	add_subdirectory(Engine/Physics)
endif()
# Runtime gameplay on top of the physics bridge; no editor, renderer or ImGui dependency.
if(TARGET engine::physics_scene)
	add_subdirectory(Engine/Gameplay)
endif()
# Claude-owned CPU asset pipeline; depends on engine::core for the shared Result type.
if(TARGET engine::core AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Assets/CMakeLists.txt")
	add_subdirectory(Engine/Assets)
endif()
# Hordes (Milestone 9): plain C++ with no dependency.
add_subdirectory(Engine/Horde)
# Particles on top of the asset types; nothing else.
if(TARGET engine::assets)
	add_subdirectory(Engine/Effects)
endif()
# Skeletal animation on top of the asset types and ozz.
if(TARGET engine::assets AND TARGET gameengine::ozz)
	add_subdirectory(Engine/Animation)
endif()
# Lua scripts on top of the asset types and package names.
if(TARGET engine::assets AND TARGET gameengine::sol2)
	add_subdirectory(Engine/Scripting)
endif()
# The game's runtime, shared by the editor's Play and the standalone player (Milestone 7).
if(TARGET engine::script_world AND TARGET engine::animation AND TARGET engine::effects AND TARGET engine::renderer)
	add_subdirectory(Engine/Runtime)
endif()
# Cooking and packaging a game, on top of the runtime (Milestone 7).
if(TARGET engine::runtime)
	add_subdirectory(Engine/Package)
endif()
foreach(module IN ITEMS Networking OnlineServices)
	if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/${module}/CMakeLists.txt")
		add_subdirectory(Engine/${module})
	endif()
endforeach()

# Codex-owned editor (contract C-6). Links gameengine::imgui / gameengine::glfw and the engine libraries.
if(GAMEENGINE_BUILD_EDITOR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Editor/CMakeLists.txt")
	add_subdirectory(Engine/Editor)
endif()
# The Android game host (Milestone 8): the scene renderer on OpenGL ES, and the NativeActivity that plays a packaged game.
if(ANDROID AND TARGET engine::package)
	add_subdirectory(Engine/Android)
endif()
# The standalone player (Milestone 7, D6), on the runtime and the editor's ImGui and desktop renderer targets.
if(TARGET engine_desktop_renderer AND TARGET engine::package)
	add_subdirectory(Engine/Player)
endif()

# Dead Signal, the Milestone 8 game: its rules everywhere networking builds, the game itself where a renderer does.
if(TARGET engine::networking)
	add_subdirectory(Games/DeadSignal)
endif()

# After Engine/Editor and Engine/Android, which add Filament.
gameengine_link_meshoptimizer()

if(GAMEENGINE_BUILD_TESTS)
	add_subdirectory(Tests)
endif()

message(STATUS "GameEngine ${PROJECT_VERSION}: physics=${GAMEENGINE_WITH_PHYSICS} animation=${GAMEENGINE_WITH_ANIMATION} scripting=${GAMEENGINE_WITH_SCRIPTING} gns=${GAMEENGINE_WITH_GNS} editor=${GAMEENGINE_BUILD_EDITOR} tests=${GAMEENGINE_BUILD_TESTS}")
