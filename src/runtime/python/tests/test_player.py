import json
import threading
from pathlib import Path

import emerick_runtime
import numpy as np
import pytest
import soundfile

FIXTURE = Path(__file__).parents[2] / "tests" / "fixture"
SCENARIO = json.loads((FIXTURE / "scenario.json").read_text())
MANIFEST = (FIXTURE / "manifest.json").read_text()
BAR_FRAMES = 8000


def square(frames: int, level: float, period: int) -> np.ndarray:
    frame = np.arange(frames)
    return np.where(frame % period < period // 2, level, -level).astype(np.float32)


@pytest.fixture
def audio_folder(tmp_path: Path) -> Path:
    for wave in SCENARIO["audio"]:
        samples = square(wave["frames"], wave["level"], wave["period"])
        soundfile.write(tmp_path / wave["file"], samples, 8000, subtype="PCM_16")
    return tmp_path


def load(audio_folder: Path) -> emerick_runtime.Player:
    player = emerick_runtime.Player(MANIFEST)
    for name in player.audio_names:
        samples, rate = soundfile.read(audio_folder / name, dtype="float32", always_2d=True)
        player.set_audio(name, samples, rate)
    return player


def render_quanta(player: emerick_runtime.Player, quanta: int) -> np.ndarray:
    return np.concatenate([player.render(SCENARIO["quantum"]) for _ in range(quanta)])


def play_scenario(audio_folder: Path, seed: int) -> np.ndarray:
    player = load(audio_folder)
    player.seed(seed)
    player.set_param(SCENARIO["param"], SCENARIO["value"])
    player.play(SCENARIO["part"])
    first = render_quanta(player, SCENARIO["quantaBeforeEvent"])
    assert player.event(SCENARIO["event"]) is True
    return np.concatenate([first, render_quanta(player, SCENARIO["quantaAfterEvent"])])


def test_the_player_names_its_audio_files_and_sample_rate(audio_folder: Path) -> None:
    player = load(audio_folder)
    assert player.audio_names == json.loads(MANIFEST)["audio"]
    assert player.sample_rate == 8000


def test_the_render_matches_the_native_render(audio_folder: Path) -> None:
    rendered = play_scenario(audio_folder, SCENARIO["seed"])
    expected = np.fromfile(FIXTURE / "render.f32", dtype="<f4").reshape(-1, 2)
    assert rendered.shape == expected.shape
    assert rendered.dtype == np.float32
    assert np.abs(rendered).max() > 0.1
    np.testing.assert_allclose(rendered, expected, atol=1e-5)


def test_another_seed_renders_something_else(audio_folder: Path) -> None:
    rendered = play_scenario(audio_folder, SCENARIO["otherSeed"])
    expected = np.fromfile(FIXTURE / "render.f32", dtype="<f4").reshape(-1, 2)
    assert np.abs(rendered - expected).max() > 0.01


def test_the_queued_part_becomes_the_playing_part_at_the_bar(audio_folder: Path) -> None:
    player = load(audio_folder)
    player.play(SCENARIO["part"])
    render_quanta(player, SCENARIO["quantaBeforeEvent"])
    player.event(SCENARIO["event"])
    assert (player.playing, player.playing_part, player.queued_part) == (True, "calm", "fight")
    assert player.queued_at_ticks == 3840
    render_quanta(player, 70 - SCENARIO["quantaBeforeEvent"])
    assert (player.playing_part, player.queued_part) == ("fight", None)
    player.stop()
    assert player.playing is False


def test_the_player_reports_its_playhead_in_ticks(audio_folder: Path) -> None:
    player = load(audio_folder)
    assert player.position_ticks == 0
    player.play(SCENARIO["part"])
    render_quanta(player, 10)
    assert player.position_ticks > 0
    player.stop()
    assert player.position_ticks == 0


def test_a_part_request_waits_for_its_timing(audio_folder: Path) -> None:
    player = load(audio_folder)
    player.request("Calm")
    assert player.playing_part == "calm"
    render_quanta(player, SCENARIO["quantaBeforeEvent"])
    player.request("Fight", "bar")
    assert (player.playing_part, player.queued_part, player.queued_at_ticks) == ("calm", "fight", 3840)
    render_quanta(player, 70 - SCENARIO["quantaBeforeEvent"])
    assert (player.playing_part, player.queued_part) == ("fight", None)
    with pytest.raises(RuntimeError, match="when"):
        player.request("Calm", "later")


def test_the_player_reports_what_it_refuses() -> None:
    player = emerick_runtime.Player(MANIFEST)
    with pytest.raises(RuntimeError, match="give the audio of calm.flac before playing"):
        player.play("calm")
    with pytest.raises(RuntimeError, match="no game parameter nope"):
        player.set_param("nope", 1.0)
    with pytest.raises(RuntimeError, match="manifest"):
        emerick_runtime.Player("not json")


def test_calls_from_another_thread_while_rendering_do_not_race(audio_folder: Path) -> None:
    player = load(audio_folder)
    player.play(SCENARIO["part"])
    rendering = threading.Event()
    failures: list[Exception] = []

    def render_loop() -> None:
        try:
            while not rendering.is_set():
                player.render(SCENARIO["quantum"])
        except RuntimeError as failure:
            failures.append(failure)

    thread = threading.Thread(target=render_loop)
    thread.start()
    try:
        for step in range(200):
            player.set_param(SCENARIO["param"], step % 2)
            player.play(SCENARIO["part"])
            player.event(SCENARIO["event"])
    finally:
        rendering.set()
        thread.join()
    assert failures == []
