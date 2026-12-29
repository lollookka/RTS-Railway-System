## 3.4 Measurement and Comparison

Member 1 captured [one Wokwi session](../Part3/logs/member1-run-01.txt) covering both policies under each workload in Section 3.3. The simulator reported a 1,000 Hz tick rate and 1,003 µs for the nominal 1 ms busy loop.

We measured end-to-end response from message generation to completion of gate processing using `complete_us − event_us`. For an urgent alert, the completion timestamp immediately follows the GPIO 4 command to start closing the gate. Physical gate travel is outside this interval. A missing urgent completion or a response above 50,000 µs counts as a miss. Routine messages have no assigned deadline.

The sender and receiver used the same ESP32-C3 `micros()` clock. We matched timestamps by ID. Within each workload, both policies used the same release schedule, message types, ten-tick transmission delay and receiver code. All four tests reported contention and complete delivery. Actual releases were 4–8 µs later than planned.

**Prediction and trace check.** Each alert arrives during the first routine transmission. Once it finishes, FIFO should select the oldest waiting routine update and urgent-first should select the alert. The minimum trace confirms this at the second selection (ID 2 at 13.140 ms and ID 6 at 13.138 ms, relative to each burst). With four routines waiting, the backlog trace likewise shows ID 8 at 13.181 ms and ID 18 at 13.173 ms.

| Workload | Policy | Delivery order by ID (U marks the alert) | Urgent response (ms) | Urgent misses |
|---|---|---|---:|---:|
| Minimum | FIFO | 1 → 2 → 3U | 35.027 | 0/1 |
| Minimum | Urgent-first | 4 → 6U → 5 | 22.027 | 0/1 |
| Backlog | FIFO | 7 → 8 → 9 → 10 → 11 → 12U | 72.025 | 1/1 |
| Backlog | Urgent-first | 13 → 18U → 14 → 15 → 16 → 17 | 20.024 | 0/1 |

Routine messages are paired by planned release time because IDs change between runs.

| Workload | Release (ms) | FIFO response (ms) | Urgent-first response (ms) | Change (ms) |
|---|---:|---:|---:|---:|
| Minimum | 0 | 13.016 | 13.016 | 0.000 |
| Minimum | 2 | 24.018 | 37.020 | +13.002 |
| Backlog | 0 | 13.016 | 13.016 | 0.000 |
| Backlog | 2 | 24.018 | 37.020 | +13.002 |
| Backlog | 3 | 36.019 | 49.019 | +13.000 |
| Backlog | 4 | 48.019 | 61.020 | +13.001 |
| Backlog | 5 | 60.019 | 73.019 | +13.000 |

Both policies met the minimum-case deadline. Moving the alert ahead of one waiting update saved 13.000 ms. Under backlog, FIFO selected alert 12 at 65.115 ms, after its deadline of 56.006 ms. Its response was (78,031 − 6,006) µs = 72.025 ms, exceeding the limit by 22.025 ms. Urgent-first selected alert 18 at 13.173 ms. Its response was (26,031 − 6,007) µs = 20.024 ms, leaving 29.976 ms to spare.

Urgent-first saved 52.001 ms under backlog by bypassing four waiting updates. Neither policy interrupted the first transmission. Each bypassed update waited about one extra service interval, roughly 1 ms of link work, 10 ticks of simulated transmission and 2 ms of higher-priority gate processing before the next selection. Routine updates retained their relative order.

For these workloads, urgent-first better protected the train alert at the cost of less timely routine information. Repeated urgent arrivals could delay routine updates further. One alert per condition cannot establish a worst-case bound or a long-term miss rate.

### Evidence and verification

The [project linked in the Part 3 README](https://wokwi.com/projects/484388732163400705) and repository implementation at `faa78f4` are the reproduction references. The serial output does not identify the hosted source revision.

Run `python Part3/tests/measure.py Part3/logs/member1-run-01.txt` from the repository root. The script checks delivery order and timestamps, recomputes responses and validates the reported deadline decisions. Its response lists follow release order.

AI assistance was used to draft the comparison and create the log checker. The checker validated all 18 records in Member 1’s capture. The backlog calculations above show how to verify the timing directly from the raw records.
