#!/usr/bin/env bash
#
# corpus_jobs_default.sh - the corpus captures' default job count, with no
# side effects. SOURCED, not executed.
#
# scripts/corpus-jobs.sh takes CORPUS_JOBS from here when the caller sets
# none; a harness that must run at the count the corpus itself picks
# (tests/harness/check_contention.sh) reads it here without sourcing
# corpus-jobs.sh, which starts a sandbox and installs an EXIT trap.
#
# Usage:
#   source scripts/lib/corpus_jobs_default.sh
#   jobs="$(cj_default_jobs)"

# cj_default_jobs: print 3/8 of nproc, at least 1. The count depends on the
# core count alone; no memory term enters it.
cj_default_jobs() {
    local n=$(( $(nproc) * 3 / 8 ))
    (( n < 1 )) && n=1
    echo "$n"
}
