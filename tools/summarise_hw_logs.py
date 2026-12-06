#!/usr/bin/env python3
"""
summarise_hw_logs.py - per-node figures from the serial logs of a hardware run, as Markdown.

Reads every <node>_*.txt log (n1 ... n5) written by the console script during
docs/testing/HARDWARE_TEST.md and collects:
  - each finished transfer a node sent: radio, outcome, fragments, fragments resent, time
  - the counters the `s` command prints: longest comms loop, least free stack per task, DHT22
    reads, mesh relays and receive errors, capture queue full, log and USB lines dropped
  - audio samples lost per recording

Counters restart from zero when a board reboots, so a counter is reported as the highest value
printed in any one log. Logs whose name contains "step7" were taken with 30% receive loss
switched on (`d`), so their transfers are counted separately.

Run:  python tools/summarise_hw_logs.py [log dir] > LOG_SUMMARY.md
      (default: docs/testing/results/2026-11-25-five-nodes/logs)
"""
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_DIR = ROOT / "docs/testing/results/2026-11-25-five-nodes/logs"

TX = re.compile(r"tx (\S+): (done|gave_up) via (wifi|lora), (\d+) frags, (\d+) rounds, (\d+) resent, "
                r"([\d.]+) s")
MESH = re.compile(r"^\s*[\d.]+\s+(wifi|lora): tx \d+ rx \d+ delivered \d+ relayed (\d+) dup \d+ rxerr (\d+)")
DHT = re.compile(r"dht22 good (\d+) fail (\d+)")
STACK = re.compile(r"task (\w+): core \d prio \d+ stack free (\d+) of (\d+) B")
LOOP = re.compile(r"longest comms loop (\d+) ms \| capture q full (\d+) \| log dropped (\d+) lines \| "
                  r"usb dropped (\d+) lines")
SOUND = re.compile(r"\[SOUND\] .*\blost=(\d+)")


class Node:
    def __init__(self):
        self.transfers = defaultdict(list)  # (radio, kind, lossy) -> [(outcome, frags, resent, secs)]
        self.loop = 0                       # longest comms loop in any log
        self.loop_step5 = 0                 # longest in the Step 5 (normal captures) logs
        self.stack = {}                     # task -> (least free, size)
        self.dht = (0, 0)                   # (good, fail) at the highest fail count
        self.relayed = defaultdict(int)
        self.rxerr = defaultdict(int)
        self.q_full = 0
        self.log_dropped = 0
        self.usb_dropped = 0
        self.recordings = 0
        self.lost = 0


def read_log(path: Path, node: Node) -> None:
    lossy = "step7" in path.name
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if m := TX.search(line):
            kind = "telemetry" if m[1].startswith("tel/") else "image"
            node.transfers[(m[3], kind, lossy)].append((m[2], int(m[4]), int(m[6]), float(m[7])))
        elif m := MESH.search(line):
            node.relayed[m[1]] = max(node.relayed[m[1]], int(m[2]))
            node.rxerr[m[1]] = max(node.rxerr[m[1]], int(m[3]))
        elif m := DHT.search(line):
            if int(m[2]) >= node.dht[1]:
                node.dht = (int(m[1]), int(m[2]))
        elif m := STACK.search(line):
            free, size = int(m[2]), int(m[3])
            if m[1] not in node.stack or free < node.stack[m[1]][0]:
                node.stack[m[1]] = (free, size)
        elif m := LOOP.search(line):
            node.loop = max(node.loop, int(m[1]))
            if "step5" in path.name:
                node.loop_step5 = max(node.loop_step5, int(m[1]))
            node.q_full = max(node.q_full, int(m[2]))
            node.log_dropped = max(node.log_dropped, int(m[3]))
            node.usb_dropped = max(node.usb_dropped, int(m[4]))
        elif m := SOUND.search(line):
            node.recordings += 1
            node.lost += int(m[1])


def transfer_rows(nodes: dict) -> list:
    rows = []
    for name, node in sorted(nodes.items()):
        for (radio, kind, lossy), items in sorted(node.transfers.items()):
            done = [i for i in items if i[0] == "done"]
            frags = sum(i[1] for i in done)
            resent = sum(i[2] for i in done)
            first = f"{100.0 * (frags - resent) / frags:.0f}%" if frags and resent <= frags else "–"
            median = f"{statistics.median(i[3] for i in done):.1f} s" if done else "–"
            rows.append(f"| {name} | {radio} | {kind} | {'30% (`d`)' if lossy else 'none'} | {len(done)} | "
                        f"{len(items) - len(done)} | {median} | {frags} | {resent} | {first} |")
    return rows


def health_rows(nodes: dict) -> list:
    rows = []
    for name, node in sorted(nodes.items()):
        stack = ", ".join(f"{task} {free}/{size}" for task, (free, size) in sorted(node.stack.items()))
        dht = f"{node.dht[0]} / {node.dht[1]}" if any(node.dht) else "–"
        step5 = f"{node.loop_step5} ms" if node.loop_step5 else "–"
        rows.append(f"| {name} | {step5} | {node.loop} ms | {stack or '–'} | {dht} | "
                    f"{node.relayed['wifi']} / {node.relayed['lora']} | {node.rxerr['wifi']} / {node.rxerr['lora']} | "
                    f"{node.q_full} | {node.log_dropped} / {node.usb_dropped} | {node.recordings} / {node.lost} |")
    return rows


def main() -> int:
    log_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_DIR
    nodes = defaultdict(Node)
    logs = sorted(log_dir.glob("n[1-5]*.txt"))
    for path in logs:
        read_log(path, nodes[f"node {path.name[1]}"])
    if not logs:
        print(f"no n1 ... n5 logs in {log_dir}", file=sys.stderr)
        return 1

    print(f"Generated by `tools/summarise_hw_logs.py` from the {len(logs)} logs in `{log_dir.name}/`.\n")
    print("## Transfers each node sent\n")
    print("First pass = fragments that arrived without being resent, of all fragments in finished transfers.\n")
    print("| Node | Radio | File | Injected loss | Done | Gave up | Median time | Fragments | Resent | First pass |")
    print("| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    print("\n".join(transfer_rows(nodes)))
    print("\n## Counters (highest value printed in any one log)\n")
    print("The longest comms loop is a maximum since boot, so later logs of the same boot repeat it. "
          "Stack is the least free stack seen, in bytes free / size. Relayed and rxerr are WiFi / LoRa. "
          "Recordings / lost is the number of 5 s recordings and the audio samples lost in all of them.\n")
    print("| Node | Longest comms loop, Step 5 | Longest comms loop, any log | Least free stack | DHT22 good / fail | Relayed | rxerr | Capture q full | "
          "Log / USB lines dropped | Recordings / lost |")
    print("| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    print("\n".join(health_rows(nodes)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
