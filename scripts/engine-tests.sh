#!/usr/bin/env bash
# Builds and runs kepyur's tests that need no adapter, in the engine build tree (MSYS2 UCRT64 shell).
# Usage: scripts/engine-tests.sh [REPO_ROOT]      SPDX-License-Identifier: GPL-2.0-only
cd "${1:-$(cd "$(dirname "$0")/.." && pwd)}/build/engine" || exit 1
fails=0
for t in ${TESTS:-kp_decoder_tests kp_combine_test kp_dc_tests kp_hdz_tests kp_hdz_hide_tests kp_hdz_rules_tests}; do
  if ninja "$t" > "../test-$t.log" 2>&1; then
    exe=$(find . -name "$t.exe" | head -1)
    "$exe" > "../run-$t.log" 2>&1
    rc=$?
    echo "$t: built ($exe), exit $rc: $(tail -1 "../run-$t.log" | cut -c1-110)"
    [ $rc -ne 0 ] && fails=$((fails + 1))
  else
    echo "$t: BUILD FAILED: $(grep -m1 -E 'error|FAILED|unknown target' "../test-$t.log" | cut -c1-170)"
    fails=$((fails + 1))
  fi
done
echo "failures: $fails"
exit $fails
