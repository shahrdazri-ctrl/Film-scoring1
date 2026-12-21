#!/usr/bin/env bash
# Build the current isolated-note realism probe against the pre-realism baseline
# core (default commit a8d91df) without touching this worktree. The probe only
# renders dry notes to WAV; the engine never reads these files.
#
# Usage: tools/build_realism_baseline.sh <outdir> [git-revision]
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "usage: $0 <outdir> [git-revision]" >&2
    exit 2
fi

outdir=$1
rev=${2:-a8d91df}
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
export PATH="$root/.venv/bin:$PATH"

if ! command -v cmake >/dev/null 2>&1; then
    echo "cmake not found; add the project venv to PATH" >&2
    exit 1
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git -C "$root" archive "$rev" | tar -x -C "$tmp"
cp "$root/src/standalone/realism.cpp" "$tmp/src/standalone/realism.cpp"
cat >> "$tmp/CMakeLists.txt" <<'EOF'

add_executable(film_realism_probe src/standalone/realism.cpp)
target_link_libraries(film_realism_probe PRIVATE filmcore)
target_compile_options(film_realism_probe PRIVATE -Wall -Wextra -Wpedantic -Werror $<$<CONFIG:Release>:-O3>)
if(FILM_PROTOTYPE_NATIVE)
  target_compile_options(film_realism_probe PRIVATE -march=native)
endif()
EOF

cmake -S "$tmp" -B "$tmp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$tmp/build" --target film_realism_probe >/dev/null
mkdir -p "$outdir"
"$tmp/build/film_realism_probe" --outdir "$outdir"
echo "Baseline realism probe ($rev) written to $outdir"
