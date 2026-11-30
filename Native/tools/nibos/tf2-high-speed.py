import fcntl
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import signal
import sys
import time


CONTROLLER = "fe2c0000.mmc"
DRIVER = Path("/sys/bus/platform/drivers/dwmmc_rockchip")
HOST = Path("/sys/class/mmc_host/mmc1/device")
CAPS = Path("/sys/kernel/debug/mmc1/caps")
BLOCK = Path("/sys/block/mmcblk1")
MOUNT = Path("/mnt/ds")
SD_HIGH_SPEED = 1 << 2
SDR104 = 1 << 19


def wait_for(check, seconds, interval=0.05):
    deadline = time.monotonic() + seconds
    while not check():
        if time.monotonic() >= deadline:
            return False
        time.sleep(interval)
    return True


def set_high_speed():
    if not wait_for(CAPS.exists, 2, 0.001):
        raise TimeoutError("TF2 capabilities did not reappear")
    caps = int(CAPS.read_text(), 0)
    if not caps & SD_HIGH_SPEED:
        raise RuntimeError("TF2 does not advertise SD High Speed")
    fallback = caps & ~SDR104
    CAPS.write_text(f"0x{fallback:08x}\n")
    if int(CAPS.read_text(), 0) != fallback:
        raise RuntimeError("Could not verify the TF2 capability change")


def reprobe():
    # Register caps as the host comes back, before it starts card detection.
    # Finish rebinding even if the launcher is stopped during this operation.
    old_mask = signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT, signal.SIGTERM})
    try:
        if BLOCK.exists() or MOUNT.is_mount():
            return
        (DRIVER / "unbind").write_text(CONTROLLER)
        try:
            with ThreadPoolExecutor(max_workers=1) as worker:
                fallback = worker.submit(set_high_speed)
                (DRIVER / "bind").write_text(CONTROLLER)
                fallback.result()
        finally:
            if not (DRIVER / CONTROLLER).exists():
                (DRIVER / "bind").write_text(CONTROLLER)
    finally:
        signal.pthread_sigmask(signal.SIG_SETMASK, old_mask)


def prepare_tf2():
    if not (DRIVER / CONTROLLER).exists() or HOST.resolve().name != CONTROLLER:
        return "unavailable"
    if MOUNT.is_mount():
        return "mounted"
    if not BLOCK.exists():
        caps = int(CAPS.read_text(), 0)
        if caps & SDR104 and caps & SD_HIGH_SPEED:
            reprobe()
    if not wait_for(BLOCK.exists, 2):
        return "absent"
    if not wait_for(MOUNT.is_mount, 6):
        raise TimeoutError(f"TF2 card appeared but did not mount at {MOUNT}")
    return "mounted"


if __name__ == "__main__":
    try:
        with open("/run/deckds-tf2.lock", "a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            print(prepare_tf2())
    except (OSError, RuntimeError, ValueError) as error:
        sys.exit(f"TF2 startup: {error}")
