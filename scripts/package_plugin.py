#!/usr/bin/env python3
"""Assemble a tested OBS build and frozen worker into one installable ZIP."""

import argparse
import json
from pathlib import Path
import platform
import shutil
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[1]
WORKER = "obs-radiosub-worker"


def require_file(path: Path) -> Path:
    if not path.is_file():
        raise FileNotFoundError(path)
    return path


def package(native: Path, worker: Path, output: Path, target: str) -> Path:
    spec = json.loads((ROOT / "buildspec.json").read_text(encoding="utf-8"))
    name = spec["name"]
    is_windows = target == "windows-x64"
    if platform.system() != ("Windows" if is_windows else "Darwin"):
        raise ValueError(f"Package {target} on its native operating system")

    worker_name = WORKER + (".exe" if is_windows else "")
    require_file(worker / worker_name)
    if not (worker / "_internal").is_dir():
        raise FileNotFoundError(worker / "_internal")

    output.mkdir(parents=True, exist_ok=True)
    archive = output / f'{name}-{spec["version"]}-{target}.zip'
    with TemporaryDirectory(prefix="package-", dir=output) as temp:
        stage = Path(temp) / "stage"
        stage.mkdir()
        if is_windows:
            bundle = stage / name
            binary = Path("bin", "64bit", f"{name}.dll")
            (bundle / binary).parent.mkdir(parents=True)
            shutil.copy2(require_file(native / binary), bundle / binary)
            resources = bundle / "data"
            source_resources = native / "data"
            (resources / "locale").mkdir(parents=True)
            shutil.copy2(require_file(source_resources / "engine.json"), resources)
            require_file(source_resources / "locale" / "en-US.ini")
            for locale in (source_resources / "locale").glob("*.ini"):
                shutil.copy2(locale, resources / "locale")
            installer = "install_windows.ps1"
        else:
            bundle = stage / f"{name}.plugin"
            shutil.copytree(native, bundle, symlinks=True)
            binary = require_file(bundle / "Contents" / "MacOS" / name)
            resources = bundle / "Contents" / "Resources"
            require_file(resources / "engine.json")
            require_file(resources / "locale" / "en-US.ini")
            arch = target.removeprefix("macos-")
            for mach_o in (binary, worker / worker_name):
                actual = subprocess.check_output(["lipo", "-archs", mach_o], text=True).strip()
                if actual != arch:
                    raise ValueError(f"{mach_o}: expected {arch}, got {actual}")
            installer = "install_macos.sh"

        shutil.copytree(worker, resources / "worker", symlinks=not is_windows)
        if not is_windows:
            # PyInstaller already signs its Mach-O files. Sign the outer plug-in
            # again after adding resources so the signature seals the final bundle.
            subprocess.run(["codesign", "--force", "--sign", "-", bundle], check=True)
            subprocess.run(["codesign", "--verify", "--deep", "--strict", bundle], check=True)

        shutil.copy2(ROOT / "scripts" / installer, stage)
        shutil.copy2(ROOT / "docs" / "INSTALL.md", stage)
        for notice in ("LICENSE", "THIRD_PARTY.md"):
            shutil.copy2(ROOT / notice, stage)
        shutil.copy2(
            ROOT / "backend" / "gamesub" / "vendor" / "LICENSE-audfprint",
            stage / "LICENSE-audfprint",
        )

        staged_zip = Path(temp) / archive.name
        if is_windows:
            with ZipFile(staged_zip, mode="w", compression=ZIP_DEFLATED) as zf:
                for entry in sorted(stage.rglob("*")):
                    if entry.is_file():
                        zf.write(entry, entry.relative_to(stage))
        else:
            # Preserve the worker's execute bit and relative framework symlinks.
            subprocess.run(["ditto", "-c", "-k", "--norsrc", stage, staged_zip], check=True)
        staged_zip.replace(archive)
    return archive


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native", type=Path, required=True, help="Installed plugin folder or macOS bundle")
    parser.add_argument("--worker", type=Path, default=ROOT / "dist" / "worker" / WORKER)
    parser.add_argument("--output", type=Path, default=ROOT / "dist" / "packages")
    parser.add_argument("--target", choices=("windows-x64", "macos-arm64", "macos-x86_64"), required=True)
    args = parser.parse_args()
    print(package(args.native, args.worker, args.output, args.target))


if __name__ == "__main__":
    main()
