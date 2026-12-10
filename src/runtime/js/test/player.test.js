import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { setImmediate } from 'node:timers/promises';
import { after, before, describe, test } from 'node:test';
import { fileURLToPath } from 'node:url';

import { EmerickPlayer } from '../index.js';
import { WasmPlayer } from '../wasm.js';

const fixture = (name) => fileURLToPath(new URL(`../../tests/fixture/${name}`, import.meta.url));
const wasmPath =
  process.env.EMERICK_RUNTIME_WASM ?? fileURLToPath(new URL('../../../../build/runtime-wasm/dist/emerick_runtime.wasm', import.meta.url));

const tolerance = 1e-5;
const barFrames = 8000;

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
let scenario;
let waves;
let golden;

const square = ({ frames, level, period }) =>
  Float32Array.from({ length: frames }, (_, frame) => (frame % period < period / 2 ? level : -level));

before(async () => {
  module = await WebAssembly.compile(await readFile(wasmPath));
  manifestText = await readFile(fixture('manifest.json'), 'utf8');
  scenario = JSON.parse(await readFile(fixture('scenario.json'), 'utf8'));
  waves = scenario.audio.map((wave) => ({ file: wave.file, samples: square(wave) }));
  const bytes = await readFile(fixture('render.f32'));
  golden = new Float32Array(bytes.buffer, bytes.byteOffset, bytes.length / 4);
  await import('../worklet.js');
});

function playerHost() {
  const processor = new (processors.get('emerick-player'))();
  const port = globalThis.hostPort;
  const states = [];
  const statePositions = [];
  const positions = [];
  const pending = new Map();
  let nextId = 0;
  port.onmessage = ({ data }) => {
    if (data.type === 'state') {
      states.push(data.state);
      statePositions.push(data.positionTicks);
    } else if (data.type === 'position') {
      positions.push(data.positionTicks);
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
    const out = new Float32Array(quanta * scenario.quantum * 2);
    const left = new Float32Array(scenario.quantum);
    const right = new Float32Array(scenario.quantum);
    for (let at = 0; at < quanta; at += 1) {
      processor.process([], [[left, right]]);
      for (let frame = 0; frame < scenario.quantum; frame += 1) {
        out[(at * scenario.quantum + frame) * 2] = left[frame];
        out[(at * scenario.quantum + frame) * 2 + 1] = right[frame];
      }
    }
    return out;
  };
  const loaded = async () => {
    await call('init', [module, manifestText]);
    for (const { file, samples } of waves) {
      await call('setAudio', [file, samples, 1, 8000]);
    }
  };
  const playScenario = async (seed) => {
    await loaded();
    await call('seed', [seed]);
    await call('setParam', [scenario.param, scenario.value]);
    await call('play', [scenario.part]);
    const first = render(scenario.quantaBeforeEvent);
    assert.equal(await call('event', [scenario.event]), true);
    return new Float32Array([...first, ...render(scenario.quantaAfterEvent)]);
  };
  return { call, render, loaded, playScenario, states, statePositions, positions, port };
}

const maxDifference = (left, right) => left.reduce((worst, sample, at) => Math.max(worst, Math.abs(sample - right[at])), 0);

describe('the player in an audio worklet', () => {
  const hosts = [];
  const hostOf = () => {
    const host = playerHost();
    hosts.push(host);
    return host;
  };
  after(() => hosts.forEach((host) => host.port.close()));

  test('names the audio files the song needs and its sample rate', async () => {
    assert.deepEqual(await hostOf().call('init', [module, manifestText]), {
      sampleRate: 8000,
      audioNames: JSON.parse(manifestText).audio,
    });
  });

  test('renders the native render of the same seed, parameter and event', async () => {
    const rendered = await hostOf().playScenario(scenario.seed);
    assert.equal(rendered.length, golden.length);
    assert.ok(rendered.some((sample) => Math.abs(sample) > 0.1));
    assert.ok(maxDifference(rendered, golden) < tolerance, `off by ${maxDifference(rendered, golden)}`);
  });

  test('renders something else for another seed', async () => {
    const rendered = await hostOf().playScenario(scenario.otherSeed);
    assert.ok(maxDifference(rendered, golden) > 0.01);
  });

  test('moves from the playing part to the queued part at the bar', async () => {
    const host = hostOf();
    await host.loaded();
    await host.call('play', [scenario.part]);
    host.render(scenario.quantaBeforeEvent);
    await host.call('event', [scenario.event]);
    assert.deepEqual(host.states.at(-1), { playing: true, playingPart: 'calm', queuedPart: 'fight', queuedAtTicks: 3840 });
    host.render(Math.ceil((2 * barFrames) / scenario.quantum) - scenario.quantaBeforeEvent - 10);
    await setImmediate();
    assert.deepEqual(host.states.at(-1), { playing: true, playingPart: 'fight', queuedPart: null, queuedAtTicks: null });
    await host.call('stop');
    assert.equal(host.states.at(-1).playing, false);
  });

  test('posts the playhead in ticks while it plays', async () => {
    const host = hostOf();
    await host.loaded();
    await host.call('play', [scenario.part]);
    host.render(32);
    await setImmediate();
    assert.ok(host.positions.length >= 3);
    assert.ok(host.positions.every((ticks, at) => ticks > 0 && (at === 0 || ticks > host.positions[at - 1])));
  });

  test('sends the playhead with the state that confirms a play', async () => {
    const host = hostOf();
    await host.loaded();
    await host.call('play', ['Fight']);
    assert.deepEqual(host.states.at(-1), { playing: true, playingPart: 'fight', queuedPart: null, queuedAtTicks: null });
    assert.equal(host.statePositions.at(-1), 3840);
  });

  test('queues a requested part for its timing', async () => {
    const host = hostOf();
    await host.loaded();
    await host.call('request', [scenario.part, 'bar', null]);
    host.render(scenario.quantaBeforeEvent);
    await host.call('request', ['Fight', 'bar', null]);
    assert.deepEqual(host.states.at(-1), { playing: true, playingPart: 'calm', queuedPart: 'fight', queuedAtTicks: 3840 });
    host.render(Math.ceil((2 * barFrames) / scenario.quantum) - scenario.quantaBeforeEvent - 10);
    await setImmediate();
    assert.equal(host.states.at(-1).playingPart, 'fight');
    await assert.rejects(host.call('request', ['Calm', 'later', null]), /when/);
  });

  test('reports what the player refuses', async () => {
    const host = hostOf();
    await host.call('init', [module, manifestText]);
    await assert.rejects(host.call('play', ['calm']), /give the audio of calm.flac before playing/);
    await assert.rejects(host.call('setParam', ['nope', 1]), /no game parameter nope/);
    await assert.rejects(host.call('destroy'), /no method destroy/);
  });

  test('takes calls in the order the player posts them, even when play waits for the context', async () => {
    const host = hostOf();
    await host.loaded();
    const player = new EmerickPlayer({ port: host.port }, { resume: () => setImmediate() });
    const played = player.play(scenario.part);
    const stopped = player.stop();
    await Promise.all([played, stopped]);
    await setImmediate();
    assert.equal(player.playing, false);
  });
});

describe('the player in WebAssembly', () => {
  test('plays the first part at its level and the other after the event', async () => {
    const player = await WasmPlayer.create(module, manifestText);
    for (const { file, samples } of waves) {
      player.setAudio(file, samples, 1, 8000);
    }
    player.setParam('danger', 0);
    player.play('Calm');
    const out = new Float32Array(scenario.quantum * 2);
    player.render(out);
    assert.ok(Math.abs(out[0]) > 0.4);
    assert.equal(player.playingPart, 'calm');
    assert.equal(player.event('danger'), true);
    assert.equal(player.event('unknown'), false);
    assert.equal(player.queuedPart, 'fight');
    player.destroy();
  });
});
