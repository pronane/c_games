"""Gaelic ball A/B report: what a candidate ball does to real gameplay (#781 S2).

Reads the traces produced by docs/architecture/baselines/gaelic_ball_ab.sh - the
same five baseline scenarios, played tick for tick with different ball parameter
files - and answers two questions for each flight the game actually produced:

  how far did the ball travel before it first touched the ground, and
  how much of that was in the air, and how many times did it come back up.

A flight ends when it is interrupted: a player catching the ball, a pickup, or
the next strike. Kick #2 of a scramble has nothing to do with the length of kick
#1, and averaging them together hides exactly the effect we are looking for.

No third-party imports: this runs on a bare python3 with nothing installed, which
is also the only thing CI guarantees.

Usage:
    python3 ball_ab.py --runs DIR --png OUT.png [--markdown OUT.md] [--print]
"""

from __future__ import annotations

import argparse
import glob
import math
import os
import struct
import sys
import zlib

# ---------------------------------------------------------------------------
# Trace parsing
# ---------------------------------------------------------------------------

# game.h GameAction, in the order the enum declares them.
ACTION_NONE = 0
ACTION_KICK = 1
ACTION_FREE_KICK = 2
ACTION_KICKOUT = 3
ACTION_GROUND_KICK = 4
ACTION_HANDPASS = 5

STRIKES = {
    ACTION_KICK: "kick",
    ACTION_FREE_KICK: "free kick",
    ACTION_KICKOUT: "kick-out",
    ACTION_GROUND_KICK: "ground kick",
    ACTION_HANDPASS: "handpass",
}

# The scenarios gaelic_trace.sh records, in the order a coach would watch them.
SCENARIOS = [
    ("strike", "STRIKE 25 M/S AT 35 DEG"),
    ("strike-curve", "STRIKE + FULL CURVE"),
    ("kickout", "KICK-OUT"),
    ("open-play", "OPEN PLAY"),
    ("high-field", "HIGH FIELD"),
    ("goal", "SHOT AT GOAL"),
]

# Variant order is the order of the columns in the report, and the colour order.
VARIANTS = [
    ("shipped", "SHIPPED (CD 0.20 + BOUNCE)", (60, 60, 60)),
    ("vacuum", "VACUUM (NO DRAG OR BOUNCE)", (110, 110, 110)),
    ("drag", "DRAG CD 0.25", (200, 60, 40)),
    ("drag_cd020", "DRAG CD 0.20", (230, 150, 30)),
    ("bounce", "BOUNCE", (40, 90, 200)),
    ("drag_bounce", "DRAG + BOUNCE", (140, 60, 180)),
]

GROUND = 0.11  # ball centre height resting on the grass, game.h GAME_BALL_REST


class Tick:
    __slots__ = ("t", "event", "in_flight", "x", "z", "h", "vy")

    def __init__(self, fields):
        self.t = int(fields[1])
        self.event = int(fields[2])
        self.in_flight = int(fields[20])
        self.x = float.fromhex(fields[14])
        self.z = float.fromhex(fields[15])
        self.h = float.fromhex(fields[16])
        self.vy = float.fromhex(fields[19])


def read_trace(path):
    """Return (params row, ticks, releases). Releases are keyed by tick."""
    params = None
    ticks = []
    releases = {}
    with open(path) as handle:
        for line in handle:
            if line.startswith("ball-params,"):
                params = dict(part.split("=", 1) for part in line.strip().split(",")[1:])
            elif line.startswith("tick,"):
                tick = Tick(line.strip().split(","))
                ticks.append(tick)
            elif line.startswith("release,"):
                parts = line.strip().split(",")
                releases.setdefault(int(parts[1]), []).append(int(parts[4]))
    return params, ticks, releases


def flights(ticks, releases):
    """Split the ball's life into flights, each starting at a strike or a loose ball.

    A tick that strikes the ball sets the velocity outright, so the negative-to-
    positive flip that a bounce produces has to be told apart from a kick. The
    release record is that distinction, and it is also where a flight ends: the
    next strike starts a new one.
    """
    result = []
    current = None
    prev = None
    for tick in ticks:
        struck = tick.t in releases
        if struck and current is not None:
            current["end"] = prev  # the flight ends the tick before the strike
            if is_reportable(current):
                result.append(current)
            current = None
        if tick.in_flight and current is None:
            current = {
                "start": tick,
                "end": tick,
                "apex": tick.h,
                "bounces": 0,
                "action": None,
                "path": [],
                "first_touch": None,
            }
        if current is not None and tick.in_flight:
            current["end"] = tick
            current["path"].append(tick)
            current["apex"] = max(current["apex"], tick.h)
            if prev is not None and prev.in_flight and prev.vy < 0.0 <= tick.vy                     and tick.h < 0.75 and not struck:
                # A ground contact that left the ball in flight is a bounce. The
                # height check keeps a low strike from being counted as one, and
                # the strike check keeps a kick from being read as a bounce.
                current["bounces"] += 1
                if current["first_touch"] is None:
                    current["first_touch"] = prev
        if prev is not None and prev.in_flight and not tick.in_flight:
            if current is not None:
                if current["first_touch"] is None:
                    current["first_touch"] = prev
                if is_reportable(current):
                    result.append(current)
            current = None
        prev = tick
    if current is not None:
        if current["first_touch"] is None:
            current["first_touch"] = current["end"]
        if is_reportable(current):
            result.append(current)

    # Attach the strike that started each flight, so kicks and handpasses are
    # measured apart. A flight with no release began loose (a rebound, a tackle).
    for flight in result:
        for action in releases.get(flight["start"].t, []):
            if action in STRIKES:
                flight["action"] = action
                break
    return result


def is_reportable(flight):
    # One or two ticks of drift is the ball being carried or nudged, not a flight.
    return (flight["end"].t - flight["start"].t) >= 3


def carry_to_first_contact(flight):
    touch = flight["first_touch"] or flight["end"]
    return math.hypot(touch.x - flight["start"].x, touch.z - flight["start"].z)


def carry_total(flight):
    """Distance travelled including every bounce, which is what a chase sees."""
    distance = 0.0
    path = flight["path"]
    for previous, current in zip(path, path[1:]):
        distance += math.hypot(current.x - previous.x, current.z - previous.z)
    return distance


def summarise(ticks, releases):
    """Aggregate the flights in a trace by kind (kick, handpass, loose)."""
    stats = {}
    for flight in flights(ticks, releases):
        kind = STRIKES.get(flight["action"], "loose")
        entry = stats.setdefault(kind, {"n": 0, "carry": 0.0, "peak": 0.0, "air": 0.0,
                                        "bounces": 0, "max_carry": 0.0, "total": 0.0,
                                        "max_total": 0.0})
        carry = carry_to_first_contact(flight)
        total = carry_total(flight)
        touch = flight["first_touch"] or flight["end"]
        airtime = (touch.t - flight["start"].t) / 60.0
        entry["n"] += 1
        entry["carry"] += carry
        entry["max_carry"] = max(entry["max_carry"], carry)
        entry["total"] += total
        entry["max_total"] = max(entry["max_total"], total)
        entry["peak"] = max(entry["peak"], flight["apex"])
        entry["air"] += airtime
        entry["bounces"] += flight["bounces"]
    for entry in stats.values():
        if entry["n"]:
            entry["carry"] /= entry["n"]
            entry["total"] /= entry["n"]
            entry["air"] /= entry["n"]
    return stats


# ---------------------------------------------------------------------------
# Five by seven font - enough to label a chart without a dependency
# ---------------------------------------------------------------------------

FONT = {
    " ": ["     "] * 7,
    "A": [" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"],
    "B": ["#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "],
    "C": [" ####", "#    ", "#    ", "#    ", "#    ", "#    ", " ####"],
    "D": ["#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "],
    "E": ["#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"],
    "F": ["#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#    "],
    "G": [" ####", "#    ", "#    ", "#  ##", "#   #", "#   #", " ####"],
    "H": ["#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"],
    "I": ["#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "#####"],
    "J": ["  ###", "   # ", "   # ", "   # ", "   # ", "#  # ", " ##  "],
    "K": ["#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"],
    "L": ["#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"],
    "M": ["#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"],
    "N": ["#   #", "##  #", "# # #", "#  ##", "#   #", "#   #", "#   #"],
    "O": [" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "],
    "P": ["#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "],
    "Q": [" ### ", "#   #", "#   #", "#   #", "# # #", "#  # ", " ## #"],
    "R": ["#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"],
    "S": [" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "],
    "T": ["#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "],
    "U": ["#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "],
    "V": ["#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "],
    "W": ["#   #", "#   #", "#   #", "# # #", "# # #", "## ##", "#   #"],
    "X": ["#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"],
    "Y": ["#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "],
    "Z": ["#####", "    #", "   # ", "  #  ", " #   ", "#    ", "#####"],
    "0": [" ### ", "#   #", "#  ##", "# # #", "##  #", "#   #", " ### "],
    "1": ["  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", "#####"],
    "2": [" ### ", "#   #", "    #", "   # ", "  #  ", " #   ", "#####"],
    "3": ["#####", "   # ", "  #  ", "   # ", "    #", "#   #", " ### "],
    "4": ["   # ", "  ## ", " # # ", "#  # ", "#####", "   # ", "   # "],
    "5": ["#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "],
    "6": ["  ## ", " #   ", "#    ", "#### ", "#   #", "#   #", " ### "],
    "7": ["#####", "    #", "   # ", "  #  ", " #   ", " #   ", " #   "],
    "8": [" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "],
    "9": [" ### ", "#   #", "#   #", " ####", "    #", "   # ", " ##  "],
    ".": ["     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "],
    ",": ["     ", "     ", "     ", "     ", " ##  ", " ##  ", " #   "],
    "-": ["     ", "     ", "     ", "#####", "     ", "     ", "     "],
    "+": ["     ", "  #  ", "  #  ", "#####", "  #  ", "  #  ", "     "],
    "/": ["    #", "    #", "   # ", "  #  ", " #   ", "#    ", "#    "],
    ":": ["     ", " ##  ", " ##  ", "     ", " ##  ", " ##  ", "     "],
    "%": ["##   ", "##  #", "   # ", "  #  ", " #   ", "#  ##", "   ##"],
    "(": ["   # ", "  #  ", " #   ", " #   ", " #   ", "  #  ", "   # "],
    ")": [" #   ", "  #  ", "   # ", "   # ", "   # ", "  #  ", " #   "],
    "=": ["     ", "     ", "#####", "     ", "#####", "     ", "     "],
    "?": [" ### ", "#   #", "    #", "   # ", "  #  ", "     ", "  #  "],
}


class Canvas:
    """A tiny RGB surface with lines, rectangles and text."""

    def __init__(self, width, height, background=(255, 255, 255)):
        self.width = width
        self.height = height
        self.pixels = bytearray(bytes(background) * (width * height))

    def _blend(self, x, y, colour):
        if 0 <= x < self.width and 0 <= y < self.height:
            offset = (y * self.width + x) * 3
            self.pixels[offset:offset + 3] = bytes(colour)

    def rect(self, x0, y0, x1, y1, colour):
        for y in range(max(0, y0), min(self.height, y1)):
            row = (y * self.width) * 3
            start = row + max(0, x0) * 3
            end = row + min(self.width, x1) * 3
            if end > start:
                self.pixels[start:end] = bytes(colour) * ((end - start) // 3)

    def line(self, x0, y0, x1, y1, colour, width=1):
        x0, y0, x1, y1 = int(x0), int(y0), int(x1), int(y1)
        dx = abs(x1 - x0)
        dy = -abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx + dy
        while True:
            for ox in range(width):
                for oy in range(width):
                    self._blend(x0 + ox, y0 + oy, colour)
            if x0 == x1 and y0 == y1:
                break
            err2 = 2 * err
            if err2 >= dy:
                err += dy
                x0 += sx
            if err2 <= dx:
                err += dx
                y0 += sy

    def text(self, x, y, string, colour=(0, 0, 0), scale=1):
        pen = x
        for ch in string.upper():
            glyph = FONT.get(ch, FONT["?"])
            for row, bits in enumerate(glyph):
                for col, bit in enumerate(bits):
                    if bit != "#":
                        continue
                    self.rect(pen + col * scale, y + row * scale,
                              pen + (col + 1) * scale, y + (row + 1) * scale, colour)
            pen += 6 * scale
        return pen

    def png(self, path):
        raw = bytearray()
        stride = self.width * 3
        for y in range(self.height):
            raw.append(0)  # filter: none
            raw.extend(self.pixels[y * stride:(y + 1) * stride])

        def chunk(kind, data):
            return (struct.pack(">I", len(data)) + kind + data +
                    struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

        with open(path, "wb") as handle:
            handle.write(b"\x89PNG\r\n\x1a\n")
            handle.write(chunk(b"IHDR", struct.pack(">IIBBBBB", self.width, self.height, 8, 2, 0, 0, 0)))
            handle.write(chunk(b"IDAT", zlib.compress(bytes(raw), 6)))
            handle.write(chunk(b"IEND", b""))


def longest_strike(runs, scenario, variant):
    path = os.path.join(runs, "%s__%s.csv" % (scenario, variant))
    if not os.path.exists(path):
        return None
    _params, ticks, releases = read_trace(path)
    best = None
    for flight in flights(ticks, releases):
        if flight["action"] not in STRIKES:
            continue
        length = carry_total(flight)
        if best is None or length > best[0]:
            best = (length, flight)
    return best[1] if best else None


def draw_scenarios(canvas, runs, origin_x, origin_y, panel_width, panel_height, top_view):
    """One scenario per row: the longest strike of each variant, overlaid.

    Side view is distance across and height up, which is the shape a kick makes.
    Top view is distance across and depth up, which is where a curving ball goes.
    """
    for row, (scenario, title) in enumerate(SCENARIOS):
        y0 = origin_y + row * panel_height
        plot_left = origin_x + 10
        plot_right = origin_x + panel_width - 10
        plot_top = y0 + 20
        plot_bottom = y0 + panel_height - 24

        traces = []
        for variant, _label, colour in VARIANTS:
            flight = longest_strike(runs, scenario, variant)
            if flight is not None:
                traces.append((colour, flight))

        canvas.text(origin_x + 2, y0 + 2, title, (0, 0, 0))
        canvas.rect(plot_left, plot_top, plot_right, plot_bottom, (250, 250, 250))
        if not traces:
            canvas.text(plot_left + 8, plot_top + 8, "NO STRIKE RECORDED", (150, 0, 0))
            continue

        reach = max(carry_total(flight) for _colour, flight in traces)
        reach = max(reach, 5.0)
        if top_view:
            depth = max(max(abs(t.z - flight["start"].z) for t in flight["path"])
                        for _colour, flight in traces)
            depth = max(depth, 5.0)
            span = max(depth, reach * 0.35)
        else:
            span = max(max(flight["apex"] for _colour, flight in traces), 1.0) * 1.12

        def project(flight, tick):
            travelled = 0.0
            for previous, current in zip(flight["path"], flight["path"][1:]):
                travelled += math.hypot(current.x - previous.x, current.z - previous.z)
                if current is tick:
                    break
            if travelled == 0.0 and tick is flight["start"]:
                travelled = 0.0
            across = travelled / reach
            if top_view:
                up = 0.5 + (tick.z - flight["start"].z) / (2.0 * span)
            else:
                up = tick.h / span
            px = plot_left + int(min(max(across, 0.0), 1.0) * (plot_right - plot_left))
            py = plot_bottom - int(min(max(up, 0.0), 1.0) * (plot_bottom - plot_top))
            return px, py

        if not top_view:
            # Centre line at the height the ball rests, so a bounce is visible as
            # the curve touching it rather than the axis passing under it.
            rest = int(plot_bottom - (GROUND / span) * (plot_bottom - plot_top))
            canvas.line(plot_left, rest, plot_right, rest, (200, 200, 200))
        else:
            middle = plot_left + (plot_right - plot_left) // 2
            canvas.line(middle, plot_top + 2, middle, plot_bottom - 2, (228, 228, 228))

        for colour, flight in traces:
            previous = None
            for tick in flight["path"]:
                current = project(flight, tick)
                if previous is not None:
                    canvas.line(previous[0], previous[1], current[0], current[1], colour, 2)
                previous = current

        canvas.text(plot_left + 2, plot_bottom + 6, "0", (120, 120, 120))
        label = "%.0f M" % reach
        canvas.text(plot_right - len(label) * 6 - 2, plot_bottom + 6, label, (120, 120, 120))
        if not top_view:
            canvas.text(plot_right - 30, plot_top + 4, "%.0f M UP" % span, (150, 150, 150))


def draw_legend(canvas, runs, x, y):
    canvas.text(x, y, "KEY", (0, 0, 0))
    pen = x
    for index, (variant, label, colour) in enumerate(VARIANTS):
        if not any(os.path.exists(os.path.join(runs, "%s__%s.csv" % (s, variant))) for s, _t in SCENARIOS):
            continue
        canvas.line(pen, y + 22, pen + 18, y + 22, colour, 3)
        pen = canvas.text(pen + 24, y + 18, label, colour) + 20


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runs", required=True, help="directory of <scenario>__<variant>.csv traces")
    parser.add_argument("--png", help="write the trajectory chart here")
    parser.add_argument("--markdown", help="write the summary table here")
    args = parser.parse_args(argv)

    summaries = {}
    for scenario, _title in SCENARIOS:
        for variant, _label, _colour in VARIANTS:
            path = os.path.join(args.runs, "%s__%s.csv" % (scenario, variant))
            if not os.path.exists(path):
                continue
            _params, ticks, releases = read_trace(path)
            summaries[(scenario, variant)] = summarise(ticks, releases)

    lines = ["| scenario | ball | strikes | to first touch | longest | airtime | bounces | travelled |",
             "|---|---|---|---|---|---|---|---|"]
    for scenario, title in SCENARIOS:
        for variant, label, _colour in VARIANTS:
            stats = summaries.get((scenario, variant))
            if stats is None:
                continue
            strikes = None
            for kind in ("kick", "kick-out", "free kick", "ground kick"):
                if kind in stats:
                    strikes = stats[kind]
                    break
            if strikes is None:
                lines.append("| %s | %s | 0 strikes | - | - | - | - | - |" % (title, label))
                continue
            lines.append("| %s | %s | %d | %.1f m | %.1f m | %.2f s | %d | %.1f m |" % (
                title, label, strikes["n"], strikes["carry"], strikes["max_carry"],
                strikes["air"], strikes["bounces"], strikes["total"]))
    report = "\n".join(lines)

    if args.markdown:
        with open(args.markdown, "w") as handle:
            handle.write(report + "\n")

    if args.png:
        rows = len(SCENARIOS)
        canvas = Canvas(1520, 120 + rows * 205, (255, 255, 255))
        canvas.text(24, 20, "GAELIC BALL A/B - LONGEST STRIKE OF EACH SCENARIO (#781 S2)", (0, 0, 0), 2)
        canvas.text(24, 44, "LEFT: SIDE VIEW, DISTANCE ACROSS AND HEIGHT UP. RIGHT: TOP VIEW, DISTANCE ACROSS AND DEPTH UP.",
                    (90, 90, 90))
        draw_legend(canvas, args.runs, 24, 60)
        draw_scenarios(canvas, args.runs, 24, 100, 720, 205, top_view=False)
        draw_scenarios(canvas, args.runs, 776, 100, 720, 205, top_view=True)
        canvas.png(args.png)

    print(report)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
