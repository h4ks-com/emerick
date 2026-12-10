from pathlib import Path

import emerick_runtime
import numpy as np
import pytest
import soundfile

FIXTURE = Path(__file__).parents[2] / "tests" / "fixture"
SAMPLE_RATE = 8000
QUANTUM = 128
BEFORE_EVENT = 32
AFTER_EVENT = 96


def square(frames: int, level: float, period: int) -> np.ndarray:
    frame = np.arange(frames)
    return np.where(frame % period < period // 2, level, -level).astype(np.float32)


@pytest.fixture
def audio_folder(tmp_path: Path) -> Path:
    for name, samples in {"calm.flac": square(9000, 0.5, 64), "fight.flac": square(8000, 0.25, 40)}.items():
        soundfile.write(tmp_path / name, samples, SAMPLE_RATE, subtype="PCM_16")
    return tmp_path


def load(audio_folder: Path) -> emerick_runtime.Player:
    player = emerick_runtime.Player((FIXTURE / "manifest.json").read_text())
    for name in player.audio_names:
        samples, rate = soundfile.read(audio_folder / name, dtype="float32", always_2d=True)
        player.set_audio(name, samples, rate)
    return player


def render_quanta(player: emerick_runtime.Player, quanta: int) -> np.ndarray:
    return np.concatenate([player.render(QUANTUM) for _ in range(quanta)])


def test_the_player_names_its_audio_files_and_sample_rate(audio_folder: Path) -> None:
    player = load(audio_folder)
    assert player.audio_names == ["calm.flac", "fight.flac"]
    assert player.sample_rate == SAMPLE_RATE


def test_the_render_matches_the_native_render(audio_folder: Path) -> None:
    player = load(audio_folder)
    player.seed(7)
    player.set_param("danger", 0.75)
    player.play("calm")
    first = render_quanta(player, BEFORE_EVENT)
    assert player.event("danger") is True
    second = render_quanta(player, AFTER_EVENT)

    rendered = np.concatenate([first, second])
    expected = np.fromfile(FIXTURE / "render.f32", dtype="<f4").reshape(-1, 2)
    assert rendered.shape == expected.shape
    assert rendered.dtype == np.float32
    assert np.abs(rendered).max() > 0.1
    np.testing.assert_allclose(rendered, expected, atol=1e-5)


def test_the_queued_part_becomes_the_playing_part_at_the_bar(audio_folder: Path) -> None:
    player = load(audio_folder)
    player.play("calm")
    render_quanta(player, BEFORE_EVENT)
    player.event("danger")
    assert (player.playing, player.playing_part, player.queued_part) == (True, "calm", "fight")
    render_quanta(player, AFTER_EVENT)
    assert (player.playing_part, player.queued_part) == ("fight", None)
    player.stop()
    assert player.playing is False


def test_the_player_reports_what_it_refuses(audio_folder: Path) -> None:
    player = emerick_runtime.Player((FIXTURE / "manifest.json").read_text())
    with pytest.raises(RuntimeError, match="give the audio of calm.flac before playing"):
        player.play("calm")
    with pytest.raises(RuntimeError, match="no game parameter nope"):
        player.set_param("nope", 1.0)
    with pytest.raises(RuntimeError, match="manifest"):
        emerick_runtime.Player("not json")
    assert not player.render(QUANTUM).any()
