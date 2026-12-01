#!/usr/bin/env python3
"""
Physical oscillation test on the device, without Unity. Drives the handles itself and measures how they settle.

    python3 utils/scripts/oscillationTest.py [--port /dev/cu.SLAB_USBtoUART] [--panto 0|1|255]
                                             [--tests move,hold,wall] [--plot]

Tests (all handles one after another, the other handle is free):
- home: homing (0xAE), pushes the handle into the gap of the zero position and corrects the encoders. With
        --home-from it moves the handle away first.
- pid: runs the PID calibration of the linkage motors (0xAB, up to about 8 minutes), which saves its result.
- calibrate: moves to the center and runs the contact calibration (0xAD), which saves its result on the device.
  The two are independent: PID is for moves, contact for walls and the freeze. pid,calibrate runs both.
- move: moves to a list of targets (--targets) and reports per move the result, duration, overshoot past the target,
        the oscillation while settling and how far the handle drifts after the motors are released.
- hold: moves to the center and freezes the handle there (0xA8). Freezing holds the handle with the force path
        (god object spring), so a self-excited oscillation of the force loop shows up here without any input.
- wall: moves above a horizontal wall, enables it and then moves through it. The move pushes into the wall and the
        wall pushes back, which shows how stable the wall contact is (penetration, bounces).
- push: interactive, the motors are free and you push the handle into the wall yourself for --push-time seconds.

The positions come with the 60 Hz of the position messages, faster oscillations show up aliased, but still as
motion around the target. The device's own loop timing ("Task ... fps ... loop period") is taken from its debug log.

Writes to <out>/: log.txt, positions.csv, summary.json and with --plot one png per test (needs matplotlib).
Needs pyserial. Reuses the connection code of graphTest.py.
"""

import argparse
import json
import math
import os
import random
import re
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from graphTest import (Device, Session, MOTOR, FREE, POSITION, TRANSITION_ENDED, DEBUG_LOG)  # noqa: E402

FREEZE = 0xA8
CREATE_OBSTACLE = 0xA0
ADD_TO_OBSTACLE = 0xA1
REMOVE_OBSTACLE = 0xA2
ENABLE_OBSTACLE = 0xA3
DISABLE_OBSTACLE = 0xA4
CONTACT_PARAMETERS = 0xAC
PID = 0x91
CALIBRATE_CONTACT = 0xAD
CALIBRATE_PID = 0xAB
HOME = 0xAE
GO_HOME = 0xAF
SET_HOME = 0xA5  # Calibrate panto
HOMING_ENDED = 0x96
HOMING_RESULTS = {0: "homed", 1: "failed", 2: "canceled", 3: "not supported"}
PID_CALIBRATION_ENDED = 0x94
CONTACT_CALIBRATION_ENDED = 0x95
CONTACT_RESULTS = {0: "calibrated", 1: "failed", 2: "canceled"}

RESULTS = {0: "landed", 1: "timed out", 2: "deviated"}
NAN = float("nan")


class Recorder:
    """Keeps all positions and the move results, and lets the tests wait for them."""

    def __init__(self, session, begin, positions_file):
        self.session = session
        self.begin = begin
        self.positions_file = positions_file
        self.samples = {0: [], 1: []}  # (time, x, y, godX, godY)
        self.transitions = []  # (time, panto, result)
        self.loop_stats = []  # (time, task, fps, min, avg, max)
        self.testing = False  # the loop timing during the boot isn't of interest
        # the firmware's own measurement during a contact, at the full frame rate:
        # (time, panto, frames, position spread, speed rms, speed max, added damping avg, added damping max)
        self.contact = []
        self.contact_calibrations = []  # (time, panto, result, stiffness, damping)
        self.pid_calibrations = []  # (time, panto, result, p, i, d)
        self.homings = []  # (time, panto, result)
        session.handlers = {POSITION: self.on_position, TRANSITION_ENDED: self.on_transition,
                            CONTACT_CALIBRATION_ENDED: self.on_contact_calibration,
                            PID_CALIBRATION_ENDED: self.on_pid_calibration,
                            HOMING_ENDED: lambda payload: self.homings.append((self.now(), payload[0], payload[1]))}
        self.log_handler = None

    def now(self):
        return time.time() - self.begin

    def on_position(self, payload):
        now = self.now()
        for panto in range(len(payload) // 20):
            x, y, rotation, god_x, god_y = struct.unpack(">5f", payload[panto * 20:panto * 20 + 20])
            self.samples[panto].append((now, x, y, god_x, god_y))
            self.positions_file.write("%.4f,%i,%.3f,%.3f,%.3f,%.3f,%.3f\n" % (now, panto, x, y, rotation, god_x, god_y))

    def on_contact_calibration(self, payload):
        panto, result = payload[0], payload[1]
        stiffness, damping = struct.unpack(">2f", payload[2:10])
        self.contact_calibrations.append((self.now(), panto, result, stiffness, damping))

    def on_pid_calibration(self, payload):
        panto, result = payload[0], payload[1]
        p, i, d = struct.unpack(">3f", payload[2:14])
        self.pid_calibrations.append((self.now(), panto, result, p, i, d))

    def on_transition(self, payload):
        self.transitions.append((self.now(), payload[0], payload[1] if len(payload) > 1 else 0))

    def on_log(self, text):
        contact = re.search(r"Contact handle (\d+): (\d+) frames, position spread ([\d.]+) mm, speed rms ([\d.]+) "
                            r"max ([\d.]+) mm/s, added damping avg ([\d.]+) max ([\d.]+)", text)
        if contact:
            values = contact.groups()
            self.contact.append((self.now(), int(values[0]), int(values[1])) + tuple(float(v) for v in values[2:]))
        match = re.search(r"Task (\S+): fps: (\d+), loop period us min/avg/max: (\d+)/(\d+)/(\d+)", text)
        if match and self.testing:
            self.loop_stats.append((self.now(), match.group(1)) + tuple(int(v) for v in match.groups()[1:]))

    def wait(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            self.session.poll()

    def wait_for_transition(self, panto, since, timeout):
        """Returns (time, result) of the first move end of the handle after since, or None."""
        end = time.time() + timeout
        while time.time() < end:
            self.session.poll()
            for t, p, result in self.transitions:
                if p == panto and t >= since:
                    return t, result
        return None

    def position(self, panto):
        return self.samples[panto][-1][1:3] if self.samples[panto] else None

    def window(self, panto, start, end):
        return [s for s in self.samples[panto] if start <= s[0] <= end]


def count_reversals(values, hysteresis):
    """Direction changes of a signal that are larger than hysteresis, so encoder noise doesn't count."""
    reversals = 0
    direction = 0
    high = low = values[0] if values else 0
    for value in values[1:]:
        high = max(high, value)
        low = min(low, value)
        if direction >= 0 and value < high - hysteresis:
            reversals += direction == 1
            direction, low = -1, value
        elif direction <= 0 and value > low + hysteresis:
            reversals += direction == -1
            direction, high = 1, value
    return reversals


def motion_stats(samples, axis=None, center=None, hysteresis=0.2):
    """Motion of the handle in a window: rms and peak to peak around the center (mean if None), and the number of
    direction reversals along axis (the main direction of the motion if None) that are larger than hysteresis mm."""
    if len(samples) < 3:
        return {"samples": len(samples)}
    xs = [s[1] for s in samples]
    ys = [s[2] for s in samples]
    cx, cy = center if center else (sum(xs) / len(xs), sum(ys) / len(ys))
    if axis is None:
        # principal axis of the motion
        sxx = sum((x - cx) ** 2 for x in xs)
        syy = sum((y - cy) ** 2 for y in ys)
        sxy = sum((x - cx) * (y - cy) for x, y in zip(xs, ys))
        angle = 0.5 * math.atan2(2 * sxy, sxx - syy)
        axis = (math.cos(angle), math.sin(angle))
    values = [(x - cx) * axis[0] + (y - cy) * axis[1] for x, y in zip(xs, ys)]
    distances = [math.hypot(x - cx, y - cy) for x, y in zip(xs, ys)]
    reversals = count_reversals(values, hysteresis)
    duration = samples[-1][0] - samples[0][0]
    return {
        "samples": len(samples),
        "duration": round(duration, 3),
        "rms": round(math.sqrt(sum(d * d for d in distances) / len(distances)), 3),
        "peakToPeak": round(max(values) - min(values), 3),
        "reversals": reversals,
        # two reversals per period
        "frequency": round(reversals / 2 / duration, 2) if duration > 0 else 0,
    }


def send_motor(session, panto, target):
    return session.send_tracked(MOTOR, struct.pack(">BB3f", 0, panto, target[0], target[1], NAN))


def move(recorder, session, log, panto, target, timeout=12):
    """Moves the handle to the target and returns the end time and result, or None."""
    sent_at = recorder.now()
    if not send_motor(session, panto, target):
        return None, sent_at
    ended = recorder.wait_for_transition(panto, sent_at, timeout)
    if ended is None:
        log("handle %i: move to (%.1f, %.1f) didn't end in %i s" % (panto, target[0], target[1], timeout))
        session.send_tracked(FREE, bytes([panto]))
    return ended, sent_at


def test_move(recorder, session, log, panto, targets, problems):
    results = []
    for target in targets:
        start = recorder.position(panto)
        ended, sent_at = move(recorder, session, log, panto, target)
        recorder.wait(0.6)  # the motors are released, see if the handle drifts
        if ended is None or start is None:
            results.append({"target": target, "result": "no end"})
            problems.append("handle %i: move to %s didn't end" % (panto, target))
            continue
        end_time, result = ended
        samples = recorder.window(panto, sent_at, end_time)
        after = recorder.window(panto, end_time, end_time + 0.6)
        dx, dy = target[0] - start[0], target[1] - start[1]
        length = math.hypot(dx, dy) or 1
        direction = (dx / length, dy / length)
        # past the target along the move direction
        overshoot = max([(s[1] - target[0]) * direction[0] + (s[2] - target[1]) * direction[1] for s in samples] + [0])
        final = samples[-1] if samples else None
        final_error = math.hypot(final[1] - target[0], final[2] - target[1]) if final else NAN
        # from the first time within 2 mm of the target, how much it moves around
        near = next((s[0] for s in samples if math.hypot(s[1] - target[0], s[2] - target[1]) < 2), None)
        settle = motion_stats(recorder.window(panto, near, end_time), center=target) if near else {}
        drift = math.hypot(after[-1][1] - final[1], after[-1][2] - final[2]) if after and final else NAN
        entry = {
            "target": target, "from": [round(v, 1) for v in start], "result": RESULTS.get(result, result),
            "duration": round(end_time - sent_at, 2), "overshoot": round(overshoot, 2),
            "finalError": round(final_error, 2), "settle": settle,
            "driftAfterRelease": round(drift, 2),
        }
        results.append(entry)
        log("handle %i move to (%.0f, %.0f): %s in %.2f s, overshoot %.2f mm, final error %.2f mm, settling rms %s mm "
            "reversals %s, drift after release %.2f mm"
            % (panto, target[0], target[1], entry["result"], entry["duration"], overshoot, final_error,
               settle.get("rms", "-"), settle.get("reversals", "-"), drift))
        if result != 0:
            problems.append("handle %i: move to %s %s" % (panto, target, entry["result"]))
    return results


SPEED = 0x92
# the firmware's minimum jerk tween: peak speed relative to the mean speed, and the peak speed limit in mm/s
PROFILE_PEAK = 1.875
MAX_SPEED = 100


def tween_duration(distance, speed):
    return max(1 / speed, distance * PROFILE_PEAK / MAX_SPEED)


def path_stats(samples, start, target, hysteresis=0.3):
    """Motion relative to the straight line from start to target. Along the path a smooth move only goes forward,
    every turn back is an oscillation. Across the path it should stay at 0."""
    dx, dy = target[0] - start[0], target[1] - start[1]
    length = math.hypot(dx, dy) or 1
    ux, uy = dx / length, dy / length
    along = [(s[1] - start[0]) * ux + (s[2] - start[1]) * uy for s in samples]
    across = [-(s[1] - start[0]) * uy + (s[2] - start[1]) * ux for s in samples]
    if not samples:
        return {}
    return {
        "alongReversals": count_reversals(along, hysteresis),
        "acrossReversals": count_reversals(across, hysteresis),
        "acrossMax": round(max(abs(v) for v in across), 2),
        "acrossRms": round(math.sqrt(sum(v * v for v in across) / len(across)), 2),
        "overshoot": round(max(along) - length, 2),
    }


def test_random(recorder, session, log, panto, count, rng, area, speed_range, min_distance, rest_time, problems):
    """Random moves with random speeds (log uniform, so slow and fast moves are equally likely).
    Reports the oscillation per move and where the handle comes to rest after the motors are released."""
    results = []
    low, high = math.log(speed_range[0]), math.log(speed_range[1])
    for index in range(count):
        start = recorder.position(panto)
        if start is None:
            problems.append("handle %i: no position" % panto)
            break
        while True:
            target = (round(rng.uniform(area[0], area[2]), 1), round(rng.uniform(area[1], area[3]), 1))
            if math.hypot(target[0] - start[0], target[1] - start[1]) >= min_distance:
                break
        speed = round(math.exp(rng.uniform(low, high)), 3)
        distance = math.hypot(target[0] - start[0], target[1] - start[1])
        session.send_tracked(SPEED, struct.pack(">Bf", panto, speed))
        # the tween, 3 s settle timeout in the firmware, and margin
        ended, sent_at = move(recorder, session, log, panto, target,
                              timeout=min(30, tween_duration(distance, speed)) + 8)
        recorder.wait(rest_time)
        if ended is None:
            results.append({"index": index, "target": target, "speed": speed, "result": "no end"})
            problems.append("handle %i: random move %i didn't end" % (panto, index))
            continue
        end_time, result = ended
        samples = recorder.window(panto, sent_at, end_time)
        rest = recorder.window(panto, end_time + rest_time - 0.1, end_time + rest_time)
        tween = tween_duration(distance, speed)
        # oscillation during the tween and while settling at the target (from when the tween should be over)
        settle = motion_stats(recorder.window(panto, sent_at + tween, end_time), center=target)
        at_end = samples[-1][1:3] if samples else (NAN, NAN)
        at_rest = rest[-1][1:3] if rest else (NAN, NAN)
        entry = {
            "index": index, "from": [round(v, 1) for v in start], "target": target, "speed": speed,
            "distance": round(distance, 1), "tween": round(tween, 2),
            "result": RESULTS.get(result, result), "duration": round(end_time - sent_at, 2),
            "path": path_stats(recorder.window(panto, sent_at, sent_at + tween), start, target),
            "settle": settle,
            "endError": round(math.hypot(at_end[0] - target[0], at_end[1] - target[1]), 2),
            "rest": [round(v, 2) for v in at_rest],
            "restError": round(math.hypot(at_rest[0] - target[0], at_rest[1] - target[1]), 2),
            "time": [sent_at, end_time + rest_time],
        }
        results.append(entry)
        log("handle %i #%02i speed %6.3f %5.1f mm: %-9s %5.2f s | tween: along reversals %i, across max %.2f mm "
            "reversals %i | settle: reversals %s p2p %s mm | error at end %.2f mm, at rest %.2f mm"
            % (panto, index, speed, distance, entry["result"], entry["duration"],
               entry["path"].get("alongReversals", -1), entry["path"].get("acrossMax", -1),
               entry["path"].get("acrossReversals", -1), settle.get("reversals", "-"), settle.get("peakToPeak", "-"),
               entry["endError"], entry["restError"]))
    session.send_tracked(SPEED, struct.pack(">Bf", panto, 1.0))
    return results


def summarize_random(log, panto, results):
    bins = [("slow  < 0.2", lambda v: v < 0.2), ("mid 0.2..1", lambda v: 0.2 <= v < 1), ("fast  >= 1", lambda v: v >= 1)]
    table = {}
    for name, test in bins:
        entries = [r for r in results if test(r["speed"]) and "path" in r]
        if not entries:
            continue

        def mean(values):
            values = [v for v in values if v == v]
            return round(sum(values) / len(values), 2) if values else NAN
        row = {
            "moves": len(entries),
            "landed": sum(r["result"] == "landed" for r in entries),
            "alongReversals": mean([r["path"].get("alongReversals", NAN) for r in entries]),
            "acrossMax": mean([r["path"].get("acrossMax", NAN) for r in entries]),
            "settleReversals": mean([r["settle"].get("reversals", NAN) for r in entries]),
            "settleP2P": mean([r["settle"].get("peakToPeak", NAN) for r in entries]),
            "endError": mean([r["endError"] for r in entries]),
            "restError": mean([r["restError"] for r in entries]),
            "restErrorMax": max(r["restError"] for r in entries),
        }
        table[name] = row
        log("handle %i %s: %2i moves, %2i landed | tween: along reversals %.2f, across max %.2f mm | settle: reversals "
            "%.2f, p2p %.2f mm | error at end %.2f mm, at rest %.2f mm (max %.2f)"
            % (panto, name, row["moves"], row["landed"], row["alongReversals"], row["acrossMax"],
               row["settleReversals"], row["settleP2P"], row["endError"], row["restError"], row["restErrorMax"]))
    return table


def plot_random(path, results, panto):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        return
    entries = [r for r in results if "path" in r]
    if not entries:
        return
    figure, (left, middle, right) = plt.subplots(1, 3, figsize=(18, 6))
    colors = {"landed": "tab:green", "timed out": "tab:orange", "deviated": "tab:red"}
    for r in entries:
        color = colors.get(r["result"], "black")
        left.annotate("", xy=r["rest"], xytext=r["target"], arrowprops={"arrowstyle": "->", "color": color})
        left.scatter(*r["target"], s=8, color="black")
    left.set_title("handle %i: target (dot) to rest position (arrow), green landed" % panto)
    left.set_aspect("equal")
    speeds = [r["speed"] for r in entries]
    middle.scatter(speeds, [r["path"]["alongReversals"] + r["settle"].get("reversals", 0) for r in entries],
                   c=[colors.get(r["result"], "black") for r in entries])
    middle.set_xscale("log")
    middle.set_xlabel("speed")
    middle.set_ylabel("reversals (tween + settle)")
    middle.set_title("oscillation per move")
    right.scatter(speeds, [r["restError"] for r in entries], c=[colors.get(r["result"], "black") for r in entries])
    right.set_xscale("log")
    right.set_xlabel("speed")
    right.set_ylabel("distance rest position to target [mm]")
    right.set_title("where it lands")
    figure.tight_layout()
    figure.savefig(path, dpi=120)
    plt.close(figure)


def set_contact(session, panto, stiffness, damping, max_added):
    """0xAC, negative values go back to the hardware config."""
    return session.send_tracked(CONTACT_PARAMETERS, struct.pack(">B3f", panto, stiffness, damping, max_added))


def device_contact_stats(recorder, panto, start, end):
    """The firmware's contact logs in a time window, at the full frame rate."""
    entries = [c for c in recorder.contact if c[1] == panto and start <= c[0] <= end]
    if not entries:
        return {}
    return {
        "logs": len(entries),
        "spreadAvg": round(sum(c[3] for c in entries) / len(entries), 3),
        "spreadMax": round(max(c[3] for c in entries), 3),
        "speedRmsAvg": round(sum(c[4] for c in entries) / len(entries), 1),
        "speedMax": round(max(c[5] for c in entries), 1),
        "addedDampingAvg": round(sum(c[6] for c in entries) / len(entries), 5),
        "addedDampingMax": round(max(c[7] for c in entries), 5),
    }


def test_home(recorder, session, log, panto, start, problems):
    """0xAE: pushes the handle into the gap of the zero position and corrects the encoders. With start, the handle is
    moved there first, to test the way back to the gap."""
    if start is not None:
        ended, _ = move(recorder, session, log, panto, start)
        recorder.wait(0.5)
        log("handle %i moved away to (%.1f, %.1f) before homing" % ((panto,) + tuple(recorder.position(panto))))
    before = recorder.position(panto)
    started = recorder.now()
    session.device.send(HOME, bytes([panto]))
    # with the sideways steps up to about a minute
    end = time.time() + 120
    while time.time() < end:
        recorder.wait(0.1)
        results = [h for h in recorder.homings if h[1] == panto and h[0] >= started]
        if results:
            result = HOMING_RESULTS.get(results[0][2], results[0][2])
            recorder.wait(0.5)
            after = recorder.position(panto)
            log("handle %i homing %s after %.1f s, from (%.2f, %.2f), rests at (%.2f, %.2f)"
                % (panto, result, recorder.now() - started, before[0], before[1], after[0], after[1]))
            if result != "homed":
                problems.append("handle %i: homing %s" % (panto, result))
            return {"result": result, "before": before, "after": after,
                    "duration": round(recorder.now() - started, 1)}
    problems.append("handle %i: no homing result" % panto)
    session.send_tracked(FREE, bytes([panto]))
    return {}


def test_set_home(recorder, session, log, homes, wait_time, problems):
    """0xA5: the user holds both handles in the gap, the encoders are set to the home positions and saved."""
    log("hold both handles in the gap of their home position now, setting the home in %i s" % wait_time)
    for left in range(int(wait_time), 0, -1):
        log("  %i ..." % left)
        recorder.wait(1)
    before = {panto: recorder.position(panto) for panto in homes}
    session.device.send(SET_HOME, b"")
    recorder.wait(1.5)
    result = {}
    for panto, home in homes.items():
        after = recorder.position(panto)
        error = math.hypot(after[0] - home[0], after[1] - home[1])
        log("handle %i: home set, seen at (%.2f, %.2f) before, (%.2f, %.2f) now, %.2f mm from homePosition"
            % (panto, before[panto][0], before[panto][1], after[0], after[1], error))
        if error > 1:
            problems.append("handle %i: %.2f mm from homePosition after setting the home" % (panto, error))
        result[panto] = {"before": before[panto], "after": after, "error": round(error, 2)}
    return result


def test_go_home(recorder, session, log, panto, start, home, problems, timeout=30):
    """0xAF: drives the handle from start into the gap of its home position."""
    if start is not None:
        move(recorder, session, log, panto, start)
        recorder.wait(0.5)
    before = recorder.position(panto)
    started = recorder.now()
    session.device.send(GO_HOME, bytes([panto]))
    ended = recorder.wait_for_transition(panto, started, timeout)
    if ended is None:
        problems.append("handle %i: way home didn't end in %i s" % (panto, timeout))
        session.send_tracked(FREE, bytes([panto]))
        return {}
    result = RESULTS.get(ended[1], ended[1])
    recorder.wait(1)
    after = recorder.position(panto)
    error = math.hypot(after[0] - home[0], after[1] - home[1])
    log("handle %i went home: %s after %.1f s, from (%.1f, %.1f), rests at (%.2f, %.2f), %.2f mm from home"
        % (panto, result, ended[0] - started, before[0], before[1], after[0], after[1], error))
    if result != "landed":
        problems.append("handle %i: way home %s" % (panto, result))
    return {"result": result, "before": before, "after": after, "error": round(error, 2),
            "duration": round(ended[0] - started, 1)}


def test_pid(recorder, session, log, panto, problems, timeout=2400):
    """0xAB, the firmware moves the handle to the middle itself and logs every trial. Takes up to about 8 minutes."""
    started = recorder.now()
    session.device.send(CALIBRATE_PID, bytes([panto]))
    end = time.time() + timeout
    while time.time() < end:
        recorder.wait(0.1)
        results = [c for c in recorder.pid_calibrations if c[1] == panto and c[0] >= started]
        if results:
            _, _, result, p, i, d = results[0]
            name = CONTACT_RESULTS.get(result, result)
            log("handle %i PID calibration %s after %.0f s: P %.3f, I %.3f, D %.1f"
                % (panto, name, recorder.now() - started, p, i, d))
            if result != 0:
                problems.append("handle %i: PID calibration %s" % (panto, name))
            return {"result": name, "p": p, "i": i, "d": d, "duration": round(recorder.now() - started)}
    problems.append("handle %i: no PID calibration result" % panto)
    session.send_tracked(FREE, bytes([panto]))
    return {}


def test_calibrate(recorder, session, log, panto, center, problems):
    """0xAD at the center, the firmware logs every level."""
    ended, _ = move(recorder, session, log, panto, center)
    if ended is None:
        problems.append("handle %i: couldn't move to the center for the contact calibration" % panto)
        return {}
    recorder.wait(0.5)
    started = recorder.now()
    session.device.send(CALIBRATE_CONTACT, bytes([panto]))
    end = time.time() + 60
    while time.time() < end:
        recorder.wait(0.1)
        results = [c for c in recorder.contact_calibrations if c[1] == panto and c[0] >= started]
        if results:
            _, _, result, stiffness, damping = results[0]
            log("handle %i contact calibration %s after %.1f s: stiffness %.4f, damping %.6f"
                % (panto, CONTACT_RESULTS.get(result, result), recorder.now() - started, stiffness, damping))
            if result != 0:
                problems.append("handle %i: contact calibration %s" % (panto, CONTACT_RESULTS.get(result, result)))
            return {"result": CONTACT_RESULTS.get(result, result), "stiffness": stiffness, "damping": damping,
                    "duration": round(recorder.now() - started, 1)}
    problems.append("handle %i: no contact calibration result" % panto)
    session.send_tracked(FREE, bytes([panto]))
    return {}


def test_hold(recorder, session, log, panto, center, hold_time, problems):
    ended, _ = move(recorder, session, log, panto, center)
    if ended is None:
        problems.append("handle %i: couldn't move to the hold position" % panto)
        return {}
    recorder.wait(0.3)
    session.send_tracked(FREEZE, bytes([panto]))
    frozen_at = recorder.now()
    recorder.wait(hold_time)
    session.send_tracked(FREE, bytes([panto]))
    recorder.wait(0.6)  # the last contact log
    # the first 0.2 s: switching from position to force control
    stats = motion_stats(recorder.window(panto, frozen_at + 0.2, frozen_at + hold_time))
    # the device logs every 0.5 s, the first log includes the switch
    device = device_contact_stats(recorder, panto, frozen_at + 0.6, frozen_at + hold_time + 0.6)
    log("handle %i frozen at (%.0f, %.0f) for %.1f s: rms %s mm, peak to peak %s mm, reversals %s (%s Hz) | device: "
        "position spread %s mm (max %s), speed rms %s mm/s, added damping avg %s max %s"
        % (panto, center[0], center[1], hold_time, stats.get("rms"), stats.get("peakToPeak"),
           stats.get("reversals"), stats.get("frequency"), device.get("spreadAvg"), device.get("spreadMax"),
           device.get("speedRmsAvg"), device.get("addedDampingAvg"), device.get("addedDampingMax")))
    if stats.get("peakToPeak", 0) > 1:
        problems.append("handle %i: frozen handle moves %.2f mm peak to peak" % (panto, stats["peakToPeak"]))
    return {"position": center, "time": frozen_at, "stats": stats, "device": device}


def create_wall(session, panto, wall_id, wall_y, x_from, x_to):
    header = struct.pack(">BH", panto, wall_id)
    ok = session.send_tracked(CREATE_OBSTACLE, header)
    session.walls[panto] = True
    # one point per message, the device only reads the first point of an add message.
    # The NaN point at the end keeps the device from reading past the last point when it builds the edges.
    for point in ((x_from, wall_y), (x_to, wall_y), (NAN, NAN)):
        ok = ok and session.send_tracked(ADD_TO_OBSTACLE, header + struct.pack(">2f", *point))
    return ok and session.send_tracked(ENABLE_OBSTACLE, header)


def remove_wall(session, panto, wall_id):
    if not session.walls.pop(panto, False):
        return
    header = struct.pack(">BH", panto, wall_id)
    session.send_tracked(DISABLE_OBSTACLE, header, timeout=0.5)
    session.send_tracked(REMOVE_OBSTACLE, header, timeout=0.5)


def wall_contact_stats(samples, wall_y, side):
    """side: +1 if the handle comes from y > wall_y. Penetration is positive past the wall."""
    if not samples:
        return {}
    penetration = [side * (wall_y - s[2]) for s in samples]
    contact = [s for s, p in zip(samples, penetration) if p > -1]
    god_off_wall = max((abs(s[4] - wall_y) for s in contact), default=0)
    stats = {
        "maxPenetration": round(max(penetration), 2),
        "contactTime": round(contact[-1][0] - contact[0][0], 2) if contact else 0,
        "godObjectOffWall": round(god_off_wall, 2),
    }
    if len(contact) > 3:
        # only the motion across the wall
        stats["contact"] = motion_stats(contact, axis=(0, 1))
        # leaving the wall again and again is a bouncing contact
        leaves = sum(1 for a, b in zip(penetration, penetration[1:]) if a > 0 >= b)
        stats["bounces"] = leaves
    return stats


def test_wall(recorder, session, log, panto, center, wall_id, problems):
    wall_y = center[1]
    above = (center[0], wall_y + 20)
    below = (center[0], wall_y - 20)
    ended, _ = move(recorder, session, log, panto, above)
    recorder.wait(0.3)
    position = recorder.position(panto)
    # the handle has to start above the wall, otherwise the wall is created around it and the test shows nothing
    if ended is None or position is None or position[1] < wall_y + 10:
        problems.append("handle %i: couldn't move above the wall (at %s), wall test skipped" % (panto, position))
        session.send_tracked(FREE, bytes([panto]))
        return {}
    if not create_wall(session, panto, wall_id, wall_y, center[0] - 30, center[0] + 30):
        problems.append("handle %i: wall not acknowledged" % panto)
        return {}
    recorder.wait(0.5)
    ended, sent_at = move(recorder, session, log, panto, below, timeout=8)
    recorder.wait(0.3)
    session.send_tracked(FREE, bytes([panto]))
    end_time = ended[0] if ended else recorder.now()
    stats = wall_contact_stats(recorder.window(panto, sent_at, end_time), wall_y, 1)
    stats["result"] = RESULTS.get(ended[1], ended[1]) if ended else "no end"
    stats["time"] = [sent_at, end_time]
    contact = stats.get("contact", {})
    log("handle %i wall at y=%.0f: move %s, max penetration %s mm, contact %s s, across the wall rms %s mm "
        "peak to peak %s mm, reversals %s (%s Hz), bounces %s, god object off the wall %s mm"
        % (panto, wall_y, stats["result"], stats.get("maxPenetration"), stats.get("contactTime"),
           contact.get("rms"), contact.get("peakToPeak"), contact.get("reversals"), contact.get("frequency"),
           stats.get("bounces"), stats.get("godObjectOffWall")))
    if stats.get("maxPenetration", 0) > 10:
        problems.append("handle %i: went %.1f mm through the wall" % (panto, stats["maxPenetration"]))
    remove_wall(session, panto, wall_id)
    return stats


def test_push(recorder, session, log, panto, center, wall_id, push_time, problems):
    wall_y = center[1]
    if not create_wall(session, panto, wall_id, wall_y, center[0] - 30, center[0] + 30):
        problems.append("handle %i: wall not acknowledged" % panto)
        return {}
    session.send_tracked(FREE, bytes([panto]))
    log("handle %i: wall from (%.0f, %.0f) to (%.0f, %.0f). Push the handle from above (y > %.0f) into it for %.0f s"
        % (panto, center[0] - 30, wall_y, center[0] + 30, wall_y, wall_y, push_time))
    start = recorder.now()
    recorder.wait(push_time)
    stats = wall_contact_stats(recorder.window(panto, start, recorder.now()), wall_y, 1)
    stats["time"] = [start, recorder.now()]
    contact = stats.get("contact", {})
    log("handle %i pushed: max penetration %s mm, contact %s s, across the wall rms %s mm, reversals %s (%s Hz), "
        "bounces %s" % (panto, stats.get("maxPenetration"), stats.get("contactTime"), contact.get("rms"),
                        contact.get("reversals"), contact.get("frequency"), stats.get("bounces")))
    remove_wall(session, panto, wall_id)
    return stats


def plot_window(path, recorder, panto, start, end, title, marks=()):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        return False
    samples = recorder.window(panto, start, end)
    if not samples:
        return False
    figure, (axis_x, axis_y) = plt.subplots(2, 1, figsize=(12, 6), sharex=True)
    t = [s[0] - start for s in samples]
    axis_x.plot(t, [s[1] for s in samples], label="handle x", linewidth=0.8)
    axis_x.plot(t, [s[3] for s in samples], label="god object x", linewidth=0.6, linestyle="--")
    axis_y.plot(t, [s[2] for s in samples], label="handle y", linewidth=0.8)
    axis_y.plot(t, [s[4] for s in samples], label="god object y", linewidth=0.6, linestyle="--")
    for value, label in marks:
        axis_y.axhline(value, color="gray", linewidth=0.5)
        axis_y.annotate(label, (0, value), fontsize=7)
    for tt, p, result in recorder.transitions:
        if p == panto and start <= tt <= end:
            for axis in (axis_x, axis_y):
                axis.axvline(tt - start, color="red", linewidth=0.5)
    axis_x.set_ylabel("x [mm]")
    axis_y.set_ylabel("y [mm]")
    axis_y.set_xlabel("time [s]")
    axis_x.legend(loc="upper right")
    axis_y.legend(loc="upper right")
    figure.suptitle(title)
    figure.tight_layout()
    figure.savefig(path, dpi=120)
    plt.close(figure)
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="/dev/cu.SLAB_USBtoUART")
    parser.add_argument("--panto", type=int, default=0xFF, help="0, 1 or 255 for both")
    parser.add_argument("--tests", default="move,hold,wall",
                        help="comma separated: sethome (0xA5, hold both handles in the gap), "
                             "gohome (0xAF, from --home-from or the center), home (automatic homing, 0xAE), pid (PID calibration, 0xAB), "
                             "calibrate (contact calibration, 0xAD), "
                             "move, hold, wall, push, random")
    parser.add_argument("--center", default="0,-100", help="x,y in mm, for hold, wall and as the middle of the moves")
    parser.add_argument("--targets", default="0,-100;-40,-100;40,-100;0,-140;0,-70;-30,-130;30,-130;0,-100",
                        help="move targets x,y;x,y;... in mm")
    parser.add_argument("--hold-time", type=float, default=3)
    parser.add_argument("--push-time", type=float, default=15)
    parser.add_argument("--contact", default="",
                        help="contact parameters (0xAC) before the tests: panto:stiffness,damping,maxAdded;... "
                             "panto 255 for both, negative values for the hardware config")
    parser.add_argument("--pid", default="",
                        help="PID gains (0x91) before the tests: motor:p,i,d;... motor 0..5, 2 and 5 are the handle "
                             "rotation motors. Until the next restart.")
    parser.add_argument("--sweep", default="",
                        help="runs the hold test per handle for each contact parameter set: "
                             "stiffness,damping,maxAdded;... (negative for the hardware config)")
    parser.add_argument("--home-from", default="", help="x,y;x,y;... in mm: home moves the handle to the first, gohome to each in turn first")
    parser.add_argument("--homes", default="0.44,-14.3;0,-13.95",
                        help="homePosition of handle 0;1 from the hardware config, to check sethome and gohome")
    parser.add_argument("--sethome-wait", type=float, default=8, help="s to get the handles into the gap")
    parser.add_argument("--count", type=int, default=50, help="random moves per handle")
    parser.add_argument("--seed", type=int, default=None, help="seed of the random moves, a new one every run if not set")
    parser.add_argument("--speeds", default="0.05,10", help="min,max speed of the random moves (1 / tween seconds)")
    parser.add_argument("--area", default="-45,-140,45,-65", help="minX,minY,maxX,maxY of the random targets in mm")
    parser.add_argument("--min-distance", type=float, default=10, help="mm between random targets")
    parser.add_argument("--rest-time", type=float, default=1.0, help="s after the move end to read the rest position")
    parser.add_argument("--plot", action="store_true", help="write a png per test (needs matplotlib)")
    parser.add_argument("--out", default="oscillationTest_" + time.strftime("%Y%m%d_%H%M%S"))
    parser.add_argument("--no-reset", action="store_true", help="don't reset the device before connecting")
    args = parser.parse_args()

    center = tuple(float(v) for v in args.center.split(","))
    targets = [tuple(float(v) for v in t.split(",")) for t in args.targets.split(";") if t]
    tests = [t.strip() for t in args.tests.split(",") if t.strip()]
    pantos = [0, 1] if args.panto == 0xFF else [args.panto]
    seed = args.seed if args.seed is not None else int.from_bytes(os.urandom(4), "big")
    rng = random.Random(seed)

    os.makedirs(args.out, exist_ok=True)
    log_file = open(os.path.join(args.out, "log.txt"), "w")
    positions_file = open(os.path.join(args.out, "positions.csv"), "w")
    positions_file.write("time,panto,x,y,rotation,godX,godY\n")
    begin = time.time()
    recorder = None

    def log(text):
        line = "%7.2f %s" % (time.time() - begin, text)
        print(line, flush=True)
        log_file.write(line + "\n")
        log_file.flush()
        if recorder and text.startswith("[device] "):
            recorder.on_log(text)

    device = Device(args.port)
    # graphTest's 50 ms read timeout gives whole batches of positions the same time stamp
    device.serial.timeout = 0.001
    if not args.no_reset:
        device.reset()
    session = Session(device, log)
    recorder = Recorder(session, begin, positions_file)
    session.walls = {}

    problems = []
    summary = {"tests": tests, "center": center, "seed": seed, "handles": {}}
    if "random" in tests:
        log("random moves with seed %i (repeat with --seed %i)" % (seed, seed))
    wall_id = 0x77
    try:
        while session.connected_at is None or time.time() - session.connected_at < 1.5:
            session.poll()
            if time.time() - begin > 15:
                log("could not connect")
                return 1
        session.send_tracked(FREE, bytes([0xFF]))
        recorder.testing = True
        for entry in [e for e in args.pid.split(";") if e]:
            motor, values = entry.split(":")
            # not a tracked message
            device.send(PID, struct.pack(">B3f", int(motor), *[float(v) for v in values.split(",")]))
            log("PID of motor %s set to %s" % (motor, values))
        for entry in [e for e in args.contact.split(";") if e]:
            panto, values = entry.split(":")
            set_contact(session, int(panto), *[float(v) for v in values.split(",")])

        if args.sweep:
            rows = []
            for entry in [e for e in args.sweep.split(";") if e]:
                values = [float(v) for v in entry.split(",")]
                for panto in pantos:
                    set_contact(session, panto, *values)
                    result = test_hold(recorder, session, log, panto, center, args.hold_time, [])
                    rows.append({"panto": panto, "parameters": values, "host": result.get("stats", {}),
                                 "device": result.get("device", {})})
                    session.send_tracked(FREE, bytes([panto]))
            # back to the hardware config
            set_contact(session, 0xFF, -1, -1, -1)
            summary["sweep"] = rows
            log("sweep: stiffness, damping, max added -> device position spread avg/max mm, speed rms mm/s, "
                "added damping avg | host peak to peak mm")
            for row in rows:
                device = row["device"]
                log("  handle %i %-22s -> spread %s/%s, speed %s, added %s | p2p %s"
                    % (row["panto"], ",".join("%g" % v for v in row["parameters"]), device.get("spreadAvg"),
                       device.get("spreadMax"), device.get("speedRmsAvg"), device.get("addedDampingAvg"),
                       row["host"].get("peakToPeak")))

        homes = {i: tuple(float(v) for v in h.split(",")) for i, h in enumerate(args.homes.split(";"))}
        if "sethome" in tests:
            summary["setHome"] = test_set_home(recorder, session, log, homes, args.sethome_wait, problems)

        for panto in pantos:
            handle = summary["handles"].setdefault(panto, {})
            if "gohome" in tests:
                starts = [tuple(float(v) for v in p.split(",")) for p in args.home_from.split(";") if p] or [center]
                handle["goHome"] = [test_go_home(recorder, session, log, panto, start, homes[panto], problems)
                                    for start in starts]
            if "home" in tests:
                start = tuple(float(v) for v in args.home_from.split(";")[0].split(",")) if args.home_from else None
                handle["home"] = test_home(recorder, session, log, panto, start, problems)
            if "pid" in tests:
                handle["pid"] = test_pid(recorder, session, log, panto, problems)
            if "calibrate" in tests:
                handle["calibrate"] = test_calibrate(recorder, session, log, panto, center, problems)
            if "move" in tests:
                start = recorder.now()
                handle["move"] = test_move(recorder, session, log, panto, targets, problems)
                handle["moveTime"] = [start, recorder.now()]
            if "hold" in tests:
                handle["hold"] = test_hold(recorder, session, log, panto, center, args.hold_time, problems)
            if "wall" in tests:
                handle["wall"] = test_wall(recorder, session, log, panto, center, wall_id, problems)
            if "random" in tests:
                handle["random"] = test_random(
                    recorder, session, log, panto, args.count, rng, [float(v) for v in args.area.split(",")],
                    [float(v) for v in args.speeds.split(",")], args.min_distance, args.rest_time, problems)
            if "push" in tests:
                handle["push"] = test_push(recorder, session, log, panto, center, wall_id, args.push_time, problems)
            session.send_tracked(FREE, bytes([panto]))
        recorder.wait(1.5)  # one more loop timing log
    except KeyboardInterrupt:
        log("interrupted")
    finally:
        try:
            for panto in list(session.walls):
                remove_wall(session, panto, wall_id)
            session.send_tracked(FREE, bytes([0xFF]), timeout=0.5)
        except KeyboardInterrupt:
            pass
        for panto, handle in summary["handles"].items():
            if handle.get("random"):
                handle["randomSummary"] = summarize_random(log, panto, handle["random"])
        loop = {}
        for _, task, fps, low, avg, high in recorder.loop_stats:
            entry = loop.setdefault(task, {"fps": [], "periodMin": low, "periodAvg": [], "periodMax": high})
            entry["fps"].append(fps)
            entry["periodAvg"].append(avg)
            entry["periodMin"] = min(entry["periodMin"], low)
            entry["periodMax"] = max(entry["periodMax"], high)
        for task, entry in loop.items():
            entry["fps"] = [min(entry["fps"]), max(entry["fps"])]
            entry["periodAvg"] = round(sum(entry["periodAvg"]) / len(entry["periodAvg"]))
            log("loop timing %s: fps %i..%i, period us min %i avg %i max %i"
                % (task, entry["fps"][0], entry["fps"][1], entry["periodMin"], entry["periodAvg"], entry["periodMax"]))
        if not loop:
            log("no loop timing in the debug log, is the new firmware on the device?")
        summary["loopTiming"] = loop
        summary["problems"] = problems
        with open(os.path.join(args.out, "summary.json"), "w") as summary_file:
            json.dump(summary, summary_file, indent=2)
        positions_file.close()
        if args.plot:
            for panto, handle in summary["handles"].items():
                if handle.get("random"):
                    plot_random(os.path.join(args.out, "random_%i.png" % panto), handle["random"], panto)
                    times = [r["time"] for r in handle["random"] if "time" in r]
                    if times:
                        plot_window(os.path.join(args.out, "random_trace_%i.png" % panto), recorder, panto,
                                    times[0][0], times[-1][1], title="handle %i random moves" % panto)
                if "moveTime" in handle:
                    plot_window(os.path.join(args.out, "move_%i.png" % panto), recorder, panto, *handle["moveTime"],
                                title="handle %i moves" % panto)
                if handle.get("hold"):
                    start = handle["hold"]["time"]
                    plot_window(os.path.join(args.out, "hold_%i.png" % panto), recorder, panto, start - 0.5,
                                start + args.hold_time + 0.5, title="handle %i frozen" % panto)
                for name in ("wall", "push"):
                    if handle.get(name) and "time" in handle[name]:
                        start, end = handle[name]["time"]
                        plot_window(os.path.join(args.out, "%s_%i.png" % (name, panto)), recorder, panto,
                                    start - 0.5, end + 0.5, title="handle %i %s" % (panto, name),
                                    marks=[(center[1], "wall")])
        for problem in problems:
            log("PROBLEM: " + problem)
        log_file.close()
        print("written to", args.out)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
