# Simulation results: NFR4, NFR5, NFR7 and T1

[Back to the testing index](../../README.md)

These requirements call for traffic rates or file sizes that were not measured on the boards. The runs
below are on the laptop. **They are simulation results, not measurements on air.** Next to each one
is what the boards did on 25 November, where the logs show it.

Rerun everything (about 2 minutes) with:

```bash
host/experiments/run_requirement_sims.sh
```

Each file in [raw/](raw/) starts with the command that produced it. The simulator runs are seeded and
reproduce exactly; the two integration runs use random file contents and real time.

## The tools

| Tool | What runs | What it can show |
| --- | --- | --- |
| `host/experiments/wifi_flood.c` | node E sends numbered 240 B packets straight to A through the simulated WiFi mesh, without ALFP, so nothing is resent. The links are the boards' WiFi neighbour table ([`wifi_mesh_config.h`](../../../../third_party/wifi_mesh/wifi_mesh_config.h)): E hears only C and D, so every packet takes 2 hops and flooding gives it two paths | packets per second, and the share that arrives the first time |
| `host/experiments/experiments.c` (`one`) | ALFP over the simulated meshes, the same simulator as the design experiments in [docs/results/](../../../results/) | time to deliver a whole file, with resends |
| `host/integration/` | the real `lora_mesh.c` and `wifi_mesh.c`, one process per node, over a fake radio that drops 20% of packets | that a 20 KB file arrives byte for byte. The fake radio has no air time, so these are not timings |

The simulator ([`host/sim/sim_mesh.h`](../../../../host/sim/sim_mesh.h)) models the 115 200 baud
Pico to ESP-01 UART, ESP-NOW listen-before-talk, collisions, half duplex, the 5–30 ms relay delay, the
30 s duplicate cache, hop limit 4 and random loss on every link. It follows the same rules as the
firmware, but it is a model of the mesh, not `wifi_mesh.c` itself.

## Results

| Requirement | Target | Run ([raw/](raw/)) | Result | Met in simulation |
| --- | --- | --- | --- | --- |
| NFR4, T1 | at least 40 packets/s over 2 hops | 200 × 240 B, E → A as fast as the mesh takes them, no loss (`nfr4_wifi_rate_table`) | **8.6 packets/s**, 21% of packets delivered (mean of 20 trials) | No |
| | | the same with only E – C – A linked, one relay (`nfr4_wifi_rate_chain`) | 38.1 packets/s, 96% delivered | No (just under) |
| NFR5 | at 20% loss, at least 90% arrive over 2 hops before any resend | 20% loss on every link, as fast as possible (`nfr5_wifi_loss20_table`) | **47%** delivered first time | No |
| | | the same at 10 packets/s (`nfr5_wifi_loss20_table_gap100`) | 77% | No |
| | | 20% loss, E – C – A only (`nfr5_wifi_loss20_chain`) | 50% | No |
| NFR7 (WiFi) | a ~20 KB capture within 10 s | 20 000 B through ALFP, 2 hops, 10% loss per hop, 40 trials (`nfr7_wifi_20k`) | **median 5.5 s**, 40 of 40 delivered, 4.3 rounds | Yes |
| NFR7 (LoRa) | about 150 s | the same over LoRa (`nfr7_lora_20k`) | **median 149.3 s**, 40 of 40, 109 s of air time | Yes |
| NFR7 (real mesh code) | the file arrives intact | 20 000 B at 20% loss with the real `wifi_mesh.c` (E → C → A) and `lora_mesh.c` (1 hop) | both byte for byte identical: WiFi 85 fragments, 5 rounds, 52 resent; LoRa 83 fragments, 3 rounds, 17 resent | Yes (correctness only) |

T1 also asks for the run to happen while the SD card is written and the dashboard streams. The
simulator has no SD card or USB, so T1 stays Partial.

## Why NFR4 and NFR5 are not met in simulation

- **The UART limits every node.** Each 245 B frame takes 21.5 ms to cross the 115 200 baud link to the
  ESP-01, so one node can hand at most about 46 frames a second to its radio. Every relay has to
  forward every packet through its own UART, which leaves almost no margin above 40 packets/s. The
  design review named this risk and the fix: a faster UART.
- **Relays collide with each other.** In the boards' table, C and D both hear E and both relay every
  packet, and B relays their copies again. In the last trial of each run on the boards' table, every
  node lost 40 to 187 frames to collisions (`rxerr` in the raw files). With one relay (E – C – A) it
  lost at most 2, and the rate rises to 38 packets/s.
- **The model is probably pessimistic.** It checks for a busy channel when a node starts pushing a
  frame over the UART, then puts the frame on air 21 ms later without checking again. The ESP-01
  listens at the moment it transmits. So two relays that start their UART pushes together always
  collide in the model, and may not on the boards. The model check confirms the direction: with no
  injected loss at about 12 packets/s (`model_check_loss0_gap80`), the model delivers 68.5% of
  packets the first time, where the boards delivered 91% of fragments over the same 2 hops (below).
  The simulator was not changed to remove this, because the design experiments in
  [docs/results/](../../../results/) were produced with it.
- **The design review figures cannot be reproduced.** The Week 6 design review quoted 45 packets/s
  for NFR4 and 96% for NFR5 from an earlier simulation that was not kept in the repository. This
  simulator does not reproduce them, so [TRACEABILITY.md](../../TRACEABILITY.md) now cites these runs
  instead.

## What the boards showed (25 November)

From [LOG_SUMMARY.md](../2026-11-25-five-nodes/LOG_SUMMARY.md):

- Without injected loss, 97–98% of image fragments arrived the first time over one hop (nodes 2, 3
  and 4) and 91% over two hops (node 5 via node 4).
- A 41-fragment image crossed two hops in 3.3 s (median), about 12 fragments a second including
  ALFP's polls and acknowledgements. The boards were never driven at their maximum packet rate, so
  this is not a measurement of NFR4.
- With 30% receive loss switched on at the bridge (Step 7), 36–72% of fragments arrived the first
  time, and ALFP's resends still finished every image.

So delivery does not depend on flooding alone: ALFP resends exactly the fragments that are missing
(FR4), and every finished transfer in simulation, integration and on the boards arrived complete.
