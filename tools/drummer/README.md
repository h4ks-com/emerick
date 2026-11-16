# Drummer library

`build_library.py` downloads the Groove MIDI Dataset into `~/.cache/emerick/gmd` and writes the drummer's pattern library to `src/drummer/data/library.bin`, then prints how many patterns each style has. Run it again after changing how patterns are cut or scored:

```
cd tools/drummer && uv run python build_library.py
```

## Format

Every number is little endian; `u8`, `u16` and `u32` are unsigned and `i16` is signed.

| Part | Layout |
|---|---|
| Header | the 4 bytes `EMDL`, `u16` format version (3) |
| Kit pieces | `u8` count, then per piece `u8` length and that many bytes of its name |
| Styles | the same as the kit pieces |
| Runs | `u32` count, then each run |
| Run | `u8` style, `u8` kind (0 beat, 1 fill), `u8` meter numerator, `u8` meter denominator, `u16` tempo in BPM, `u16` family (the recording), `u16` session (the recording session, shared by the beats and fills a drummer played in it), `u16` bar count (at least 1), the bars, then the patterns |
| Bar | `u16` hit count, then per hit `i16` offset in ticks at 960 per quarter note from the bar line (from -960 to below the bar length), `u8` kit piece (an index into the kit pieces), `u8` velocity |
| Patterns | `u16` count, then per pattern `u16` first bar within the run, `u8` bar count, `u16` index of the next pattern within the run (65535 for none), `u8` complexity and `u8` loudness from 0 to 255, `u8` right hand (0 hats, 1 ride, 2 neither) |

Kit pieces and styles are matched to the engine by name, so their order in the file is free.
