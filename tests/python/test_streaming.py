"""Replay noisy, deterministic 16 kHz audio through the real worker process."""

import json
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import threading
import time
import unittest

import numpy as np

from stream_fixture import RATE, ROOT, write_fixture

HEADER = struct.Struct('<4sIQqII')
BLOCK = 800
EPOCH = 7
# Offset the test host clock by hours to exercise synchronization even on machines
# where the system and Python monotonic clocks normally share the same epoch.
CLOCK_DELTA = 41_000_000_000


def frame(kind, time_us=0, payload=b''):
    return HEADER.pack(b'VASR', kind, EPOCH, time_us, len(payload), 0) + payload


def host_clock_us():
    return time.perf_counter_ns()//1000 + CLOCK_DELTA


class StreamingTest(unittest.TestCase):
    def test_noisy_pcm_matches_bilingual_and_english_only_cues(self):
        with TemporaryDirectory(prefix='OBS 字幕 # ') as tmp:
            folder = Path(tmp)
            db, raw, config = write_fixture(folder)
            original = db.read_bytes()
            pcm = np.fromfile(raw, dtype='<f4')
            executable = os.environ.get('RADIOSUB_TEST_WORKER')
            command = [executable] if executable else [sys.executable, str(ROOT / 'backend' / 'worker.py')]
            command += ['--db', str(folder), '--config', str(config), '--language', 'zh-TW']
            events = []
            ready = threading.Event()
            with subprocess.Popen(command, cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, env=dict(os.environ, GAMESUB_OBS_PORT='0')) as child:
                def read():
                    for line in child.stdout:
                        event = json.loads(line)
                        events.append(event)
                        if event['event'] in ('ready', 'error'):
                            ready.set()
                    ready.set()

                reader = threading.Thread(target=read, daemon=True)
                reader.start()
                sent = 0
                try:
                    self.assertTrue(ready.wait(90), events)
                    self.assertEqual(events[:1], [{'event': 'ready'}])
                    origin = host_clock_us()
                    child.stdin.write(frame(1, payload=json.dumps({'host_clock_us': origin}).encode()))
                    child.stdin.flush()
                    for start in range(0, int(4.35 * RATE), BLOCK):
                        playout = origin + start * 1_000_000 // RATE
                        # Send slightly ahead, as an OBS source can, to let the
                        # worker exercise its scheduled window readiness check.
                        time.sleep(max(0, (playout - host_clock_us() - 100_000)/1_000_000))
                        payload = pcm[start:start+BLOCK].tobytes()
                        child.stdin.write(frame(3, playout, payload))
                        child.stdin.flush()
                        sent += len(payload)
                    time.sleep(.25)
                    child.stdin.write(frame(4))
                    child.stdin.flush()
                    self.assertEqual(child.wait(timeout=12), 0, events)
                finally:
                    if child.poll() is None:
                        child.kill()
                        child.wait(timeout=12)
                    reader.join(5)
            self.assertFalse([event for event in events if event['event'] == 'error'], events)
            self.assertEqual(sum(e['bytes'] for e in events if e['event'] == 'credit'), sent)
            captions = [e for e in events if e['event'] == 'caption' and e['source']]
            self.assertEqual(list(dict.fromkeys(e['source'] for e in captions)),
                             ['Live from the station.', 'English-only fallback.'])
            for caption in captions:
                self.assertEqual((caption['audio_id'], caption['source_kind'], caption['epoch']),
                                 ('station', 'radio', EPOCH))
                self.assertAlmostEqual((caption['valid_until_us']-origin)/1_000_000,
                                       caption['cue_end_seconds'], delta=.11)
                self.assertGreater(caption['playout_us'], origin)
            self.assertEqual((captions[0]['translation'], captions[0]['speaker']), ('電台現場。', 'DJ'))
            self.assertEqual(captions[-1]['translation'], '')
            self.assertEqual((events[-1]['reason'], events[-1]['source']), ('quit', ''))
            self.assertEqual(db.read_bytes(), original)
            self.assertEqual(list(folder.glob('*.sqlite-*')), [])


if __name__ == '__main__':
    unittest.main()
