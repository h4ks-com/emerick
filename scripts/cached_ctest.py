"""Run the dev preset's tests and skip every test binary whose inputs match a run where all its tests passed.

A test reads its own binary, the plugins and shared libraries the build made, and the repository's fixtures and data.
The key of each binary covers all of them, so a skipped binary would have run on identical inputs. Code and QML reach
a test through a binary, a plugin or a library, so C++ sources and QML stay out of the key of every other binary.
"""

import argparse
import hashlib
import json
import platform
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
LIBRARY_SUFFIXES = {".dll", ".dylib", ".so"}
RUNTIME_FOLDERS = ("bundled", "test-clap", "test-clap-effect", "test-vst3")


def file_chunks(path: Path) -> Iterator[bytes]:
    yield str(path).encode()
    with path.open("rb") as file:
        yield from iter(lambda: file.read(1 << 20), b"")


def runtime_files() -> list[Path]:
    libraries = [
        path
        for path in BUILD.rglob("*")
        if path.is_file() and (path.suffix in LIBRARY_SUFFIXES or ".so." in path.name or ".dylib" in path.name)
    ]
    folders = [path for folder in RUNTIME_FOLDERS for path in (BUILD / folder).rglob("*") if path.is_file()]
    return sorted(set(libraries + folders))


def qt_identity() -> str:
    for line in (BUILD / "CMakeCache.txt").read_text().splitlines():
        if line.startswith("Qt6Core_DIR:"):
            return str(Path(line.split("=", 1)[1]).resolve())
    return ""


def files_digest(paths: list[Path], seed: str = "") -> str:
    digest = hashlib.sha256(seed.encode())
    for path in paths:
        if path.is_file():
            for chunk in file_chunks(path):
                digest.update(chunk)
    return digest.hexdigest()


def tracked_files() -> list[Path]:
    listing = subprocess.run(["git", "ls-files", "-z"], check=True, capture_output=True).stdout.split(b"\0")
    return sorted(Path(name.decode()) for name in listing if name)


def shared_digest(tracked: list[Path]) -> str:
    data = [path for path in tracked if path.suffix not in CODE_SUFFIXES and path.suffix != ".qml"]
    return files_digest(data + runtime_files(), f"{platform.platform()} {qt_identity()}")


def binary_key(shared: str, qml: str, binary: Path) -> str:
    return files_digest([binary], shared + (qml if binary.name in QML_READERS else ""))


def tests_by_binary() -> dict[Path, list[str]]:
    listing = subprocess.run(
        ["ctest", "--preset", "dev", "--show-only=json-v1"], check=True, capture_output=True, text=True
    ).stdout
    groups: dict[Path, list[str]] = defaultdict(list)
    for test in json.loads(listing)["tests"]:
        groups[Path(test["command"][0])].append(test["name"])
    return groups


def passed_tests(junit: Path) -> set[str]:
    if not junit.exists():
        return set()
    return {
        case.get("name", "")
        for case in ElementTree.parse(junit).getroot().iter("testcase")
        if case.get("status") == "run" and case.find("failure") is None and case.find("error") is None
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, required=True)
    options, ctest_args = parser.parse_known_args()
    options.cache.mkdir(parents=True, exist_ok=True)

    tracked = tracked_files()
    shared = shared_digest(tracked)
    qml = files_digest([path for path in tracked if path.suffix == ".qml"])
    groups = tests_by_binary()
    keys = {binary: binary_key(shared, qml, binary) for binary in groups}
    pending = {binary: names for binary, names in groups.items() if not (options.cache / keys[binary]).exists()}
    skipped = sum(len(names) for binary, names in groups.items() if binary not in pending)
    print(f"Test cache: {len(groups) - len(pending)} of {len(groups)} test binaries unchanged, {skipped} tests skipped")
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
