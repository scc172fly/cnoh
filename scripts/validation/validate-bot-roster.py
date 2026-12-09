"""Run the native short checks for every bundled hero and write one report."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import time
import uuid
from control_heroes import CORE_ABILITIES, DEDICATED_HEROES, bundled_heroes


ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / '.local/logs'
HERO_ASSETS = ROOT / 'Heroes of Newerth/game/heroes'
VALIDATOR = Path(__file__).with_name('validate-bot-danger.py')
SUITES = (
    ('shared', ['--all-core']),
    ('Pyromancer', []),
    ('Hammerstorm', ['--melee']),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--volume', type=int, default=15, metavar='PERCENT')
    parser.add_argument('--label', default='bot-roster-danger-runtime')
    args = parser.parse_args()
    if not 0 <= args.volume <= 100:
        parser.error('volume must be between 0 and 100')
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', args.label):
        parser.error('label may only contain letters, digits, underscores and hyphens')
    expected = {*CORE_ABILITIES, *DEDICATED_HEROES}
    actual = bundled_heroes(HERO_ASSETS)
    missing = sorted(actual - expected)
    unbundled = sorted(expected - actual)
    if missing or unbundled:
        parser.exit(1, f'Test roster differs from hero assets. Heroes missing checks {missing}. '
                       f'Checks missing hero assets {unbundled}.\n')

    OUT.mkdir(parents=True, exist_ok=True)
    token = uuid.uuid4().hex[:8]
    started = time.monotonic()
    heroes = {}
    suites = {}
    hashes = set()
    for name, mode in SUITES:
        label = f'{args.label}-{token}-{name.lower()}'
        result = subprocess.run([sys.executable, '-X', 'utf8', str(VALIDATOR), *mode,
                                 '--volume', str(args.volume), '--label', label])
        path = OUT / f'{label}-validation.json'
        report = json.loads(path.read_text(encoding='utf-8')) if path.exists() else {}
        if server_hash := report.get('server_sha256'):
            hashes.add(server_hash)
        suites[name] = {'passed': result.returncode == 0 and bool(server_hash) and
                                  report.get('passed', False) and report.get('volume_percent') == args.volume,
                        'exit_code': result.returncode, 'report': path.name if report else None}
        results = report.get('heroes', {}) if name == 'shared' else {name: report}
        heroes.update({hero: {'passed': status.get('passed', False), 'checks': len(status.get('checks', {}))}
                       for hero, status in results.items()})

    passed = (len(hashes) == 1 and expected == heroes.keys() and
              all(suite['passed'] for suite in suites.values()) and all(hero['passed'] for hero in heroes.values()))
    summary = {'passed': passed, 'volume_percent': args.volume, 'server_hashes': sorted(hashes),
               'hero_count': len(heroes), 'total_checks': sum(hero['checks'] for hero in heroes.values()),
               'wall_seconds': round(time.monotonic() - started, 2), 'suites': suites, 'heroes': heroes}
    path = OUT / f'{args.label}-validation.json'
    path.write_text(json.dumps(summary, indent=2), encoding='utf-8')
    print(f'Roster report: {path}', flush=True)
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
