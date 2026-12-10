import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { setImmediate } from 'node:timers/promises';
import { after, before, describe, test } from 'node:test';
import { fileURLToPath } from 'node:url';

import { WasmPlayer } from '../wasm.js';

const fixture = (name) => fileURLToPath(new URL(`../../tests/fixture/${name}`, import.meta.url));
const wasmPath =
  process.env.EMERICK_RUNTIME_WASM ?? fileURLToPath(new URL('../../../../build/runtime-wasm/dist/emerick_runtime.wasm', import.meta.url));

const quantum = 128;
const sampleRate = 8000;
const tolerance = 1e-5;
const beforeEvent = 32;
const afterEvent = 96;

const square = (frames, level, period) =>
  Float32Array.from({ length: frames }, (_, frame) => (frame % period < period / 2 ? level : -level));
const calm = square(9000, 0.5, 64);
const fight = square(8000, 0.25, 40);

const processors = new Map();
globalThis.AudioWorkletProcessor = class {
  constructor() {
    const { port1, port2 } = new MessageChannel();
    this.port = port1;
    globalThis.hostPort = port2;
  }
};
globalThis.registerProcessor = (name, processor) => processors.set(name, processor);

let module;
let manifestText;
let golden;

before(async () => {
  module = await WebAssembly.compile(await readFile(wasmPath));
  manifestText = await readFile(fixture('manifest.json'), 'utf8');
  const bytes = await readFile(fixture('render.f32'));
  golden = new Float32Array(bytes.buffer, bytes.byteOffset, bytes.length / 4);
  await import('../worklet.js');
});

function playerHost() {
  const processor = new (processors.get('emerick-player'))();
  const port = globalThis.hostPort;
  const states = [];
  const pending = new Map();
  let nextId = 0;
  port.onmessage = ({ data }) => {
    if (data.state) {
      states.push(data.state);
    } else {
      pending.get(data.id)(data);
    }
  };
  const call = (method, args = []) =>
    new Promise((resolve, reject) => {
      const id = nextId++;
      pending.set(id, ({ result, error }) => (error === undefined ? resolve(result) : reject(new Error(error))));
      port.postMessage({ id, method, args });
    });
  const render = (quanta) => {
    const out = new Float32Array(quanta * quantum * 2);
    const left = new Float32Array(quantum);
    const right = new Float32Array(quantum);
    for (let at = 0; at < quanta; at += 1) {
      processor.process([], [[left, right]]);
      for (let frame = 0; frame < quantum; frame += 1) {
        out[(at * quantum + frame) * 2] = left[frame];
        out[(at * quantum + frame) * 2 + 1] = right[frame];
      }
    }
    return out;
  };
  const loaded = async () => {
    await call('init', [module, manifestText]);
    await call('setAudio', ['calm.flac', calm, 1, sampleRate]);
    await call('setAudio', ['fight.flac', fight, 1, sampleRate]);
  };
  return { call, render, loaded, states, close: () => port.close() };
}

const maxDifference = (left, right) => left.reduce((worst, sample, at) => Math.max(worst, Math.abs(sample - right[at])), 0);
const left = (out, frame) => out[frame * 2];

describe('the player in an audio worklet', () => {
  const hosts = [];
  after(() => hosts.forEach((host) => host.close()));

  test('names the audio files the song needs and its sample rate', async () => {
    const host = playerHost();
    hosts.push(host);
    assert.deepEqual(await host.call('init', [module, manifestText]), {
      sampleRate,
      audioNames: ['calm.flac', 'fight.flac'],
    });
  });

  test('renders the native render of the same seed, parameter and event', async () => {
    const host = playerHost();
    hosts.push(host);
    await host.loaded();
    await host.call('seed', [7]);
    await host.call('setParam', ['danger', 0.75]);
    await host.call('play', ['calm']);
    const first = host.render(beforeEvent);
    assert.equal(await host.call('event', ['danger']), true);
    const second = host.render(afterEvent);

    const rendered = new Float32Array([...first, ...second]);
    assert.equal(rendered.length, golden.length);
    assert.ok(rendered.some((sample) => Math.abs(sample) > 0.1));
    assert.ok(maxDifference(rendered, golden) < tolerance, `off by ${maxDifference(rendered, golden)}`);
  });

  test('moves from the playing part to the queued part at the bar', async () => {
    const host = playerHost();
    hosts.push(host);
    await host.loaded();
    await host.call('play', ['calm']);
    host.render(beforeEvent);
    await host.call('event', ['danger']);
    const queued = host.states.at(-1);
    assert.deepEqual(queued, { playing: true, playingPart: 'calm', queuedPart: 'fight' });
    host.render(afterEvent);
    await setImmediate();
    assert.deepEqual(host.states.at(-1), { playing: true, playingPart: 'fight', queuedPart: null });
    await host.call('stop');
    assert.equal(host.states.at(-1).playing, false);
  });

  test('stays silent until a part plays and reports what the player refuses', async () => {
    const host = playerHost();
    hosts.push(host);
    await host.call('init', [module, manifestText]);
    await assert.rejects(host.call('play', ['calm']), /give the audio of calm.flac before playing/);
    await assert.rejects(host.call('setParam', ['nope', 1]), /no game parameter nope/);
    assert.ok(host.render(4).every((sample) => sample === 0));
  });
});

describe('the player in WebAssembly', () => {
  test('plays the first part at its level and the other after the event', async () => {
    const player = await WasmPlayer.create(module, manifestText);
    player.setAudio('calm.flac', calm, 1, sampleRate);
    player.setAudio('fight.flac', fight, 1, sampleRate);
    player.setParam('danger', 0);
    player.play('Calm');
    const out = new Float32Array(quantum * 2);
    player.render(out);
    assert.ok(Math.abs(left(out, 0)) > 0.4);
    assert.equal(player.playingPart, 'calm');
    assert.equal(player.event('danger'), true);
    assert.equal(player.event('unknown'), false);
    assert.equal(player.queuedPart, 'fight');
    player.destroy();
  });
});
