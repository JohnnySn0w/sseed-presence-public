"""Wrapper to run the e87 CLI from an isolated --target install, so it never
disturbs the machine's global Python packages (a global e87 install upgrades
bleak and can break other tools, e.g. esphome).

Install once (into ./e87lib next to this script, or set E87LIB elsewhere):
    py -m pip install --target tools/badge/e87lib git+https://github.com/jumpingmushroom/e87_badge@v0.1.14

Then run:
    py tools/badge/run_e87.py info  --address 00:00:5E:00:53:4A
    py tools/badge/run_e87.py text  "HELLO" --address 00:00:5E:00:53:4A
    py tools/badge/run_e87.py image pic.png --address 00:00:5E:00:53:4A
"""
import os
import sys

_here = os.path.dirname(os.path.abspath(__file__))
_libdir = os.environ.get("E87LIB", os.path.join(_here, "e87lib"))
if not os.path.isdir(_libdir):
    sys.exit(
        f"e87 lib dir not found: {_libdir}\n"
        "Install it with:\n"
        f"  py -m pip install --target {os.path.join(_here, 'e87lib')} "
        "git+https://github.com/jumpingmushroom/e87_badge@v0.1.14\n"
        "or set the E87LIB env var to an existing --target install."
    )
sys.path.insert(0, _libdir)

from e87_badge.cli import main  # noqa: E402

main()
