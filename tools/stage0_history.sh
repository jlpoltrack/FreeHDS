#!/bin/zsh
# Builds stage0.bin at every commit from FROM to TO and lists each distinct image with the commits that produced it: the
# candidates for tools/stage0_old/ (the known old stage 0 builds M3 accepts, docs/plan-layout-v3.md). Release build, as
# install.bin's. Usage: tools/stage0_history.sh out_dir [from [to]]   (default: layout V2's commits, layout-v1-migration
# up to the commit before layout V3); out_dir gets <sha256-prefix>.bin and history.txt
set -e
root=${0:A:h:h}
out=${1:?usage: stage0_history.sh out_dir [from [to]]}
from=${2:-layout-v1-migration}
to=${3:-$(git -C "$root" log -1 --format=%H -S'#define LAYOUT_NUMBER 3' -- src/layout.h)^}
mkdir -p "$out"
: > "$out/history.txt"
for c in $(git -C "$root" rev-list --reverse "$from^..$to"); do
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
