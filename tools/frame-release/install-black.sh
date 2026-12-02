#!/usr/bin/env bash
# Builds BLACK for the Steam Frame from your own disc and adds it to the Steam library.
#
#   ./install-black.sh --game "/path/to/BLACK disc folder"   on the Frame itself (a terminal or SSH)
#   ./install-black.sh --frame steamos@frame.local --game "/path on the Frame"
#                                                            from a computer that can SSH to the Frame
#   ./install-black.sh --uninstall                           removes the library entry and the install folder
#                                                            (your game files, saves and settings stay)
#
# Options (before or after --frame):
#   --game DIR           folder with your own default.xbe and the rest of the extracted disc
#                        (default ~/.local/share/black-vr-frame/game); it's read in place, not copied
#   --dir PATH           install folder (default ~/Games/BLACKFrame)
#   --title NAME         library title (default "BLACK")
#   --jobs N             compiler jobs (default 2; the Frame shares its memory with the headset)
#   --openxr-loader PATH a libopenxr_loader.so.1 to build against and ship in lib/
#                        (default: SteamVR's at /opt/steamvr/bin/linuxarm64, else the system one)
#
# The game code is generated from your default.xbe on this machine and compiled here, so the
# first run takes a long while. Nothing from the game is in the download. Running it again
# updates in place and reuses the finished build when nothing changed.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
name="BLACK"
install_dir="$HOME/Games/BLACKFrame"
steam_root="$HOME/.local/share/Steam"
data_dir="${XDG_DATA_HOME:-$HOME/.local/share}/black-vr-frame"
game=""
jobs=2
loader=""
uninstall=0
xbe_sha256="df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6"

say() { printf '%s\n' "$*"; }
die() { printf 'install-black: %s\n' "$*" >&2; exit 1; }

# ---- from a computer: run it on the Frame --------------------------------------
if [[ "${1:-}" == "--frame" ]]; then
    target="${2:-}"
    [[ -n "$target" ]] || die "--frame needs the headset's SSH address, like steamos@frame.local"
    shift 2
    tmp="/tmp/black-install-$$"
    say "Copying the package to $target ..."
    ssh -n "$target" "mkdir -p $tmp"
    scp -q -r "$here"/. "$target:$tmp/"
    args=""
    for a in "$@"; do args+=" $(printf '%q' "$a")"; done
    status=0
    ssh -t -o ServerAliveInterval=30 "$target" "bash $tmp/install-black.sh$args" || status=$?
    ssh -n "$target" "rm -rf $tmp"
    exit $status
fi

while [[ $# -gt 0 ]]; do
    case "$1" in
        --game) game="${2:?--game needs the folder with default.xbe}"; shift 2 ;;
        --dir) install_dir="${2:?--dir needs a path}"; shift 2 ;;
        --title) name="${2:?--title needs a name}"; shift 2 ;;
        --jobs) jobs="${2:?--jobs needs a number}"; shift 2 ;;
        --openxr-loader) loader="${2:?--openxr-loader needs a path}"; shift 2 ;;
        --uninstall) uninstall=1; shift ;;
        *) die "unknown option $1" ;;
    esac
done
# a path typed as ~/x or $HOME/x reaches here unexpanded when sent over --frame
for v in install_dir game loader; do
    p="${!v}"; p="${p/#\~/$HOME}"; p="${p/#\$HOME/$HOME}"; printf -v "$v" '%s' "$p"
done
[[ "$jobs" =~ ^[0-9]+$ && "$jobs" -ge 1 ]] || die "--jobs needs a number"

[[ "$(uname -m)" == "aarch64" && -d "$steam_root" ]] \
    || die "run this on the Steam Frame (or use --frame steamos@<headset> from a computer)"

game_running() { pgrep -f '[r]eaper SteamLaunch' >/dev/null 2>&1; }
helper="$install_dir/steam/steam_shortcut.py"
[[ -f "$helper" ]] || helper="$here/steam/steam_shortcut.py"

# ---- uninstall -----------------------------------------------------------------
if [[ $uninstall -eq 1 ]]; then
    game_running && die "a game is running; quit it first (Steam restarts to drop the entry)"
    appid="$(python3 "$helper" appid "$name" 2>/dev/null || true)"
    python3 "$helper" remove "$name"
    rm -f "$HOME"/.local/share/Steam/userdata/*/config/shortcuts.vdf.black-backup \
          "$HOME"/.local/share/Steam/config/config.vdf.black-backup
    if [[ -n "$appid" ]]; then
        # SteamVR keeps its own copy of its settings and rewrites it while it runs: leave it then
        if ! pgrep -x vrserver >/dev/null 2>&1; then
            python3 - "$appid" <<'PY'
import json, os, sys
app = sys.argv[1]
path = os.path.expanduser("~/.config/openvr/config/steamvr.vrsettings")
try:
    data = json.loads(open(path).read())
    if data.pop("steam.app." + app, None) is not None:
        json.dump(data, open(path, "w"), indent=3)
except (OSError, ValueError):
    pass
PY
        fi
        for f in "$HOME"/.config/openvr/config/openxr/steam.app."$appid"_*_binding.json; do
            [[ -e "$f" ]] && rm -f "$f"
        done
    fi
    rm -rf "$install_dir"
    rmdir "$(dirname "$install_dir")" 2>/dev/null || true
    say "$name is gone from the library. Your game files, saves and settings are still in $data_dir."
    exit 0
fi

[[ -f "$here/source/frame/generate.py" ]] || die "no source/ folder next to this script"
game_running && die "a game is running; quit it first (Steam restarts once during the install)"

# ---- your disc, checked before anything is changed -----------------------------
[[ -n "$game" ]] || game="$data_dir/game"
if [[ ! -f "$game/default.xbe" ]]; then
    say "Put your own extracted BLACK disc (default.xbe, GlobData.bin, levels/, sound/, videos/) in"
    say "  $data_dir/game"
    say "or run this again with --game /path/to/the/folder."
    exit 1
fi
game="$(cd "$game" && pwd)"
have="$(sha256sum "$game/default.xbe" | cut -d' ' -f1)"
[[ "$have" == "$xbe_sha256" ]] \
    || die "that default.xbe isn't the supported Xbox release of BLACK (sha256 $have). The PS2 version and other Xbox releases don't work."

# ---- build tools ----------------------------------------------------------------
missing=()
for t in clang cmake ninja python3 pkg-config; do command -v "$t" >/dev/null || missing+=("$t"); done
[[ ${#missing[@]} -eq 0 ]] || die "missing build tools: ${missing[*]} (see README.txt for the list)"
python3 -c 'import venv, ensurepip' 2>/dev/null || die "python3 needs its venv module"
# the Frame has no OpenXR package, only SteamVR's loader; the runtime source bundles the headers
steamvr_loader=/opt/steamvr/bin/linuxarm64/libopenxr_loader.so
[[ -n "$loader" || ! -f "$steamvr_loader" ]] || loader="$steamvr_loader"
[[ -z "$loader" || -f "$loader" ]] || die "no such file: $loader"

# ---- sources -------------------------------------------------------------------
say "Installing to $install_dir ..."
mkdir -p "$install_dir"
src="$install_dir/source"
# replace the sources in place; the finished build, venv and disc stay where they are
mkdir -p "$src"
find "$src" -mindepth 1 -maxdepth 1 ! -name build-frame -exec rm -rf {} +
cp -r "$here/source/." "$src/"
rm -rf "$install_dir/steam"
cp -r "$here/steam" "$install_dir/steam"
for f in README.txt BUILD-INFO.txt; do cp "$here/$f" "$install_dir/$f"; done

# ---- Capstone for the generator --------------------------------------------------
if python3 -I -c 'import capstone' 2>/dev/null; then
    py=python3
else
    say "Setting up Python with Capstone (needs the internet once) ..."
    [[ -x "$install_dir/venv/bin/python" ]] || python3 -m venv "$install_dir/venv"
    "$install_dir/venv/bin/python" -c 'import capstone' 2>/dev/null \
        || "$install_dir/venv/bin/pip" install --quiet capstone==5.0.9 \
        || "$install_dir/venv/bin/pip" install --quiet capstone \
        || die "couldn't install Capstone"
    py="$install_dir/venv/bin/python"
fi

# ---- generate and build ---------------------------------------------------------
log="$install_dir/build.log"
# the first build runs the Frame hot for a long time: keep it at low priority
nice=(nice -n 10)
command -v ionice >/dev/null && nice=(ionice -c 3 nice -n 10)
say "Generating the game code from your default.xbe (this takes a while; log: $log) ..."
(cd "$src" && "${nice[@]}" "$py" frame/generate.py --xbe "$game/default.xbe") >"$log" 2>&1 \
    || { tail -n 20 "$log" >&2; die "the generator failed; the full log is $log"; }
tail -n 2 "$log"

say "Compiling with $jobs jobs (this takes a long while) ..."
cmake_args=(-S "$src/frame" -B "$src/build-frame" -GNinja -DCMAKE_BUILD_TYPE=RelWithDebInfo
    "-DBLACK_GEN_DIR=$src/build-frame/gen" -DNV2A_VK_XR=ON -DBUILD_TESTING=OFF)
[[ -z "$loader" ]] || cmake_args+=("-DNV2A_VK_OPENXR_LOADER=$loader")
{ CC=clang "${nice[@]}" cmake "${cmake_args[@]}" && "${nice[@]}" cmake --build "$src/build-frame" --parallel "$jobs"; } >>"$log" 2>&1 \
    || { tail -n 30 "$log" >&2; die "the build failed; the full log is $log"; }
[[ -x "$src/build-frame/black_frame" ]] || die "the build finished without black_frame"

# ---- install the program --------------------------------------------------------
rm -rf "$install_dir/lib"
mkdir -p "$install_dir/lib"
cp "$src/build-frame/black_frame" "$install_dir/black_frame"
cp "$src/frame/LAUNCH-STEAM-FRAME.sh" "$install_dir/LAUNCH-STEAM-FRAME.sh"
if [[ -z "$loader" ]]; then
    loader="$(ldd "$install_dir/black_frame" | awk '/libopenxr_loader/ && $3 ~ /^\// {print $3; exit}')"
    [[ -n "$loader" ]] || die "no OpenXR loader found for black_frame; pass --openxr-loader PATH"
fi
# the launcher puts lib/ on LD_LIBRARY_PATH; give the loader the name black_frame asks for
cp -L "$loader" "$install_dir/lib/libopenxr_loader.so.1"
needed="$(readelf -d "$install_dir/black_frame" 2>/dev/null | sed -n 's/.*NEEDED.*\[\(.*openxr_loader[^]]*\)\].*/\1/p' | head -1)"
[[ -z "$needed" || "$needed" == /* || "$needed" == libopenxr_loader.so.1 ]] || cp -L "$loader" "$install_dir/lib/$needed"
# Steam starts this wrapper, which points the launcher at your disc folder
cat > "$install_dir/start-black.sh" <<WRAP
#!/usr/bin/env bash
export BLACK_GAME_DIR="\${BLACK_GAME_DIR:-$game}"
exec "$install_dir/LAUNCH-STEAM-FRAME.sh" "\$@"
WRAP
chmod +x "$install_dir/black_frame" "$install_dir/LAUNCH-STEAM-FRAME.sh" "$install_dir/start-black.sh"

# ---- the library entry ---------------------------------------------------------
say "Adding $name to the Steam library (Steam restarts for a moment) ..."
python3 "$install_dir/steam/steam_shortcut.py" add "$name" "$install_dir/start-black.sh" "$install_dir" \
    --vr --compat SteamLinuxRuntime_4-arm64 --refresh 90 --eye 1728

cat <<EOF

Done. Start "$name" from your Steam library; it opens in VR.
Game files: $game
Saves and settings: $data_dir
Log of the last run: ~/.local/state/black-vr-frame/run.log
EOF
