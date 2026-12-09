#!/usr/bin/env bash
#
# corpus_jobs_default.sh - the corpus captures' default job count, the
# per-leg memory prices and the admission that sums them, with no side
# effects. SOURCED, not executed.
#
# scripts/corpus-jobs.sh takes CORPUS_JOBS from here when the caller sets
# none and admits each leg against cj_mem_budget_mib; a harness that must run
# at the count the corpus itself picks (tests/harness/check_contention.sh)
# reads it here without sourcing corpus-jobs.sh, which starts a sandbox and
# installs an EXIT trap; scripts/golden-fleet.py drops a host whose
# MemAvailable fits no leg of the dearest class (cj_mem_jobs).
#
# Two limits, applied at different places:
#   cores:  CORPUS_JOBS, default 3/8 of nproc (cj_default_jobs): the most
#           legs running at once.
#   memory: per leg, in scripts/corpus-jobs.sh. A leg is admitted only while
#           the summed class peaks of the running legs plus its own stay
#           within cj_mem_budget_mib (MemAvailable read once, minus
#           CJ_RESERVE_MIB); a leg is always admitted when none runs. The
#           reserve covers growth of the processes outside the corpus.
#
# Leg classes (cj_leg_mib). A leg is one game process; its class is read from
# its launch fields, never from its row name: the game, the LOD mode it runs
# (the leg's --lod, overridden by a later --lod or --no-lod among the run's
# and the row's launch tokens) and whether the terrain cache is forced on (the
# last OPENPETE_TERRAIN_CACHE_FORCE among the environment and the row's
# tokens; set, non-empty and not starting with 0 forces it, as the binary
# reads it). The price is the class's peak resident set (VmHWM) on llvmpipe
# in the capture image, rounded up. Measured on ptah and steam-machine, one
# presentation row per game and path, both LOD modes (MiB, larger host):
#
#                   walk orig  walk ext  cache orig  cache ext
#   spyro-1               773       846        3226       3060
#   spyro-2               778       828        3293       3141
#   spyro-3               824       905        3215       3199
#
# A forced-cache leg grows with the terrain it bakes, and the rows above are
# short ones; whole-golden runs on the local host saw legs up to ~3.6 GiB,
# so the cache classes keep 4 GiB. A leg of an unknown game is priced at its
# class's dearest game; a leg of an unknown LOD mode at CJ_LEG_PEAK_MIB. A
# hardware Vulkan device draws through the cache on every leg, so it would
# need the cache price on unforced legs; the corpus captures run on llvmpipe.
#
# Environment:
#   CJ_MEMAVAIL_KIB  MemAvailable in KiB, used in place of /proc/meminfo
#                    (tests; the fleet passes a remote host's probed value).
#
# Usage:
#   source scripts/lib/corpus_jobs_default.sh
#   jobs="$(cj_default_jobs)"                 # the core cap on stdout, its terms on stderr
#   mib="$(cj_leg_mib GAME LOD [TOKENS])"     # a leg's class price
#   budget="$(cj_mem_budget_mib)"             # MiB the running legs' prices may sum to
#   fit="$(cj_mem_jobs [KIB])"                # legs of the dearest class KIB fits, may be 0
#   cj_admit MIB; cmd & cj_admitted $! MIB    # admission (CORPUS_JOBS, CJ_BUDGET_MIB set)

# Peak resident set per leg class, MiB, keyed GAME:LOD:walk|cache.
declare -gA CJ_PEAK_MIB=(
    [spyro-1:original:walk]=1024 [spyro-1:extended:walk]=1024
    [spyro-1:original:cache]=4096 [spyro-1:extended:cache]=4096
    [spyro-2:original:walk]=1024 [spyro-2:extended:walk]=1024
    [spyro-2:original:cache]=4096 [spyro-2:extended:cache]=4096
    [spyro-3:original:walk]=1024 [spyro-3:extended:walk]=1024
    [spyro-3:original:cache]=4096 [spyro-3:extended:cache]=4096
)
# The dearest class: the price of a leg whose class is unknown.
CJ_LEG_PEAK_MIB=0
for _cj_k in "${!CJ_PEAK_MIB[@]}"; do
    (( CJ_PEAK_MIB[$_cj_k] > CJ_LEG_PEAK_MIB )) && CJ_LEG_PEAK_MIB=${CJ_PEAK_MIB[$_cj_k]}
done
unset _cj_k
CJ_RESERVE_MIB=2048

# cj_memavail_kib: print MemAvailable in KiB, CJ_MEMAVAIL_KIB when set.
cj_memavail_kib() {
    if [[ -n "${CJ_MEMAVAIL_KIB:-}" ]]; then
        echo "$CJ_MEMAVAIL_KIB"
    else
        awk '/^MemAvailable:/{print $2; exit}' /proc/meminfo
    fi
}

# cj_mem_budget_mib [KIB]: print the MiB the running legs' class prices may
# sum to, MemAvailable (default: cj_memavail_kib) minus CJ_RESERVE_MIB,
# floored at 0.
cj_mem_budget_mib() {
    local n=$(( ${1:-$(cj_memavail_kib)} / 1024 - CJ_RESERVE_MIB ))
    (( n < 0 )) && n=0
    echo "$n"
}

# cj_mem_jobs [KIB]: print how many legs of the dearest class fit KIB of
# MemAvailable (default: cj_memavail_kib), cj_mem_budget_mib /
# CJ_LEG_PEAK_MIB.
cj_mem_jobs() {
    echo $(( $(cj_mem_budget_mib "${1:-}") / CJ_LEG_PEAK_MIB ))
}

# cj_leg_mib GAME LOD [TOKENS]: print the class price in MiB of a GAME leg
# launched with --lod LOD followed by TOKENS (one whitespace-separated string
# of CLI arguments and KEY=VALUE environment entries, in launch order).
cj_leg_mib() {
    local game="$1" lod="$2" force="${OPENPETE_TERRAIN_CACHE_FORCE:-}" prev="" t k best=0
    local -a toks=()
    read -ra toks <<<"${3:-}"
    for t in "${toks[@]}"; do
        if [[ "$prev" == --lod ]]; then lod="$t"; fi
        case "$t" in
            OPENPETE_TERRAIN_CACHE_FORCE=*) force="${t#*=}";;
            --no-lod) lod=extended;;
            --lod=*) lod="${t#--lod=}";;
        esac
        prev="$t"
    done
    local path=walk
    [[ -n "$force" && "$force" != 0* ]] && path=cache
    if [[ -n "${CJ_PEAK_MIB[$game:$lod:$path]:-}" ]]; then
        echo "${CJ_PEAK_MIB[$game:$lod:$path]}"; return
    fi
    for k in "${!CJ_PEAK_MIB[@]}"; do
        [[ "$k" == *":$lod:$path" ]] && (( CJ_PEAK_MIB[$k] > best )) && best=${CJ_PEAK_MIB[$k]}
    done
    (( best > 0 )) || best=$CJ_LEG_PEAK_MIB
    echo "$best"
}

# cj_default_jobs: print 3/8 of nproc, at least 1, and write the count, its
# terms and the memory budget legs are admitted against to stderr on one line.
cj_default_jobs() {
    local cores
    cores="$(nproc)"
    local n=$(( cores * 3 / 8 ))
    (( n < 1 )) && n=1
    local avail_kib
    avail_kib="$(cj_memavail_kib)"
    echo "[corpus-jobs] jobs=$n: cores $cores x 3/8;" \
         "legs admitted while their class peaks sum within" \
         "$(cj_mem_budget_mib "$avail_kib") MiB ($(( avail_kib / 1024 )) MiB" \
         "available - $CJ_RESERVE_MIB reserve)" >&2
    echo "$n"
}

# Price of each running job, by pid; the starts memory held back; the
# largest sum of running prices admitted beside another job.
declare -gA _cj_mib=()
_cj_held=0 _cj_peak_sum=0

# cj_admit MIB: block until fewer than CORPUS_JOBS of this shell's jobs run
# and a job priced at MIB fits CJ_BUDGET_MIB beside the running ones' prices
# (or no job runs). `wait -n` returns as soon as any child exits.
cj_admit() {
    local need="$1" pid sum n held=0
    local -A live=()
    while :; do
        live=(); sum=0; n=0
        for pid in $(jobs -rp 2>/dev/null); do live[$pid]=1; n=$((n + 1)); done
        for pid in "${!_cj_mib[@]}"; do
            if [[ -n "${live[$pid]:-}" ]]; then sum=$((sum + _cj_mib[$pid])); else unset "_cj_mib[$pid]"; fi
        done
        if (( n < CORPUS_JOBS )); then
            if (( n == 0 || sum + need <= CJ_BUDGET_MIB )); then
                (( n > 0 && sum + need > _cj_peak_sum )) && _cj_peak_sum=$((sum + need))
                return 0
            fi
            (( held )) || { held=1; _cj_held=$((_cj_held + 1)); }
        fi
        wait -n 2>/dev/null
    done
}

# cj_admitted PID MIB: record the job just started as PID at price MIB.
cj_admitted() {
    _cj_mib[$1]="$2"
}

# cj_admission_note: print how many starts memory held back and the largest
# shared running price sum, when it held any.
cj_admission_note() {
    (( _cj_held )) || return 0
    echo "[corpus-jobs] memory admission held $_cj_held start(s);" \
         "shared running prices peaked at $_cj_peak_sum of $CJ_BUDGET_MIB MiB"
}
