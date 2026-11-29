#!/usr/bin/env bash
set -euo pipefail

runtime=/run/deckds-cover-art
drop_in=90-deckds-cover-art.conf
override=/run/systemd/system/bluetooth.service.d/$drop_in
responder=deckds-cover-art.service

restore_bluez() {
    if systemctl --user is-active --quiet "$responder"; then
        systemctl --user stop "$responder"
    fi
    if [[ -f "$override" ]]; then
        sudo -n rm -f -- "$override"
        sudo -n systemctl daemon-reload
        sudo -n systemctl restart bluetooth.service
    fi
}

case "${1:-}" in
    stop)
        restore_bluez
        exit
        ;;
    start)
        if [[ $# != 2 ]]; then
            printf 'Usage: %s start BUNDLE_DIRECTORY\n' "$0" >&2
            exit 2
        fi
        bundle=$(realpath -e -- "$2")
        ;;
    *)
        printf 'Usage: %s start BUNDLE_DIRECTORY | stop\n' "$0" >&2
        exit 2
        ;;
esac

if [[ -f "$override" ]]; then
    printf 'The DeckDS cover art override is already installed. Stop it before upgrading.\n' >&2
    exit 1
fi
if [[ ! -x "$bundle/bluetoothd" || ! -x "$bundle/obexd" ]]; then
    printf 'Expected bluetoothd and obexd in %s\n' "$bundle" >&2
    exit 1
fi
shopt -s nullglob
libraries=("$bundle"/lib/*.so*)
"$bundle/bluetoothd" --version
LD_LIBRARY_PATH="$bundle/lib" "$bundle/obexd" --help >/dev/null

sudo -n install -d -o root -g root -m 0755 "$runtime" "$runtime/lib"
sudo -n install -o root -g root -m 0755 "$bundle/bluetoothd" "$bundle/obexd" "$runtime/"
if (( ${#libraries[@]} )); then
    sudo -n install -o root -g root -m 0644 "${libraries[@]}" "$runtime/lib/"
fi

trap 'restore_bluez' ERR
sudo -n systemctl edit --runtime --drop-in="$drop_in" --stdin bluetooth.service <<UNIT
[Service]
ExecStart=
ExecStart=$runtime/bluetoothd --debug=*/profiles/audio/avrcp.c:*/src/profile.c
UNIT
sudo -n systemctl restart bluetooth.service
systemd-run --user --collect --unit="$responder" --property=Type=exec --property=Restart=on-failure \
    --setenv=LD_LIBRARY_PATH="$runtime/lib" "$runtime/obexd" --nodetach --plugin=bluetooth,bip_avrcp
trap - ERR

printf 'The Bluetooth cover art test is active until reboot.\n'
