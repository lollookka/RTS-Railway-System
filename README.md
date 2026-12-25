# RTS Railway Crossing (WIF3008 Group Project)

Real-time railway crossing system on a simulated ESP32-C3 with FreeRTOS, built in Wokwi.

## Wokwi links
- Baseline (Part 2.1): https://wokwi.com/projects/484391196175817729
- Timing version (Part 2.4): https://wokwi.com/projects/484394565538224129

## Files
| File / folder | What it is |
|---|---|
| `sketch.ino` | Baseline: 4 tasks, 2 queues, priorities (Part 2.1) |
| `part2_timing.ino` | Baseline plus job timing and report (Part 2.4) |
| `diagram.json` | Wokwi board and wiring |
| `calibration/` | Busy-loop calibration and WCET sketches (Part 1) |
| `logs/` | Raw Serial Monitor output from every run |
| `docs/` | Task table, diagrams, report drafts |

## Task set
| Task | Type | Period / trigger | Priority | C (ms) | Deadline |
|---|---|---|---|---|---|
| GateControlTask | Event-driven | Message from link | 4 | 2.1 | 50 ms end to end (urgent) |
| CommLinkTask | Event-driven | Message from sender | 3 | 1.1 + 10 ms delay | Covered by end to end |
| TrackSensorTask | Periodic | 50 ms | 2 | 5 | 50 ms |
| SystemMonitorTask | Periodic | 100 ms | 1 | 30 | 100 ms |

## How timing is measured
- **Clock:** all timestamps use `micros()`. Tick rate is 1000 Hz (1 tick = 1 ms). Ticks are converted with `baseUs + (tick - baseTick) * 1000`, synchronised at the start of a tick. Check: 13 µs difference (`logs/clock_check.txt`).
- **Release:** periodic tasks use the scheduled tick (`wake`). Link and Gate use the message's `eventUs` (when TrackSensor created it).
- **Start / finish:** `micros()` when the task begins and ends its work for that job. Link's finish is taken before forwarding, so it excludes Gate's work.
- **Results:** start delay = start − release, response = finish − release. A job misses if response > deadline, or if it was released but never finished.
- **Run window:** only jobs released within `RUN_MS` are recorded. The report prints 200 ms after the window, so printing cannot disturb measured jobs.
- **CPU load:** busy loops calibrated at about 2575 iterations per ms (`logs/calibration.txt`, `logs/wcet_check.txt`).

## How to reproduce
1. Open the Wokwi link for the version you want and press play.
2. Wait for the report (about `RUN_MS` + 0.5 s). It prints one CSV row per job, then a summary per task.
3. To change run length, edit `RUN_MS`. For runs over about 4 s, raise `MAX_JOBS` to 2000.
4. Copy the Serial output into `logs/` with a header (sketch, date, settings).

## Test runs
| Test | Sketch | Settings | Log | Result |
|---|---|---|---|---|
| Normal | `part2_timing.ino` | RUN_MS 1000, baseline workload | `logs/part2_normal_1s.txt` | Urgent end to end max 22.947 ms, 0 misses |
| Stress | (to be added) | | | |
| Part 3 FIFO | (to be added) | | | |
| Part 3 urgent-first | (to be added) | | | |