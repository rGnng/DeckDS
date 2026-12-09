# <img src="Native/assets/deckds-logo.svg" width="280" alt="DeckDS">

**DeckDS** is a native dual-screen music player built for the **ANBERNIC RG DS Plus** handheld (dual 4.3" `1024 × 768` IPS displays, RK3568, 64-bit Linux).

The SDL3 desktop preview is a design and testing aid.

- [`Native/`](Native/) contains the handheld app and desktop preview.
- [`Archive/Design/`](Archive/Design/) holds the retired HTML prototype and its [original handoff](Archive/Design/DESIGN.md).

## RG DS Plus on nibOS

Put the ARM64 `DeckDS` executable at `app/DeckDS` relative to the nibOS launcher. Run `launch.sh` to start DeckDS in kiosk mode. [nibOS launcher](Native/tools/nibos/launch.sh)

The launcher sets `SDL_VIDEODRIVER=kmsdrm` and `SDL_KMSDRM_ATOMIC=0` and passes `--kiosk --swap-displays`. Kiosk mode uses both hardware backlights for screen brightness on nibOS. The controls follow changes from the system's brightness shortcut.

For the shorter Function 1 release delay, apply the [120 ms Guide patch](Native/tools/nibos/sdl-guide-delay.patch) to SDL `release-3.4.20` and build a shared ARM64 SDL library with KMSDRM. Set `-DSDL_UNIX_CONSOLE_BUILD=ON` for a KMSDRM-only build. Install the built library as `app/lib/libSDL3.so.0` relative to the nibOS launcher. The launcher loads that copy for DeckDS.

Build with `libpulse` to sync the DeckDS and Web Config volume controls with the active PipeWire output in nibOS kiosk mode. Volume and mute changes from the handheld's buttons or the system are reflected in DeckDS.

On Linux, DeckDS exposes playback controls and track metadata over MPRIS. The nibOS [launcher](Native/tools/nibos/launch.sh) starts the OS's `mpris-proxy` service so Bluetooth receivers can control playback and read title, artist, and album. The [cover art test launcher](Native/tools/nibos/cover-art-test.sh) accepts a bundle with patched BlueZ and OBEX binaries for AVRCP Cover Art. Its override lasts until reboot and can be removed sooner with `cover-art-test.sh stop`.

## Playback and settings

The library starts empty. Add a music folder through **Web Config → Library → Add**.

On the handheld, press **Start** for play or pause, **X** to cycle Cover, VU, Spectrum, and Track Details, and **L1/R1** to change tabs. The second bottom-left button opens **Audio Output**. Press **Up** at the top of a library view to reveal its toolbar. On the Deck tab, hold the D-pad **Up** or **Down** to adjust volume repeatedly.

In a top-level list or grid, tap **B** to reset the viewport and cursor to the start. In Queue, it resets to the first Up Next song. Hold **B** for half a second and release to return to Deck.

On the Deck tab, **Select** opens Settings. **Time Format** switches the local time between 12-hour and 24-hour display on the top screen.

DeckDS remembers the theme, accent colors, audio settings, library layout and sorting, and the last tab. It restores favorites, playlists, the queue, and the last track and position. Playback opens paused.

DeckDS stores settings in `./conf/settings.conf` and the library index in `./conf/library.sqlite`, relative to its working directory. The nibOS launcher uses its own directory. You can set `DECKDS_CONFIG_DIR` to choose another location. On macOS, when Finder opens DeckDS with `/` as its working directory, DeckDS uses the `conf` subdirectory of its application support folder. First launch imports existing DeckDS preferences and the library index when the destination is empty.

Queue shows Played and Up Next with the current song between them. Opening Queue starts at Up Next and focuses its first song. Selecting a song plays it immediately and keeps the remaining Up Next order. After the queue finishes, Play starts the played sequence again.

## Local music library

DeckDS opens the combined catalog from `conf/library.sqlite`, then checks the configured folders in the background. Library scans read audio files without modifying them. The combined library keeps its saved playback position, queue, history, favorites, and playlists across restarts.

Under **Deck Settings → Library**, **Quick Scan** and **Full Scan** read tags for new files and reuse indexed metadata when both file size and modification time match. The preview’s **Rescan** button runs a quick scan. If a scan finds missing files, **Keep** leaves them in the index and marks them in Get Info. **Remove** drops the missing entries from the index. **Sync** starts the configured library or opens a picker if several enabled libraries have a Sync URL. The top status bar shows the sync icon during transfers, and DeckDS runs a Quick Scan after each completed sync.

DeckDS reads, decodes, and resizes visible embedded or folder covers in the background. Artwork thumbnails share one compressed 256 × 256 file per source. The Deck waveform uses fixed-scale RMS and caches the previous track and first Up Next waveform in the background. Set the folder for artwork and waveforms under **Library → Cache path** in Web Config.

Audio playback uses a shared 128 MiB RAM cache. DeckDS buffers the current file before playback, preloads the next queued file in the background, and keeps the previous file when space allows. Files larger than the cache stream directly from disk.

## Web Config

Install `libmicrohttpd` and `openssl@3` with Homebrew on macOS or `libmicrohttpd-dev` and `libssl-dev` on Debian or Ubuntu, then reconfigure and rebuild. On macOS, include `-DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"` in the CMake configure command.

Web Config starts with DeckDS and listens on all IPv4 interfaces at port 8080. Open `http://127.0.0.1:8080` on the same computer. From another device, use the IPv4 address of the computer running DeckDS and port 8080. The Web Config password defaults to empty. A password enables the sign-in dialog. The browser remembers sign-in using a persistent cookie. Changing or clearing the password invalidates earlier cookies. DeckDS serves Bootstrap and all other browser assets locally.

When forwarding port 8080 to a different local port, set `DECKDS_WEB_FORWARD_PORT` to that local port when launching DeckDS. Open `http://127.0.0.1:<port>` in the browser.

The browser shows the active library, scan progress, and Now Playing. The Now Playing controls operate the DeckDS player, including previous and next track, play and pause, seeking, volume, and mute. Scans and missing-file decisions share the same state with the SDL3 app. Theme, accent color, brightness, clock format, SFX, SFX volume, SFX output, and lid behavior apply live. nibOS owns brightness in kiosk mode. The preview settings file stores the other controls and the desktop brightness level.

Set **Sync URL** and **Sync Quality** in the library’s **Add** or **Edit** dialog. New libraries default to **AAC 256 kbps**. Use the server address, such as `http://192.168.1.20:8768/`, and enter the DeckDS library identifier as the server’s namespace. DeckDS finds the sync endpoint automatically. Press **Sync** in the library row to pull files. Saving an empty URL disables sync for that library. DeckDS uses `curl` for transfers.

**Original** copies the source bytes. **AAC 192 kbps** and **AAC 256 kbps** ask the Mac to encode supported tracks whose source bitrate exceeds the selected rate. Tracks at or below the selected rate are copied as-is. In an existing folder, Sync keeps local audio when the relative folder and filename stem match, even if the extension differs. DeckDS can replace a copy it previously synced when you change quality. If a file fails to sync, DeckDS reports it and continues with the other files. Song IDs use the original relative paths, so switching from MP3 or FLAC to AAC preserves queue and playlist references. **Remove synced files deleted from the server** is checked by default in each library’s sync settings. It removes previously synced copies after the server confirms a complete listing. Files added directly to the handheld and locally edited copies are kept.

**Library** lists music folders by their identifiers. Use **Add** to add a folder and **Edit** to update its settings. Saving a changed identifier updates that library’s namespace and song IDs immediately. Queue, history, playlists, and stars follow the change during playback. Album and artist IDs still derive from the tags. Fill in **Relocate to** in **Edit** to preview matches by full relative path and review unmatched files before moving.

Choose **Edit → Download playlists** to download `<library-uuid>.json` in your browser. The JSON contains the publisher UUID and each playlist’s UUID, name, and song UUIDs with their zero-based positions in the full playlist. It includes a **Star** playlist with the selected library’s starred songs. The Star playlist UUID is shared across that publisher’s library exports.

Use **Disable** in **Edit** to take a library out of browsing, scanning, and playback. **Delete** is available for disabled libraries. After confirmation, DeckDS backs up the index and playback settings, then removes the library’s indexed tracks and their playlist references. Audio files stay on disk.

See [Library namespaces and UUIDs](docs/library-identity.md) for the ID formulas, database writes, and upgrade behavior.

**Connectivity** scans for visible open and WPA Personal Wi-Fi networks and joins them through NetworkManager on Linux or CoreWLAN on macOS. **Manual** joins a network by SSID and password. Linux requires GIO at build time and a NetworkManager-managed adapter at runtime. **Bluetooth Audio** discovers, pairs, connects, and forgets devices through the same BlueZ controller as the Deck on Linux. The macOS preview uses demo Bluetooth devices.

Under **Deck Settings → Updates**, use **Edit URL** to save or clear the device’s OTA URL. **Update** is disabled pending hardware support.

**Debug** opens the live diagnostics page at `/debug`. `GET /api/debug` returns the versioned JSON snapshot and the latest 96 in-memory DeckDS log entries. Use it to inspect the SDL display and audio drivers, active audio rates, controller and touch devices, power, memory, and scan status.

## nibOS troubleshooting

### Disable Wi-Fi roaming scans on nibOS

Under **Deck Settings → Wi-Fi**, choose **Off**, **Off when BT connected**, or **On**.

To permanently disable automatic roaming scans on the handheld, run `sudoedit /etc/iwd/main.conf` and add the following. If the file already has a `[Scan]` section, add the setting there.

```ini
[Scan]
DisableRoamingScan=true
```

Apply it with `sudo systemctl restart iwd`. This briefly drops Wi-Fi, including any SSH session using Wi-Fi. The setting applies across reboots and can make the handheld hold on to a weak access point as you move. Manual scans are still available. To restore automatic roaming scans, remove the setting and restart iwd again. [iwd configuration reference](https://kernel.googlesource.com/pub/scm/network/wireless/iwd/+/master/src/iwd.config.rst#423)

### Bluetooth AAC on nibOS

**Known issue on PipeWire 1.6.12.** Bluetooth AAC stuttered during playback on the tested AirPods. Switching their playback profile to SBC cleared the stutter. The cause is unconfirmed. Use SBC for regular playback until the AAC issue is resolved.

nibOS ships without PipeWire’s Bluetooth AAC plugin. These manual steps enable AAC for testing with compatible headphones. [nibOS Bluetooth AAC notes](https://github.com/abradburne/nibos/blob/main/rootfs/no-fdk-aac/README.md)

1. Check that the installed and repository versions of `pipewire-audio` match. If they differ, update nibOS first and check again.

   ```sh
   pacman -Q pipewire-audio
   pacman -Si pipewire-audio
   ```

2. Edit `/etc/pacman.conf` as root and remove this line so pacman can install the AAC plugin.

   ```ini
   NoExtract = usr/lib/spa-0.2/bluez5/libspa-codec-bluez5-aac.so
   ```

3. Install `libfdk-aac` and reinstall the matching `pipewire-audio` package. Confirm removal of `nibos-no-fdk-aac` when prompted.

   ```sh
   sudo pacman -S libfdk-aac pipewire-audio
   ```

4. Restart WirePlumber as the user running DeckDS.

   ```sh
   systemctl --user restart wireplumber
   ```

5. Disconnect and reconnect the headphones. Check for `AAC` beside the device name in DeckDS Audio Output or verify the active codec on the command line.

   ```sh
   pactl list sinks | grep -F 'api.bluez5.codec = "aac"'
   ```

If AAC stutters, run `pactl list cards` and find the Bluetooth card name and the profile labeled `codec SBC`. Select that profile with `pactl set-card-profile` followed by the card name and profile name. With AAC installed, the SBC profile is usually named `a2dp-sink-sbc`.

### TF2 microSD workaround on nibOS

On the RG DS Plus, `mmc1: tuning execution failed: -5` and `All phases bad!` at 150 MHz indicate that TF2 failed to initialize the card in SDR104 mode. Switching TF2 to 50 MHz SD High Speed allowed the tested 256 GB card to mount at `/mnt/ds`.

Place [tf2-high-speed.py](Native/tools/nibos/tf2-high-speed.py) beside the nibOS [launch.sh](Native/tools/nibos/launch.sh). Leave the card inserted across reboots. The launcher retries an uninitialized TF2 card at 50 MHz, and the DeckDS splash shows **SD Card** status while waiting for nibOS to mount it at `/mnt/ds`. DeckDS continues after a short timeout if the card or mount is unavailable.

To apply the workaround manually, follow these steps after each reboot.

1. With the handheld running, use `sudo umount /mnt/ds` if the card is mounted. Remove the TF2 card and leave the TF1 boot card inserted.

2. Run this on the handheld. It checks that `mmc1` is the TF2 controller and clears only the SDR104 capability. [Linux MMC capability definitions](https://github.com/torvalds/linux/blob/master/include/linux/mmc/host.h)

   ```sh
   (
     set -eu
     test "$(basename "$(readlink -f /sys/class/mmc_host/mmc1/device)")" = fe2c0000.mmc
     test ! -b /dev/mmcblk1
     caps=$(sudo cat /sys/kernel/debug/mmc1/caps)
     printf '0x%08x\n' "$((caps & ~(1 << 19)))" | sudo tee /sys/kernel/debug/mmc1/caps
   )
   ```

3. Reinsert the TF2 card. Check that the actual clock is `50000000 Hz` and that nibOS mounted the card at `/mnt/ds`.

   ```sh
   sudo cat /sys/kernel/debug/mmc1/ios
   findmnt /mnt/ds
   ```

## Desktop design preview

On macOS, install the build dependencies and run these commands from the repository root.

```sh
brew install cmake sdl3 sdl3_ttf sdl3_image
cmake -S Native -B Native/build -DCMAKE_PREFIX_PATH="$(brew --prefix)" -DCMAKE_BUILD_TYPE=Release
cmake --build Native/build --parallel
open Native/build/DeckDS.app
```

On Linux, install CMake and the SDL3, SDL3_ttf and SDL3_image development packages with SDL_image SVG support. Configure and build with the same commands, omitting the Homebrew prefix if the libraries are installed system-wide. Launch `Native/build/DeckDS`.

The **Audio** tab beside **Settings** lists the built-in and Bluetooth outputs. On the handheld, the first lower-left button cycles **Settings**, **Audio**, and closed. The second lower-left button opens **Audio** directly. **Select** stars or unstars the current track. With a paired device selected, press **Y** twice to unpair it. Compatible AirPods report individual earbud battery levels and can expose Noise Control in the **Audio** tab.

Bluetooth pairing uses demo devices on macOS. On Linux, install the GIO development package (`gio-2.0` in pkg-config) at build time and run with BlueZ and an enabled adapter to discover and pair audio devices. Playback in the preview uses the host’s default audio output.

Run with `--bluetooth-demo` to open Audio Output with ten simulated paired devices. On macOS, use `open -n Native/build/DeckDS.app --args --bluetooth-demo`. Changes to the simulated devices are discarded on exit.

The main window scales two fixed 1024 × 768 panels. The right panel provides clickable RG DS Plus controls, theme switching, and five display modes. **Fit** fills the available space. **Integer** snaps to a whole-number pixel scale with a minimum of 1×. **1× Pixels** and **2× Pixels** use 1024 × 768 and 2048 × 1536 backing pixels per panel. **Studio Display 5K / 1:1** calibrates for the 27-inch, 218 PPI Studio Display and targets 87.4 × 65.5 mm per panel. Use the display's native Retina mode for physical pixel matching. Right-drag or Option-scroll to pan an oversized preview.

Click the lower panel to simulate touch. Use **Keys** for keyboard shortcuts or **F2** to cycle display modes. Run with `--panels` to preview the two panels in separate windows. On macOS, use `open Native/build/DeckDS.app --args --panels`.

In the preview, **Space** controls playback, **C** cycles the top views, **Q/E** switch tabs, and **/** opens search. **D** cycles **Settings**, **Audio**, and closed. **O** opens **Audio**, and **Tab** stars or unstars the current track.

For music library and playback testing, install FFmpeg and SQLite development libraries and pkg-config, then configure and rebuild. On macOS, use `brew install ffmpeg pkgconf` and the SQLite library from the macOS SDK. On Debian or Ubuntu, install `pkg-config libavformat-dev libavcodec-dev libavutil-dev libswresample-dev libsqlite3-dev libicu-dev`.

```sh
# macOS
open -n Native/build/DeckDS.app --args --music-path "/path/to/Music"
# Linux
Native/build/DeckDS --music-path "/path/to/Music"
```

Use **Music Folder** in the preview’s left column to add a music folder. Run with `--dump-views <dir>` to save PNGs of the empty Deck, library, and settings views.
