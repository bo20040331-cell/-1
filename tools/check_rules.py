#!/usr/bin/env python3
"""AURORA repository rules check (Python 3 standard library only).

Rules:
  TRACKTION  Tracktion Engine types must not leave core/engine.
  DEPS       Third-party dependencies are pinned and registered.
  HONESTY    Docs must not claim hardware testing that was never done.

Usage:
    python tools/check_rules.py [--root <folder>]

Exit code 0 and "rules OK" when everything passes; exit code 1 with one
line per violation otherwise, in the form "[RULE] file:line: message".
"""

import argparse
import os
import re
import sys
from pathlib import Path

TRACKTION_EXTS = {".h", ".hpp", ".hh", ".cpp", ".cc", ".cxx", ".mm"}
TRACKTION_HEADER_EXTS = {".h", ".hpp", ".hh"}
TRACKTION_SOURCE_DIRS = ("core", "apps", "tests")

FULL_HASH_RE = re.compile(r"^[0-9a-fA-F]{40}$")
VERSION_TAG_RE = re.compile(r"^(v?\d+(\.\d+)*|b\d+)$")

HONESTY_POSITIVE = (
    re.compile(
        r"\b(verified|tested|run|ran) on (a |the )?(real |physical |actual )?"
        r"(windows|macos|mac|ipad|ipados)\b",
        re.IGNORECASE,
    ),
    re.compile(r"device[- ]tested", re.IGNORECASE),
    re.compile(
        r"已在[^。；;]{0,12}(Windows|macOS|Mac|iPad|iPadOS)[^。；;]{0,12}"
        r"(實機|實體|驗證|測試)"
    ),
    re.compile(r"(實機|實體)(驗證|測試)(通過|完成|成功)"),
    re.compile(
        r"(Windows|macOS|Mac|iPad|iPadOS)[^。；;，,]{0,8}(實機|實體)(驗證|測試)"
        r"[^。；;，,]{0,4}(已|完成|通過|成功)"
    ),
)

# A qualifier only excuses the clause (text between punctuation) it stands in.
HONESTY_CLAUSE_SPLIT = re.compile(r"[。；;，,]|(?<=[.!?])\s+")
HONESTY_QUALIFIER = re.compile(
    r"\b(never|not|no|unless|only)\b|尚未|未|不|沒|僅|若",
    re.IGNORECASE,
)

HONESTY_SKIPPED_FILES = {"AGENTS.md", "CLAUDE.md"}
# Folders that never hold the project's own docs (build output, fetched sources).
HONESTY_SKIPPED_DIRS = {".git", "_deps", "node_modules"}


def _read_text(path):
    """Read a file as UTF-8, replacing undecodable bytes instead of crashing."""
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""
    # Editors on Windows sometimes save a UTF-8 BOM; ignore it so that a
    # leading #include is still seen at the start of line 1.
    if text.startswith("\ufeff"):
        text = text[1:]
    return text


def _strip_comments(text, keep_strings):
    """Remove // and /* */ comments, preserving line structure.

    When keep_strings is False the contents of string and character literals
    are blanked as well, so identifiers inside them are not matched.
    Newlines are always preserved, so line numbers stay valid.
    """
    out = []
    i = 0
    n = len(text)
    state = "code"  # code | line_comment | block_comment | string | char

    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""

        if state == "code":
            if ch == "/" and nxt == "/":
                state = "line_comment"
                out.append("  ")
                i += 2
                continue
            if ch == "/" and nxt == "*":
                state = "block_comment"
                out.append("  ")
                i += 2
                continue
            if ch == '"':
                state = "string"
                out.append('"')
                i += 1
                continue
            if ch == "'":
                state = "char"
                out.append("'")
                i += 1
                continue
            out.append(ch)
            i += 1
            continue

        if state == "line_comment":
            if ch == "\n":
                state = "code"
                out.append(ch)
            else:
                out.append(" ")
            i += 1
            continue

        if state == "block_comment":
            if ch == "*" and nxt == "/":
                state = "code"
                out.append("  ")
                i += 2
                continue
            out.append("\n" if ch == "\n" else " ")
            i += 1
            continue

        # Inside a string or character literal.
        if ch == "\\":
            if keep_strings:
                out.append(ch)
            else:
                out.append(" ")
            if i + 1 < n:
                following = text[i + 1]
                if keep_strings:
                    out.append(following)
                else:
                    out.append("\n" if following == "\n" else " ")
                i += 2
            else:
                i += 1
            continue
        if ch == "\n":
            # Unterminated literal: resume normal parsing on the next line.
            state = "code"
            out.append(ch)
            i += 1
            continue
        if (state == "string" and ch == '"') or (state == "char" and ch == "'"):
            state = "code"
            out.append(ch if keep_strings else " ")
            i += 1
            continue
        out.append(ch if keep_strings else " ")
        i += 1

    return "".join(out)


def _relative(root, path):
    return path.relative_to(root).as_posix()


def _iter_tracktion_sources(root):
    for top in TRACKTION_SOURCE_DIRS:
        base = root / top
        if not base.is_dir():
            continue
        for dirpath, dirnames, filenames in os.walk(base):
            dirnames.sort()
            for name in sorted(filenames):
                if Path(name).suffix.lower() in TRACKTION_EXTS:
                    yield Path(dirpath) / name


def check_tracktion(root):
    """Tracktion Engine types must not appear outside core/engine.

    - core/engine/src/** is not checked at all (it is the engine's home).
    - Other .cpp files under core/engine may include Tracktion (headers only
      are checked there).
    - Every .h/.hpp anywhere, and every .cpp/.mm under apps/ or tests/, must
      not include Tracktion or use tracktion:: / te:: identifiers.
    Comments and string literals do not count.
    """
    root = Path(root)
    violations = []
    include_re = re.compile(r"^\s*#\s*include\b")
    identifier_re = re.compile(
        r"\b(?:tracktion|te)::|\busing\s+namespace\s+(?:tracktion|te)\b"
    )

    for path in _iter_tracktion_sources(root):
        rel = _relative(root, path)
        suffix = path.suffix.lower()

        if rel.startswith("core/engine/src/"):
            continue
        if rel.startswith("core/engine/") and suffix not in TRACKTION_HEADER_EXTS:
            continue

        text = _read_text(path)
        commentless = _strip_comments(text, keep_strings=True)
        plain = _strip_comments(text, keep_strings=False)

        for lineno, (include_line, code_line) in enumerate(
            zip(commentless.split("\n"), plain.split("\n")), start=1
        ):
            if include_re.match(include_line) and "tracktion" in include_line.lower():
                violations.append(
                    "[TRACKTION] {}:{}: includes a Tracktion header outside "
                    "core/engine/src".format(rel, lineno)
                )
            if identifier_re.search(code_line):
                violations.append(
                    "[TRACKTION] {}:{}: uses a Tracktion type (tracktion:: or "
                    "te::) outside core/engine".format(rel, lineno)
                )

    return violations


def _find_declare_blocks(text):
    """Yield (name, body, body_offset) for every FetchContent_Declare(...)."""
    for match in re.finditer(r"\bFetchContent_Declare\s*\(", text):
        body_start = match.end()
        depth = 1
        i = body_start
        while i < len(text) and depth > 0:
            if text[i] == "(":
                depth += 1
            elif text[i] == ")":
                depth -= 1
            i += 1
        body = text[body_start : i - 1]
        name_match = re.match(r"\s*([^\s()]+)", body)
        name = name_match.group(1) if name_match else ""
        yield name, body, body_start


def _line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def _resolve_cmake_variable(text, variable):
    pattern = re.compile(
        r"\bset\s*\(\s*" + re.escape(variable) + r"\s+\"?([^\")\s]*)\"?\s*\)"
    )
    match = pattern.search(text)
    return match.group(1) if match else None


def _normalise_dependency_name(value):
    return re.sub(r"[^a-z0-9]", "", value.lower())


def check_deps(root):
    """Every FetchContent dependency must be pinned and registered.

    - GIT_TAG must be a full 40-character commit hash or a version tag
      (v1.2.3 / 1.2 / b13154), never a branch such as main or master.
    - ${VAR} tags are resolved from set(VAR "value") in the same file.
    - The resolved value must appear in docs/THIRD_PARTY_LICENSES.md.
    - The dependency name must appear there too, compared after lowercasing
      and removing every non-alphanumeric character.
    """
    root = Path(root)
    deps_path = root / "cmake" / "AuroraDependencies.cmake"
    licenses_path = root / "docs" / "THIRD_PARTY_LICENSES.md"
    rel = "cmake/AuroraDependencies.cmake"

    if not deps_path.is_file():
        return ["[DEPS] {}: file is missing".format(rel)]

    text = _read_text(deps_path)
    licenses = _read_text(licenses_path) if licenses_path.is_file() else ""
    licences_normalised = _normalise_dependency_name(licenses)

    violations = []

    for name, body, body_offset in _find_declare_blocks(text):
        tag_match = re.search(r"\bGIT_TAG\b\s+([^\s)]+)", body)
        lineno = _line_of(
            text, body_offset + (tag_match.start() if tag_match else 0)
        )
        label = name or "<unnamed>"

        if not tag_match:
            violations.append(
                "[DEPS] {}:{}: {} has no GIT_TAG (pin a tag or commit)".format(
                    rel, lineno, label
                )
            )
            continue

        value = tag_match.group(1)
        variable_match = re.fullmatch(r"\$\{([^}]+)\}", value)
        if variable_match:
            resolved = _resolve_cmake_variable(text, variable_match.group(1))
            if resolved is None:
                violations.append(
                    "[DEPS] {}:{}: {} uses ${{{}}}, which is not set in this "
                    "file".format(rel, lineno, label, variable_match.group(1))
                )
                continue
            value = resolved

        if not value:
            violations.append(
                "[DEPS] {}:{}: {} has an empty GIT_TAG".format(rel, lineno, label)
            )
            continue

        if not (FULL_HASH_RE.match(value) or VERSION_TAG_RE.match(value)):
            violations.append(
                "[DEPS] {}:{}: {} pins GIT_TAG '{}', which is not a full "
                "40-character commit or a version tag".format(
                    rel, lineno, label, value
                )
            )

        if value not in licenses:
            violations.append(
                "[DEPS] {}:{}: {} version '{}' is not listed in "
                "docs/THIRD_PARTY_LICENSES.md".format(rel, lineno, label, value)
            )

        if _normalise_dependency_name(name) not in licences_normalised:
            violations.append(
                "[DEPS] {}:{}: dependency '{}' is not registered in "
                "docs/THIRD_PARTY_LICENSES.md".format(rel, lineno, label)
            )

    return violations


def _iter_markdown_files(root):
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(
            d
            for d in dirnames
            if d not in HONESTY_SKIPPED_DIRS and not d.startswith("build")
        )
        for name in sorted(filenames):
            if name.lower().endswith(".md") and name not in HONESTY_SKIPPED_FILES:
                yield Path(dirpath) / name


def check_honesty(root):
    """Docs must not claim testing on hardware that was never used.

    A clause (a line split at punctuation) is a violation when it contains a
    positive claim ("verified on Windows", "device-tested", "已在 iPad 實機驗證",
    "Windows 實機測試已完成", ...) and none of the qualifiers that make the
    claim negative or conditional in that same clause. AGENTS.md and
    CLAUDE.md are skipped because they quote the forbidden wording.
    """
    root = Path(root)
    violations = []

    for path in _iter_markdown_files(root):
        rel = _relative(root, path)
        text = _read_text(path)
        for lineno, line in enumerate(text.split("\n"), start=1):
            for clause in HONESTY_CLAUSE_SPLIT.split(line):
                if not any(p.search(clause) for p in HONESTY_POSITIVE):
                    continue
                if HONESTY_QUALIFIER.search(clause):
                    continue
                violations.append(
                    "[HONESTY] {}:{}: claims hardware testing that was not done "
                    "without saying it was not".format(rel, lineno)
                )
                break

    return violations


def collect_violations(root):
    root = Path(root)
    return (
        check_tracktion(root) + check_deps(root) + check_honesty(root)
    )


def main(argv=None):
    sys.stdout.reconfigure(encoding="utf-8")

    parser = argparse.ArgumentParser(description="AURORA repository rules check")
    parser.add_argument(
        "--root",
        default=None,
        help="repository root (default: the folder above tools/)",
    )
    args = parser.parse_args(argv)

    if args.root:
        root = Path(args.root).resolve()
    else:
        root = Path(__file__).resolve().parent.parent

    violations = collect_violations(root)
    if violations:
        for violation in violations:
            print(violation)
        return 1

    print("rules OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
