import json
import math
import statistics
import struct
import argparse
import shlex
import subprocess
import time

from install import BASE, PACKAGE, Device


def presents(data):
    values = set()
    for row in data.splitlines()[1:]:
        parts = row.split()
        if len(parts) == 3 and parts[1].isdigit() and 0 < int(parts[1]) < 2**63 - 1:
            values.add(int(parts[1]))
    if not values:
        raise ValueError("Empty presentation history")
    return values


def analyze(histories, raw):
    previous = histories[0]
    start = max(previous)
    times = {start}
    for current in histories[1:]:
        if not previous.intersection(current) or max(current) <= max(previous):
            raise ValueError("stopped surface or missing intervals")
        times.update(t for t in current if t > start)
        previous = current
    times = sorted(times)
    dt = sorted((b - a) / 1e6 for a, b in zip(times, times[1:]))
    count = len(dt)
    end = times[-1]
    if len(raw) != 65536 or struct.unpack_from("<I", raw)[0] != 0x33445048:
        raise ValueError("unexpected XInput telemetry")
    n, valid = struct.unpack_from("<II", raw, 2208)
    rows = [struct.unpack_from("<II10f", raw, 2216 + (i % 1024) * 48) for i in range(max(0, n - 1024), n)]
    rows = [(end // 1000000 - (end // 1000000 - r[0]) % (1 << 32), r) for r in rows]
    hits = [(ms, row) for ms, row in rows if start <= ms * 1000000 <= end]
    if not valid or len(hits) < 2 or any(b[0] < a[0] for a, b in zip(hits, hits[1:])):
        raise ValueError("invalid game clock samples")
    duration = (end - start) / 1e9
    wall = (hits[-1][0] - hits[0][0]) / 1000
    if wall < 0.95 * duration:
        raise ValueError("less than 95% clock coverage")
    active = [row for _, row in hits[1:]]
    if any(not math.isfinite(row[5]) or row[5] < 0 or row[8] != 60 or row[2] != 1 for row in active):
        raise ValueError("check timing state")
    game = sum(r[5] for r in active)
    lows = {f"low_{percent}_fps": 1000 / statistics.mean(dt[-math.ceil(count * percent / 100):]) for percent in (1, 0.1)}
    return dict(intervals=count, seconds=duration, displayed_fps=count/duration, **lows,
                median_ms=statistics.median(dt), p95_ms=dt[math.ceil(count*0.95)-1], worst_ms=dt[-1],
                over_1000_30_ms=sum(t>1000/30 for t in dt), over_50_ms=sum(t>50 for t in dt),
                over_100_ms=sum(t>100 for t in dt), clock_coverage=wall/duration, clock_intervals=len(active),
                clock_wall_seconds=wall, game_seconds=game, rate=game/wall,
                capped_ticks=sum(row[3]==row[10] for row in active), long_resets=sum(row[4]*row[8]>1000*row[11] for row in active))


def measure(serial):
    device = Device(serial)
    layers = device.shell("dumpsys SurfaceFlinger --list").splitlines()
    candidates = [x for x in layers if "SurfaceView[" + PACKAGE + "/" in x and "BLAST" in x]
    if not candidates:
        candidates = [x for x in layers if "SurfaceView[" + PACKAGE + "/" in x]
    if len(candidates) != 1:
        raise ValueError(f"Expected one active game layer. Found {candidates}")
    query = "dumpsys SurfaceFlinger --latency " + shlex.quote(candidates[0])
    histories = [presents(device.shell(query))]
    for _ in range(12):
        time.sleep(1)
        histories.append(presents(device.shell(query)))
    raw = subprocess.check_output(device.command + ["exec-out", "run-as", PACKAGE, "cat", BASE + "/live/pad.bin"], timeout=10)
    return analyze(histories, raw)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--serial", required=True)
    print(json.dumps(measure(parser.parse_args().serial), indent=2))
