#!/usr/bin/env bash
#
# corpus_jobs_default.sh - the corpus captures' default job count, with no
# side effects. SOURCED, not executed.
#
# scripts/corpus-jobs.sh takes CORPUS_JOBS from here when the caller sets
# none; a harness that must run at the count the corpus itself picks
# (tests/harness/check_contention.sh) reads it here without sourcing
# corpus-jobs.sh, which starts a sandbox and installs an EXIT trap;
# scripts/golden-fleet.py fits each host's slots to its MemAvailable with
# cj_mem_jobs.
#
# The count is the smaller of two terms, at least 1:
#   cores:  3/8 of nproc.
#   memory: (MemAvailable - CJ_RESERVE_MIB) / CJ_LEG_PEAK_MIB, MemAvailable
#           read once at the call. A leg is one game process; its peak
#           resident set is up to ~3.6 GiB (Spyro 1 and Spyro 3 presentation
#           legs, VmHWM), and six Spyro 1 legs together drew MemAvailable
#           down by ~20 GiB, ~3.4 GiB each. The reserve covers growth of the
#           processes outside the corpus during the run.
#
# Environment:
#   CJ_MEMAVAIL_KIB  MemAvailable in KiB, used in place of /proc/meminfo
#                    (tests; the fleet passes a remote host's probed value).
#
# Usage:
#   source scripts/lib/corpus_jobs_default.sh
#   jobs="$(cj_default_jobs)"      # the count on stdout, the terms on stderr
#   fit="$(cj_mem_jobs [KIB])"     # the memory term alone, may be 0

CJ_LEG_PEAK_MIB=4096
CJ_RESERVE_MIB=2048

# cj_memavail_kib: print MemAvailable in KiB, CJ_MEMAVAIL_KIB when set.
cj_memavail_kib() {
    if [[ -n "${CJ_MEMAVAIL_KIB:-}" ]]; then
        echo "$CJ_MEMAVAIL_KIB"
    else
        awk '/^MemAvailable:/{print $2; exit}' /proc/meminfo
    fi
}

# cj_mem_jobs [KIB]: print how many legs fit KIB of MemAvailable (default:
# cj_memavail_kib), (MemAvailable - CJ_RESERVE_MIB) / CJ_LEG_PEAK_MIB,
# floored at 0.
cj_mem_jobs() {
    local avail_mib=$(( ${1:-$(cj_memavail_kib)} / 1024 ))
    local n=$(( (avail_mib - CJ_RESERVE_MIB) / CJ_LEG_PEAK_MIB ))
    (( n < 0 )) && n=0
    echo "$n"
}

# cj_default_jobs: print min(3/8 of nproc, cj_mem_jobs), at least 1, and
# write the count with both terms to stderr on one line.
cj_default_jobs() {
    local cores
    cores="$(nproc)"
    local core_n=$(( cores * 3 / 8 ))
    local avail_kib
    avail_kib="$(cj_memavail_kib)"
    local avail_mib=$(( avail_kib / 1024 ))
    local mem_n
    mem_n="$(cj_mem_jobs "$avail_kib")"
    local n=$(( core_n < mem_n ? core_n : mem_n ))
    (( n < 1 )) && n=1
    echo "[corpus-jobs] jobs=$n: cores $cores x 3/8 = $core_n;" \
         "memory ($avail_mib MiB available - $CJ_RESERVE_MIB reserve)" \
         "/ $CJ_LEG_PEAK_MIB per leg = $mem_n" >&2
    echo "$n"
}
