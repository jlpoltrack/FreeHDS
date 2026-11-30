#!/bin/zsh
# Everything CI leaves out, before a release: the ARM build, every host test (labelled "full" included) with clang and
# GCC, and the stock boot comparison. Needs out/firmware/ (the unit's dump) and Tools-Bench beside this repo.
# Usage: tools/release_check.sh [work_dir]
set -e
root=${0:A:h:h}
work=${1:-$(mktemp -d)}
gcc=${GCC:-/opt/homebrew/bin/gcc-16}

print "== ARM build (warning-free)"
cmake -S "$root" -B "$work/arm" -DCMAKE_BUILD_TYPE=Release > /dev/null
cmake --build "$work/arm" --parallel 2>&1 | tee "$work/arm.log" | grep -E "warning|error|install.bin:" || true
if grep -q -i "warning" "$work/arm.log"; then
  print "ARM build has warnings"
  exit 1
fi

for cc in cc "$gcc"; do
  print "== host tests, all labels, $cc"
  cmake -S "$root/tests" -B "$work/host-${cc:t}" -DCMAKE_C_COMPILER="$cc" > /dev/null
  cmake --build "$work/host-${cc:t}" --parallel > /dev/null
  ctest --test-dir "$work/host-${cc:t}" --parallel 8 --output-on-failure
done

print "== stock boot comparison"
python3 "$root/tools/scope_boot_check.py"
print "release check: ok"
