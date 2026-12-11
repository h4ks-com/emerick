"""Builds the lyric readings in src/vocal/data from MeCab's IPADIC and pypinyin."""

import hashlib
import importlib.metadata
import struct
import sys
import tarfile
import urllib.request
from pathlib import Path

from pypinyin import Style, lazy_pinyin, pinyin
from pypinyin.phrases_dict import phrases_dict
from pypinyin.pinyin_dict import pinyin_dict

MECAB_COMMIT = "61b90ba6e669dc2d7d533d4a80d206f3b31d52b1"
MECAB_URL = f"https://codeload.github.com/taku910/mecab/tar.gz/{MECAB_COMMIT}"
MECAB_SHA256 = "7ad44f987ae0b7fd345c72a4b67e14dbe0f4bd1669d247a8aaeb0f15218a3fd1"
CACHE = Path.home() / ".cache" / "emerick" / "ipadic"
DATA = Path(__file__).resolve().parents[2] / "src" / "vocal" / "data"
FORMAT_VERSION = 1
READING = 11
MAX_TEXT_BYTES = 255
KATAKANA = range(ord("ァ"), ord("ヶ") + 1)
KATAKANA_TO_HIRAGANA = ord("ァ") - ord("ぁ")
# IPADIC reads these words in a way songs seldom sing them, so we add the usual reading at a cost that wins.
READING_FIXES = {"二人": "ふたり"}
FIX_COST = 1000
NOUN_ID = 1285
# MeCab's char.def: whether a category also tries unknown words where the dictionary has words, whether a run of it
# makes one unknown word, and the longest unknown word of it read letter by letter.
CATEGORIES = {
    "DEFAULT": (0, 1, 0),
    "SPACE": (0, 1, 0),
    "KANJI": (0, 0, 2),
    "SYMBOL": (1, 1, 0),
    "NUMERIC": (1, 1, 0),
    "ALPHA": (1, 1, 0),
    "HIRAGANA": (0, 1, 2),
    "KATAKANA": (1, 1, 2),
    "KANJINUMERIC": (1, 1, 0),
    "GREEK": (1, 1, 0),
    "CYRILLIC": (1, 1, 0),
}


def ipadic() -> Path:
    folder = CACHE / f"mecab-{MECAB_COMMIT}" / "mecab-ipadic"
    if folder.exists():
        return folder
    CACHE.mkdir(parents=True, exist_ok=True)
    archive = CACHE / f"mecab-{MECAB_COMMIT}.tar.gz"
    if not archive.exists():
        urllib.request.urlretrieve(MECAB_URL, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != MECAB_SHA256:
        sys.exit(f"{archive} does not match the pinned sha256, delete it and run again")
    with tarfile.open(archive) as tar:
        members = [member for member in tar.getmembers() if "/mecab-ipadic/" in member.name and member.isfile()]
        tar.extractall(CACHE, members=members, filter="data")
    return folder


def hiragana(text: str) -> str:
    return "".join(chr(ord(letter) - KATAKANA_TO_HIRAGANA) if ord(letter) in KATAKANA else letter for letter in text)


def sung_reading(fields: list[str]) -> str:
    surface = fields[0]
    reading = fields[READING] if len(fields) > READING and fields[READING] != "*" else surface
    if fields[4] == "助詞" and surface in ("は", "へ"):
        reading = {"は": "わ", "へ": "え"}[surface]
    return hiragana(reading).replace("を", "お")


def text_bytes(text: str) -> bytes:
    data = text.encode()
    if len(data) > MAX_TEXT_BYTES:
        sys.exit(f"{text} is longer than {MAX_TEXT_BYTES} bytes")
    return bytes([len(data)]) + data


def japanese(folder: Path) -> bytes:
    words = []
    for path in sorted(folder.glob("*.csv")):
        for line in path.read_text(encoding="euc_jp").splitlines():
            fields = line.split(",")
            if fields[1] != fields[2]:
                sys.exit(f"{line} has different left and right ids")
            words.append((fields[0], int(fields[1]), int(fields[3]), sung_reading(fields)))
    words += [(surface, NOUN_ID, FIX_COST, reading) for surface, reading in READING_FIXES.items()]

    matrix_lines = (folder / "matrix.def").read_text().splitlines()
    size = int(matrix_lines[0].split()[0])
    costs = [0] * (size * size)
    for line in matrix_lines[1:]:
        previous, following, cost = map(int, line.split())
        costs[previous + size * following] = cost

    unknown: dict[str, list[tuple[int, int]]] = {}
    for line in (folder / "unk.def").read_text(encoding="euc_jp").splitlines():
        fields = line.split(",")
        unknown.setdefault(fields[0], []).append((int(fields[1]), int(fields[3])))

    out = bytearray(b"EMJA" + struct.pack("<HH", FORMAT_VERSION, size))
    out += struct.pack(f"<{size * size}h", *costs)
    out += bytes([len(CATEGORIES)])
    for name, (invoke, group, length) in CATEGORIES.items():
        out += text_bytes(name) + bytes([invoke, group, length]) + struct.pack("<H", len(unknown[name]))
        for word_id, cost in unknown[name]:
            out += struct.pack("<Hh", word_id, cost)
    out += struct.pack("<I", len(words))
    for surface, word_id, cost, reading in words:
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
    folder = ipadic()
    DATA.mkdir(parents=True, exist_ok=True)
    (DATA / "japanese.bin").write_bytes(japanese(folder))
    (DATA / "ipadic-COPYING").write_bytes((folder / "COPYING").read_bytes())
    (DATA / "chinese.txt").write_text(chinese(), encoding="utf-8", newline="\n")
    license_file = next(f for f in importlib.metadata.files("pypinyin") or [] if f.name == "LICENSE.txt")
    (DATA / "pypinyin-LICENSE").write_text(license_file.read_text(encoding="utf-8"), encoding="utf-8", newline="\n")
    for path in sorted(DATA.iterdir()):
        print(f"{path.name}: {path.stat().st_size} bytes")


if __name__ == "__main__":
    main()
