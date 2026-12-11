"""Builds the lyric readings in src/vocal/data from UniDic and pypinyin."""

import hashlib
import importlib.metadata
import struct
import sys
import zipfile
from array import array
from pathlib import Path
from urllib.request import urlretrieve

from pypinyin import Style, lazy_pinyin, pinyin
from pypinyin.phrases_dict import phrases_dict
from pypinyin.pinyin_dict import pinyin_dict

UNIDIC = "unidic-mecab-2.1.2_src"
UNIDIC_URL = f"https://clrd.ninjal.ac.jp/unidic_archive/cwj/2.1.2/{UNIDIC}.zip"
UNIDIC_SHA256 = "6cce98269214ce7de6159f61a25ffc5b436375c098cc86d6aa98c0605cbf90d4"
UNIDIC_FILES = ("lex.csv", "matrix.def", "char.def", "unk.def", "BSD")
CACHE = Path.home() / ".cache" / "emerick" / "unidic"
DATA = Path(__file__).resolve().parents[2] / "src" / "vocal" / "data"
FORMAT_VERSION = 1
PRONUNCIATION = 13
MAX_TEXT_BYTES = 255
CATEGORY_FIELDS = 4
KATAKANA = range(ord("ァ"), ord("ヶ") + 1)
KATAKANA_TO_HIRAGANA = ord("ァ") - ord("ぁ")
# Songs sing these words in one of their readings, so we keep only that one.
SUNG_READINGS = {"明日": "あした", "弾ける": "はじける", "私": "わたし"}
# UniDic reads these as words that sound wrong together, so we add each whole at a cost that always wins, with the
# context of its last word so it joins the words after it as that word does.
WHOLE_WORDS = {"何も": "なにも"}
WHOLE_WORD_COST = -20000


def unidic() -> Path:
    folder = CACHE / UNIDIC
    if all((folder / name).exists() for name in UNIDIC_FILES):
        return folder
    CACHE.mkdir(parents=True, exist_ok=True)
    archive = CACHE / f"{UNIDIC}.zip"
    if not archive.exists():
        urlretrieve(UNIDIC_URL, archive)
    digest = hashlib.sha256()
    with archive.open("rb") as file:
        for block in iter(lambda: file.read(1 << 20), b""):
            digest.update(block)
    if digest.hexdigest() != UNIDIC_SHA256:
        sys.exit(f"{archive} does not match the pinned sha256, delete it and run again")
    with zipfile.ZipFile(archive) as unpacked:
        unpacked.extractall(CACHE, members=[f"{UNIDIC}/{name}" for name in UNIDIC_FILES])
    return folder


def hiragana(text: str) -> str:
    return "".join(chr(ord(letter) - KATAKANA_TO_HIRAGANA) if ord(letter) in KATAKANA else letter for letter in text)


def text_bytes(text: str) -> bytes:
    data = text.encode()
    if len(data) > MAX_TEXT_BYTES:
        sys.exit(f"{text} is longer than {MAX_TEXT_BYTES} bytes")
    return bytes([len(data)]) + data


def same_context(fields: list[str]) -> int:
    if fields[1] != fields[2]:
        sys.exit(f"{','.join(fields)} has different left and right ids")
    return int(fields[1])


def categories(folder: Path) -> dict[str, tuple[int, int, int]]:
    found = {}
    for line in (folder / "char.def").read_text(encoding="utf-8").splitlines():
        fields = line.split("#")[0].split()
        if len(fields) == CATEGORY_FIELDS and not fields[0].startswith("0x"):
            found[fields[0]] = (int(fields[1]), int(fields[2]), int(fields[3]))
    return found


def japanese(folder: Path) -> bytes:
    words = []
    with (folder / "lex.csv").open(encoding="utf-8") as lex:
        for line in lex:
            fields = line.rstrip("\n").split(",")
            pronunciation = fields[PRONUNCIATION] if len(fields) > PRONUNCIATION else ""
            reading = hiragana(pronunciation if pronunciation not in ("", "*") else fields[0])
            if SUNG_READINGS.get(fields[0], reading) == reading:
                words.append((fields[0], same_context(fields), int(fields[3]), reading))

    with (folder / "matrix.def").open() as matrix:
        size = int(matrix.readline().split()[0])
        costs = array("h", bytes(2 * size * size))
        for line in matrix:
            previous, following, cost = line.split()
            costs[int(previous) + size * int(following)] = int(cost)

    for whole, reading in WHOLE_WORDS.items():
        last = min(
            (word for word in words if word[0] != whole and whole.endswith(word[0]) and reading.endswith(word[3])),
            key=lambda word: word[2],
        )
        words.append((whole, last[1], WHOLE_WORD_COST, reading))

    unknown: dict[str, list[tuple[int, int]]] = {}
    for line in (folder / "unk.def").read_text(encoding="utf-8").splitlines():
        fields = line.split(",")
        unknown.setdefault(fields[0], []).append((same_context(fields), int(fields[3])))

    classes = categories(folder)
    out = bytearray(b"EMJA" + struct.pack("<HH", FORMAT_VERSION, size))
    if sys.byteorder == "big":
        costs.byteswap()
    out += costs.tobytes()
    out += bytes([len(classes)])
    for name, (invoke, group, length) in classes.items():
        out += text_bytes(name) + bytes([invoke, group, length]) + struct.pack("<H", len(unknown[name]))
        for word_id, cost in unknown[name]:
            out += struct.pack("<Hh", word_id, cost)
    out += struct.pack("<I", len(words))
    for surface, word_id, cost, reading in sorted(words, key=lambda word: word[0].encode()):
        out += text_bytes(surface) + struct.pack("<Hh", word_id, cost)
        out += text_bytes("" if reading == hiragana(surface) else reading)
    return bytes(out)


def toneless(syllables: list[str]) -> list[str]:
    return list(dict.fromkeys(syllables))


def read_as_runtime(phrase: str, defaults: dict[str, str], kept: dict[str, list[str]]) -> list[str]:
    syllables = []
    at = 0
    while at < len(phrase):
        length = next((size for size in range(len(phrase) - at, 1, -1) if phrase[at : at + size] in kept), 1)
        part = phrase[at : at + length]
        syllables += kept[part] if length > 1 else [defaults.get(part, part)]
        at += length
    return syllables


def chinese() -> str:
    lines = []
    defaults = {}
    for code in sorted(pinyin_dict):
        character = chr(code)
        defaults[character] = lazy_pinyin(character, style=Style.NORMAL)[0]
        others = pinyin(character, style=Style.NORMAL, heteronym=True)[0]
        lines.append(f"{character}\t{' '.join(toneless([defaults[character], *others]))}")
    # We keep each phrase the runtime would read otherwise, shortest first, as it matches the longest phrase it knows.
    kept: dict[str, list[str]] = {}
    for phrase in sorted(phrases_dict, key=lambda text: (len(text), text)):
        whole = lazy_pinyin(phrase, style=Style.NORMAL)
        if len(whole) == len(phrase) and whole != read_as_runtime(phrase, defaults, kept):
            kept[phrase] = whole
    lines += [f"{phrase}\t{' '.join(kept[phrase])}" for phrase in sorted(kept)]
    return "\n".join(lines) + "\n"


def main() -> None:
    folder = unidic()
    DATA.mkdir(parents=True, exist_ok=True)
    (DATA / "japanese.bin").write_bytes(japanese(folder))
    (DATA / "unidic-BSD").write_bytes((folder / "BSD").read_bytes())
    (DATA / "chinese.txt").write_text(chinese(), encoding="utf-8", newline="\n")
    license_file = next(f for f in importlib.metadata.files("pypinyin") or [] if f.name == "LICENSE.txt")
    (DATA / "pypinyin-LICENSE").write_text(license_file.read_text(encoding="utf-8"), encoding="utf-8", newline="\n")
    for path in sorted(DATA.iterdir()):
        print(f"{path.name}: {path.stat().st_size} bytes")


if __name__ == "__main__":
    main()
