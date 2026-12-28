#!/usr/bin/env python3
"""Reject explicit non-loopback URLs/hosts in Body and fake brain sources."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
FILES = [p for folder in (ROOT / "core/body", ROOT / "examples/fake_brain")
         for p in folder.rglob("*") if p.is_file() and p.suffix in {".h", ".cpp", ".py"}]
BAD = re.compile(r"(?:https?|ftp)://(?!127\.0\.0\.1(?::\d+)?(?:/|$)|localhost(?::\d+)?(?:/|$))|(?:connect|create_connection)\s*\(\s*['\"](?!127\.0\.0\.1|localhost)", re.I)
failed = []
for path in FILES:
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if BAD.search(line):
            failed.append(f"{path.relative_to(ROOT)}:{number}: forbidden host or URL")
if failed:
    print("\n".join(failed), file=sys.stderr)
    raise SystemExit(1)
print("Body local-only source check passed")
