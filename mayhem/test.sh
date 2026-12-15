#!/usr/bin/env bash
#
# mayhem/test.sh — RUN this repo's OWN functional test suite (already built by mayhem/build.sh).
# exit 0 = pass. EDIT per repo. PATCH-grade oracle: after an agent patches the source, the grader
# rebuilds (build.sh) then runs this. DELETE this file if the repo has no meaningful tests.
#
# IMPORTANT:
#  * Must assert BEHAVIOR/OUTPUT, not just exit status. The oracle has to check asserted values /
#    golden-output diffs / known-answer results — so a PATCH that "fixes" a bug by making the program
#    exit(0) (or any no-op) FAILS here. Running inputs and checking only "exit 0 / didn't crash" is
#    NOT a functional test (it's trivially reward-hackable) — use the project's real assertion suite.
#  * Do NOT build here — mayhem/build.sh already compiled the test suite (with the project's normal
#    flags). This script only RUNS the pre-built tests and reports counts. If the test runner is
#    missing, that's a build.sh bug — fail loudly rather than silently rebuilding.
#  * REQUIRED OUTPUT — a CTRF (https://ctrf.io) summary so Mayhem/the PATCH grader reads the counts:
#      - writes a CTRF JSON report to ${CTRF_REPORT:-$SRC/ctrf-report.json}, and
#      - prints a one-line `CTRF {...}` marker to stdout (same JSON, compact).
#    Only `results.summary` (with tests/passed/failed/pending/skipped/other) is required.
#    Use the emit_ctrf helper below; it computes tests = passed+failed+skipped and sets the exit
#    code (0 iff failed==0). Map your framework's output to passed/failed/skipped.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${MAYHEM_JOBS:=$(nproc)}"   # build parallelism; env-overridable, falls back to nproc (use -j"$MAYHEM_JOBS")
cd "$SRC"

# emit_ctrf <tool> <passed> <failed> [skipped] [pending] [other]
# Writes a CTRF report (file + stdout `CTRF {...}` marker) and returns non-zero iff failed>0.
emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

# 1) Upstream's host regression test (components/claw_modules/claw_endpoint/test_host): static auth,
#    all three LLM protocols, retry/redirect/cancel; it asserts internally and prints a PASS line.
# 2) IR protocol known-answer test: every bundled protocol in lua_module_ir/fs_image/ir/protocols.jsonl
#    must encode its default state to the exact pulse train recorded in mayhem/ir_selftest.expected.
B="$SRC/mayhem/build"
for bin in "$B/test_endpoint" "$B/ir_selftest"; do
  [ -x "$bin" ] || { echo "missing $bin — run mayhem/build.sh" >&2; emit_ctrf host-tests 0 1; exit 1; }
done
passed=0; failed=0
out=$("$B/test_endpoint" 2>&1); rc=$?
echo "$out"
if [ $rc -eq 0 ] && grep -q '^PASS: static auth, all three protocols' <<<"$out"; then
  passed=$((passed+1))
else
  echo "FAIL: test_endpoint (rc=$rc)"; failed=$((failed+1))
fi
actual=$("$B/ir_selftest" components/lua_modules/lua_module_ir/fs_image/ir/protocols.jsonl 2>&1)
while IFS= read -r want; do
  if grep -qxF -- "$want" <<<"$actual"; then passed=$((passed+1)); else echo "FAIL: missing '$want'"; failed=$((failed+1)); fi
done < "$SRC/mayhem/ir_selftest.expected"
emit_ctrf host-tests "$passed" "$failed"
