# Lyric readings

`build_readings.py` downloads UniDic 2.1.2 into `~/.cache/emerick/unidic`, checked against a pinned hash, and writes the readings the singers use for Japanese and Chinese lyrics into `src/vocal/data`, with the licenses of UniDic and pypinyin. Run it again after changing how words are read:

```
cd tools/readings && uv run python build_readings.py
```

## japanese.bin

Every number is little endian; `u8`, `u16` and `u32` are unsigned and `i16` is signed. Text is UTF-8 with a `u8` length.

| Part | Layout |
|---|---|
| Header | the 4 bytes `EMJA`, `u16` format version (1), `u16` context id count N |
| Connection costs | N × N `i16`, the cost of `next` after `previous` at `previous + N × next` |
| Categories | `u8` count, then per category its name, `u8` invoke, `u8` group, `u8` length, `u16` entry count, then per entry `u16` context id and `i16` word cost |
| Words | `u32` count, then per word, in the byte order of their surfaces, its surface, `u16` context id, `i16` word cost and its pronunciation in hiragana, empty when it is the surface in hiragana |

A word's context id is both its left and right id, as UniDic keeps them equal. The app reads the file in place, so it stays uncompressed in the binary. The categories are MeCab's character classes for words the dictionary lacks.

## chinese.txt

One entry per line, a tab between the text and its readings. A single character lists its toneless pinyin readings parted by spaces, the most common first. A phrase of two or more characters lists one syllable per character. The singer reads each run of characters by the longest phrase that starts it, so the table lists only the phrases that reading would get wrong without them.
