#!/usr/bin/env bash
#
# corpus-jobs.sh - job-slot helper shared by the corpus capture scripts.
# SOURCED, not executed.
#
# Every corpus capture is an independent headless process writing its own
# filenames, so they parallelize with nothing to synchronise. Serially the two
# corpora take ~24 minutes together, which made the presentation golden too
# expensive to run per change; that cost is scheduling, not work.
#
# CORPUS_JOBS caps concurrency (default 3/8 of nproc:
# scripts/lib/corpus_jobs_default.sh). Memory is admitted per leg: a job
# queued with cj_run_mem carries its class price (cj_leg_mib), and it starts
# only while the prices of the running jobs plus its own fit the budget
# (cj_mem_budget_mib: MemAvailable when this file is sourced minus the
# reserve; CJ_BUDGET_MIB set by the caller replaces it), or when no job runs.
# A job queued with cj_run is priced at the dearest class. Admission is in
# queue order: a job that does not fit holds the jobs behind it. cj_wait
# prints how many starts memory held back. The captures render under
# software Vulkan, which is ITSELF multithreaded, so the useful ceiling is well
# below core count - past it the jobs just contend and wall-clock stops
# improving. CORPUS_JOBS=1 restores strictly serial execution, which is the
# reference any parallel run must reproduce byte-for-byte.
#
# LP_NUM_THREADS (llvmpipe's rasterizer threads per process) defaults to
# ceil(nproc / CORPUS_JOBS), so jobs x threads stays near the core count:
# llvmpipe's own default of one thread per core in every job oversubscribes the
# CPU CORPUS_JOBS-fold. On 16 cores the spyro-1 presentation golden took 1123 s
# at 6 x 3, 1191 s at 16 x 1, 1317 s at 8 x 2 and 1397-1547 s at 4 x 16. The
# thread count does not change a captured pixel.
#
# Usage:
#   source scripts/corpus-jobs.sh
#   cj_run some_function arg1 arg2      # queues, blocking only when full
#   cj_run_mem MIB some_function arg1   # the same, priced at MIB for admission
#   cj_wait || fail=1                   # drains; non-zero if ANY job failed
#
# cj_run backgrounds the call, so a job cannot report failure by assigning to a
# variable - the caller's `fail=1` would be set in a subshell and lost. Failures
# are recorded in a status file instead, and surface from cj_wait.

# shellcheck source=scripts/lib/corpus_jobs_default.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/corpus_jobs_default.sh"
CORPUS_JOBS="${CORPUS_JOBS:-$(cj_default_jobs)}"
[[ "$CORPUS_JOBS" -lt 1 ]] && CORPUS_JOBS=1
export LP_NUM_THREADS="${LP_NUM_THREADS:-$(( ($(nproc) + CORPUS_JOBS - 1) / CORPUS_JOBS ))}"

# Every capture runs in a sandbox root (scripts/lib/sandbox.sh), removed with
# the status file on exit.
# shellcheck source=scripts/lib/sandbox.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/sandbox.sh"

_cj_status="$(mktemp -t corpus-jobs.XXXXXX)"
trap 'rm -f "${_cj_status:?}"; op_sandbox_cleanup' EXIT

CJ_BUDGET_MIB="${CJ_BUDGET_MIB:-$(cj_mem_budget_mib)}"

# Queue a job priced at MIB for memory admission. args: mib command arg...
cj_run_mem() {
  local mib="$1"; shift
  cj_admit "$mib"
  { "$@" || echo x >> "$_cj_status"; } &
  cj_admitted "$!" "$mib"
}

# Queue a job priced at the dearest class. args: command arg...
cj_run() {
  cj_run_mem "$CJ_LEG_PEAK_MIB" "$@"
}

# Drain every job; print the memory admission's record when it held a start.
# Returns non-zero when any job failed.
cj_wait() {
  wait
  cj_admission_note
  [[ -s "$_cj_status" ]] && { : > "$_cj_status"; return 1; }
  return 0
}
