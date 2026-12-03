"""Build the native-platform OBS RadioSub worker and optionally replay a smoke fixture."""

import argparse
import os
from pathlib import Path
from shutil import copyfile
import subprocess
import sys
import sysconfig
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[1]
NAME = 'obs-radiosub-worker'


def python_license():
    stdlib = Path(sysconfig.get_path('stdlib'))
    for folder in (stdlib, stdlib.parent, Path(sys.base_prefix)):
        for name in ('LICENSE.txt', 'LICENSE'):
            path = folder / name
            if path.is_file():
                return path
    raise FileNotFoundError(f'CPython license not found under {sys.base_prefix}')


def build(distpath):
    with TemporaryDirectory(prefix='radiosub-pyinstaller-') as tmp:
        work = Path(tmp)
        copyfile(python_license(), work / 'LICENSE-CPython')
        subprocess.run([
            sys.executable, '-m', 'PyInstaller', '--noconfirm',
            '--onedir', '--name', NAME, '--distpath', str(distpath),
            '--workpath', str(work / 'build'), '--specpath', str(work),
            '--paths', str(ROOT / 'backend'),
            '--exclude-module', 'sounddevice', '--exclude-module', 'soundfile',
            '--copy-metadata', 'numpy', '--copy-metadata', 'scipy', '--copy-metadata', 'pyinstaller',
            '--add-data', f'{work / "LICENSE-CPython"}:licenses',
            '--add-data', f'{ROOT / "backend" / "NOTICE.md"}:licenses',
            '--add-data', f'{ROOT / "backend" / "LICENSE-Veyra"}:licenses',
            '--add-data', f'{ROOT / "backend" / "gamesub" / "vendor" / "LICENSE-audfprint"}:licenses',
            str(ROOT / 'backend' / 'worker.py'),
        ], cwd=ROOT, check=True)


def smoke(worker):
    subprocess.run(
        [sys.executable, '-m', 'unittest', 'discover', '-s', 'tests/python', '-p', 'test_streaming.py', '-v'],
        env=dict(os.environ, RADIOSUB_TEST_WORKER=str(worker.resolve(strict=True))),
        cwd=ROOT, check=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--distpath', type=Path, default=ROOT / 'dist' / 'worker')
    smoke_options = parser.add_mutually_exclusive_group()
    smoke_options.add_argument('--smoke', action='store_true', help='build, then run the streaming smoke test')
    smoke_options.add_argument('--smoke-only', action='store_true', help='test an already built executable')
    smoke_options.add_argument('--make-fixture', type=Path, metavar='DIRECTORY',
                               help='write the synthetic 16 kHz PCM and SQLite smoke-test inputs')
    parser.add_argument('--worker-exe', type=Path, help='test this executable (with --smoke-only)')
    args = parser.parse_args()
    if args.worker_exe is not None and not args.smoke_only:
        parser.error('--worker-exe requires --smoke-only')
    if args.make_fixture is not None:
        sys.path[:0] = [str(ROOT), str(ROOT / 'tests' / 'python')]
        from stream_fixture import write_fixture
        for path in write_fixture(args.make_fixture.resolve()):
            print(path)
        return
    distpath = args.distpath.resolve()
    exe_name = NAME + ('.exe' if sys.platform == 'win32' else '')
    worker = args.worker_exe or distpath / NAME / exe_name
    if not args.smoke_only:
        build(distpath)
        print(f'Worker: {worker}', flush=True)
    if args.smoke or args.smoke_only:
        smoke(worker)


if __name__ == '__main__':
    main()
