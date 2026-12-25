# WIF3008 Part 3 | Railway crossing

[Run Part 3 in Wokwi](https://wokwi.com/projects/484388732163400705)

Press Start once to run all four tests. The Serial Monitor displays the results for each workload and policy, ending with `END PART 3`.

## Rebuild from source

Based on Part 2.1 commit 0cfbc1c. The ESP32-C3 runs Arduino and FreeRTOS. No external libraries.
Use the ESP32-C3 Arduino template in Wokwi. Paste the standalone wokwi/sketch.ino
into the editor and replace diagram.json with wokwi/diagram.json. Press Run once.
Alternatively, use Part3.ino and Policy.h together instead of the standalone sketch.
Do not put both sketches in the same project.

## Test conditions

TrackSensorTask (priority 2) injects a scheduled burst instead of the Part 2
50 ms poll and 5 ms sensor work. Offsets are relative to each run. Check actual
event_us against planned_us for scheduler jitter. CommLinkTask (3) drains the
sender queue into a private ordered buffer when available. It removes either
the oldest message or the oldest urgent message if present. No transmission
can be interrupted by a later arrival. GateControlTask (4) consumes the FIFO
receiver queue and commands closure on GPIO 4 only for urgent messages.
The LED is reset between runs. Both queues hold ten messages each.
The baseline Message fields are id, urgent and eventUs. Per-message timings
are stored separately. The calibrated busyWork loop uses 2575 iterations/ms
for link (1 ms), gate (2 ms) and monitor (30 ms every 100 ms, GPIO 8).
Each burst starts two ticks after a monitor release, 300 ms apart.
The link blocks for ten ticks. The first line of the log shows calibration.

## Expected delivery order

| Input (ms) | FIFO | Urgent-first |
|---|---|---|
| R0, R2, U4 | 1 2 3 | 4 6 5 |
| R0, R2, R3, R4, R5, U6 | 7 8 9 10 11 12 | 13 18 14 15 16 17 |

Numbers are global message IDs in delivery order. In the second case one
routine is in service and four more wait. The higher-priority gate task runs before the next link selection.

## Wokwi measurements after alignment

Use [run 02](logs/wokwi-run-02.txt) for Part 3.4. Run 01 is historical
and used the earlier standalone implementation. The response table uses
microseconds relative to each burst. The baseline event log uses milliseconds
relative to the first monitor start. Logging adds a few microseconds.

| Workload | FIFO | Urgent-first | Urgent misses (FIFO / urgent-first) |
|---|---:|---:|---:|
| Minimum | 35.024 ms | 22.024 ms | 0 / 0 |
| Backlog | 72.025 ms | 20.024 ms | 1 / 0 |

The four waiting routine messages each took about 13 ms longer under urgent-first.

## Member 1 handover

Save the full Serial Monitor output (115200) through END PART 3 as a raw log
with the Wokwi URL and commit. Expect four valid=1 blocks. Check contention=1,
delivery IDs, actual offsets and the number of routine messages waiting at
the second selection. Repeat an invalid run and retain its diagnostic log.
Timestamps use micros() relative to the burst origin. Response is complete_us
minus event_us. For U, completion is the gate command, not physical travel.
Exactly 50000 us meets the deadline. Late or missing urgent completions count
as misses. The 500 ms watchdog after generation allows late messages to finish.
Compare routine response times as well as urgent misses. Use your own Wokwi
measurements for the report and disclose AI assistance and verification.

## Local policy check

From Part3 run `clang++ -std=c++11 tests/policy.cpp -o /tmp/wifpolicy && /tmp/wifpolicy`.
This checks ordering, contention and deadline logic under ideal timing only.
Regenerate the standalone file after edits using the following command from Part3.

    sed '/^#include "Policy.h"/r Policy.h
    /^#include "Policy.h"/d' Part3.ino | grep -v '^#pragma once' > wokwi/sketch.ino
