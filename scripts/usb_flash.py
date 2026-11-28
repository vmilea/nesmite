#!/usr/bin/env python3
"""Installs mite.uf2 over USB on a board whose debug probe drives only its reset, as holding BOOTSEL and
copying the file would.

  scripts/usb_flash.py BUILD [--probe SERIAL]

The build needs MITE_BOOTSEL_VIA_DOUBLE_RESET. The board's probe, picked by --probe or
private/env/debug_probes.json as for device.py, has its reset output (GP1 on Debugprobe on Pico) wired to the
board's RUN pin (RST on the Feathers), grounds joined. The script resets the board twice, which starts its
BOOTSEL, then loads the file with picotool and starts it.
"""

import argparse
import glob
import os
import subprocess
import time

from lib import paths
from lib.common import fail
from lib.paths import PICO_SDK
from lib.probe import add_build_options, firmware_build, lock_probe, openocd_command

BOOTSEL_USB_IDS = {("2e8a", "0003"), ("2e8a", "000f")}  # the RP2040's, the RP2350's
RESET_PULSE = "adapter assert srst; sleep 10; adapter deassert srst"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    add_build_options(parser, "install")
    args = parser.parse_args()
    build = paths.chosen_build(args)

    cache, probe = firmware_build(build, args.probe)
    if cache.get("MITE_BOOTSEL_VIA_DOUBLE_RESET") != "ON":
        fail(f"{build} needs MITE_BOOTSEL_VIA_DOUBLE_RESET: cmake {build} -DMITE_BOOTSEL_VIA_DOUBLE_RESET=ON")
    probe_lock = lock_probe(probe)  # held until the script exits
    subprocess.run(["cmake", "--build", build, "--target", "mite_uf2"], check=True)

    print("Resetting the board twice", flush=True)
    # the second reset once the first start reached the loader, within the 200 ms it waits for it
    ocd = subprocess.run([*openocd_command(probe),
                          "-c", "transport select swd; adapter speed 1000; reset_config srst_only srst_open_drain",
                          "-c", "gdb port disabled; telnet port disabled; tcl port disabled",
                          "-c", f"init; {RESET_PULSE}; sleep 120; {RESET_PULSE}; shutdown"],
                         capture_output=True, text=True)
    if ocd.returncode:
        fail(f"OpenOCD failed:\n{ocd.stdout}{ocd.stderr}")

    def in_bootsel():
        for d in glob.glob("/sys/bus/usb/devices/*/idVendor"):
            d = os.path.dirname(d)
            with open(os.path.join(d, "idVendor")) as v, open(os.path.join(d, "idProduct")) as p:
                if (v.read().strip(), p.read().strip()) in BOOTSEL_USB_IDS:
                    return True
        return False

    deadline = time.time() + 5
    while not in_bootsel():
        if time.time() > deadline:
            fail("The board didn't start BOOTSEL: check the wiring, and that it runs a loader built with the option")
        time.sleep(0.1)

    picotools = sorted(glob.glob(os.path.join(PICO_SDK, "picotool/*/picotool/picotool")))
    if not picotools:
        fail(f"No picotool in {PICO_SDK}")
    subprocess.run([picotools[-1], "load", "-x", os.path.join(build, "mite.uf2")], check=True)


if __name__ == "__main__":
    main()
