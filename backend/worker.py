"""Entry point for the OBS RadioSub worker."""

import argparse
from pathlib import Path

from gamesub.obs_worker import run


def main():
    parser = argparse.ArgumentParser(description=__doc__, prog='obs-radiosub-worker')
    parser.add_argument('--db', required=True, type=Path, help='SQLite library file or directory')
    parser.add_argument('--config', type=Path, help='Optional fingerprint engine JSON')
    parser.add_argument('--language', default='auto', choices=('auto', 'zh-CN', 'zh-TW'),
                        help='Preferred library when --db is a directory')
    args = parser.parse_args()
    return run(args.db, args.config, args.language)


if __name__ == '__main__':
    raise SystemExit(main())
