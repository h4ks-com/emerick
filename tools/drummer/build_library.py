"""Builds src/drummer/data/library.bin from the Groove MIDI Dataset."""

import argparse
import csv
import hashlib
import struct
import sys
import urllib.request
import zipfile
from collections import Counter, defaultdict
from dataclasses import dataclass
from pathlib import Path

import mido

DATASET_URL = "https://storage.googleapis.com/magentadata/datasets/groove/groove-v1.0.0-midionly.zip"
DATASET_SHA256 = "651cbc524ffb891be1a3e46d89dc82a1cecb09a57c748c7b45b844c4841dcc1e"
FORMAT_VERSION = 3
NO_NEXT = 0xFFFF
TICKS_PER_QUARTER = 960
EARLY_TICKS = TICKS_PER_QUARTER // 8
GHOST_VELOCITY = 40
MAX_FILL_BARS = 2
DENSITY_WEIGHT = 0.35
SYNCOPATION_WEIGHT = 0.3
GHOST_WEIGHT = 0.15
VARIETY_WEIGHT = 0.2
FULL_DENSITY_HITS_PER_STEP = 2
FULL_VARIETY_PIECES = 7
# A fill whose last hit comes more than this many beats before the next downbeat moves later by whole 8ths, so it leads
# into the downbeat in any meter.
FILL_LEAD_BEATS = 0.5
FILL_SHIFT_TICKS = TICKS_PER_QUARTER // 2
STRAIGHT_GRID = TICKS_PER_QUARTER // 4
TRIPLET_GRID = TICKS_PER_QUARTER // 3
# How far toward the grid a hit within SNAP_TICKS of it moves, after its run's own offset from the grid is taken out.
QUANTIZE_STRENGTH = 0.5
SNAP_TICKS = 60
# The median velocity each piece plays at after normalisation, so kicks and snares sit above the hats.
TARGET_VELOCITY = {
    "kick": 100,
    "snare": 100,
    "snare_ghost": 32,
    "snare_rim": 105,
    "side_stick": 90,
    "hihat_closed": 78,
    "hihat_pedal": 70,
    "hihat_open": 88,
    "tom_high": 95,
    "tom_mid": 95,
    "tom_floor": 98,
    "crash": 105,
    "crash2": 105,
    "ride": 82,
    "ride_bell": 92,
}
GHOST_MAX_VELOCITY = 50

# The library names these, and emerick::drummer reads them into KitPiece by name.
KIT_PIECES = (
    "kick",
    "snare",
    "snare_ghost",
    "snare_rim",
    "side_stick",
    "hihat_closed",
    "hihat_pedal",
    "hihat_open",
    "tom_high",
    "tom_mid",
    "tom_floor",
    "crash",
    "crash2",
    "ride",
    "ride_bell",
)
# The library names these, and emerick::drummer reads them into Style by name.
STYLES = (
    "afrobeat",
    "afrocuban",
    "blues",
    "country",
    "dance",
    "funk",
    "gospel",
    "highlife",
    "hiphop",
    "jazz",
    "latin",
    "middleeastern",
    "neworleans",
    "pop",
    "punk",
    "reggae",
    "rock",
    "soul",
)
# The Roland TD-11 notes the dataset was recorded with.
ROLAND_PIECES = {
    36: "kick",
    38: "snare",
    40: "snare_rim",
    37: "side_stick",
    48: "tom_high",
    50: "tom_high",
    45: "tom_mid",
    47: "tom_mid",
    43: "tom_floor",
    58: "tom_floor",
    46: "hihat_open",
    26: "hihat_open",
    42: "hihat_closed",
    22: "hihat_closed",
    44: "hihat_pedal",
    49: "crash",
    55: "crash",
    57: "crash2",
    52: "crash2",
    51: "ride",
    59: "ride",
    53: "ride_bell",
}
TIMEKEEPERS = {"hihat_closed", "hihat_pedal", "hihat_open", "ride", "ride_bell"}
# The pieces a groove keeps time on, the crash included for drummers who ride it.
TIME_KEEPING_PIECES = {"hihat_closed", "hihat_open", "ride", "ride_bell", "crash", "crash2"}
HAT_PIECES = {"hihat_closed", "hihat_open"}
RIDE_PIECES = {"ride", "ride_bell"}
BEAT, FILL = 0, 1
# The piece a pattern keeps time on, as emerick::drummer::RightHand numbers it.
HATS, RIDE, OTHER_HAND = 0, 1, 2


@dataclass(frozen=True)
class Hit:
    offset: int
    piece: int
    velocity: int


@dataclass
class Pattern:
    first_bar: int
    bars: int
    next: int | None = None
    complexity: float = 0.0
    loudness: float = 0.0
    right_hand: int = OTHER_HAND


@dataclass
class Run:
    style: int
    kind: int
    meter: tuple[int, int]
    bpm: int
    family: int
    session: int
    bars: list[list[Hit]]
    patterns: list[Pattern]


def fetch_dataset(cache: Path) -> Path:
    archive = cache / "groove-v1.0.0-midionly.zip"
    if not archive.exists():
        cache.mkdir(parents=True, exist_ok=True)
        urllib.request.urlretrieve(DATASET_URL, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != DATASET_SHA256:
        sys.exit(f"{archive} does not match the pinned sha256, delete it and run again")
    root = cache / "groove"
    if not (root / "info.csv").exists():
        with zipfile.ZipFile(archive) as files:
            files.extractall(cache)
    return root


def bar_ticks(meter: tuple[int, int]) -> int:
    return meter[0] * TICKS_PER_QUARTER * 4 // meter[1]


def sixteenths(meter: tuple[int, int]) -> int:
    return bar_ticks(meter) // (TICKS_PER_QUARTER // 4)


def read_hits(path: Path) -> list[tuple[int, int, int]]:
    midi = mido.MidiFile(path)
    scale = TICKS_PER_QUARTER / midi.ticks_per_beat
    hits: list[tuple[int, int, int]] = []
    tick = 0
    for message in mido.merge_tracks(midi.tracks):
        tick += message.time
        if message.type == "note_on" and message.velocity > 0 and message.note in ROLAND_PIECES:
            piece = ROLAND_PIECES[message.note]
            if piece == "snare" and message.velocity < GHOST_VELOCITY:
                piece = "snare_ghost"
            hits.append((round(tick * scale), KIT_PIECES.index(piece), message.velocity))
    return hits


def cut_bars(hits: list[tuple[int, int, int]], meter: tuple[int, int]) -> list[list[Hit]]:
    length = bar_ticks(meter)
    count = (max(tick for tick, _, _ in hits) + EARLY_TICKS) // length + 1 if hits else 0
    bars: list[list[Hit]] = [[] for _ in range(count)]
    for tick, piece, velocity in hits:
        index = (tick + EARLY_TICKS) // length
        bars[index].append(Hit(tick - index * length, piece, velocity))
    return bars


def tightened(hits: list[tuple[int, int, int]]) -> list[tuple[int, int, int]]:
    """Takes out the run's median offset from its grid, straight 16ths or 8th triplets whichever it fits closer, then
    moves each hit near the grid partway toward it, so the feel stays and the drift goes."""

    def residual(tick: int, grid: int) -> int:
        return tick - round(tick / grid) * grid

    if not hits:
        return hits
    grid = min((STRAIGHT_GRID, TRIPLET_GRID), key=lambda each: sum(abs(residual(tick, each)) for tick, _, _ in hits))
    offsets = sorted(residual(tick, grid) for tick, _, _ in hits)
    median = offsets[len(offsets) // 2]
    tight: list[tuple[int, int, int]] = []
    for tick, piece, velocity in hits:
        centered = tick - median
        off = residual(centered, grid)
        moved = centered - round(off * QUANTIZE_STRENGTH) if abs(off) <= SNAP_TICKS else centered
        tight.append((max(0, moved), piece, velocity))
    return tight


def right_hand(bars: list[list[Hit]]) -> int:
    hats = sum(1 for bar in bars for hit in bar if KIT_PIECES[hit.piece] in HAT_PIECES)
    rides = sum(1 for bar in bars for hit in bar if KIT_PIECES[hit.piece] in RIDE_PIECES)
    if hats == 0 and rides == 0:
        return OTHER_HAND
    return HATS if hats >= rides else RIDE


def reaching_downbeat(bars: list[list[Hit]], meter: tuple[int, int]) -> list[list[Hit]]:
    """Moves a fill later by whole 8ths until its last hit falls in the last half beat before the next downbeat."""
    length = bar_ticks(meter)
    beat = TICKS_PER_QUARTER * 4 // meter[1]
    total = length * len(bars)
    hits = [(index * length + hit.offset, hit) for index, bar in enumerate(bars) for hit in bar]
    if not hits:
        return bars
    target = total - round(FILL_LEAD_BEATS * beat)
    last = max(tick for tick, _ in hits)
    shift = max(0, -(-(target - last) // FILL_SHIFT_TICKS) * FILL_SHIFT_TICKS)
    moved: list[list[Hit]] = [[] for _ in bars]
    for tick, hit in hits:
        at = tick + shift
        index = min(len(bars) - 1, (at + EARLY_TICKS) // length)
        moved[index].append(Hit(at - index * length, hit.piece, hit.velocity))
    return moved


def normalise_velocities(runs: list[Run]) -> None:
    """Scales each piece so its median velocity across the library meets TARGET_VELOCITY, keeping ghosts soft."""
    velocities: defaultdict[int, list[int]] = defaultdict(list)
    for run in runs:
        for bar in run.bars:
            for hit in bar:
                velocities[hit.piece].append(hit.velocity)
    scale = {
        piece: TARGET_VELOCITY[KIT_PIECES[piece]] / sorted(values)[len(values) // 2]
        for piece, values in velocities.items()
    }
    for run in runs:
        for index, bar in enumerate(run.bars):
            run.bars[index] = [Hit(hit.offset, hit.piece, normalised(hit, scale[hit.piece])) for hit in bar]


def normalised(hit: Hit, scale: float) -> int:
    ceiling = GHOST_MAX_VELOCITY if KIT_PIECES[hit.piece] == "snare_ghost" else 127
    return max(1, min(ceiling, round(hit.velocity * scale)))


def keeps_time(bar: list[Hit], meter: tuple[int, int]) -> bool:
    """True when hats, ride or crash play on more than half the beats, so the bar grooves rather than solos."""
    beat = TICKS_PER_QUARTER * 4 // meter[1]
    beats = bar_ticks(meter) // beat
    kept = {(hit.offset + EARLY_TICKS) // beat for hit in bar if KIT_PIECES[hit.piece] in TIME_KEEPING_PIECES}
    return 2 * len(kept & set(range(beats))) > beats


def mostly_empty(bar: list[Hit], meter: tuple[int, int]) -> bool:
    step = TICKS_PER_QUARTER // 4
    return len({round(hit.offset / step) for hit in bar}) < sixteenths(meter) // 4


def complexity_score(bars: list[list[Hit]], meter: tuple[int, int]) -> float:
    """Raw complexity of a pattern, before the builder ranks it within its style.

    density: hits per 16th step, FULL_DENSITY_HITS_PER_STEP hits a step counting as full.
    syncopation: the share of kick, snare and tom accents off the beat, an 8th off counting half and a 16th off fully.
    ghosts: ghost snare hits per beat, one a beat counting as full.
    variety: distinct kit pieces past the first, FULL_VARIETY_PIECES counting as full.
    """
    hits = [hit for bar in bars for hit in bar]
    steps = sixteenths(meter) * len(bars)
    density = min(1.0, len(hits) / (FULL_DENSITY_HITS_PER_STEP * steps))
    accents = [
        hit for hit in hits if KIT_PIECES[hit.piece] not in TIMEKEEPERS and KIT_PIECES[hit.piece] != "snare_ghost"
    ]
    off_beat = [0.0, 1.0, 0.5, 1.0]
    syncopation = sum(off_beat[round(hit.offset / (TICKS_PER_QUARTER // 4)) % 4] for hit in accents) / max(
        1, len(accents)
    )
    ghosts = min(1.0, sum(1 for hit in hits if KIT_PIECES[hit.piece] == "snare_ghost") / (steps / 4))
    variety = min(1.0, (len({hit.piece for hit in hits}) - 1) / FULL_VARIETY_PIECES)
    return (
        DENSITY_WEIGHT * density + SYNCOPATION_WEIGHT * syncopation + GHOST_WEIGHT * ghosts + VARIETY_WEIGHT * variety
    )


def loudness_score(bars: list[list[Hit]]) -> float:
    """Raw loudness of a pattern: its mean velocity over 127, ghost notes left out."""
    velocities = [hit.velocity for bar in bars for hit in bar if KIT_PIECES[hit.piece] != "snare_ghost"]
    return sum(velocities) / (127 * max(1, len(velocities)))


def rank(values: list[float]) -> list[float]:
    """Spreads scores evenly over 0..1 by their rank, ties sharing their mean rank."""
    order = sorted(range(len(values)), key=lambda index: values[index])
    ranks = [0.0] * len(values)
    start = 0
    while start < len(order):
        end = start
        while end + 1 < len(order) and values[order[end + 1]] == values[order[start]]:
            end += 1
        for position in range(start, end + 1):
            ranks[order[position]] = (start + end) / 2 / max(1, len(order) - 1)
        start = end + 1
    return ranks


def run_patterns(kind: int, bars: int) -> list[Pattern]:
    """A fill is one pattern. A beat run has a 1-bar pattern per bar, then a 2-bar pattern per bar pair, each leading
    to the pattern of the same length that follows it."""
    if kind == FILL:
        return [Pattern(0, bars)]
    pairs = bars // 2
    singles = [Pattern(index, 1, index + 1 if index + 1 < bars else None) for index in range(bars)]
    doubles = [Pattern(2 * index, 2, bars + index + 1 if index + 1 < pairs else None) for index in range(pairs)]
    return singles + doubles


def kept_ranges(keep: list[bool], kind: int) -> list[tuple[int, int]]:
    """The runs of bars to keep: every stretch of full bars of a beat, the last full bars of a fill."""
    if kind == FILL:
        end = len(keep)
        while end > 0 and not keep[end - 1]:
            end -= 1
        first = end
        while first > 0 and keep[first - 1] and end - first < MAX_FILL_BARS:
            first -= 1
        return [(first, end)] if first < end else []
    ranges: list[tuple[int, int]] = []
    first = 0
    while first < len(keep):
        end = first
        while end < len(keep) and keep[end]:
            end += 1
        if end > first:
            ranges.append((first, end))
        first = end + 1
    return ranges


def build_runs(root: Path) -> list[Run]:
    runs: list[Run] = []
    with (root / "info.csv").open() as info:
        rows = list(csv.DictReader(info))
    sessions = sorted({row["session"] for row in rows})
    for family, row in enumerate(rows):
        numerator, denominator = (int(part) for part in row["time_signature"].split("-"))
        meter = (numerator, denominator)
        style = STYLES.index(row["style"].split("/")[0])
        kind = FILL if row["beat_type"] == "fill" else BEAT
        bpm = round(float(row["bpm"]))
        session = sessions.index(row["session"])
        bars = cut_bars(tightened(read_hits(root / row["midi_filename"])), meter)
        keep = [not mostly_empty(bar, meter) and (kind == FILL or keeps_time(bar, meter)) for bar in bars]
        for first, end in kept_ranges(keep, kind):
            kept = bars[first:end] if kind == BEAT else reaching_downbeat(bars[first:end], meter)
            runs.append(Run(style, kind, meter, bpm, family, session, kept, run_patterns(kind, end - first)))
    normalise_velocities(runs)
    score(runs)
    assign_right_hands(runs)
    return runs


def score(runs: list[Run]) -> None:
    groups: defaultdict[tuple[int, int, int], list[tuple[Run, Pattern]]] = defaultdict(list)
    for run in runs:
        for pattern in run.patterns:
            groups[(run.kind, run.style, pattern.bars)].append((run, pattern))
    for members in groups.values():
        bars = [run.bars[pattern.first_bar : pattern.first_bar + pattern.bars] for run, pattern in members]
        complexities = rank([complexity_score(each, run.meter) for each, (run, _) in zip(bars, members, strict=True)])
        loudnesses = rank([loudness_score(each) for each in bars])
        for (_, pattern), complexity, loudness in zip(members, complexities, loudnesses, strict=True):
            pattern.complexity = complexity
            pattern.loudness = loudness


def assign_right_hands(runs: list[Run]) -> None:
    for run in runs:
        for pattern in run.patterns:
            pattern.right_hand = right_hand(run.bars[pattern.first_bar : pattern.first_bar + pattern.bars])


def name_table(names: tuple[str, ...]) -> bytes:
    return struct.pack("<B", len(names)) + b"".join(struct.pack("<B", len(name)) + name.encode() for name in names)


def encode(runs: list[Run]) -> bytes:
    """Writes the layout tools/drummer/README.md describes."""
    out = bytearray(b"EMDL")
    out += struct.pack("<H", FORMAT_VERSION)
    out += name_table(KIT_PIECES) + name_table(STYLES)
    out += struct.pack("<I", len(runs))
    for run in runs:
        out += struct.pack(
            "<BBBBHHHH", run.style, run.kind, *run.meter, run.bpm, run.family, run.session, len(run.bars)
        )
        for bar in run.bars:
            out += struct.pack("<H", len(bar))
            for hit in sorted(bar, key=lambda hit: (hit.offset, hit.piece)):
                out += struct.pack("<hBB", hit.offset, hit.piece, hit.velocity)
        out += struct.pack("<H", len(run.patterns))
        for pattern in run.patterns:
            out += struct.pack(
                "<HBHBBB",
                pattern.first_bar,
                pattern.bars,
                NO_NEXT if pattern.next is None else pattern.next,
                round(pattern.complexity * 255),
                round(pattern.loudness * 255),
                pattern.right_hand,
            )
    return bytes(out)


def report(runs: list[Run], size: int) -> str:
    patterns: Counter[tuple[str, str]] = Counter()
    meters: Counter[str] = Counter()
    for run in runs:
        meter = f"{run.meter[0]}/{run.meter[1]}"
        for pattern in run.patterns:
            kind = "fill" if run.kind == FILL else "beat"
            patterns[(STYLES[run.style], f"{kind} {pattern.bars} bar")] += 1
            meters[f"{meter} {kind}"] += 1
    columns = ("beat 1 bar", "beat 2 bar", "fill 1 bar", "fill 2 bar")
    lines = [f"{'style':<14}" + "".join(f"{column:>12}" for column in columns)]
    lines += [f"{style:<14}" + "".join(f"{patterns[(style, column)]:>12}" for column in columns) for style in STYLES]
    lines.append(f"{'total':<14}" + "".join(f"{sum(patterns[(s, c)] for s in STYLES):>12}" for c in columns))
    lines.append("patterns by meter: " + ", ".join(f"{meter} {count}" for meter, count in sorted(meters.items())))
    bars = sum(len(run.bars) for run in runs)
    hits = sum(len(bar) for run in runs for bar in run.bars)
    lines.append(f"{len(runs)} runs, {bars} bars, {hits} hits, {size} bytes")
    return "\n".join(lines)


def main() -> None:
    repo = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, default=Path.home() / ".cache" / "emerick" / "gmd")
    parser.add_argument("--out", type=Path, default=repo / "src" / "drummer" / "data" / "library.bin")
    args = parser.parse_args()
    runs = build_runs(fetch_dataset(args.cache))
    data = encode(runs)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(data)
    print(report(runs, len(data)))


if __name__ == "__main__":
    main()
