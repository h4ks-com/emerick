# Emerick runtime

The runtime plays the dynamic songs that Emerick's `dynamic.export` writes. A game gives it the exported manifest and the decoded audio, then starts a part, sends game events and sets game parameters while the music follows. It has no dependencies beyond the C++ standard library, so it runs in a game engine, a browser or a Python script. Everything here is MIT licensed.

There is a C API in `include/emerick/player.h`, a JavaScript player for browsers in `js`, and a Python module in `python`.

## JavaScript

`make runtime-wasm` builds the WebAssembly module and copies it with the JavaScript files to `build/runtime-wasm/dist`. `make runtime-wasm-check` also runs the Node tests. Both install emscripten once into `~/.cache/emerick/wasm-toolchain`.

```js
import { EmerickPlayer } from './index.js';

const player = await EmerickPlayer.load('/music/manifest.json');
player.connect();
player.addEventListener('statechange', ({ detail }) => console.log(detail.playingPart, detail.queuedPart));

await player.setParam('danger', 0.4);
await player.play('Calm');
await player.event('combat');
await player.stop();
```

The browser decodes the FLAC files, and the audio context runs at the song's sample rate. `play` resumes the context, so call it from a click. `request(part, when, via)` starts a part like `play` while stopped, and while a part plays waits for `when` (`now`, `beat`, `bar` or `end`) and plays the optional `via` part on the way; the C API has `emerick_player_request` and Python has `request`. `positionTicks` is the playhead in the song's ticks (960 to a quarter note) and `queuedAtTicks` the tick a waiting change plays at; the C API has `emerick_player_position_ticks` and `emerick_player_queued_at_ticks`, and Python has `position_ticks` and `queued_at_ticks`.

## Python

`make runtime-python-check` builds the module and runs its tests with uv. `pip install src/runtime/python` installs it.

```python
import emerick_runtime
import numpy as np
import soundfile

player = emerick_runtime.Player(open("music/manifest.json").read())
for name in player.audio_names:
    samples, rate = soundfile.read(f"music/{name}", dtype="float32", always_2d=True)
    player.set_audio(name, samples, rate)
player.set_param("danger", 0.4)
player.play("Calm")
player.event("combat")
audio = np.concatenate([player.render(128) for _ in range(1000)])
```

`render` returns frames of interleaved stereo as a `(frames, 2)` float32 array.
