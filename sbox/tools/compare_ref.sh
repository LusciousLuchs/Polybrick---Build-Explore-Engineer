#!/bin/bash
# Runs the C# game on every reference mode in Tests/ref and compares it with the C++ output saved there
# (tools/build_pbref.sh writes those). Usage: tools/compare_ref.sh [mode...] (default: every Tests/ref/*.txt).
# Prints SAME or DIFF per mode, with the first differing lines.
cd "$(dirname "$0")/../Tests" || exit 1
dotnet build -c Release -v q 2>&1 | grep -E " error " | sort -u | head -20
modes=${@:-$(ls ref/*.txt | xargs -n1 basename | sed 's/\.txt$//')}
same=0; diff=0
for mode in $modes; do
  out=$(timeout 1200 dotnet run -c Release --no-build -- ref $mode 2>&1)
  if [ "$out" == "$(cat ref/$mode.txt)" ]; then same=$((same+1)); echo "SAME $mode"
  else diff=$((diff+1)); echo "DIFF $mode:"; diff <(echo "$out") ref/$mode.txt | head -8; fi
done
echo "$same same, $diff different"
[ $diff -eq 0 ]
