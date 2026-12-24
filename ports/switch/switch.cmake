# Name:        switch.cmake
# Description: the Nintendo Switch build (devkitPro's toolchain): the console game alone, as the pieces of its
#              .nsp (the NSO, main.npdm, the NACP and the icon) and, where the assets pack is, as OutRunners.nro
# Version:     0.1.4
# Created:     30-10-2026
# Modified:    23-12-2026
# Author:      Sebastian Toyos
#
# Included by CMakeLists.txt when the toolchain is the Switch's (aarch64-none-elf-cmake), as SegaSonic's port
# does. The game is the same console build as on a computer, with SDL 3 for the Switch (below: devkitPro's own
# branch of it), its picture fixed and WIDE (ORUNNERS_HANDHELD, ORUNNERS_SCREEN_WIDE), its controls put where the
# player wants them on OPTIONS > CONTROLS, with the Switch's letters (ORUNNERS_CONTROLS_PAGE: issues 68 and 72), 2
# PLAYERS side by side with a second controller (ORUNNERS_TWO_PLAYERS), three or four in four quarters of the screen
# with theirs (ORUNNERS_FOUR_PLAYERS) and no EXIT in its menu (ORUNNERS_SYSTEM_EXIT:
# HOME leaves it). The Switch makes nothing from the ROM set: the game reads its assets pack from its own romfs,
# which a computer fills with the player's (the .nsp, made there with the player's keys; or, where the build has
# the pack beside the executables, build/bin/outrunners.assets, the .nro for the Homebrew Menu, the player's own
# and never shared).

target_compile_definitions(orunners_game_console PUBLIC ORUNNERS_HANDHELD ORUNNERS_SCREEN_WIDE ORUNNERS_TWO_PLAYERS
	ORUNNERS_SYSTEM_EXIT ORUNNERS_CONTROLS_PAGE ORUNNERS_FOUR_PLAYERS)

# Three or four players (ORUNNERS_FOUR_PLAYERS: issue 35): the second machine, the game's libraries a second time in
# the one program (ports/sdl/second_machine.h). Its copy of them is joined into one object, whose names are made its
# own but for second_machine_open; what it takes from outside (the C library, libnx, arcade-lan) is the program's
add_library(orunners_second_objects OBJECT ports/sdl/second_machine.c)
target_link_libraries(orunners_second_objects PRIVATE orunners_game_console orunners_sound)
set(ORUNNERS_SECOND_MACHINE ${CMAKE_BINARY_DIR}/second_machine.o)
add_custom_command(OUTPUT ${ORUNNERS_SECOND_MACHINE}
	COMMAND ${CMAKE_C_COMPILER} -r -nostdlib -o ${CMAKE_BINARY_DIR}/second_machine_joined.o
		$<TARGET_OBJECTS:orunners_second_objects> -Wl,--start-group $<TARGET_FILE:orunners_game_console>
		$<TARGET_FILE:orunners_sound> $<TARGET_FILE:s32runtime> -Wl,--end-group
	COMMAND ${CMAKE_OBJCOPY} --keep-global-symbol=second_machine_open ${CMAKE_BINARY_DIR}/second_machine_joined.o
		${ORUNNERS_SECOND_MACHINE}
	DEPENDS orunners_second_objects $<TARGET_OBJECTS:orunners_second_objects> orunners_game_console orunners_sound s32runtime
	COMMENT "The second machine: the game's libraries with names of their own"
	VERBATIM COMMAND_EXPAND_LISTS)

# SDL 3 for the Switch (Sebas, 19-11-2026: "Probar SDL3 en Switch"; issue 47). SDL's own Switch port is for those
# under Nintendo's NDA (its docs/README-switch.md), and devkitPro has no package of SDL 3 yet (its portlibs have
# switch-sdl2 alone): SDL is built here from devkitPro's own branch of it (github.com/devkitPro/SDL, switch-sdl-3.4:
# SDL 3.4.0 with libnx's video, sound and controllers; not released, its maintainer: "a couple of tests failing"),
# the commit below by its archive's hash (the one in build/downloads/sdl3-switch-archive where it is there), into
# the game, as TMNT's port has it. A package of devkitPro's (switch-sdl3) is taken instead once there is one
find_package(SDL3 CONFIG QUIET)
if(TARGET SDL3::SDL3)
	set(ORUNNERS_SWITCH_SDL SDL3::SDL3)
else()
	set(ORUNNERS_SWITCH_SDL_COMMIT c329016c0e338ab4397ad930f83330c9fe058348)
	set(ORUNNERS_SWITCH_SDL_SHA256 6047e4787f105ab4a0c6293ee3090ce5d1ebad112fcbe2a3e5a8874b0cc6f709)
	set(ORUNNERS_SWITCH_SDL_URL https://github.com/devkitPro/SDL/archive/${ORUNNERS_SWITCH_SDL_COMMIT}.tar.gz)
	if(EXISTS ${CMAKE_SOURCE_DIR}/build/downloads/sdl3-switch-archive/${ORUNNERS_SWITCH_SDL_COMMIT}.tar.gz)
		set(ORUNNERS_SWITCH_SDL_URL
			${CMAKE_SOURCE_DIR}/build/downloads/sdl3-switch-archive/${ORUNNERS_SWITCH_SDL_COMMIT}.tar.gz)
	endif()
	include(FetchContent)
	FetchContent_Declare(SDL3 URL ${ORUNNERS_SWITCH_SDL_URL} URL_HASH SHA256=${ORUNNERS_SWITCH_SDL_SHA256})
	set(SDL_SHARED OFF CACHE BOOL "" FORCE)
	set(SDL_STATIC ON CACHE BOOL "" FORCE)
	set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
	# On Windows devkitPro's CMake is MSYS2's, which writes SDL's precompiled header with a /d/... path in it, and
	# devkitPro's compiler, a Windows program, does not find it. There SDL's sources get SDL_internal.h included
	# first by the compiler's own option instead (the Switch's files of SDL count on it: without it they are empty)
	if(CMAKE_HOST_SYSTEM_NAME MATCHES "MSYS|CYGWIN|MINGW")
		set(CMAKE_DISABLE_PRECOMPILE_HEADERS ON)
	endif()
	FetchContent_MakeAvailable(SDL3)
	if(CMAKE_DISABLE_PRECOMPILE_HEADERS)
		target_compile_options(SDL3-static PRIVATE -include SDL_internal.h)
	endif()
	set(ORUNNERS_SWITCH_SDL SDL3::SDL3-static)
endif()

add_executable(OutRunners ports/sdl/main.c ports/sdl/gl_present.c ports/sdl/gl_mixer.c ports/sdl/forces.c ports/sdl/controls.c
	ports/sdl/kept_files.c ports/sdl/four_players.c ${ORUNNERS_SECOND_MACHINE})
set_source_files_properties(${ORUNNERS_SECOND_MACHINE} PROPERTIES EXTERNAL_OBJECT ON GENERATED ON)
target_link_libraries(OutRunners PRIVATE orunners_game_console orunners_sound ${ORUNNERS_SWITCH_SDL})
# a check's build, on an emulator: its game controllers played from tests/pads.txt in the game's folder
# (ports/sdl/test_pads.c; the same check on Windows: CMakeLists.txt)
option(ORUNNERS_FOUR_TEST "Build OutRunners with its players' controllers played from a file" OFF)
if(ORUNNERS_FOUR_TEST)
	target_sources(OutRunners PRIVATE ports/sdl/test_pads.c)
	target_compile_definitions(OutRunners PRIVATE ORUNNERS_FOUR_TEST)
endif()
set_target_properties(OutRunners PROPERTIES SUFFIX ".elf")

# devkitPro's tools: the NACP (the title's name, author and version), the NSO, main.npdm and the .nro
set(ORUNNERS_SWITCH_TOOLS $ENV{DEVKITPRO}/tools/bin)
find_program(ORUNNERS_NACPTOOL nacptool HINTS ${ORUNNERS_SWITCH_TOOLS} REQUIRED)
find_program(ORUNNERS_ELF2NSO elf2nso HINTS ${ORUNNERS_SWITCH_TOOLS} REQUIRED)
find_program(ORUNNERS_NPDMTOOL npdmtool HINTS ${ORUNNERS_SWITCH_TOOLS} REQUIRED)
find_program(ORUNNERS_ELF2NRO elf2nro HINTS ${ORUNNERS_SWITCH_TOOLS} REQUIRED)

set(ORUNNERS_SWITCH_TITLE_ID 05005e6a4f520000)    # (homebrew's range; the .nsp's title; nacptool takes it with no 0x)
set(ORUNNERS_SWITCH_VERSION ${PROJECT_VERSION})
set(ORUNNERS_SWITCH_OUT ${ORUNNERS_BIN_DIR}/switch)
# the HOME menu's icon, 256 x 256: the player's own where this computer has one (local/icon.jpg: local/ holds
# the player's own pictures, never in the repository), else the project's (ports/switch/icon.jpg,
# tools/make_icon.py), else libnx's; the .nsp's maker takes the player's own instead
if(EXISTS ${CMAKE_SOURCE_DIR}/local/icon.jpg)
	set(ORUNNERS_SWITCH_ICON ${CMAKE_SOURCE_DIR}/local/icon.jpg)
elseif(EXISTS ${CMAKE_SOURCE_DIR}/ports/switch/icon.jpg)
	set(ORUNNERS_SWITCH_ICON ${CMAKE_SOURCE_DIR}/ports/switch/icon.jpg)
else()
	set(ORUNNERS_SWITCH_ICON ${NX_DEFAULT_ICON})
endif()

# the .nsp's pieces, which the computer's tool puts together with the player's assets and keys, and the pictures the
# game reads in its romfs with them (the ChevimanPorts splash after the SEGA presentation, console/art; CONTROLS'
# button pictures)
set(ORUNNERS_SWITCH_PICTURES ${CMAKE_SOURCE_DIR}/console/art/chevimanports.bmp
	${CMAKE_SOURCE_DIR}/ports/sdl/prompts/input_prompts.bmp)
add_custom_command(OUTPUT ${ORUNNERS_SWITCH_OUT}/main ${ORUNNERS_SWITCH_OUT}/main.npdm ${ORUNNERS_SWITCH_OUT}/control.nacp
		${ORUNNERS_SWITCH_OUT}/icon.jpg ${ORUNNERS_SWITCH_OUT}/chevimanports.bmp ${ORUNNERS_SWITCH_OUT}/input_prompts.bmp
	COMMAND ${CMAKE_COMMAND} -E make_directory ${ORUNNERS_SWITCH_OUT}
	COMMAND ${ORUNNERS_NACPTOOL} --create "OutRunners" "Sebastian Toyos" ${ORUNNERS_SWITCH_VERSION}
		${ORUNNERS_SWITCH_OUT}/control.nacp --titleid=${ORUNNERS_SWITCH_TITLE_ID}
	COMMAND ${ORUNNERS_ELF2NSO} $<TARGET_FILE:OutRunners> ${ORUNNERS_SWITCH_OUT}/main
	COMMAND ${ORUNNERS_NPDMTOOL} ${CMAKE_SOURCE_DIR}/ports/switch/outrunners.json ${ORUNNERS_SWITCH_OUT}/main.npdm
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORUNNERS_SWITCH_ICON} ${ORUNNERS_SWITCH_OUT}/icon.jpg
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORUNNERS_SWITCH_PICTURES} ${ORUNNERS_SWITCH_OUT}
	DEPENDS OutRunners ${ORUNNERS_SWITCH_ICON} ${CMAKE_SOURCE_DIR}/ports/switch/outrunners.json ${ORUNNERS_SWITCH_PICTURES}
	COMMENT "The .nsp's pieces: main (NSO), main.npdm, control.nacp, icon.jpg, chevimanports.bmp, input_prompts.bmp"
	VERBATIM)
set(ORUNNERS_SWITCH_OUTPUTS ${ORUNNERS_SWITCH_OUT}/main ${ORUNNERS_SWITCH_OUT}/main.npdm
	${ORUNNERS_SWITCH_OUT}/chevimanports.bmp ${ORUNNERS_SWITCH_OUT}/input_prompts.bmp)

# the .nro with the player's assets in its romfs, where this build has them, and the pictures
set(ORUNNERS_SWITCH_PACK ${ORUNNERS_BIN_DIR}/outrunners.assets)
if(EXISTS ${ORUNNERS_SWITCH_PACK})
	set(ORUNNERS_SWITCH_ROMFS ${CMAKE_BINARY_DIR}/switch_romfs)
	add_custom_command(OUTPUT ${ORUNNERS_SWITCH_OUT}/OutRunners.nro
		COMMAND ${CMAKE_COMMAND} -E make_directory ${ORUNNERS_SWITCH_ROMFS}
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORUNNERS_SWITCH_PACK} ${ORUNNERS_SWITCH_ROMFS}
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORUNNERS_SWITCH_PICTURES} ${ORUNNERS_SWITCH_ROMFS}
		COMMAND ${ORUNNERS_ELF2NRO} $<TARGET_FILE:OutRunners> ${ORUNNERS_SWITCH_OUT}/OutRunners.nro
			--icon=${ORUNNERS_SWITCH_ICON} --nacp=${ORUNNERS_SWITCH_OUT}/control.nacp --romfsdir=${ORUNNERS_SWITCH_ROMFS}
		DEPENDS OutRunners ${ORUNNERS_SWITCH_PACK} ${ORUNNERS_SWITCH_OUT}/control.nacp ${ORUNNERS_SWITCH_ICON}
			${ORUNNERS_SWITCH_PICTURES}
		COMMENT "OutRunners.nro with the assets pack in its romfs (the player's own: never shared)"
		VERBATIM)
	list(APPEND ORUNNERS_SWITCH_OUTPUTS ${ORUNNERS_SWITCH_OUT}/OutRunners.nro)
else()
	message(STATUS "No assets pack at ${ORUNNERS_SWITCH_PACK}: no OutRunners.nro, the .nsp's pieces alone")
endif()
add_custom_target(OutRunners_switch ALL DEPENDS ${ORUNNERS_SWITCH_OUTPUTS})
