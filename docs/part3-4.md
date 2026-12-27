## 3.4 Measurement and Comparison

**Reference draft.** These results come from the [team's second Wokwi capture](../Part3/logs/wokwi-run-02.txt), committed in `faa78f4`. Member 1's independent run is pending. The earlier capture used a different implementation and is excluded.

We measured end-to-end response from message generation to completion of gate processing using `complete_us − event_us`. For an urgent alert, the completion timestamp immediately follows the GPIO 4 command to start closing the gate. Physical gate travel is outside this interval. A missing urgent completion or a response above 50,000 µs counts as a miss. Routine messages have no assigned deadline.

All four tests reported contention and complete delivery. Actual releases were 4–7 µs later than planned. Each alert arrived during the first routine transmission. At the next selection, one routine message was waiting in the minimum case and four were waiting in the backlog case.

| Workload | Policy | Delivery order by ID (U marks the alert) | Urgent response (ms) | Urgent misses |
|---|---|---|---:|---:|
| Minimum | FIFO | 1 → 2 → 3U | 35.024 | 0/1 |
| Minimum | Urgent-first | 4 → 6U → 5 | 22.024 | 0/1 |
| Backlog | FIFO | 7 → 8 → 9 → 10 → 11 → 12U | 72.025 | 1/1 |
| Backlog | Urgent-first | 13 → 18U → 14 → 15 → 16 → 17 | 20.024 | 0/1 |

Routine messages are paired by planned release time because IDs change between runs.

| Workload | Release (ms) | FIFO response (ms) | Urgent-first response (ms) | Change (ms) |
|---|---:|---:|---:|---:|
| Minimum | 0 | 13.017 | 13.016 | −0.001 |
| Minimum | 2 | 24.017 | 37.017 | +13.000 |
| Backlog | 0 | 13.016 | 13.016 | 0.000 |
| Backlog | 2 | 24.018 | 37.017 | +12.999 |
| Backlog | 3 | 36.019 | 49.019 | +13.000 |
| Backlog | 4 | 48.019 | 61.017 | +12.998 |
| Backlog | 5 | 60.020 | 73.019 | +12.999 |

Both policies met the minimum-case deadline. Moving the alert ahead of one waiting update saved 13.000 ms. Under backlog, FIFO selected alert 12 at 65.114 ms, after its deadline of 56.005 ms. Its response was (78,030 − 6,005) µs = 72.025 ms, exceeding the limit by 22.025 ms. Urgent-first selected alert 18 at 13.172 ms. Its response was (26,030 − 6,006) µs = 20.024 ms, leaving 29.976 ms to spare.

Urgent-first saved 52.001 ms under backlog by bypassing four waiting updates. Neither policy interrupted the first transmission. Each bypassed update waited about one extra service interval, roughly 1 ms of link work, 10 ticks of simulated transmission and 2 ms of higher-priority gate processing before the next selection. Routine updates retained their relative order.

For these workloads, urgent-first better protected the train alert at the cost of less timely routine information. Repeated urgent arrivals could delay routine updates further. One alert per condition cannot establish a worst-case bound or a long-term miss rate.

### Evidence and verification

Run `python Part3/tests/measure.py Part3/logs/wokwi-run-02.txt` from the repository root. The script checks delivery order and timestamps, recomputes responses and validates the reported deadline decisions. Its response lists follow release order.

AI assistance was used to draft the comparison and create the log checker. The checker was run against the team capture. The backlog calculations above show how to verify the timing directly from the raw records.
