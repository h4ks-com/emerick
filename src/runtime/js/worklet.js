import { WasmPlayer } from './wasm.js';

const channels = 2;
const positionEvery = 8;
const playerMethods = ['setAudio', 'play', 'stop', 'request', 'event', 'setParam', 'seed'];

class EmerickPlayerProcessor extends AudioWorkletProcessor {
  #player = null;
  #queue = Promise.resolve();
  #scratch = new Float32Array(128 * channels);
  #quanta = 0;
  #state = { playing: false, playingPart: null, queuedPart: null, queuedAtTicks: null };

  constructor() {
    super();
    this.port.onmessage = ({ data }) => {
      this.#queue = this.#queue.then(() => this.#handle(data));
    };
  }

  async #handle({ id, method, args }) {
    try {
      this.port.postMessage({ type: 'reply', id, result: await this.#call(method, args) });
    } catch (failure) {
      this.port.postMessage({ type: 'reply', id, error: failure.message });
    }
  }

  async #call(method, args) {
    if (method === 'init') {
      const [module, manifestText] = args;
      this.#player = await WasmPlayer.create(module, manifestText);
      return { sampleRate: this.#player.sampleRate, audioNames: this.#player.audioNames };
    }
    if (!playerMethods.includes(method)) {
      throw new Error(`the player has no method ${method}`);
    }
    const result = this.#player[method](...args);
    this.#publishState();
    return result;
  }

  #publishState() {
    const { playing, playingPart, queuedPart, queuedAtTicks } = this.#player;
    const changed =
      playing !== this.#state.playing ||
      playingPart !== this.#state.playingPart ||
      queuedPart !== this.#state.queuedPart ||
      queuedAtTicks !== this.#state.queuedAtTicks;
    if (changed) {
      this.#state = { playing, playingPart, queuedPart, queuedAtTicks };
      this.port.postMessage({ type: 'state', state: this.#state, positionTicks: this.#player.positionTicks });
    }
  }

  process(_inputs, outputs) {
    const [left, right] = outputs[0];
    if (this.#player === null || !this.#player.playing) {
      return true;
    }
    const frames = left.length;
    if (this.#scratch.length < frames * channels) {
      this.#scratch = new Float32Array(frames * channels);
    }
    this.#player.render(this.#scratch, frames);
    for (let frame = 0; frame < frames; frame += 1) {
      left[frame] = this.#scratch[frame * channels];
      right[frame] = this.#scratch[frame * channels + 1];
    }
    this.#publishState();
    this.#quanta += 1;
    if (this.#quanta % positionEvery === 0) {
      this.port.postMessage({ type: 'position', positionTicks: this.#player.positionTicks });
    }
    return true;
  }
}

registerProcessor('emerick-player', EmerickPlayerProcessor);
