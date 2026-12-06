#!/usr/bin/env bash
# run_requirement_sims.sh - the laptop simulation runs behind NFR4, NFR5, NFR7 and tribunal
# test T1 (docs/testing/TRACEABILITY.md). Results: docs/testing/results/simulation/RESULTS.md.
#
#   host/experiments/run_requirement_sims.sh [outdir]
#
# Writes one text file per run to outdir (default docs/testing/results/simulation/raw), each
# starting with the command that produced it. Every run is seeded, so the simulator runs
# reproduce exactly; the two integration runs use random file contents and real time.
# Takes about 5 minutes, most of it the LoRa integration run.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="${1:-$ROOT/docs/testing/results/simulation/raw}"
BUILD="${BUILD:-${TMPDIR:-/tmp}/smartrelay-host-tests}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$OUT"

cmake -S "$ROOT/host" -B "$BUILD" > /dev/null
cmake --build "$BUILD" --target wifi_flood experiments -j > /dev/null

# run <name> <program> <args...>: saves the command and its output without local paths
run() {
    local name="$1" prog="$2"
    shift 2
    {
        echo "\$ $prog $*"
        (cd "$WORK" && "$BUILD/$prog" "$@") 2>&1
    } | sed -e "s#$ROOT#<repo>#g" -e "s#$WORK#<tmp>#g" > "$OUT/$name.txt"
    echo "$name: $(grep -m1 -E '^summary|\| ok ' "$OUT/$name.txt" || tail -1 "$OUT/$name.txt")"
}

# NFR4 and T1: 200 x 240 B packets E -> A, as fast as the mesh takes them, no loss
run nfr4_wifi_rate_table   wifi_flood loss=0 packets=200 trials=20
run nfr4_wifi_rate_chain   wifi_flood loss=0 packets=200 trials=20 chain=1

# NFR5: the same at 20% loss per link, unpaced and paced at 10 packets/s
run nfr5_wifi_loss20_table       wifi_flood loss=0.2 packets=200 trials=20
run nfr5_wifi_loss20_table_gap100 wifi_flood loss=0.2 packets=200 trials=20 gap=100
run nfr5_wifi_loss20_chain       wifi_flood loss=0.2 packets=200 trials=20 chain=1
# Model check against the boards: no injected loss at about the rate node 5 sent its 2-hop images
# on 25 November (41 fragments in 3.3 s), where 91% of fragments arrived first time
run model_check_loss0_gap80      wifi_flood loss=0 packets=200 trials=20 gap=80

# NFR7: a 20 000 B file through ALFP, 2 hops, 10% loss per hop, shipped profiles
# (the WiFi profile values are the ones experiments.c's tuned() uses for docs/results/e6_size.csv)
run nfr7_wifi_20k experiments one radio=wifi hops=2 loss=0.1 size=20000 trials=40 \
    gap=10 gapmax=10 pollto=200 polls=40
run nfr7_lora_20k experiments one radio=lora hops=2 loss=0.1 size=20000 trials=40

# The real lora_mesh.c and wifi_mesh.c with a 20 000 B file at 20% loss: the file must arrive
# byte for byte (the fake links have no air time, so these are not timings)
integration() {
    local name="$1" script="$2"
    {
        echo "\$ SIZE=20000 host/integration/$script 0.2"
        SIZE=20000 TMPDIR="$WORK" bash "$ROOT/host/integration/$script" 0.2 2>&1 || true
    } | sed -e "s#$ROOT#<repo>#g" -e "s#$WORK#<tmp>#g" > "$OUT/$name.txt"
    echo "$name: $(grep -m1 -E 'INTEGRATION (PASS|FAIL)' "$OUT/$name.txt" || echo 'no result line')"
}
integration nfr7_wifi_mesh_code_20k run_wifi_integration.sh
integration nfr7_lora_mesh_code_20k run_integration.sh
