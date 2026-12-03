"""Fixtures shared by the worker subprocess smoke and the native OBS harness."""

from pathlib import Path
from shutil import copyfile
from tempfile import TemporaryDirectory

import numpy as np
import soundfile as sf

from backend.gamesub.config import Config
from backend.gamesub.fingerprint import Library


ROOT = Path(__file__).resolve().parents[2]
RATE = 16000
PCM_NAME = 'radio-noisy-16k-mono.f32le'
DB_NAME = 'Radio_library_CHT.sqlite'
CUES = [(0, 3.1, 'Live from the station.', '電台現場。', 'DJ'),
        (3.1, 6.5, 'English-only fallback.', '', None)]


def _synthesize(seed):
    rng = np.random.default_rng(seed)
    signal = np.zeros(8 * RATE, dtype=np.float32)
    for _ in range(165):
        start = int(rng.uniform(0, 7.7) * RATE)
        t = np.arange(round(RATE * rng.uniform(.045, .25)))/RATE
        f = rng.uniform(160, 2300)
        signal[start:start+len(t)] += np.hanning(len(t))*np.sin(
            2*np.pi*(f*t + rng.uniform(-900, 900)*t*t))
    return signal * (.6 / np.max(abs(signal)))


def write_fixture(folder):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    db, pcm, config = (folder / name for name in (DB_NAME, PCM_NAME, 'engine.json'))
    for path in (db, pcm, config):
        if path.exists() or path.is_symlink():
            raise FileExistsError(path)

    reference = _synthesize(812)
    with TemporaryDirectory() as temp:
        wav = Path(temp) / 'reference.wav'
        sf.write(wav, reference, RATE, subtype='FLOAT')
        library = Library(db, Config())
        try:
            library.add(wav, 'station', 'Local test station', {'categories': ['talk']})
            n = library.by_id['station']
            with library.db:
                library.db.executemany('INSERT INTO cue VALUES (?,?,?,?,?,?)', [(n, *cue) for cue in CUES])
        finally:
            library.db.close()

    # A distinct, weaker foreground signal plus broadband noise.
    rng = np.random.default_rng(522)
    mixture = reference + .45*_synthesize(536) + rng.normal(0, .015, reference.size)
    np.asarray(mixture, dtype='<f4').tofile(pcm)
    copyfile(ROOT / 'backend' / 'engine.json', config)
    return db, pcm, config
