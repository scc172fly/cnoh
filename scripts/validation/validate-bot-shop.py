"""Run real NoH shopping integration checks through native CFG commands/logs."""
from pathlib import Path
import argparse
import collections
from hashlib import sha256
import json
import re
import subprocess
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT / 'Heroes of Newerth/game/scripts'
LOG = Path.home() / 'Documents/Heroes of Newerth/cnoh-bot-shop-validation/game/console.log'
OUT = ROOT / '.local/logs'
OUT.mkdir(parents=True,exist_ok=True)
REQUEST = SCRIPTS / 'cnoh-bot-shop-request.cfg'
TOKEN = uuid.uuid4().hex[:10]
PREFIX = 'SHOP_TEST_' + TOKEN
ROSTER_ITEMS = {
    'Electrician': {'Item_Shield2', 'Item_LifeSteal5', 'Item_Pierce'},
    'Chronos': {'Item_Critical1', 'Item_StrengthAgility', 'Item_Pierce'},
    'Defiler': {'Item_Weapon1', 'Item_Silence', 'Item_Morph'},
}
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--roster-hero', metavar='HERO', choices=tuple(ROSTER_ITEMS),
                    help='validate the mid- and late-game purchases of a representative roster hero')
parser.add_argument('--volume', type=int, default=15, metavar='PERCENT')
parser.add_argument('--label')
args = parser.parse_args()
if not 0 <= args.volume <= 100:
    parser.error('volume must be between 0 and 100')
if args.label and not re.fullmatch(r'[a-zA-Z0-9_-]+', args.label):
    parser.error('label may only contain letters, digits, underscores and hyphens')
hero = args.roster_hero or 'Pyromancer'
label = args.label or (f'bot-shop-{hero.lower()}-runtime' if args.roster_hero else 'bot-shop-runtime')
report = {'source': 'honteam/bots Community 566be1a8', 'hero': hero,
          'volume_percent': args.volume, 'server_sha256': sha256((SCRIPTS/'server.dll').read_bytes()).hexdigest(),
          'checks': {}, 'snapshots': {}}

def read_log():
    if not LOG.exists():
        return ''
    b = LOG.read_bytes()
    # Native console writes incrementally; parse completed log lines only.
    text = b.decode('utf-16' if b[:2] == b'\xff\xfe' else 'utf-8', errors='replace')
    return text[:text.rfind('\n')+1]

def request(commands, name):
    key = '_shop_' + TOKEN + '_' + name
    data = f'If #{key}# Goto done\nSet {key} true\n' + commands + f'\nEcho {PREFIX}_{name}\nFlushLogs\n@done\n'
    tmp = REQUEST.with_suffix('.tmp')
    tmp.write_text(data, encoding='utf-8')
    tmp.replace(REQUEST)

def latest(text):
    lines = text.splitlines()
    found = [i for i, line in enumerate(lines) if line.startswith('LocalBot: client=30 ')]
    if not found:
        return {}, []
    i = found[-1]
    state = dict(re.findall(r'(\w+)=([^ ]+)', lines[i]))
    items = []
    for line in lines[i+1:]:
        if line.startswith('LocalBot:'):
            break
        if line.startswith('LocalBotInventory: client=30 '):
            items.append(dict(re.findall(r'(\w+)=([^ ]+)', line)))
    return state, items

def wait_for(label, predicate, timeout=180):
    end = time.monotonic() + timeout
    next_update = 0
    while time.monotonic() < end:
        text = read_log()
        if PREFIX + '_SESSION' in text and predicate(text):
            print('PASS', label, flush=True)
            return text
        if time.monotonic() >= next_update:
            print('Waiting:', label, latest(text)[0], flush=True)
            next_update = time.monotonic() + 30
        time.sleep(1)
    raise AssertionError('Timeout: ' + label + '\n' + str(latest(read_log())))

def check(name, value):
    report['checks'][name] = bool(value)
    if not value:
        raise AssertionError(name)

def save(name, text):
    state, items = latest(text)
    report['snapshots'][name] = {'state': state, 'items': items}
    prefix = f'bot-shop-{hero.lower()}' if args.roster_hero else 'bot-shop'
    (OUT / f'{prefix}-{name}.log').write_text(text, encoding='utf-8')
    return state, items


def run_roster_shop_checks():
    text = wait_for('leave the fountain after assembling lane items',
        lambda t: latest(t)[0].get('hero') == f'Hero_{hero}' and
        int(latest(t)[0].get('shop_goal', 0)) >= 6 and latest(t)[0].get('stash_access') == '0')
    initial, items = save('initial', text)
    lane_items = {'Item_Steamboots', 'Item_PowerSupply'}
    check('lane_upgrades_assembled', lane_items <= {item['item'] for item in items if item['recipe'] == '0'})
    request('GiveGold 30 40000\nLocalBotStatus', 'fund')
    wait_for('fund the next equipment purchase while the hero is away', lambda t: PREFIX+'_fund' in t)
    time.sleep(3)
    funded, _ = save('funded-away', read_log())
    check('cannot_buy_equipment_from_the_lane',
          funded['purchases'] == initial['purchases'] and int(funded['gold']) > 40000 and
          funded['stash_access'] == '0')
    request('Set host_timeScale 3', 'equipment_return')
    text = wait_for('return, buy the full build and go back to the lane',
        lambda t: int(latest(t)[0].get('shop_goal', 0)) == 9 and latest(t)[0].get('stash_access') == '0',
        timeout=240)
    final, items = save('complete', text)
    carried = {item['item'] for item in items if int(item['slot']) <= 33 and item['recipe'] == '0'}
    expected = lane_items | ROSTER_ITEMS[hero]
    if hero == 'Defiler':
        expected.remove('Item_Weapon1')
    check('equips_the_role_build', expected <= carried)
    check('spent_gold_through_normal_shops', int(final['gold_spent']) > int(initial['gold_spent']) + 3000 and
          int(final['gold_returns']) > 0)

cfg = SCRIPTS / 'cnoh-bot-shop-validation.cfg'
cfg.write_text(f'''Sleep 4000
Echo {PREFIX}_SESSION
Set sv_localHeroBot true
Set sv_localHeroBotHero Hero_{hero}
StartGame practice "LocalBotShopValidation" "map:caldavar mode:normal teamsize:1 spectators:0 referees:0 cheats:true"
Set sv_localHeroBotTests true
LocalBotItemTest 30 log
Set sv_localHeroBotTests false
Echo {PREFIX}_SESSION
Set sv_preMatchTime 5000
Set sv_heroSelectTime 10000
@poll
LocalBotPlay Hero_Hammerstorm
LocalBotStatus
FlushLogs
Exec /scripts/cnoh-bot-shop-request.cfg
Sleep 750
Goto poll
''', encoding='utf-8')
REQUEST.write_text('')
result = subprocess.run(['powershell.exe', '-NoProfile', '-File', str(ROOT/'scripts/windows/start-validation.ps1'),
                         '-Profile', 'cnoh-bot-shop-validation', '-VolumePercent', str(args.volume)],
                        capture_output=True, text=True)
if result.returncode:
    raise RuntimeError(result.stdout + result.stderr)
print(result.stdout.strip(), flush=True)
try:
    if args.roster_hero:
        run_roster_shop_checks()
        report['passed'] = True
        raise SystemExit(0)
    text = wait_for('starting and lane purchases, then leave base without enough gold',
        lambda t: latest(t)[0].get('shop_goal') == '9' and latest(t)[0].get('stash_access') == '0',
        timeout=360)
    state, items = save('initial', text)
    check('no_gold_does_not_camp', 'shop_status=no_gold' in text and state['mode'] == 'advance')
    check('normal_deduction', int(state['gold_spent']) == 2771 and int(state['purchases']) == 13)
    check('lane_upgrades_assembled', {'Item_PowerSupply', 'Item_Steamboots'} <= {x['item'] for x in items}
          and not any(x['recipe'] != '0' for x in items))
    initial_purchases = state['purchases']
    request('GiveGold 30 40000\nLocalBotStatus', 'fund')
    wait_for('fund away from base', lambda t: PREFIX+'_fund' in t)
    time.sleep(4)
    text = read_log()
    state, _ = save('funded-away', text)
    check('no_remote_shopping_on_lane', state['purchases'] == initial_purchases and int(state['gold']) > 40000 and state['stash_access'] == '0')
    request('Set host_timeScale 3', 'natural_equipment_return')
    purchase = 'stage=late bought=Item_Beastheart'
    text = wait_for('buy at the secret shop after returning for equipment',
        lambda t: 'completed_return reason=equipment' in t and purchase in t, timeout=240)
    state, _ = save('first-secret-purchase', text)
    first_trip = text[:text.index(purchase)]
    check('fountain_return_does_not_restart_secret_trip',
        int(state['gold_returns']) >= 1 and state['respawns'] == '0'
        and first_trip.count('travel_store item=Item_Beastheart') == 1)
    request('Kill ' + state['hero_index'], 'respawn')
    text = wait_for('resume on respawn and finish all four Lua stages',
        lambda t: latest(t)[0].get('shop_goal') == '18'
        and int(latest(t)[0].get('respawns', '0')) >= 1, timeout=240)
    text = wait_for('organize final six carried items and resume lane',
        lambda t: latest(t)[0].get('shop_goal') == '18' and latest(t)[0].get('stash_access') == '0', timeout=90)
    state, items = save('complete', text)
    check('resume_queue_after_death', int(state['respawns']) >= 1 and state['shop_goal'] == '18')
    expected = {'Item_Steamboots', 'Item_PortalKey', 'Item_Silence', 'Item_BehemothsHeart', 'Item_PowerSupply', 'Item_Morph'}
    check('final_backpack', {x['item'] for x in items if int(x['slot']) <= 33} == expected)
    check('no_unassembled_paper', all(x['recipe'] == '0' for x in items))
    purchases = [(stage or 'supply', item, cost, gold) for stage, item, cost, gold in re.findall(r'LocalBot(?:Shop: client=30 stage=(\w+) bought=|SupplyBuy: client=30 item=)(\w+) cost=(\d+) gold=(\d+)', text)]
    counts = collections.Counter(p[1] for p in purchases)
    check('reuse_battery_and_duplicate_totems', counts['Item_ManaBattery'] == 1 and counts['Item_MinorTotem'] == 2)
    check('reuse_boots_and_cheapest_recipe_variant', counts['Item_Marchers'] == 1 and not counts['Item_BlessedArmband'] and not counts['Item_Fleetfeet'])
    check('zero_cost_manual_recipe', any(p[1] == 'Item_Steamboots' and p[2] == '0' for p in purchases))
    check('auto_recipes_not_bought_directly', not counts['Item_Weapon1'] and not counts['Item_Silence'])
    check('confluence_consumed_by_morph', counts['Item_Confluence'] == 1 and not any(x['item'] == 'Item_Confluence' for x in items))
    check('purchase_ledger', len(purchases) == int(state['purchases']) and sum(int(p[2]) for p in purchases) == int(state['gold_spent']))
    check('secret_store_uses_travel_and_return', 'travel_store item=Item_Beastheart' in text and 'returned_from_store' in text and counts['Item_AxeOfTheMalphai'] == 1)
    report['purchase_counts'] = dict(counts)
    report['purchase_ledger'] = purchases
    previous_count = state['purchases']
    previous_respawns = int(state['respawns'])
    request('Kill ' + state['hero_index'], 'second_death')
    text = wait_for('completed build survives another death without rebuying',
        lambda t: int(latest(t)[0].get('respawns', '0')) > previous_respawns and latest(t)[0].get('stash_access') == '0', timeout=120)
    state, _ = save('final', text)
    check('no_early_item_repurchase_after_respawn', state['shop_goal'] == '18' and state['purchases'] == previous_count)
    report['passed'] = True
except Exception as exc:
    report['passed'] = False
    report['error'] = str(exc)
    raise
finally:
    (OUT/f'{label}-validation.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    (OUT/f'{label}-final.log').write_text(read_log(), encoding='utf-8')
    request('Set host_timeScale 1\nQuit', 'quit')
    print('Report:', OUT/f'{label}-validation.json', flush=True)
