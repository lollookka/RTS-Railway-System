# WIF3008 Part 3 | Railway crossing

[Run Part 3 in Wokwi](https://wokwi.com/projects/484388732163400705)

Press Start once to run all four tests. The Serial Monitor displays the results for each workload and policy, ending with `END PART 3`.

## Rebuild from source

Standalone ESP32-C3 Arduino / FreeRTOS experiment for Member 3. No external libraries.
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
The LED is reset between runs. Both queues hold six messages each.
SystemMonitorTask (1) runs a background loop every 100 ms. Its loop duration
is uncalibrated. Link and gate use nominal busy waits of 1100 and 2100 us,
not the Part 2 iteration benchmarks. Link delay is ten 1 ms ticks, so inspect
tx_end_us minus tx_start_us for the actual wait.

## Predictions only

| Input (ms) | FIFO | Urgent-first |
|---|---|---|
| R0, R2, U4 | 1 2 3 | 4 6 5 |
| R0, R2, R3, R4, R5, U6 | 7 8 9 10 11 12 | 13 18 14 15 16 17 |

Numbers are global message IDs in delivery order. In the second case one
routine is in service and four more wait. Ignoring jitter, FIFO urgent response
is 6 × 11.1 + 2.1 − 6 = 62.7 ms. Urgent-first gives 2 × 11.1 + 2.1 − 6 =
18.3 ms. The four waiting routine messages each incur one extra service time.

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

## Wokwi run 01

See logs/wokwi-run-01.txt for the application output. Urgent responses in
run order were 35.120, 22.117, 72.115 and 20.119 ms. Only backlog FIFO missed.
The ideal estimates above omit the higher-priority gate task running before
the next selection. For example, message 7 finished transmission at 10.952 ms,
gate processing finished at 13.117 ms and message 8 was selected at 13.295 ms.
