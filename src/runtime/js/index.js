const defaultWasm = new URL('./emerick_runtime.wasm', import.meta.url);
const defaultWorklet = new URL('./worklet.js', import.meta.url);

async function fetchOk(url) {
  const response = await fetch(url);
  if (!response.ok) {
    throw new Error(`${url} answered ${response.status}`);
  }
  return response;
}

function interleave(buffer) {
  const samples = new Float32Array(buffer.length * buffer.numberOfChannels);
  for (let channel = 0; channel < buffer.numberOfChannels; channel += 1) {
    const source = buffer.getChannelData(channel);
    for (let frame = 0; frame < buffer.length; frame += 1) {
      samples[frame * buffer.numberOfChannels + channel] = source[frame];
    }
  }
  return samples;
}

export class EmerickPlayer extends EventTarget {
  #node;
  #pending = new Map();
  #nextId = 0;
  #positionTicks = 0;
  #state = { playing: false, playingPart: null, queuedPart: null, queuedAtTicks: null };

  // Loads the song a dynamic.export wrote. manifest is the URL of its manifest.json or the parsed manifest, whose audio
  // then loads from baseUrl. The context's sample rate must equal the song's, which a context made here does.
  static async load(manifest, options = {}) {
    const { baseUrl, wasmUrl = defaultWasm, workletUrl = defaultWorklet, decode } = options;
    const manifestUrl = typeof manifest === 'string' ? new URL(manifest, globalThis.location?.href) : null;
    const text = manifestUrl ? await (await fetchOk(manifestUrl)).text() : JSON.stringify(manifest);
    const parsed = JSON.parse(text);
    const context = options.context ?? new AudioContext({ sampleRate: parsed.sampleRate });
    if (context.sampleRate !== parsed.sampleRate) {
      throw new Error(`the song plays at ${parsed.sampleRate} Hz and the audio context runs at ${context.sampleRate} Hz`);
    }
    const audioBase = baseUrl ?? manifestUrl;
    if (!audioBase) {
      throw new Error('give baseUrl, the folder of the audio files, with a manifest object');
    }

    const [module] = await Promise.all([
      WebAssembly.compileStreaming(fetchOk(wasmUrl)),
      context.audioWorklet.addModule(workletUrl),
    ]);
    const node = new AudioWorkletNode(context, 'emerick-player', { numberOfInputs: 0, outputChannelCount: [2] });
    const player = new EmerickPlayer(node, context);
    await player.#call('init', [module, text]);
    await Promise.all(
      parsed.audio.map(async (name) => {
        const bytes = await (await fetchOk(new URL(name, audioBase))).arrayBuffer();
        const buffer = await (decode ? decode(context, bytes) : context.decodeAudioData(bytes));
        const samples = interleave(buffer);
        await player.#call('setAudio', [name, samples, buffer.numberOfChannels, buffer.sampleRate], [samples.buffer]);
      }),
    );
    return player;
  }

  constructor(node, context) {
    super();
    this.#node = node;
    this.context = context;
    node.port.onmessage = ({ data }) => this.#receive(data);
  }

  get playing() {
    return this.#state.playing;
  }

  get playingPart() {
    return this.#state.playingPart;
  }

  get queuedPart() {
    return this.#state.queuedPart;
  }

  get queuedAtTicks() {
    return this.#state.queuedAtTicks;
  }

  get positionTicks() {
    return this.#state.playing ? this.#positionTicks : 0;
  }

  connect(destination = this.context.destination) {
    this.#node.connect(destination);
    return this;
  }

  async play(part) {
    const played = this.#call('play', [part]);
    await Promise.all([this.context.resume(), played]);
  }

  stop() {
    return this.#call('stop', []);
  }

  // Starts the part like play while stopped. While a part plays, the change waits for when, one of 'now', 'beat', 'bar'
  // or 'end', and via, a part to play once on the way, is optional.
  async request(part, when = 'bar', via = null) {
    const requested = this.#call('request', [part, when, via]);
    await Promise.all([this.context.resume(), requested]);
  }

  // Resolves to true when a trigger moves playback.
  event(name) {
    return this.#call('event', [name]);
  }

  setParam(name, value) {
    return this.#call('setParam', [name, value]);
  }

  seed(value) {
    return this.#call('seed', [value]);
  }

  #call(method, args, transfer = []) {
    return new Promise((resolve, reject) => {
      const id = this.#nextId;
      this.#nextId += 1;
      this.#pending.set(id, { resolve, reject });
      this.#node.port.postMessage({ id, method, args }, transfer);
    });
  }

  #receive(message) {
    if (message.type === 'position') {
      this.#positionTicks = message.positionTicks;
    } else if (message.type === 'state') {
      this.#state = message.state;
      this.#positionTicks = message.positionTicks;
      this.dispatchEvent(new CustomEvent('statechange', { detail: message.state }));
    } else {
      const { resolve, reject } = this.#pending.get(message.id);
      this.#pending.delete(message.id);
      if (message.error === undefined) {
        resolve(message.result);
      } else {
        reject(new Error(message.error));
      }
    }
  }
}
