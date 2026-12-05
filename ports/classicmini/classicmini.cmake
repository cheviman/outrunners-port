# Name:        classicmini.cmake
# Description: the build for the Nintendo NES and SNES Classic (ARMv7 Cortex-A7, Mali-400 on fbdev, kernel 3.4): the
#              console game in its window, with the console's own SDL2
# Version:     0.2.0
# Created:     21-11-2026
# Modified:    03-12-2026
# Author:      DefKorns
#
# license:BSD-3-Clause
#
# Included by CMakeLists.txt with ORUNNERS_CLASSICMINI and the toolchain gcc13_armv7.cmake. The window port
# is the generic one (ports/sdl: OPTIONS, the assets made from the ROM set on the first run, 2 PLAYERS), written
# for SDL 3 and built over SDL 2 (ORUNNERS_SDL2_LAYER), with what the console asks for: SDL 2.0.4, the one the
# firmware ships. sdl2/sdl3_names.h is ports/sdl/sdl2_layer.h extended to the window port's whole use of SDL (the
# first run's window, the mouse, the racing wheels), taking its place as the first file of each source;
# sdl2/sdl_compat.h stands in for what SDL 2.0.4's API lacks (rumble, the controllers' type, vsync, the textures'
# scale mode, ...), and the headers and a library to link against come from the toolchain image (build.sh); a
# frame past its time is not drawn (ORUNNERS_PACING, the R36S's ORUNNERS_FRAMESKIP), as the console's four
# Cortex-A7 cores take about 20 ms to draw one. launcher: ports/classicmini/clvg, a game for Hakchi.

set(ORUNNERS_CLASSICMINI_SDL_DIR ${CMAKE_SOURCE_DIR}/build/classicmini-sdl CACHE PATH
	"SDL 2.0.4's headers and its libSDL2.so, from the toolchain image (ports/classicmini/build.sh)")

add_executable(outrunners ports/sdl/main.c ports/sdl/forces.c ports/sdl/controls.c ports/sdl/wheel_setup.c
	ports/sdl/wheel_extras.c ports/sdl/first_run.c ports/sdl/letters.c)
target_include_directories(outrunners PRIVATE ${ORUNNERS_CLASSICMINI_SDL_DIR}/include/SDL2)
target_compile_definitions(outrunners PRIVATE ORUNNERS_SDL2_LAYER ORUNNERS_PACING ORUNNERS_FRAMESKIP=2)
target_compile_options(outrunners PRIVATE
	$<$<COMPILE_LANGUAGE:C>:-include${CMAKE_SOURCE_DIR}/ports/classicmini/sdl2/sdl_compat.h>
	$<$<COMPILE_LANGUAGE:C>:-include${CMAKE_SOURCE_DIR}/ports/classicmini/sdl2/sdl3_names.h>)
target_link_libraries(outrunners PRIVATE orunners_game_console orunners_sound orunners_extract
	${ORUNNERS_CLASSICMINI_SDL_DIR}/lib/libSDL2.so m)
set_target_properties(outrunners PROPERTIES OUTPUT_NAME "OutRunners" SKIP_BUILD_RPATH ON)

add_custom_command(TARGET outrunners POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/ports/sdl/prompts/input_prompts.bmp
		$<TARGET_FILE_DIR:outrunners>
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/ports/sdl/font/font.bmp
		$<TARGET_FILE_DIR:outrunners>)
