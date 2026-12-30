#!/usr/bin/env python3
# Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
#
# SPDX-License-Identifier: MIT
"""Claude Code hook: ask before editing a file that was modified before the session.

A file that is already modified or untracked when a session starts is the
maintainer's work in progress. This hook makes the first edit of such a file
ask for confirmation. One script serves three events:

  SessionStart - record what `git status --porcelain` lists.
  PreToolUse   - answer "ask" for an Edit or Write on a recorded file.
  PostToolUse  - the edit ran, so the maintainer allowed it: stop asking for it.

The record lives in the system temp directory, keyed by session id, so the hook
never dirties the tree. It fails open: any error exits 0 and blocks nothing.
"""

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

GIT_TIMEOUT_S = 10
PURGE_AGE_S = 7 * 86400
STATE_DIR = Path(tempfile.gettempdir()) / "claude-qsimpleupdater-dirty-guard"


def repo_root() -> Path:
    """Resolve the repository root: CLAUDE_PROJECT_DIR when set, else this file's location."""
    override = os.environ.get("CLAUDE_PROJECT_DIR", "")
    if override:
        return Path(override).resolve()
    return Path(__file__).resolve().parents[2]


def state_file(event: dict) -> Path:
    """Map the session id to its record, with a name safe for any filesystem."""
    session = str(event.get("session_id") or "default")
    safe = "".join(c if c.isalnum() or c in "-_" else "_" for c in session)
    return STATE_DIR / f"{safe}.json"


def dirty_paths(root: Path) -> list[str]:
    """List the paths git reports as modified or untracked, relative to the repository."""
    result = subprocess.run(
        ["git", "status", "--porcelain"],
        capture_output=True,
        text=True,
        timeout=GIT_TIMEOUT_S,
        cwd=str(root),
    )
    if result.returncode != 0:
        return []

    paths = []
    for line in result.stdout.splitlines():
        if len(line) < 4:
            continue
        path = line[3:].split(" -> ")[-1]
        paths.append(path.strip('"'))
    return paths


def save(path: Path, state: dict) -> None:
    """Write the record of one session."""
    STATE_DIR.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(state), encoding="utf-8")


def load(event: dict, root: Path) -> dict:
    """Read the record of this session, taking it now if SessionStart never ran."""
    path = state_file(event)
    if path.is_file():
        return json.loads(path.read_text(encoding="utf-8"))

    state = {"dirty": dirty_paths(root), "approved": []}
    save(path, state)
    return state


def guarded_target(event: dict, root: Path, state: dict) -> str | None:
    """Return the edited path when it is recorded and not yet approved, else None."""
    raw = (event.get("tool_input") or {}).get("file_path")
    if not raw:
        return None

    rel = os.path.relpath(os.path.abspath(str(raw)), str(root)).replace(os.sep, "/")
    if rel.startswith("..") or rel in state["approved"]:
        return None

    for entry in state["dirty"]:
        if rel == entry or (entry.endswith("/") and rel.startswith(entry)):
            return rel
    return None


def on_session_start(event: dict, root: Path) -> None:
    """Record the dirty files of a new session and drop records older than a week."""
    if STATE_DIR.is_dir():
        cutoff = time.time() - PURGE_AGE_S
        for old in STATE_DIR.glob("*.json"):
            if old.stat().st_mtime < cutoff:
                old.unlink()

    save(state_file(event), {"dirty": dirty_paths(root), "approved": []})


def on_pre_tool_use(event: dict, root: Path) -> None:
    """Ask before the first edit of a file that was dirty when the session began."""
    rel = guarded_target(event, root, load(event, root))
    if rel is None:
        return

    reason = (
        f"{rel} was already modified before this session started and may be the "
        "maintainer's work in progress. Confirm before editing it."
    )
    payload = {
        "hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": "ask",
            "permissionDecisionReason": reason,
        }
    }
    print(json.dumps(payload))


def on_post_tool_use(event: dict, root: Path) -> None:
    """Remember an allowed edit so the same file does not ask twice."""
    state = load(event, root)
    rel = guarded_target(event, root, state)
    if rel is None:
        return

    state["approved"].append(rel)
    save(state_file(event), state)


def main() -> None:
    event = json.load(sys.stdin)
    handlers = {
        "SessionStart": on_session_start,
        "PreToolUse": on_pre_tool_use,
        "PostToolUse": on_post_tool_use,
    }
    handler = handlers.get(str(event.get("hook_event_name")))
    if handler:
        handler(event, repo_root())


if __name__ == "__main__":
    try:
        main()
    except Exception:
        pass
    sys.exit(0)
