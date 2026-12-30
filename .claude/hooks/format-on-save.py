#!/usr/bin/env python3
# Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
#
# SPDX-License-Identifier: MIT
"""Claude Code PostToolUse hook: check the formatting of a just-edited C++ file.

Runs clang-format in dry-run mode on the one file an Edit or Write touched and
hands any difference back to the agent as context, so a formatting regression
shows up at the edit instead of in CI.

  - It reports and never rewrites: the agent runs clang-format itself, and a file
    is never changed behind its back.
  - Only the pinned clang-format is trusted. Another version formats differently,
    so its verdict would be noise; the hook then stays silent.
  - It never blocks and never raises: any failure exits 0.
"""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

PINNED_VERSION = "23.1.0"
CXX_SUFFIXES = {".h", ".hpp", ".cpp", ".cc", ".cxx"}
TIMEOUT_S = 20
MAX_CONTEXT_CHARS = 4000


def repo_root() -> Path:
    """Resolve the repository root: CLAUDE_PROJECT_DIR when set, else this file's location."""
    override = os.environ.get("CLAUDE_PROJECT_DIR", "")
    if override:
        return Path(override).resolve()
    return Path(__file__).resolve().parents[2]


def run(args: list[str], cwd: Path) -> subprocess.CompletedProcess:
    """Run a command quietly with the hook's timeout."""
    return subprocess.run(args, capture_output=True, text=True, timeout=TIMEOUT_S, cwd=str(cwd))


def main() -> None:
    event = json.load(sys.stdin)
    raw_path = (event.get("tool_input") or {}).get("file_path")
    if not raw_path:
        return

    edited = Path(str(raw_path)).resolve()
    root = repo_root()
    if edited.suffix.lower() not in CXX_SUFFIXES or not edited.is_file():
        return
    if root not in edited.parents:
        return

    clang_format = shutil.which("clang-format")
    if not clang_format or PINNED_VERSION not in run([clang_format, "--version"], root).stdout:
        return

    result = run([clang_format, "--dry-run", "--Werror", str(edited)], root)
    if result.returncode == 0:
        return

    report = (result.stderr or result.stdout).strip()[:MAX_CONTEXT_CHARS]
    context = (
        f"clang-format {PINNED_VERSION} would change {edited.relative_to(root)} "
        "(the file just edited). CI fails on this: run clang-format -i on it.\n\n" + report
    )
    payload = {"hookSpecificOutput": {"hookEventName": "PostToolUse", "additionalContext": context}}
    print(json.dumps(payload))


if __name__ == "__main__":
    try:
        main()
    except Exception:
        pass
    sys.exit(0)
