// An AudioWorklet scope has no TextEncoder or TextDecoder, so we convert UTF-8 by hand.
function encodeUtf8(text) {
  const bytes = [];
  for (const symbol of text) {
    const code = symbol.codePointAt(0);
    if (code < 0x80) {
      bytes.push(code);
    } else if (code < 0x800) {
      bytes.push(0xc0 | (code >> 6), 0x80 | (code & 0x3f));
    } else if (code < 0x10000) {
      bytes.push(0xe0 | (code >> 12), 0x80 | ((code >> 6) & 0x3f), 0x80 | (code & 0x3f));
    } else {
      bytes.push(0xf0 | (code >> 18), 0x80 | ((code >> 12) & 0x3f), 0x80 | ((code >> 6) & 0x3f), 0x80 | (code & 0x3f));
    }
  }
  return Uint8Array.from(bytes);
}

function decodeUtf8(bytes) {
  let text = '';
  for (let at = 0; at < bytes.length; ) {
    const lead = bytes[at];
    const length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    let code = length === 1 ? lead : lead & (0xff >> (length + 1));
    for (let follow = 1; follow < length; follow += 1) {
      code = (code << 6) | (bytes[at + follow] & 0x3f);
    }
    text += String.fromCodePoint(code);
    at += length;
  }
  return text;
}

const errorSize = 512;
const failed = -1;

function hostImports(getMemory) {
  const view = () => new DataView(getMemory().buffer);
  return {
    env: { emscripten_notify_memory_growth() {} },
    wasi_snapshot_preview1: {
      clock_time_get(_id, _precision, out) {
        view().setBigUint64(out, BigInt(Date.now()) * 1000000n, true);
        return 0;
      },
      environ_sizes_get(count, size) {
        view().setUint32(count, 0, true);
        view().setUint32(size, 0, true);
        return 0;
      },
      environ_get() {
        return 0;
      },
      fd_close() {
        return 0;
      },
    },
  };
}

export class WasmPlayer {
  #exports;
  #names = new Map();
  #player = 0;
  #output = 0;
  #outputFrames = 0;
  #view = null;

  static async create(module, manifestText) {
    let memory = null;
    const instance = await WebAssembly.instantiate(module, hostImports(() => memory));
    memory = instance.exports.memory;
    instance.exports._initialize();
    return new WasmPlayer(instance.exports, manifestText);
  }

  constructor(exports, manifestText) {
    this.#exports = exports;
    const manifest = this.#allocateString(manifestText);
    const error = exports.malloc(errorSize);
    this.#player = exports.emerick_player_create(manifest, error, errorSize);
    const message = this.#readString(error);
    exports.free(manifest);
    exports.free(error);
    if (this.#player === 0) {
      throw new Error(message);
    }
    this.#reserveOutput(128);
  }

  get sampleRate() {
    return this.#exports.emerick_player_sample_rate(this.#player);
  }

  get audioNames() {
    const count = this.#exports.emerick_player_audio_count(this.#player);
    return Array.from({ length: count }, (_, index) =>
      this.#readString(this.#exports.emerick_player_audio_name(this.#player, index)),
    );
  }

  get playing() {
    return this.#exports.emerick_player_playing(this.#player) === 1;
  }

  get playingPart() {
    return this.#cachedString(this.#exports.emerick_player_playing_part(this.#player));
  }

  get queuedPart() {
    return this.#cachedString(this.#exports.emerick_player_queued_part(this.#player));
  }

  get positionTicks() {
    return Number(this.#exports.emerick_player_position_ticks(this.#player));
  }

  get queuedAtTicks() {
    const at = Number(this.#exports.emerick_player_queued_at_ticks(this.#player));
    return at < 0 ? null : at;
  }

  setAudio(name, samples, channels, sampleRate) {
    const bytes = samples.length * Float32Array.BYTES_PER_ELEMENT;
    const copy = this.#exports.malloc(bytes);
    new Float32Array(this.#exports.memory.buffer, copy, samples.length).set(samples);
    try {
      this.#check(this.#withString(name, (text) =>
        this.#exports.emerick_player_set_audio(this.#player, text, copy, samples.length / channels, channels, sampleRate),
      ));
    } finally {
      this.#exports.free(copy);
    }
  }

  play(part) {
    this.#check(this.#withString(part, (text) => this.#exports.emerick_player_play(this.#player, text)));
  }

  stop() {
    this.#check(this.#exports.emerick_player_stop(this.#player));
  }

  request(part, when, via) {
    this.#check(
      this.#withString(part, (partText) =>
        this.#withString(when, (whenText) =>
          this.#withString(via ?? '', (viaText) =>
            this.#exports.emerick_player_request(this.#player, partText, whenText, viaText),
          ),
        ),
      ),
    );
  }

  event(name) {
    return this.#check(this.#withString(name, (text) => this.#exports.emerick_player_event(this.#player, text))) === 1;
  }

  setParam(name, value) {
    this.#check(this.#withString(name, (text) => this.#exports.emerick_player_set_param(this.#player, text, value)));
  }

  seed(value) {
    this.#exports.emerick_player_set_seed(this.#player, BigInt(value));
  }

  render(out, frames = out.length / 2) {
    this.#reserveOutput(frames);
    this.#check(this.#exports.emerick_player_render(this.#player, this.#output, frames));
    if (this.#view.buffer !== this.#exports.memory.buffer) {
      this.#view = new Float32Array(this.#exports.memory.buffer, this.#output, this.#outputFrames * 2);
    }
    out.set(this.#view.subarray(0, frames * 2));
  }

  destroy() {
    this.#exports.emerick_player_destroy(this.#player);
    this.#exports.free(this.#output);
    this.#player = 0;
  }

  #check(result) {
    if (result === failed) {
      throw new Error(this.#readString(this.#exports.emerick_player_last_error(this.#player)));
    }
    return result;
  }

  #reserveOutput(frames) {
    if (frames <= this.#outputFrames) {
      return;
    }
    this.#exports.free(this.#output);
    this.#output = this.#exports.malloc(frames * 2 * Float32Array.BYTES_PER_ELEMENT);
    this.#outputFrames = frames;
    this.#view = new Float32Array(this.#exports.memory.buffer, this.#output, frames * 2);
  }

  #allocateString(text) {
    const bytes = encodeUtf8(text);
    const pointer = this.#exports.malloc(bytes.length + 1);
    const heap = new Uint8Array(this.#exports.memory.buffer, pointer, bytes.length + 1);
    heap.set(bytes);
    heap[bytes.length] = 0;
    return pointer;
  }

  #withString(text, call) {
    const pointer = this.#allocateString(text);
    try {
      return call(pointer);
    } finally {
      this.#exports.free(pointer);
    }
  }

  #readString(pointer) {
    const heap = new Uint8Array(this.#exports.memory.buffer);
    let end = pointer;
    while (heap[end] !== 0) {
      end += 1;
    }
    return decodeUtf8(heap.subarray(pointer, end));
  }

  // A part's id lives as long as the player, so its pointer names the string.
  #cachedString(pointer) {
    if (pointer === 0) {
      return null;
    }
    if (!this.#names.has(pointer)) {
      this.#names.set(pointer, this.#readString(pointer));
    }
    return this.#names.get(pointer);
  }
}
