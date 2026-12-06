#!/bin/bash
#
# setup.sh - prepares and builds Snes9x (libretro) for Circle (Raspberry Pi 1, 2 and 3, 32-bit)
#
# Run it at the root of the repository, after a clone (steps already done
# are detected and skipped, so it can safely be run again).
#
#   ./setup.sh                 asks for the action and the Pi model
#   ./setup.sh -m 3            Pi 3: build
#   ./setup.sh -m 1 -c         Pi 1: clean
#   ./setup.sh -a -d           all models: clean everything
#   ./setup.sh -m 2 -o MyOS    Pi 2: build, SD card ready in MyOS/
#   ./setup.sh -m 3 -e         Pi 3: build for a shared card (emuBoot)
#
# Options (the model is asked for if missing):
#   -m, --model N     model: 1 (Pi 1, Zero, Zero W), 2 (Pi 2),
#                     3 (Pi 3, 3+, Zero 2 W), all (cleaning only)
#   -a, --all         all models (= -m all)
#   -b, --build       build (default action with options)
#   -c, --clean       removes the objects and the kernel
#   -d, --distclean   --clean + the built circle-stdlib
#   -o, --output NAME folder ready to copy to the SD card (default: NextSFBox,
#                     in the repository; an absolute path is also accepted)
#   -e, --emuboot     card shared with other systems (emuBoot selector):
#                     only os/NextSFBox/ (kernel, os.cfg), the data and roms/
#                     (default folder: NextSFBox-emuBoot)
#   -h, --help        this help
#
# Requirements: arm-none-eabi-gcc (32-bit ARM toolchain), make, git, texinfo (makeinfo),
# (no native gcc needed: nothing is generated on the PC).
# Pi boot files (bootcode.bin, start.elf, fixup.dat): put them in boot/,
# from the raspberrypi/firmware repository.

set -e
export BUILD_AREA=$(dirname "$(readlink -f "$0")")

# maximum size of the Circle kernel: Snes9x takes about 3 MB
KERNEL_MAX_MB=16

# one model at a time, each with the optimisations for its CPU:
#   1 -> kernel.img     (Pi 1, Zero, Zero W: ARM1176, single core;
#                        Snes9x 1.63 is too slow there for most games)
#   2 -> kernel7.img    (Pi 2: Cortex-A7)
#   3 -> kernel8-32.img (Pi 3, Zero 2 W: Cortex-A53)
# Each model has its own copy of circle-stdlib in build/piN/ (newlib and
# Circle are built for a specific CPU), about 400 MB each.
models=(1 2 3)

# output folder: boot/ + the built kernel + sdcard/ (root of the SD card)
OUTPUT_DEFAULT="NextSFBox"
# shared card (emuBoot): the system's folder in /os, output folder
EMUBOOT_NAME="NextSFBox"
OUTPUT_DEFAULT_EMUBOOT="NextSFBox-emuBoot"
rom_dirs=("snes")

# asks for a value ($1 = question, $2 = default), result in $answer
ask() {

	answer=""

	if [[ -t 0 ]] ; then

		read -rp "$1 [$2] : " answer

	fi

	answer=${answer:-$2}

}

# applies a patch if it isn't already ($1 = folder, $2 = patch)
emu_patch() {

	local em_dir="$1"
	local patch="$2"
	local applied=0

	git -C "$em_dir" apply --reverse --check "$patch" 2>/dev/null || applied=$?

	if [[ $applied -eq 0 ]] ; then

		echo "already applied: $(basename "$patch")"

	else

		git -C "$em_dir" apply "$patch"
		echo "applied: $(basename "$patch")"

	fi

}

# --- action and model: options, or else questions -----------------------------

RASPPI=""
ACTION=""
OUTPUT=""
MODE=""
OPTIONS=$#

usage() {

	sed -n '/^# Run it/,/^# Requirements/p' "$0" | sed '$d; s/^# \{0,1\}//'

}

while [[ $# -gt 0 ]]
do

	case "$1" in

		-m|--model)

			if [[ $# -lt 2 ]] ; then

				echo "Error: $1 expects a model (1, 2, 3 or all)"
				exit 1

			fi

			RASPPI="$2"
			shift
			;;

		--model=*) RASPPI="${1#*=}" ;;

		-o|--output)

			if [[ $# -lt 2 || -z $2 ]] ; then

				echo "Error: $1 expects a folder name"
				exit 1

			fi

			OUTPUT="$2"
			shift
			;;

		--output=*) OUTPUT="${1#*=}" ;;
		-a|--all) RASPPI="all" ;;
		-e|--emuboot) MODE="emuboot" ;;
		-b|--build) ACTION="build" ;;
		-c|--clean) ACTION="clean" ;;
		-d|--distclean) ACTION="distclean" ;;
		-h|--help) usage ; exit 0 ;;
		*) echo "Error: unknown option \"$1\" (see ./setup.sh --help)" ; exit 1 ;;

	esac

	shift

done

# without any option: ask for the action; with options: build
if [[ $OPTIONS -eq 0 ]] ; then

	echo "Action:"
	echo "  1) Build"
	echo "  2) Clean: objects and kernel"
	echo "  3) Clean everything: also the built circle-stdlib (~400 MB per model)"
	echo "  q) Quit"
	ask "Choice" 1

	case "$answer" in

		1) ACTION="build" ;;
		2) ACTION="clean" ;;
		3) ACTION="distclean" ;;
		q|Q) exit 0 ;;
		*) echo "Error: unknown choice \"$answer\"" ; exit 1 ;;

	esac

fi

ACTION=${ACTION:-build}

if [[ -z $RASPPI ]] ; then

	echo "Raspberry Pi model:"
	echo "  1) Pi 1, Zero, Zero W"
	echo "  2) Pi 2"
	echo "  3) Pi 3, Pi 3+, Zero 2 W"

	if [[ $ACTION != "build" ]] ; then

		echo "  a) All models"

	fi

	ask "Choice" 3
	RASPPI=$answer

	if [[ $RASPPI = "a" || $RASPPI = "A" ]] ; then

		RASPPI="all"

	fi

fi

if [[ $RASPPI = "all" ]] ; then

	if [[ $ACTION = "build" ]] ; then

		echo "Error: builds are done one model at a time (-m 1, 2 or 3)"
		exit 1

	fi

elif [[ ! " ${models[*]} " =~ " $RASPPI " ]] ; then

	echo "Error: unknown model \"$RASPPI\" (possible: ${models[*]} all)"
	exit 1

fi

# without any option: alone on the card, or with other systems (emuBoot)?
if [[ -z $MODE && $OPTIONS -eq 0 && $ACTION = "build" ]] ; then

	echo "SD card:"
	echo "  1) This system alone (firmware, config.txt, kernel at the root)"
	echo "  2) With other systems: emuBoot card (kernel in os/$EMUBOOT_NAME/)"
	ask "Choice" 1

	case "$answer" in

		1) MODE="" ;;
		2) MODE="emuboot" ;;
		*) echo "Error: unknown choice \"$answer\"" ; exit 1 ;;

	esac

fi

if [[ $MODE = "emuboot" ]] ; then

	OUTPUT_DEFAULT="$OUTPUT_DEFAULT_EMUBOOT"

fi

# without any option: also ask for the output folder
if [[ -z $OUTPUT && $OPTIONS -eq 0 && $ACTION = "build" ]] ; then

	ask "Folder for the SD card" "$OUTPUT_DEFAULT"
	OUTPUT=$answer

fi

OUTPUT=${OUTPUT:-$OUTPUT_DEFAULT}

# plain name: inside the repository
if [[ $OUTPUT != /* ]] ; then

	OUTPUT="$BUILD_AREA/$OUTPUT"

fi

OUTPUT=$(readlink -m "$OUTPUT")

# never write into the repository itself or into one of its folders
for protected in "" boot build emuboot circle-stdlib patches snes9x sdcard src
do

	if [[ $OUTPUT = "$(readlink -m "$BUILD_AREA/$protected")" ]] ; then

		echo "Error: \"$OUTPUT\" is a folder of the repository, choose another name"
		exit 1

	fi

done

# name of the kernel built for a model ($1), result in $KERNEL
kernel_name() {

	case "$1" in

		1) KERNEL="kernel" ;;
		2) KERNEL="kernel7" ;;
		*) KERNEL="kernel8-32" ;;

	esac

}

# --- cleaning: without make (that needs a configured circle-stdlib) -----------

if [[ $ACTION = "clean" || $ACTION = "distclean" ]] ; then

	if [[ $RASPPI = "all" ]] ; then

		clean_models=("${models[@]}")

	else

		clean_models=("$RASPPI")

	fi

	for model in "${clean_models[@]}"
	do

		echo "== Cleaning Pi $model"
		kernel_name "$model"
		rm -rf "$BUILD_AREA/build/pi$model/obj"
		rm -f "$BUILD_AREA/src/$KERNEL".{img,elf,map,lst}
		rm -f "$OUTPUT/$KERNEL.img" "$OUTPUT/os/$EMUBOOT_NAME/$KERNEL.img" \
		      "$BUILD_AREA/$OUTPUT_DEFAULT_EMUBOOT/os/$EMUBOOT_NAME/$KERNEL.img"

		if [[ $ACTION = "distclean" ]] ; then

			rm -rf "$BUILD_AREA/build/pi$model"

		fi

	done

	# no model built any more: the empty build/ folder goes too
	if [[ $ACTION = "distclean" ]] ; then

		rmdir "$BUILD_AREA/build" 2>/dev/null || true

	fi

	echo "Done."
	exit 0

fi

kernel_name "$RASPPI"
stdlib="$BUILD_AREA/build/pi$RASPPI/circle-stdlib"

cd "$BUILD_AREA"

if ! git rev-parse --is-inside-work-tree >/dev/null 2>&1 ; then

	echo "Error: $BUILD_AREA is not a git repository."
	echo "Get the project with: git clone <repository-url>"
	exit 1

fi

echo "== Submodules (only the ones the project needs)"
# GIT_TERMINAL_PROMPT=0: a refused clone fails instead of asking for a login
export GIT_TERMINAL_PROMPT=0

# 1. circle-stdlib and snes9x only, without going inside them
git submodule update --init --jobs=$(nproc) circle-stdlib snes9x

# 2. circle-stdlib submodules we don't need: skipped even by a --recursive
subms=("libs/json" "libs/mbedtls" "libs/mongoose" "libs/doctest")
for sm in "${subms[@]}"
do

	git -C circle-stdlib config "submodule.$sm.update" none

done

# 3. Circle and newlib
git -C circle-stdlib submodule update --init --jobs=$(nproc) libs/circle libs/circle-newlib

# 4. in Circle: lvgl not needed, hostap required (the wlan addon is always built)
git -C circle-stdlib/libs/circle config submodule.addon/lvgl/lvgl.update none
git -C circle-stdlib/libs/circle submodule update --init addon/wlan/hostap

# 5. snes9x: none of its submodules (libpng, zlib, glslang, Vulkan, cubeb...
#    are only used by the Windows, GTK and Qt versions)

echo "== Snes9x patches"
emu_patch snes9x "$BUILD_AREA/patches/snes9x-uint32.patch"

# does the configuration of $stdlib match the one we want?
stdlib_config_ok() {

	local mk="libs/circle/Config.mk"
	local has_mc=0

	grep -q "KERNEL_MAX_SIZE=$WANTED" "$mk" 2>/dev/null || return 1
	grep -q "RASPPI.*=.*$RASPPI" "$mk" 2>/dev/null || return 1
	grep -q "$stdlib/" Config.mk 2>/dev/null || return 1
	grep -q "ARM_ALLOW_MULTI_CORE" "$mk" 2>/dev/null && has_mc=1
	# USB through FIQ: tried, then removed (worse with the iBuffalo pad);
	# a circle-stdlib built with it is rebuilt without it
	grep -q "USE_USB_FIQ" "$mk" 2>/dev/null && return 1

	if [[ -n $MULTICORE ]] ; then

		[[ $has_mc -eq 1 ]] || return 1

	else

		[[ $has_mc -eq 0 ]] || return 1

	fi

	return 0

}

WANTED=$(printf "0x%X" $((KERNEL_MAX_MB * 0x100000)))
stdlib_rev=$(git -C "$BUILD_AREA/circle-stdlib" rev-parse HEAD)
vc4_parts=("linux" "vc4/vchiq" "vc4/interface/vcos" "vc4/interface/vmcs_host"
	   "vc4/interface/khronos" "vc4/interface/bcm_host")

# Pi 2 / 3 (4 cores): Circle's multi-core, sound runs on core 1.
# Pi 1 (1 core): everything on the same core.
if [[ $RASPPI -ge 2 ]] ; then

	MULTICORE="-o ARM_ALLOW_MULTI_CORE"

else

	MULTICORE=""

fi

stdlib_rebuilt=0

echo "== circle-stdlib for Pi $RASPPI (kernel max $KERNEL_MAX_MB MB${MULTICORE:+, multi-core})"

# copy of the submodule, redone if it changed version
if [[ ! -d "$stdlib" || "$(cat "$stdlib.rev" 2>/dev/null)" != "$stdlib_rev" ]] ; then

	echo "   copying circle-stdlib to build/pi$RASPPI/"
	rm -rf "$stdlib"
	mkdir -p "$(dirname "$stdlib")"
	cp -a "$BUILD_AREA/circle-stdlib" "$stdlib"
	echo "$stdlib_rev" > "$stdlib.rev"

fi

cd "$stdlib"

if ! stdlib_config_ok ; then

	# not configured yet, wrong configuration, or folder moved
	# (Config.mk holds absolute paths): configure again and rebuild
	# everything
	make mrproper >/dev/null 2>&1 || true
	./configure -r $RASPPI --kernel-max-size $KERNEL_MAX_MB $MULTICORE
	make -j"$(nproc)"
	stdlib_rebuilt=1

elif [[ ! -f install/arm-none-circle/lib/libc.a ]]; then

	make -j"$(nproc)"
	stdlib_rebuilt=1

else

	# already built: running make again would reinstall the headers and
	# force a full rebuild of Snes9x
	echo "   already built (delete build/pi$RASPPI/ to force a rebuild)"

fi

echo "== Circle's vc4 addon for Pi $RASPPI (GPU: VCHIQ, EGL, OpenGL ES, Dispmanx)"
ADDON="$stdlib/libs/circle/addon"
# the addons are built with newlib's headers, as circle-stdlib does
NEWLIB_INC="-isystem $stdlib/install/arm-none-circle/include"

if [[ $stdlib_rebuilt -eq 1 || ! -f "$ADDON/vc4/interface/bcm_host/libbcm_host.a" ]] ; then

	for part in "${vc4_parts[@]}"
	do

		make -C "$ADDON/$part" clean >/dev/null
		make -j"$(nproc)" -C "$ADDON/$part" EXTRAINCLUDE="$NEWLIB_INC"

	done

else

	echo "   already built"

fi

echo "== Snes9x for Pi $RASPPI"
EMUBOOT=0
[[ $MODE = "emuboot" ]] && EMUBOOT=1
make -j"$(nproc)" -C "$BUILD_AREA/src" RASPPI=$RASPPI EMUBOOT=$EMUBOOT

# shared card (emuBoot): no firmware and no config.txt (emuBoot's are
# shared by all systems), the kernel in os/<OS>/ with its description
if [[ $MODE = "emuboot" ]] ; then

	osdir="$OUTPUT/os/$EMUBOOT_NAME"
	echo "== emuBoot card: $OUTPUT"
	mkdir -p "$osdir"
	cp "$BUILD_AREA/src/$KERNEL.img" "$osdir/"
	{ grep -v '^build=' "$BUILD_AREA/emuboot/os.cfg" ; echo "build=$(date +%Y-%m-%d)" ; } > "$osdir/os.cfg"
	# theme in the system's folder (kernel built with EMUBOOT=1)
	cp -r "$BUILD_AREA/sdcard/frontend" "$osdir/"

	for sys in "${rom_dirs[@]}"
	do

		mkdir -p "$OUTPUT/roms/$sys"

	done

	echo
	echo "Done: os/$EMUBOOT_NAME/$KERNEL.img (Pi $RASPPI)"
	echo "Copy the contents of $OUTPUT/ to the root of a card that already holds"
	echo "emuBoot (emuBoot's firmware, config.txt and cmdline.txt are shared by all)."
	exit 0

fi

echo "== Folder for the SD card: $OUTPUT"
mkdir -p "$OUTPUT"
# boot files (firmware, config.txt, cmdline.txt...), kernel, front end
cp -r "$BUILD_AREA/boot/." "$OUTPUT/"
cp "$BUILD_AREA/src/$KERNEL.img" "$OUTPUT/"
cp -r "$BUILD_AREA/sdcard/." "$OUTPUT/"

# one folder per console, for the games (nothing is overwritten)
for sys in "${rom_dirs[@]}"
do

	mkdir -p "$OUTPUT/roms/$sys"

done

missing=()

for f in bootcode.bin start.elf fixup.dat
do

	if [[ ! -f "$BUILD_AREA/boot/$f" ]] ; then

		missing+=("$f")

	fi

done

echo
echo "Done: $KERNEL.img (Pi $RASPPI)"
echo "Copy the contents of $OUTPUT/ to the root of the SD card (FAT32)."

if [[ ${#missing[@]} -gt 0 ]] ; then

	echo
	echo "Warning: ${missing[*]} missing from boot/, the Pi won't boot."
	echo "Get them from the boot/ folder of the raspberrypi/firmware repository."

fi
