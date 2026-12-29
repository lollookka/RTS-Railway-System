# RTS Railway Crossing (WIF3008 Group 14)

Real-time railway crossing system on one simulated ESP32-C3 with FreeRTOS, built in Wokwi.

**Wokwi project (Parts 2 and 3):** https://wokwi.com/projects/484734776892944385

## How to run
1. Open the Wokwi link and press the green play button.
2. Choose the test with `TEST_MODE` at the top of `sketch.ino`:

| `TEST_MODE` | Runs |
|---|---|
| 0 | All tests below, one after another (default) |
| 1 | Part 2 normal test (TrackSensorTask period 50 ms) |
| 2 | Part 2 stress test (TrackSensorTask period 25 ms, everything else unchanged) |
| 3 | Part 3 FIFO vs urgent-first (minimum and backlog workloads) |

3. Wait for `END OF SELECTED TESTS` in the Serial Monitor.
4. Set `FULL_CSV = true` to print every Part 2 job instead of only the summary and selected rows.

To rebuild locally, use the Wokwi ESP32-C3 Arduino template and replace its files with `sketch.ino` and `diagram.json` from this repo. No external libraries are needed.

## Files
| File / folder | What it is |
|---|---|
| `sketch.ino`, `diagram.json` | Final combined sketch, the same code as the Wokwi link |
| `logs/` | Raw Serial Monitor output from the test runs |
| `calibration/` | Part 1 busy-loop calibration and WCET sketches |
| `dev/part2_baseline.ino` | Part 2.1 baseline (4 tasks, 2 queues, priorities) |
| `dev/part2_timing.ino` | Part 2.4 job timing version used during development |
| `Part3/` | Part 3 development code, policy tests and the logs cited in the report |
| `docs/part3-4.md` | Part 3 measurement and comparison notes |

## Task set
| Task | Type | Period / trigger | Priority | C (ms) | Deadline |
|---|---|---|---|---|---|
| GateControlTask | Event-driven | Message in receiver queue | 4 | 2.1 | 50 ms end to end (urgent) |
| CommLinkTask | Event-driven | Message in sender queue | 3 | 1.1 + 10 ms delay | Covered by end to end |
| TrackSensorTask | Periodic | 50 ms (25 ms in stress) | 2 | 5 | 50 ms |
| SystemMonitorTask | Periodic | 100 ms | 1 | 30 | 100 ms |

## How timing is measured
- **Clock:** all timestamps use `micros()`. Tick rate is 1000 Hz (1 tick = 1 ms), and ticks are converted with `baseUs + (tick - baseTick) * 1000`, synchronised at the start of a tick (check: 13 µs, `logs/clock_check.txt`).
- **Release:** periodic tasks use the scheduled tick. CommLinkTask and GateControlTask use the message's `eventUs`, so the gate response is the end-to-end time.
- **Start / finish:** `micros()` when the task begins and completes the job. CommLinkTask's finish is taken before forwarding, so it excludes the gate's work.
- **Results:** start delay = start - release, response = finish - release. A job misses if its response is over the deadline, or if it was released but never finished.
- **Run window:** Part 2 records jobs released in a 1000 ms window and prints after a 200 ms buffer, so printing cannot disturb measured jobs and every job reaches an outcome.
- **CPU load:** busy loops calibrated at about 2575 iterations per ms (`logs/calibration.txt`, `logs/wcet_check.txt`).

## Test results (final sketch)
| Test | Log | Result |
|---|---|---|
| Normal (mode 1) | `logs/final_mode1_normal.txt` | 20/20 urgent alerts met, max 22.953 ms, 0 misses on all tasks |
| Stress (mode 2) | `logs/final_mode2_stress.txt` | 40/40 urgent alerts completed, 10 misses (#62 to #80), max 61.842 ms |
| Part 3 (mode 3) | `logs/final_mode3_part3.txt` | Backlog: FIFO alert 72.025 ms (miss), urgent-first 20.024 ms (met). Minimum: both met |

## Earlier development logs
`logs/part2_baseline_log.txt` (baseline trace used in report 2.2), `logs/part2_normal_1s.txt` (first job-timing run), and `Part3/logs/` (Part 3 runs cited in report 3.4).
