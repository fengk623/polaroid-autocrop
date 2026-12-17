#!/bin/bash
# FrameKeeper — real-scan detection accuracy (gates G1–G6, docs/v1/REAL-SCAN-GT.md §3) on the owner's own Mac.
#
# Folder layout (everything stays on this Mac; nothing is uploaded, no network is used):
#   <somewhere>/testfiles/                 the scans (*.tif) — only READ, never written to
#   <somewhere>/<this folder>/
#       run-mac-realeval.command           this script (double-click, or: bash run-mac-realeval.command)
#       fkcli                              the command-line tool from the CI artifact "macos-tools"
#       gt/*.gt.json                       ground truth, schema fk.realgt/1 (optional, see below)
#       realeval-logs/<time>/              written by this script: logs, reports, summary.txt
#
# With ground truth in gt/: runs `fkcli realeval gt/*.gt.json --scans ../testfiles --enforce` (scans are matched
# by SHA-256, file names do not matter) and reports PASS/FAIL per gate.
# Without ground truth: gates cannot be measured. The script then runs detection only (count, warnings, one
# overlay picture per scan) and writes the SHA-256 list of the scans, which is what a GT file must refer to.
#
# Options (environment): FK_SCANS=<dir> to use another scan folder; FK_OVERLAYS=0 to skip overlay pictures;
# FK_NO_PAUSE=1 to close without waiting for Return. Exit code: 0 pass, 3 gates failed, 4 no GT, 1 error.
# Overlay pictures show scan content: they stay in realeval-logs on this Mac.
set -u
HERE="$(cd "$(dirname "$0")" && pwd -P)"
SCANS="${FK_SCANS:-$HERE/../testfiles}"
FKCLI="$HERE/fkcli"
STAMP="$(date +%Y%m%d-%H%M%S)"
LOGS="$HERE/realeval-logs/$STAMP"
n=1
while [ -e "$LOGS" ]; do LOGS="$HERE/realeval-logs/$STAMP-$n"; n=$((n + 1)); done
SUMMARY="$LOGS/summary.txt"

# keep the Terminal window open after a double-click; FK_NO_PAUSE=1 (or no terminal) skips it
pause_end() {
    [ "${FK_NO_PAUSE:-0}" = "1" ] && return 0
    [ -t 0 ] || return 0
    read -r -p "Press Return to close." _ || true
}

die() {
    echo "ERROR: $*" >&2
    if [ -d "$LOGS" ]; then echo "ERROR: $*" >> "$SUMMARY"; fi
    echo
    pause_end
    exit 1
}

[ -d "$SCANS" ] || die "scan folder not found: $SCANS"
SCANS="$(cd "$SCANS" && pwd -P)"
case "$HERE/" in "$SCANS"/*) die "this folder is inside the scan folder; put it next to it instead" ;; esac
[ -f "$FKCLI" ] || die "fkcli not found next to this script ($FKCLI)"

mkdir -p "$LOGS" || die "cannot create $LOGS"
: > "$SUMMARY"
say() { echo "$*" | tee -a "$SUMMARY"; }

# Only the fkcli copy in this folder: drop the download quarantine and make it executable.
xattr -d com.apple.quarantine "$FKCLI" 2>/dev/null || true
chmod u+x "$FKCLI" 2>/dev/null || true

VERSION="$("$FKCLI" --version 2>&1)" || die "fkcli does not start: $VERSION"
say "FrameKeeper real-scan evaluation — $(date '+%Y-%m-%d %H:%M:%S')"
say "tool:   $VERSION"
say "mac:    $(sw_vers -productVersion 2>/dev/null) $(uname -m)"
say "scans:  $SCANS"
say "logs:   $LOGS"

# The scan folder before the run (names, sizes, modification times) — compared afterwards.
snapshot() { (cd "$SCANS" && find . -type f -print0 | sort -z | xargs -0 stat -f '%N %z %m'); }
snapshot > "$LOGS/testfiles-before.txt"

SCAN_FILES=()
while IFS= read -r -d '' f; do SCAN_FILES+=("$f"); done < <(find "$SCANS" -maxdepth 1 -type f \( -iname '*.tif' -o -iname '*.tiff' \) -print0 | sort -z)
say "found:  ${#SCAN_FILES[@]} TIFF scan(s)"
[ "${#SCAN_FILES[@]}" -gt 0 ] || die "no .tif files in $SCANS"

say ""
say "SHA-256 of the scans (sha256-scans.txt; a GT file names its scan by this hash):"
: > "$LOGS/sha256-scans.txt"
for f in "${SCAN_FILES[@]}"; do
    line="$(shasum -a 256 "$f" | awk '{print $1}')  $(basename "$f")"
    echo "$line" >> "$LOGS/sha256-scans.txt"
    say "  ${line:0:12}  $(basename "$f")"
done

GTS=()
while IFS= read -r -d '' g; do GTS+=("$g"); done < <(find "$HERE/gt" -maxdepth 1 -type f -name '*.gt.json' -print0 2>/dev/null | sort -z)

RESULT=""
say ""
if [ "${#GTS[@]}" -gt 0 ]; then
    say "ground truth: ${#GTS[@]} file(s) in gt/"
    missing=0
    for g in "${GTS[@]}"; do
        sha="$(grep -o '"sha256"[[:space:]]*:[[:space:]]*"[0-9a-fA-F]*"' "$g" | head -1 | sed 's/.*"\([0-9a-fA-F]*\)"$/\1/')"
        if grep -qi "^$sha " "$LOGS/sha256-scans.txt" && [ -n "$sha" ]; then
            name="$(grep -i "^$sha " "$LOGS/sha256-scans.txt" | head -1 | cut -d' ' -f3-)"
            say "  $(basename "$g") -> $name"
        else
            say "  $(basename "$g") -> NO MATCHING SCAN (sha ${sha:0:12})"
            missing=$((missing + 1))
        fi
    done
    [ "$missing" -eq 0 ] || die "$missing GT file(s) have no matching scan in $SCANS (same file, same bytes needed)"
    say ""
    say "running: fkcli realeval gt/*.gt.json --scans <testfiles> --json realeval-report.json --enforce"
    "$FKCLI" realeval "${GTS[@]}" --scans "$SCANS" --json "$LOGS/realeval-report.json" --enforce \
        > "$LOGS/realeval-summary.json" 2> "$LOGS/realeval-stderr.txt"
    rc=$?
    cat "$LOGS/realeval-stderr.txt" | tee -a "$SUMMARY"
    say ""
    say "summary (realeval-summary.json):"
    cat "$LOGS/realeval-summary.json" | tee -a "$SUMMARY"
    case $rc in
        0) RESULT="PASS — all gates G1–G6 met" ;;
        3) RESULT="FAIL — gates not met (lines 'realeval: FAILED ...' above)" ;;
        *) RESULT="ERROR — realeval exited with $rc (see realeval-stderr.txt)" ;;
    esac
else
    say "ground truth: NONE (no gt/*.gt.json next to this script)"
    say "=> gates G1–G6 are NOT evaluated. Detection only, for a first look:"
    mkdir -p "$LOGS/detect"
    for f in "${SCAN_FILES[@]}"; do
        base="$(basename "$f")"
        stem="${base%.*}"
        args=("$f" --expected 0 --json "$LOGS/detect/$stem.json")
        [ "${FK_OVERLAYS:-1}" = "0" ] || args+=(--overlay "$LOGS/detect/$stem.overlay.png")
        if "$FKCLI" detect "${args[@]}" 2> "$LOGS/detect/$stem.stderr.txt"; then
            n="$(grep -c '"filmType"' "$LOGS/detect/$stem.json")"
            w="$(tr -d '\n' < "$LOGS/detect/$stem.json" | sed -n 's/.*"warnings": *\[\([^]]*\)\].*/\1/p' | tr -s ' ')"
            say "  $base: $n print(s) found; warnings: ${w:-none}"
        else
            say "  $base: detection FAILED ($(tr '\n' ' ' < "$LOGS/detect/$stem.stderr.txt"))"
        fi
    done
    RESULT="NOT EVALUATED — no ground truth; detection-only results in detect/"
fi

snapshot > "$LOGS/testfiles-after.txt"
if cmp -s "$LOGS/testfiles-before.txt" "$LOGS/testfiles-after.txt"; then
    say ""
    say "testfiles unchanged (names, sizes, modification times compared before/after)."
else
    say ""
    say "WARNING: the scan folder changed during the run (see testfiles-before/after.txt)."
fi
say ""
say "RESULT: $RESULT"
echo
echo "Logs: $LOGS"
pause_end
case "$RESULT" in PASS*) exit 0 ;; FAIL*) exit 3 ;; NOT*) exit 4 ;; *) exit 1 ;; esac
