"""Running mite_headless as the tests do: a build's, from ../mite_run (where it reads nes20.db), on all
cores at once."""

import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from .common import fail
from .paths import REPO, RUN, build, is_build_name


def split_options(argv):
    """The script's own arguments, and the mite_headless options after "--"."""
    if "--" not in argv:
        return argv, []
    return argv[: argv.index("--")], argv[argv.index("--") + 1 :]


def runner(build_dir=None):
    """mite_headless of a build folder, or of a build given by its name (by default release), brought up
    to date first."""
    build_dir = build_dir or "release"
    if is_build_name(build_dir):
        if subprocess.run([REPO / "scripts/build.sh", build_dir]).returncode:
            sys.exit(1)
        build_dir = build(build_dir)
    path = Path(build_dir).resolve() / "mite_headless"
    if not os.access(path, os.X_OK):
        fail(f"{path} not found")
    return path


def run(runner, *args):
    """Its exit code and output (stderr is dropped)."""
    result = subprocess.run([runner, *map(str, args)], cwd=RUN, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True, errors="replace")
    return result.returncode, result.stdout


def state(output):
    """The final state's hash, as --state-hash prints it, or None."""
    return next((line for line in output.splitlines() if line.startswith("STATE")), None)


def parallel(function, items):
    """The function's results for the items, in order, run on all cores."""
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        return list(pool.map(function, items))
