#!/usr/bin/env python3
"""Checks a packaged app's self-test report (FK-014): the app must report the VERSION file's version and the
commit the package was built from, and the self-test must have passed.
Usage: check-report.py <report.json> <expected-version> <expected-commit-sha>"""
import json
import sys


def main() -> int:
    path, ver, sha = sys.argv[1], sys.argv[2], sys.argv[3]
    r = json.load(open(path, encoding="utf-8"))
    problems = []
    if r.get("version") != ver:
        problems.append(f"app reports version {r.get('version')!r}, package is {ver!r}")
    if r.get("commit") != sha:
        problems.append(f"app reports commit {r.get('commit')!r}, package source is {sha!r}")
    if not r.get("ok"):
        problems.append("self-test did not pass")
    for c in r.get("checks", []):
        if not c.get("ok") and not c.get("skipped"):
            detail = " ".join(str(c.get("detail", "")).split())[:600]
            problems.append(f"failed check: {c.get('name')} - {detail}")
    known = [k for k in r.get("knownIssues", []) if k.get("status") == "reproduced"]
    checks = r.get("checks", [])
    skipped = [c for c in checks if c.get("skipped")]
    print(f"{path}: version {r.get('version')}, commit {r.get('commit')}, build {r.get('build')}, "
          f"{len(checks) - len(skipped)} checks, {len(skipped)} skipped (precondition not met), "
          f"{len(known)} known issues reproduced")
    for c in skipped:
        print(f"  skipped: {c.get('name')} - {c.get('detail')}")
    for p in problems:
        print(f"::error::{p}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
