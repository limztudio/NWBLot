#!/usr/bin/env python3
"""Exercise single-line editing through native input and matching GPU captures."""
from __future__ import annotations

import sys

from edit_run import run
from smoke_arguments import run_ui_smoke


def main(argv):
    return run_ui_smoke(argv, run, description=__doc__, include_many_roots=True)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
