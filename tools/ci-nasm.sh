#!/usr/bin/env bash
# CI: the assembler for libjpeg-turbo's x86-64 SIMD code (U084, cmake/deps/CMakeLists.txt).
#
#   bash tools/ci-nasm.sh [universal]
#
# Looks for NASM, installs it when the runner has none, and writes "have=nasm", "have=neon" or "have=c" to
# $GITHUB_OUTPUT; the workflows put that word into the key of the dependency cache, so a cache built without
# the assembler is never taken for one built with it. It never fails the job: without NASM libjpeg-turbo
# builds in C, which is slower and gives the same pixels and file bytes.
# "universal": a macOS build of both architectures, whose x86_64 slice needs NASM (arm64 alone needs none).
set -u
mode="${1:-}"
out="${GITHUB_OUTPUT:-/dev/null}"
os="${RUNNER_OS:-$(uname -s)}"

if [ "$os" = macOS ] && [ "$mode" != universal ] && [ "$(uname -m)" = arm64 ]; then
    echo "have=neon" >> "$out"
    echo "arm64: libjpeg-turbo's NEON code needs no assembler"
    exit 0
fi

if ! command -v nasm >/dev/null 2>&1; then
    case "$os" in
    Linux) (sudo apt-get update -qq && sudo apt-get install -y -qq nasm) || true ;;
    macOS) brew install nasm || true ;;
    Windows)
        choco install nasm -y --no-progress || true
        if [ -x "/c/Program Files/NASM/nasm.exe" ]; then
            export PATH="/c/Program Files/NASM:$PATH"
            [ -n "${GITHUB_PATH:-}" ] && echo 'C:\Program Files\NASM' >> "$GITHUB_PATH"
        fi
        ;;
    esac
fi

if command -v nasm >/dev/null 2>&1; then
    echo "have=nasm" >> "$out"
    nasm -v
else
    echo "have=c" >> "$out"
    echo "::warning::NASM is not available: libjpeg-turbo's x86-64 code builds in C (slower JPEG, same results)"
fi
exit 0
