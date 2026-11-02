#!/usr/bin/env bash
# Native Steam entrypoint, adapted from the existing FlatOut2VR Frame port.
# Install beside black_frame; keep the retail game and saves in the data dir.
set -euo pipefail

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
data="${XDG_DATA_HOME:-$HOME/.local/share}/black-vr-frame"
state="${XDG_STATE_HOME:-$HOME/.local/state}/black-vr-frame"
mkdir -p "$data" "$state"

export RECOMP_XR="${RECOMP_XR:-1}"
export RECOMP_XR_MULTIVIEW="${RECOMP_XR_MULTIVIEW:-1}"
export RECOMP_XR_EYE_SIZE="${RECOMP_XR_EYE_SIZE:-1728}"
export RECOMP_XR_FOVEATION="${RECOMP_XR_FOVEATION:-2}"
export RECOMP_XR_FXAA="${RECOMP_XR_FXAA:-0}"
export RECOMP_XR_HUD_DISTANCE="${RECOMP_XR_HUD_DISTANCE:-2.0}"
export RECOMP_BLACK_MOTION_BLUR="${RECOMP_BLACK_MOTION_BLUR:-0}"
export RECOMP_BLACK_ACTION_BLUR="${RECOMP_BLACK_ACTION_BLUR:-0}"
export RECOMP_BLACK_REALTIME="${RECOMP_BLACK_REALTIME:-1}"
export RECOMP_BLACK_REALTIME_HZ="${RECOMP_BLACK_REALTIME_HZ:-60}"
export RECOMP_BLACK_HAND_AIM="${RECOMP_BLACK_HAND_AIM:-1}"
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-x11}"
export DISPLAY="${DISPLAY:-:0}"
export LD_LIBRARY_PATH="$here/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# SteamVR supplies the headset UI; remove Steam's desktop overlay preload.
if [[ -n "${LD_PRELOAD:-}" ]]; then
    LD_PRELOAD="$(printf '%s' "$LD_PRELOAD" | tr ': ' '\n\n' | { grep -v gameoverlayrenderer || true; } | paste -sd: -)"
    export LD_PRELOAD
fi

# One-shot development overrides. Treat values as data, never shell code.
diag="$data/vr-diag"
if [[ -f "$diag" ]]; then
    while IFS= read -r line || [[ -n "$line" ]]; do
        case "$line" in
            RECOMP_*=* | BLACK_GAME_DIR=* | BLACK_SAVE_DIR=* | SDL_AUDIODRIVER=* | MESA_*=* | TU_*=* | VK_*=* | XR_*=*) export "$line" ;;
        esac
    done < "$diag"
    rm -f "$diag"
fi

game="${BLACK_GAME_DIR:-$data/game}"
binary="${BLACK_FRAME_BINARY:-$here/black_frame}"
log="$state/run.log"
[[ ! -f "$log" ]] || mv -f "$log" "$state/previous-run.log"
printf '[launch] %s\n[launch] game %s\n' "$(date -Is)" "$game" > "$log"
if [[ ! -x "$binary" || ! -f "$game/default.xbe" ]]; then
    printf 'BLACK needs black_frame and your extracted retail game at %s\n' "$game" | tee -a "$log" >&2
    exit 1
fi

cd "$data"
exec "$binary" --game-dir "$game" --save-dir "${BLACK_SAVE_DIR:-$data/saves}" "$@" >> "$log" 2>&1
