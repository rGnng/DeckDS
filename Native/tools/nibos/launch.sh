#!/usr/bin/env bash
set -euo pipefail

launcher_dir=$(dirname -- "$(readlink -f -- "$0")")
export SDL_VIDEODRIVER=kmsdrm
export SDL_KMSDRM_ATOMIC=0
export SDL_AUDIO_DRIVER=${SDL_AUDIO_DRIVER:-pipewire,pulseaudio}
export DECKDS_WEB_FORWARD_PORT=${DECKDS_WEB_FORWARD_PORT:-10028}

restore_keys=false
cleanup() {
    local job
    for job in $(jobs -p); do
        kill "$job" 2>/dev/null || true
        wait "$job" 2>/dev/null || true
    done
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

if systemctl is-active --quiet nibos-keys; then
    sudo -n systemctl stop nibos-keys
    restore_keys=true
fi

show_starting_picture() {
    local attempt
    for ((attempt = 0; attempt < 5; ++attempt)); do
        if /usr/lib/nibos/splash --hold "$launcher_dir/starting.pspl"; then
            return
        fi
        sleep .15
    done
}
# The boot splash can still own the displays when the user service first starts.
if [[ -x /usr/lib/nibos/splash && -r "$launcher_dir/starting.pspl" ]]; then
    show_starting_picture &
fi

if ! systemctl is-active --quiet bluetooth.service; then
    sudo -n systemctl start bluetooth.service &
fi

if command -v mpris-proxy >/dev/null; then
    systemctl --user start mpris-proxy.service &
fi

"$player" --kiosk --swap-displays "$@"
