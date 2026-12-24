#!/bin/bash
#    Name:        build.sh
#    Description: builds what tools/pi4/pi4_check.py runs: Mesa's v3d driver over the made-up Raspberry Pi 4's GPU, and
#                 OutRunners for it
#    Version:     0.1.0
#    Created:     23-12-2026
#    Modified:    23-12-2026
#    Author:      Sebastian Toyos
#
#    Usage: tools/pi4/build.sh [NAME [FOLDER]]
#      NAME    the game's build (now): pi4_check.py's --game
#      FOLDER  files put over ports/sdl's in it, to try another version's drawing (gl_mixer.c, gl_present.c and the
#              like, out of git show REF:ports/sdl/gl_mixer.c)
#
#    On Linux or in WSL, with gcc, cmake, meson, ninja, bison, flex, pkg-config, rsync, python3 with mako, and libdrm's,
#    expat's and zlib's headers. Everything goes into PI4_FOLDER (~/.cache/outrunners-pi4), about 700 MB, nothing into
#    the system. Mesa's source is MESA_ARCHIVE's (mesa-25.2.8.tar.xz), or comes from archive.mesa3d.org; SDL's is
#    SDL_SOURCE's folder, or CMakeLists.txt gets it. JOBS (5) at a time.
set -e
name=${1:-now}
over=${2:+$(realpath "$2")}
here=$(dirname "$(realpath "$0")")
repository=$(realpath "$here/../..")
folder=${PI4_FOLDER:-$HOME/.cache/outrunners-pi4}
jobs=${JOBS:-5}
version=25.2.8
sum=097842f3e49d996868b38688db87b006f7d4541e93ce86d2f341d8b3e7be7c93
mkdir -p "$folder"
cd "$folder"

if [ ! -f mesa/meson.build ]; then
	archive=${MESA_ARCHIVE:-$folder/mesa-$version.tar.xz}
	[ -f "$archive" ] || curl -fL -o "$archive" "https://archive.mesa3d.org/mesa-$version.tar.xz"
	echo "$sum  $archive" | sha256sum -c -
	mkdir -p mesa
	tar xf "$archive" -C mesa --strip-components=1
fi
python3 "$here/patch_mesa.py" mesa
if [ ! -f mesa-build/build.ninja ]; then
	meson setup mesa-build mesa -Dbuildtype=release -Dgallium-drivers=v3d -Dvulkan-drivers= -Dplatforms= -Dglx=disabled \
		-Degl=enabled -Dgbm=enabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true -Dllvm=disabled -Dtools=drm-shim \
		-Dvideo-codecs= -Dzstd=disabled -Dvalgrind=disabled -Dlibunwind=disabled -Dgallium-va=disabled > mesa-setup.log 2>&1 ||
		{ tail -n 20 mesa-setup.log; exit 1; }
fi
ninja -j"$jobs" -C mesa-build > mesa-build.log 2>&1 || { grep -m 8 -A 4 "error" mesa-build.log; exit 1; }

# (by what is in them and with no dates kept: a file put back after a FOLDER's is newer than what was built from it)
rsync -rlp --checksum --delete --exclude .git --exclude /.claude --exclude /build --exclude /assets --exclude /rom "$repository/" source/
[ -z "$over" ] || cp "$over"/*.[ch] source/ports/sdl/
[ -f game-build/build.ninja ] || cmake -S source -B game-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DORUNNERS_SCREEN_TEST=ON \
	-DORUNNERS_STATIC_SDL=ON -DORUNNERS_REFERENCE_TOOLS=OFF -DORUNNERS_BIN_DIR="$folder/bin" -DSDL_X11=OFF \
	-DSDL_WAYLAND=OFF -DSDL_UNIX_CONSOLE_BUILD=ON ${SDL_SOURCE:+-DFETCHCONTENT_SOURCE_DIR_SDL3="$(realpath "$SDL_SOURCE")"} \
	> game-setup.log 2>&1 || { tail -n 20 game-setup.log; exit 1; }
ninja -j"$jobs" -C game-build outrunners > game-build.log 2>&1 || { grep -m 8 -A 4 "error" game-build.log; exit 1; }
mkdir -p "games/$name"
cp bin/OutRunners "games/$name/"
echo "$folder/games/$name/OutRunners"
