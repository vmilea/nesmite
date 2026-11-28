"""Where the repo, the folders beside it and the Pico SDK's tools are."""

from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
ROMS = REPO.parent / "roms"
TEST_ROMS = ROMS / "nes_test_roms"
RUN = REPO.parent / "mite_run"  # where the PC programs run, reading nes20.db
PLAN = REPO / "private/test_plan"
PICO_SDK = Path.home() / ".pico-sdk"
TOOLCHAIN = PICO_SDK / "toolchain/15_2_Rel1/bin"
OPENOCD = PICO_SDK / "openocd/0.12.0+dev"


def build(name):
    return REPO.parent / f"mite_build_{name}"


def is_build_name(build):
    """A build is given by its name (see scripts/build.sh), or by its folder's path, which has a slash."""
    return "/" not in str(build)


def add_build_options(parser, verb, default=None):
    """--build, required unless there's a default."""
    parser.add_argument("--build", metavar="NAME|DIR", required=default is None, default=default,
                        help=f"the build to {verb}: its name, for ../mite_build_NAME, or its folder (with a slash)"
                        + (f" (default: {default})" if default else ""))


def chosen_build(args):
    """The build folder that --build gives."""
    return build(args.build) if is_build_name(args.build) else Path(args.build)
