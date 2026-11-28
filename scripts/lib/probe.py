"""The debug probe wired to a board: picking it from a firmware build, locking it, and driving OpenOCD
through it."""

import ctypes
import fcntl
import json
import os
import signal
import socket
import struct
import subprocess
import tempfile
import time
from collections import namedtuple

from .common import fail, read_file
from .paths import OPENOCD, REPO

ADAPTER_KHZ = 10000
PR_SET_PDEATHSIG = 1

# A debug probe: its USB serial (None for the only one attached), its Tcl port, and the chip of the
# board it's wired to
Probe = namedtuple("Probe", "serial tcl_port chip")
DEFAULT_TCL_PORT = 6666
# Each board's probe on a bench with several, see probe_for()
BENCH_PROBES = REPO / "private/env/debug_probes.json"


def openocd_command(probe):
    """OpenOCD's command line up to the probe: its interface, and its serial where several are attached."""
    return [OPENOCD / "openocd", "-s", OPENOCD / "scripts", "-f", "interface/cmsis-dap.cfg",
            *(["-c", f"adapter serial {probe.serial}"] if probe.serial else [])]


class OpenOcd:
    """An openocd process, driven through its Tcl RPC port."""

    def __init__(self, target, probe, rescue=False):
        self.log = tempfile.NamedTemporaryFile(prefix="openocd-", suffix=".log", delete=False)
        args = OpenOcd.args(target, probe)
        if rescue:
            args += ["-c", "set RESCUE 1"]  # the target script then runs init itself
        args += ["-f", f"target/{target}.cfg", "-c", "init"]
        # in its own session, so that Ctrl+C reaches only this script, and terminated if the script dies
        # without closing it (killed)
        self.process = subprocess.Popen(args, stdout=self.log, stderr=subprocess.STDOUT, start_new_session=True,
                                        preexec_fn=lambda: ctypes.CDLL(None).prctl(PR_SET_PDEATHSIG, signal.SIGTERM))
        deadline = time.time() + 10
        while True:
            try:
                self.socket = socket.create_connection(("localhost", probe.tcl_port))
                break
            except OSError:
                if self.process.poll() is not None or time.time() > deadline:
                    self.close()
                    fail(f"Couldn't start OpenOCD on probe {probe.serial or '(the only one)'}, see {self.log.name}")
                time.sleep(0.05)

    @staticmethod
    def args(target, probe):
        args = openocd_command(probe) + ["-c", f"gdb port disabled; telnet port disabled; tcl port {probe.tcl_port}; "
                                               f"adapter speed {ADAPTER_KHZ}"]
        if target == "rp2040":
            args += ["-c", "set USE_CORE 0"]  # core 1 stays in the bootrom, unhalted
        return args

    def __enter__(self):
        return self

    def __exit__(self, exc_type, *_):
        self.close(keep_log=exc_type not in (None, KeyboardInterrupt))

    def close(self, keep_log=True):
        if getattr(self, "socket", None):
            self.socket.close()
            self.socket = None
        if self.process.poll() is None:
            self.process.terminate()
            self.process.wait()
        if not keep_log:
            os.remove(self.log.name)

    def raw(self, command):
        self.socket.sendall(command.encode() + b"\x1a")
        reply = b""
        while not reply.endswith(b"\x1a"):
            chunk = self.socket.recv(65536)
            if not chunk:
                fail(f"OpenOCD exited, see {self.log.name}")
            reply += chunk
        return reply[:-1].decode(errors="replace")

    def cmd(self, command, check=True):
        code = self.raw(f"catch {{{command}}} mite_result")
        result = self.raw("set mite_result")
        if check and code.strip() != "0":
            fail(f"OpenOCD command {command} failed: {result.strip()}")
        return result

    def read32(self, addr, count):
        words = []
        while len(words) < count:
            n = min(64, count - len(words))  # larger reads crash openocd on RISC-V
            words += [int(w, 0) for w in self.cmd(f"read_memory {addr + 4 * len(words):#x} 32 {n}").split()]
        return words

    def read_bytes(self, addr, size):
        base = addr & ~3
        words = self.read32(base, (addr + size - base + 3) // 4)
        return struct.pack(f"<{len(words)}I", *words)[addr - base : addr - base + size]

    def write32(self, addr, words):
        for i in range(0, len(words), 64):
            chunk = " ".join(f"{w:#x}" for w in words[i : i + 64])
            self.cmd(f"write_memory {addr + 4 * i:#x} 32 {{{chunk}}}")

    def write_bytes(self, addr, data):
        """addr must be word-aligned, the last word is padded with zeros"""
        data = bytes(data) + bytes(-len(data) % 4)
        self.write32(addr, list(struct.unpack(f"<{len(data) // 4}I", data)))


def rescued(chip, probe):
    """OpenOCD on core 0 after a rescue reset, which stops the cores in the bootrom whatever ran before
    (even a hung RISC-V image), at the default clock and voltage. Core 0 is halted, with XIP reads
    enabled."""
    if chip == "rp2040":
        # The target script resets the chip and exits, then the bootrom waits for the debugger.
        args = OpenOcd.args(chip, probe) + ["-c", "set RESCUE 1", "-f", "target/rp2040.cfg"]
        result = subprocess.run(args, capture_output=True, text=True, timeout=10)
        if "Rescue failed" in result.stdout + result.stderr:
            fail(f"Rescue reset failed: {(result.stdout + result.stderr).strip()}")
        ocd = OpenOcd(chip, probe)
        ocd.cmd("halt")
    else:
        ocd = OpenOcd(chip, probe, rescue=True)
        ocd.cmd("rp2350.cm0 arp_examine; rp2350.cm1 arp_examine; targets rp2350.cm0; halt")
    enable_xip_reads(ocd, chip)
    return ocd


def enable_xip_reads(ocd, chip):
    ocd.cmd("rp2xxx rom_api_call IF; rp2xxx rom_api_call CX" if chip == "rp2040" else "rp2xxx rom_api_call FC")


def park(chip, probe):
    """Rescue reset: stops the cores in the bootrom, at the default clock and voltage."""
    with rescued(chip, probe):
        pass


def probe_for(board, platform, chip, serial):
    """The probe given by its serial, else the board's on a bench with several, where BENCH_PROBES maps
    each board (PICO_BOARD, or "PICO_BOARD_riscv" for a board kept for the RISC-V builds) to
    {"serial": ..., "tcl_port": ...}, else the only one attached."""
    bench = json.loads(read_file(BENCH_PROBES, "bench probes")) if os.path.exists(BENCH_PROBES) else {}
    if serial:
        tcl_port = next((p.get("tcl_port", DEFAULT_TCL_PORT) for p in bench.values() if p["serial"] == serial), DEFAULT_TCL_PORT)
        return Probe(serial, tcl_port, chip)
    if not bench:
        return Probe(None, DEFAULT_TCL_PORT, chip)
    # never a guess, which could write to another board
    probe = ("riscv" in platform and bench.get(f"{board}_riscv")) or bench.get(board)
    if not probe:
        fail(f"No probe for {board} ({platform}) in {BENCH_PROBES}: add it, or give --probe")
    return Probe(probe["serial"], probe.get("tcl_port", DEFAULT_TCL_PORT), chip)


def firmware_build(build, serial):
    """A firmware build folder's CMake cache, and the probe of the board it's for."""
    path = os.path.join(build, "CMakeCache.txt")
    if not os.path.exists(path):
        fail(f"{build} isn't a configured build folder")
    cache = {}
    for line in read_file(path, "CMake cache").decode().splitlines():
        key, separator, value = line.partition("=")
        if separator and not line.startswith(("#", "//")):
            cache[key.partition(":")[0]] = value
    platform = cache.get("PICO_PLATFORM", "")
    if not platform.startswith(("rp2040", "rp2350")):
        fail(f"{build} isn't a firmware build (PICO_PLATFORM: {platform or 'none'})")
    return cache, probe_for(cache.get("PICO_BOARD"), platform, platform[:6], serial)


def lock_probe(probe):
    """At most one device.py can use a probe at a time: a second one fails instead of resetting the
    board under the first."""
    path = os.path.join(tempfile.gettempdir(), f"mite_{probe.serial or 'probe'}.lock")
    fd = os.open(path, os.O_CREAT | os.O_RDWR, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        os.close(fd)
        fail(f"Probe {probe.serial or '(the only one)'} is busy (another device.py is using it)")
    return fd


def add_build_options(parser, verb):
    """The firmware build, first, then --probe."""
    parser.add_argument("build", metavar="BUILD", help=f"the firmware build to {verb}: its name, for ../mite_build_NAME, or its folder (with a slash)")
    parser.add_argument("--probe", metavar="SERIAL", help="the debug probe's USB serial, where several are attached")
