"""Run the dev preset's tests and skip every test binary whose inputs match a run where all its tests passed."""

import argparse
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import tempfile
from collections import defaultdict
from collections.abc import Iterator
from pathlib import Path
from xml.etree import ElementTree

BUILD = Path("build/dev")
CODE_SUFFIXES = {".c", ".cpp", ".h", ".hpp", ".mm"}
# QML is compiled into the binaries, and only the reachability test also reads it from the source tree.
QML_READERS = {"emerick_reachability_tests"}
PACKAGE_LISTS = (["brew", "list", "--formula", "--versions"], ["dpkg-query", "-W"])
# No test starts the app or the viewer, and both embed QML, so counting them would rerun every test on a QML edit.
APP_PROGRAMS = {
    BUILD / "app/emerick",
    BUILD / "app/emerick.app/Contents/MacOS/emerick",
    BUILD / "src/viewer/emerick_viewer",
    BUILD / "src/viewer/emerick_viewer.app/Contents/MacOS/emerick_viewer",
}


def file_chunks(path: Path) -> Iterator[bytes]:
    yield str(path).encode()
    with path.open("rb") as file:
        yield from iter(lambda: file.read(1 << 20), b"")


def files_digest(paths: list[Path], seed: str = "") -> str:
    digest = hashlib.sha256(seed.encode())
    for path in paths:
        if path.is_file():
            for chunk in file_chunks(path):
                digest.update(chunk)
    return digest.hexdigest()


# Tests start the build's other programs and load its plugins and libraries, so every built file beside the test
# binaries counts, except intermediate objects.
def built_files(test_binaries: set[Path]) -> list[Path]:
    return sorted(
        path
        for path in BUILD.rglob("*")
        if path.is_file()
        and path.resolve() not in test_binaries
        and path not in APP_PROGRAMS
        and "CMakeFiles" not in path.parts
        and not path.name.endswith("_autogen")
        and (os.access(path, os.X_OK) or "bundled" in path.parts or path.suffix in {".so", ".dylib", ".dll"})
    )


# Tests link Homebrew or apt libraries and start tools such as ffmpeg, so an upgraded package changes every key.
def system_identity() -> str:
    lines = [platform.platform()]
    for line in (BUILD / "CMakeCache.txt").read_text().splitlines():
        if line.startswith("Qt6Core_DIR:"):
            lines.append(str(Path(line.split("=", 1)[1]).resolve()))
    for command in PACKAGE_LISTS:
        if shutil.which(command[0]):
            lines.append(subprocess.run(command, check=True, capture_output=True, text=True).stdout)
    return "\n".join(lines)


def tracked_files() -> list[Path]:
    listing = subprocess.run(["git", "ls-files", "-z"], check=True, capture_output=True).stdout.split(b"\0")
    return sorted(Path(name.decode()) for name in listing if name)


def tests_by_binary() -> dict[Path, list[str]]:
    listing = subprocess.run(
        ["ctest", "--preset", "dev", "--show-only=json-v1"], check=True, capture_output=True, text=True
    ).stdout
    groups: dict[Path, list[str]] = defaultdict(list)
    for test in json.loads(listing)["tests"]:
        groups[Path(test["command"][0]).resolve()].append(test["name"])
    return groups


# Two binaries can hold tests with the same name, so a name passes only when none of its runs failed.
def passed_tests(junit: Path) -> set[str]:
    if not junit.exists():
        return set()
    passed: set[str] = set()
    failed: set[str] = set()
    for case in ElementTree.parse(junit).getroot().iter("testcase"):
        clean = case.get("status") == "run" and case.find("failure") is None and case.find("error") is None
        (passed if clean else failed).add(case.get("name", ""))
    return passed - failed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, required=True)
    options, ctest_args = parser.parse_known_args()
    options.cache.mkdir(parents=True, exist_ok=True)

    groups = tests_by_binary()
    tracked = tracked_files()
    data = [path for path in tracked if path.suffix not in CODE_SUFFIXES and path.suffix != ".qml"]
    shared = files_digest(data + built_files(set(groups)), system_identity())
    qml = files_digest([path for path in tracked if path.suffix == ".qml"])
    keys = {binary: files_digest([binary], shared + (qml if binary.name in QML_READERS else "")) for binary in groups}
    pending = {binary: names for binary, names in groups.items() if not (options.cache / keys[binary]).exists()}
    skipped = sum(len(names) for binary, names in groups.items() if binary not in pending)
    print(
        f"Test cache: {len(groups) - len(pending)} of {len(groups)} test binaries unchanged, {skipped} tests skipped",
        flush=True,
    )
    if not pending:
        return 0

    with tempfile.TemporaryDirectory() as scratch:
        selection = Path(scratch) / "tests.txt"
        selection.write_text("".join(f"{name}\n" for names in pending.values() for name in names))
        junit = Path(scratch) / "junit.xml"
        command = ["ctest", "--preset", "dev", "--tests-from-file", str(selection), "--output-junit", str(junit)]
        result = subprocess.run([*command, *ctest_args], check=False)
        passed = passed_tests(junit)

    for binary, names in pending.items():
        if passed.issuperset(names):
            (options.cache / keys[binary]).touch()
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
