#!/bin/sh
# Xenogears in the Godot shell over WeltallCore — the Linux counterpart of play.cmd.
# Needs Godot 4.7.x (the binary play.cmd uses from tools/godot/, or any godot/godot4 on PATH),
# and your own disc image (BIN + CUE side by side, or CHD) in weltall/Games — disc images may
# not be given away, see the README. The HD pack: port/pack/ with the textures unpacked, or
# XenogearsHD_pack.zip in this folder (the game reads the zip in place).
# Keyboard: arrows = directions, X = Cross, Z = Circle, A = Square, S = Triangle,
#           Enter = Start, Backspace = Select, Q/W = L1/R1, E/R = L2/R2.
# F1 cheat panel, F2 light, F3 HD pack on/off, F4 win battle, F5 save state, F6 frame report,
# F7 brighten dark places, F8 battle flashes, F9 load newest state, F11 fullscreen,
# Tab held = 4x pace. Arguments are the ones play.cmd takes: ./play.sh lang=en boot=1 ...
DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$DIR" || exit 1
GODOT="$DIR/tools/godot/godot"
if [ ! -x "$GODOT" ]; then
	GODOT=$(command -v godot || command -v godot4 || true)
fi
if [ -z "$GODOT" ] && [ -x /usr/sbin/godot ]; then
	GODOT=/usr/sbin/godot
fi
if [ -z "$GODOT" ]; then
	echo "Godot not found: put the 4.7 linux binary at tools/godot/godot, or install godot on PATH." >&2
	exit 1
fi
# Display driver: under a Wayland session the game draws natively through Wayland when the binary offers it (Godot
# 4.3+ on Linux); X11 — XWayland under a Wayland session — otherwise. XENO_DISPLAY_DRIVER overrides the choice:
# "wayland" forces native, "x11" forces XWayland.
DRIVER=""
case "${XENO_DISPLAY_DRIVER:-}" in
	wayland|x11)
		DRIVER="$XENO_DISPLAY_DRIVER"
		;;
	*)
		if [ "${XDG_SESSION_TYPE:-}" = "wayland" ] || [ -n "${WAYLAND_DISPLAY:-}" ]; then
			if "$GODOT" --help 2>/dev/null | grep -q '"wayland"'; then
				DRIVER=wayland
			fi
		fi
		;;
esac
if [ -n "$DRIVER" ]; then
	exec "$GODOT" --display-driver "$DRIVER" --path "$DIR/game" -- map=4 reports=out/frame_reports "$@"
else
	exec "$GODOT" --path "$DIR/game" -- map=4 reports=out/frame_reports "$@"
fi
