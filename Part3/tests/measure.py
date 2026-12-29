"""Validate one complete Part 3 serial capture and compare matched releases."""
import csv
import sys
from pathlib import Path


def check(condition, label):
    if not condition:
        raise ValueError(label)


def compare(text):
    lines = [line.strip() for line in text.splitlines() if line.strip()]
    check(lines.count("END PART 3") == 1 and lines[-1] == "END PART 3", "Incomplete capture")
    check(any("tick rate = 1000 Hz" in line for line in lines), "Missing calibration")
    check(not any(line.startswith(("ERROR", "TIMEOUT", "INCOMPLETE")) for line in lines),
          "Run failed")
    starts = [i for i, line in enumerate(lines) if line.startswith("case=")]
    check(len(starts) == 4, "Expected four cases")
    base = 1
    for name, offsets in [("minimum", [0, 2, 4]), ("backlog", [0, 2, 3, 4, 5, 6])]:
        n = len(offsets)
        for policy in ("FIFO", "URGENT_FIRST"):
            i = starts.pop(0)
            label = f"case={name} policy={policy}"
            check(lines[i] == f"{label} contention=1 delivered={n}", label)
            rows = list(csv.DictReader(lines[i+1:i+2+n]))
            order = list(range(n))
            if policy == "URGENT_FIRST":
                order.insert(1, order.pop())
            responses = [0] * n
            second = int(rows[1]["select_us"])
            for pos, (row, k) in enumerate(zip(rows, order), 1):
                urgent = k == n-1
                check(int(row["id"]) == base+k and int(row["order"]) == pos
                      and row["type"] == ("U" if urgent else "R"), label + " order")
                times = [int(row[field + "_us"]) for field in
                         ("event", "select", "tx_start", "tx_end", "receive", "complete")]
                check(times == sorted(times) and int(row["planned_us"]) == offsets[k]*1000,
                      label + " timing")
                check(times[0] < second and (not urgent or
                      int(rows[0]["tx_start_us"]) <= times[0] < int(rows[0]["tx_end_us"])),
                      label + " contention")
                response = times[-1] - times[0]
                responses[k] = response
                status = ("MISS" if response > 50000 else "MET") if urgent else "NA"
                check(response == int(row["response_us"]) and row["deadline"] == status,
                      label + " response")
            misses = int(responses[-1] > 50000)
            check(lines[i+2+n] == f"urgent_misses={misses} valid=1", label + " summary")
            print(label, "IDs", [base+k for k in order], "responses (us, release order)",
                  responses, "misses", misses)
            base += n
            if policy == "FIFO":
                fifo = responses
            else:
                print("Urgent-first minus FIFO (us, release order)",
                      [a-b for a, b in zip(responses, fifo)])


if __name__ == "__main__":
    compare(Path(sys.argv[1]).read_text(encoding="utf-8-sig"))
