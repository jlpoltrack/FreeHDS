#!/bin/zsh
# Builds stage0.bin at every commit from the first one that had a stage 0 up to REV (default HEAD) and lists each
# distinct image with the commits that produced it: the candidates for tools/stage0_old/ (the "known old" stage 0
# builds the migration image accepts, docs/plan-layout.md 4.2). Release build, as install.bin's.
# Usage: tools/stage0_history.sh [out_dir [rev]]     out_dir gets <sha256-prefix>.bin and history.txt
set -e
root=${0:A:h:h}
out=${1:-$(mktemp -d)}
rev=${2:-HEAD}
mkdir -p "$out"
: > "$out/history.txt"
for c in $(git -C "$root" rev-list --reverse 6bc5ed9^.."$rev"); do
  w=$(mktemp -d)
  git -C "$root" archive "$c" | tar -x -C "$w"
  ln -s "$root/third_party" "$w/third_party"
  if cmake -S "$w" -B "$w/b" -DCMAKE_BUILD_TYPE=Release > /dev/null 2>&1 && cmake --build "$w/b" --target stage0 > /dev/null 2>&1; then
    h=$(shasum -a 256 "$w/b/stage0.bin" | cut -c1-64)
    cp "$w/b/stage0.bin" "$out/${h[1,12]}.bin"
    print "${h[1,12]} $(wc -c < "$w/b/stage0.bin") $(git -C "$root" log -1 --format='%h %ad %s' --date=short $c | cut -c1-90)" >> "$out/history.txt"
  else
    print "build-failed - $c" >> "$out/history.txt"
  fi
  rm -rf "$w"
done
awk '{print $1, $2}' "$out/history.txt" | sort | uniq -c
print "history: $out/history.txt"
