#!/bin/sh
# BT2 Recomp for Linux: installs the game for you (no administrator rights needed).
#
#   ./install.sh               install, or update an installed copy (your saves, settings and disc stay)
#   ./install.sh --uninstall   remove the program and its menu entry (your saves, settings and disc stay)
#
# The game goes to ~/.local/share/bt2-recomp, with "BT2 Recomp" in your applications menu and a `bt2-recomp` command
# in ~/.local/bin. You can also skip installing and start ./bt2-launcher from this folder.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
share="${XDG_DATA_HOME:-$HOME/.local/share}"
target="$share/bt2-recomp"
apps="$share/applications"
icons="$share/icons/hicolor/256x256/apps"
bin="$HOME/.local/bin"

refresh_menus() {
    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$apps" >/dev/null 2>&1 || true
    command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t "$share/icons/hicolor" >/dev/null 2>&1 || true
}

case "${1:-}" in
--uninstall)
    rm -f "$apps/bt2-recomp.desktop" "$icons/bt2-recomp.png"
    [ -L "$bin/bt2-recomp" ] && rm -f "$bin/bt2-recomp"
    if [ -d "$target" ]; then
        for item in bt2-game bt2-launcher bt2-entry-probe lib assets README.txt SAVES.txt ONLINE-SETUP.txt LICENSE.txt \
                    THIRD-PARTY-NOTICES.txt SOURCE.txt install.sh; do
            rm -rf "$target/$item"
        done
    fi
    refresh_menus
    echo "BT2 Recomp is uninstalled."
    [ -d "$target" ] && echo "Your saves, settings and disc are kept in $target (delete that folder to remove them too)."
    exit 0 ;;
--help|-h)
    sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'
    exit 0 ;;
"") ;;
*)
    echo "Unknown option: $1 (try --help)" >&2
    exit 2 ;;
esac

if [ "$here" = "$target" ]; then
    echo "This is the installed copy already; to update, run install.sh from the new release's folder." >&2
    exit 1
fi
if ! command -v vulkaninfo >/dev/null 2>&1 && ! ls /usr/lib*/libvulkan.so.1 /usr/lib/*/libvulkan.so.1 >/dev/null 2>&1; then
    echo "Note: no Vulkan loader was found. The game draws with Vulkan: install your distribution's Vulkan driver" \
         "(Mesa's for AMD and Intel, NVIDIA's for NVIDIA) and its loader (vulkan-icd-loader / libvulkan1)."
fi

mkdir -p "$target" "$apps" "$icons" "$bin"
# The program's files are replaced; data (the disc), saves and user (settings, logs) are never touched.
for item in bt2-game bt2-launcher bt2-entry-probe lib assets README.txt SAVES.txt ONLINE-SETUP.txt LICENSE.txt \
            THIRD-PARTY-NOTICES.txt SOURCE.txt install.sh; do
    rm -rf "$target/$item"
    cp -R "$here/$item" "$target/$item"
done
for folder in data data/textures; do
    mkdir -p "$target/$folder"
    for note in "$here/$folder"/*.txt; do
        [ -e "$note" ] && [ ! -e "$target/$folder/$(basename "$note")" ] && cp "$note" "$target/$folder/"
    done
done
cp "$here/assets/bt2-launcher.png" "$icons/bt2-recomp.png"
cat > "$apps/bt2-recomp.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=BT2 Recomp
GenericName=Dragon Ball Z: Budokai Tenkaichi 2
Comment=Native PC port of Budokai Tenkaichi 2 (needs your own disc image)
Exec="$target/bt2-launcher"
Path=$target
Icon=bt2-recomp
Terminal=false
Categories=Game;ActionGame;
StartupWMClass=bt2-recomp
EOF
ln -sf "$target/bt2-launcher" "$bin/bt2-recomp"
refresh_menus

echo "BT2 Recomp is installed in $target."
echo "Start it from your applications menu (BT2 Recomp) or with: bt2-recomp"
echo "The first time you press Play, choose your disc image of the game (USA, SLUS-21441)."
case ":$PATH:" in *":$bin:"*) ;; *) echo "($bin is not on your PATH: the menu entry works, or run $target/bt2-launcher.)" ;; esac
