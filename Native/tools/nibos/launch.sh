#!/usr/bin/env bash
set -euo pipefail

launcher_dir=$(dirname -- "$(readlink -f -- "$0")")
cd -- "$launcher_dir"
export SDL_VIDEODRIVER=kmsdrm
export SDL_KMSDRM_ATOMIC=0
export SDL_AUDIO_DRIVER=${SDL_AUDIO_DRIVER:-pipewire,pulseaudio}
export DECKDS_WEB_FORWARD_PORT=${DECKDS_WEB_FORWARD_PORT:-10028}

restore_keys=false
card_dir=
cleanup() {
    local job
    for job in $(jobs -p); do
        kill "$job" 2>/dev/null || true
        wait "$job" 2>/dev/null || true
    done
    if [[ -n "$card_dir" ]]; then
        rm -f -- "$card_dir/status" "$card_dir/status.tmp"
        rmdir -- "$card_dir"
    fi
    if "$restore_keys"; then
        sudo -n systemctl start nibos-keys || true
    fi
}
trap cleanup EXIT

player="$launcher_dir/app/DeckDS"
if [[ ! -x "$player" ]]; then
    printf 'Cannot run DeckDS at %s\n' "$player" >&2
    exit 126
fi

if [[ -f "$launcher_dir/tf2-high-speed.py" ]]; then
    if card_dir=$(mktemp -d -- "${XDG_RUNTIME_DIR:-/tmp}/deckds-card.XXXXXX"); then
        export DECKDS_STARTUP_SD_CARD="$card_dir/status"
        (
            result=$(sudo -n /usr/bin/python3 "$launcher_dir/tf2-high-speed.py") || result=unavailable
            printf '%s\n' "$result" > "$card_dir/status.tmp"
            mv -f -- "$card_dir/status.tmp" "$DECKDS_STARTUP_SD_CARD"
        ) &
    else
        sudo -n /usr/bin/python3 "$launcher_dir/tf2-high-speed.py" || true
    fi
fi

if systemctl is-active --quiet nibos-keys; then
    sudo -n systemctl stop nibos-keys
    restore_keys=true
fi

if systemctl is-active --quiet bluetooth.service; then
    export DECKDS_STARTUP_BLUETOOTH=active
else
    export DECKDS_STARTUP_BLUETOOTH=starting
    sudo -n systemctl start bluetooth.service &
fi

if command -v mpris-proxy >/dev/null; then
    systemctl --user start mpris-proxy.service &
fi

if [[ -f "$launcher_dir/app/lib/libSDL3.so.0" ]]; then
    export LD_LIBRARY_PATH="$launcher_dir/app/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

"$player" --kiosk --swap-displays --startup-screen "$@"
