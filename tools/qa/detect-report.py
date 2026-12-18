#!/usr/bin/env python3
"""Runs `fkcli detect --expected 0` on many files and writes one JSON report: per file the number of prints,
each print's film type, confidence, reasons and the share of the picture its outer box covers, and a SHA-256
of the whole detection result without its timings. Two uses:

- same results before and after a change: run it with the old and the new fkcli, then --compare lists the
  files whose result differs (the #104 gate: 273 files byte-identical);
- right or wrong: with --index, a JSON {"file": {"prints": N, "filmType": "..."}} (as written by
  single-print-crops.py; "filmType" optional), the summary counts the files with the expected number of
  prints and, for one print, the expected film type.

Usage: detect-report.py <fkcli> <out.json> [--jobs N] [--index index.json] [--compare old.json] <file>...
       (with --index and no files: every file of the index, relative to the index's folder)"""
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

TIMINGS = ("seconds", "secondsDetect", "secondsRefine", "memory")


def area(points):
    n = len(points)
    return abs(sum(points[i][0] * points[(i + 1) % n][1] - points[(i + 1) % n][0] * points[i][1]
                   for i in range(n))) / 2


def detect(fkcli, path):
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "d.json")
        run = subprocess.run([fkcli, "detect", path, "--expected", "0", "--json", out],
                             capture_output=True, text=True)
        if not os.path.exists(out):
            return {"error": (run.stderr or run.stdout).strip()[-300:]}
        with open(out, encoding="utf-8") as f:
            result = json.load(f)
    info = subprocess.run([fkcli, "info", path], capture_output=True, text=True).stdout
    try:
        size = json.loads(info)
        pixels = size["width"] * size["height"]
    except (ValueError, KeyError):
        pixels = 0
    seconds = result.get("secondsDetect")
    for key in TIMINGS:
        result.pop(key, None)
    digest = hashlib.sha256(json.dumps(result, sort_keys=True).encode()).hexdigest()
    return {
        "prints": len(result["items"]),
        "dpiUsed": result.get("dpiUsed"),
        "warnings": result.get("warnings", []),
        "secondsDetect": seconds,
        "sha256": digest,
        "items": [{"filmType": it["filmType"], "confidence": round(it["confidence"], 3),
                   "cover": round(area(it["outer"]["points"]) / pixels, 3) if pixels else None,
                   "reasons": it["reasons"]} for it in result["items"]],
    }


def right(entry, want):
    if "error" in entry or entry["prints"] != want.get("prints"):
        return False
    film = want.get("filmType")
    return not film or want["prints"] != 1 or entry["items"][0]["filmType"] == film


def main():
    args = sys.argv[1:]
    fkcli, out = args[0], args[1]
    args = args[2:]
    jobs, index, old = 4, None, None
    while args and args[0].startswith("--"):
        option, value = args[0], args[1]
        args = args[2:]
        if option == "--jobs":
            jobs = int(value)
        elif option == "--index":
            index = value
        elif option == "--compare":
            old = value
        else:
            sys.exit(f"unknown option {option}")
    wanted = {}
    files = args
    if index:
        with open(index, encoding="utf-8") as f:
            wanted = json.load(f)
        if not files:
            files = [os.path.join(os.path.dirname(index), name) for name in sorted(wanted)]
    with ThreadPoolExecutor(jobs) as pool:
        report = dict(zip(files, pool.map(lambda p: detect(fkcli, p), files)))
    with open(out, "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1, sort_keys=True, ensure_ascii=False)
    errors = sum("error" in e for e in report.values())
    total = sum(e.get("secondsDetect") or 0 for e in report.values())
    print(f"{len(report)} files, {errors} not opened, detection {total:.1f} s summed")
    if wanted:
        ok = sum(right(e, wanted[os.path.basename(p)]) for p, e in report.items() if os.path.basename(p) in wanted)
        print(f"right (expected prints and film type): {ok} of {len(report)}")
    if old:
        with open(old, encoding="utf-8") as f:
            before = json.load(f)
        changed = [p for p in report if p in before and before[p].get("sha256") != report[p].get("sha256")]
        print(f"compared with {old}: {len(changed)} of {len(report)} results differ")
        for p in changed:
            print(f"  {p}: {before[p].get('prints')} -> {report[p].get('prints')} prints")
        if wanted:
            name = os.path.basename
            worse = [p for p in report if p in before and name(p) in wanted
                     and right(before[p], wanted[name(p)]) and not right(report[p], wanted[name(p)])]
            better = [p for p in report if p in before and name(p) in wanted
                      and not right(before[p], wanted[name(p)]) and right(report[p], wanted[name(p)])]
            print(f"  got worse: {len(worse)}, got better: {len(better)}")
            for p in worse:
                print(f"  worse: {p}")


if __name__ == "__main__":
    main()
