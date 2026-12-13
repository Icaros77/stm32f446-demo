#!/usr/bin/env python3
"""Check the one coding rule of the project: the size of a function body (docs/coding-rule.md).

A function body holds at most 60 statements. 85 is the hard limit. A statement is counted by its
semicolon: every `;` in the body counts, nested blocks included. Comments and string literals do
not count, and neither do the two semicolons in a `for (init; condition; step)` header.

    check_function_length.py [--warn N] [--fail N] [--github] [PATH ...]

Without a PATH it checks every C source and header that git knows about, except third_party/.
A path can be a file or a directory.

Over --warn (default 60) a function is reported. Over --fail (default 85) the exit code is 1.
The `main` of a test file is a table of RUN_TEST lines and only has the hard limit.
--github prints the reports as GitHub Actions annotations.
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path

NOT_FUNCTIONS = {"if", "for", "while", "switch", "sizeof", "return", "_Static_assert", "defined"}
SIGNATURE = re.compile(r"([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*(?:\[\[\w+\]\]\s*)?\{")


def blank_comments_and_strings(src: str) -> str:
    """Return src with comments removed and string and char literals emptied, same newlines."""
    out = []
    i = 0
    n = len(src)
    while i < n:
        c = src[i]
        if src.startswith("//", i):
            while i < n and src[i] != "\n":
                i += 1
        elif src.startswith("/*", i):
            end = src.find("*/", i + 2)
            end = n if end < 0 else end + 2
            out.append("\n" * src.count("\n", i, end))
            i = end
        elif c in "\"'":
            quote = c
            out.append(quote)
            i += 1
            while i < n and src[i] != quote:
                i += 2 if src[i] == "\\" else 1
            out.append(quote)
            i += 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def count_statements(body: str) -> int:
    """Count the semicolons in body, except those inside the parentheses of a `for`."""
    count = 0
    depth = 0           # parentheses
    for_depth = None    # the depth at which a for header was opened
    i = 0
    n = len(body)
    while i < n:
        c = body[i]
        if c == "(":
            if for_depth is None and re.search(r"\bfor\s*$", body[max(0, i - 8):i]):
                for_depth = depth
            depth += 1
        elif c == ")":
            depth -= 1
            if for_depth is not None and depth == for_depth:
                for_depth = None
        elif c == ";" and for_depth is None:
            count += 1
        i += 1
    return count


def functions(src: str):
    """Yield (name, line, statements) for every function defined at file level."""
    text = blank_comments_and_strings(src.replace("\r\n", "\n"))
    n = len(text)
    pos = 0
    while True:
        m = SIGNATURE.search(text, pos)
        if m is None:
            return
        pos = m.end()
        if m.group(1) in NOT_FUNCTIONS:
            continue
        if text.count("{", 0, m.start()) != text.count("}", 0, m.start()):
            continue    # inside another block: not a function definition
        depth = 1
        j = m.end()
        while j < n and depth:
            depth += (text[j] == "{") - (text[j] == "}")
            j += 1
        yield m.group(1), text.count("\n", 0, m.start()) + 1, count_statements(text[m.end():j - 1])
        pos = j


def source_files(paths):
    if paths:
        for p in map(Path, paths):
            if p.is_dir():
                yield from sorted(f for f in p.rglob("*") if f.suffix in (".c", ".h"))
            else:
                yield p
        return
    listed = subprocess.run(
        ["git", "ls-files", "-co", "--exclude-standard", "--", "*.c", "*.h"],
        capture_output=True, text=True, check=True,
    ).stdout.split()
    for name in listed:
        if not name.startswith("third_party/") and Path(name).is_file():
            yield Path(name)


def main() -> int:
    parser = argparse.ArgumentParser(description="check the function size rule")
    parser.add_argument("paths", nargs="*")
    parser.add_argument("--warn", type=int, default=60)
    parser.add_argument("--fail", type=int, default=85)
    parser.add_argument("--github", action="store_true", help="print GitHub annotations")
    args = parser.parse_args()

    total = 0
    warned = 0
    failed = 0
    longest = (0, "", "")
    for path in source_files(args.paths):
        for name, line, statements in functions(path.read_text(errors="replace")):
            total += 1
            if statements > longest[0]:
                longest = (statements, str(path), name)
            # the main of a test file is a list of RUN_TEST lines: a table, so only the hard limit
            warn_limit = args.fail if name == "main" and "tests" in path.parts else args.warn
            if statements <= warn_limit:
                continue
            level = "error" if statements > args.fail else "warning"
            warned += level == "warning"
            failed += level == "error"
            limit = args.fail if level == "error" else args.warn
            message = f"{name} has {statements} statements, the limit is {limit}"
            if args.github:
                print(f"::{level} file={path},line={line}::{message}")
            else:
                print(f"{path}:{line}: {level}: {message}")

    print(
        f"{total} functions, {warned} over {args.warn}, {failed} over {args.fail}; "
        f"longest: {longest[2]} in {longest[1]} with {longest[0]}"
    )
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
