# THIRD_PARTY_NOTICES.txt for the player (Milestone 7, D5): the licence of each library whose code is in the player's
# program, read from the dependency tree, with the commit each is pinned at. Package Project puts it beside the game and
# adds the game's own credits after it. Run at build time (Engine/Player/CMakeLists.txt):
#
#   cmake -DRESOURCES=<GAMEENGINE_RESOURCES_DIR> -DLOCK=<cmake/DependencyLock.cmake> -DOUTPUT=<file> -P ThirdPartyNotices.cmake
#
# The list is what the Release player's link map showed on 2026-11-07, and meshoptimizer, linked since Milestone 12. ImGuizmo, ImGuiColorTextEdit, spdlog (with fmt)
# and getopt are in libraries the player links, but none of their code is in it, so they are not listed.
foreach(required RESOURCES LOCK OUTPUT)
	if(NOT ${required})
		message(FATAL_ERROR "ThirdPartyNotices.cmake needs -D${required}=...")
	endif()
endforeach()
include("${LOCK}")
function(pinned directory out)
	foreach(entry IN LISTS GAMEENGINE_DEPENDENCY_LOCK)
		string(REPLACE "|" ";" fields "${entry}")
		list(GET fields 0 name)
		if(name STREQUAL directory)
			list(GET fields 1 origin)
			list(GET fields 2 commit)
			string(SUBSTRING "${commit}" 0 12 short)
			string(REGEX REPLACE "^https://" "" origin "${origin}")
			set(${out} "${origin}, commit ${short}" PARENT_SCOPE)
			return()
		endif()
	endforeach()
	message(FATAL_ERROR "${directory} is not in ${LOCK}")
endfunction()
function(licence_text file out)
	if(NOT EXISTS "${file}")
		message(FATAL_ERROR "The licence ${file} is not there: the dependency tree has changed, and this list must follow it")
	endif()
	file(READ "${file}" text)
	string(REPLACE "\r\n" "\n" text "${text}")
	# Blank lines around it go, but not the spaces that centre its first line, as the Apache licence's does.
	string(REGEX REPLACE "^\n+" "" text "${text}")
	string(REGEX REPLACE "[ \t\n]+$" "" text "${text}")
	set(${out} "${text}" PARENT_SCOPE)
endfunction()

set(rule "================================================================================")
set(notices "THIRD-PARTY NOTICES

This game's program is built with the following libraries, which are used under the licences given below. Each entry
says what of the library the program contains and where its source comes from.

Visual Studio's C++ runtime (VCRUNTIME140.dll and the others of its DLLs beside the program) is Microsoft's, and is
distributed with the program as Visual Studio's licence allows for its redistributable files.
")
# Name | what of it is in the program | directory under RESOURCES, for its pinned commit | licence file, under RESOURCES
set(libraries
	"Filament|the renderer, its OpenGL backend, and the code compiled into the materials|filament|filament/LICENSE"
	"Zstandard (in Filament)|decompression, for Filament's materials|filament|filament/third_party/zstd/LICENSE"
	"robin-map (in Filament)|hash tables Filament uses|filament|filament/third_party/robin-map/LICENSE"
	"cgltf (from Filament's third_party)|reading glTF models|filament|filament/third_party/cgltf/LICENSE"
	"stb_image (from Filament's third_party)|decoding PNG, JPEG and HDR images, and writing PNG captures (stb_image_write, same licence)|filament|filament/third_party/stb/LICENSE"
	"meshoptimizer (from Filament's third_party)|making models' levels of detail|filament|filament/third_party/meshoptimizer/LICENSE"
	"GLFW|the window, the keyboard and the mouse|glfw|glfw/LICENSE.md"
	"Dear ImGui|the menus and the HUD|imgui|imgui/LICENSE.txt"
	"Box3D|physics|box3d|box3d/LICENSE"
	"ozz-animation|skeletal animation|ozz-animation|ozz-animation/LICENSE.md"
	"Lua|the scripting language|lua|lua/lua.h"
	"sol2|binding Lua to the engine|sol2|sol2/LICENSE.txt"
	"Flecs|the entity component system|flecs|flecs/LICENSE"
	"GLM|mathematics|glm|glm/copying.txt"
)
foreach(library IN LISTS libraries)
	string(REPLACE "|" ";" fields "${library}")
	list(GET fields 0 name)
	list(GET fields 1 what)
	list(GET fields 2 directory)
	list(GET fields 3 licence)
	pinned("${directory}" source)
	if(licence STREQUAL "lua/lua.h")
		# Lua has no licence file: its licence is the notice at the end of lua.h.
		file(READ "${RESOURCES}/${licence}" header)
		string(REPLACE "\r\n" "\n" header "${header}")
		set(last_words "SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.")
		string(LENGTH "${last_words}" last_length)
		string(FIND "${header}" "* Copyright (C) 1994" start)
		string(FIND "${header}" "${last_words}" end)
		if(start EQUAL -1 OR end EQUAL -1 OR end LESS start)
			message(FATAL_ERROR "The licence notice at the end of ${RESOURCES}/${licence} is not where it was")
		endif()
		math(EXPR length "${end} + ${last_length} - ${start}")
		string(SUBSTRING "${header}" ${start} ${length} text)
		string(REGEX REPLACE "\n\\* ?" "\n" text "${text}")
		string(REGEX REPLACE "^\\* ?" "" text "${text}")
		string(REGEX REPLACE "\n\n+" "\n\n" text "${text}")
	else()
		licence_text("${RESOURCES}/${licence}" text)
	endif()
	string(APPEND notices "\n${rule}\n${name}: ${what}\n${source}\n${rule}\n\n${text}\n")
endforeach()

# Written only when it changes, so what depends on it is not rebuilt for nothing. On Windows file(WRITE) gives it CRLF
# endings; Package Project writes the package's copy with LF, as it does its other text files.
set(existing "")
if(EXISTS "${OUTPUT}")
	file(READ "${OUTPUT}" existing)
endif()
if(NOT existing STREQUAL notices)
	file(WRITE "${OUTPUT}" "${notices}")
endif()
