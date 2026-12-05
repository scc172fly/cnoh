"""Observe real item casts/effects in an opt-in native NoH practice arena."""
from pathlib import Path
import json
import math
import re
import subprocess
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT / 'Heroes of Newerth/game/scripts'
OUT = ROOT / '.local/logs'
OUT.mkdir(parents=True,exist_ok=True)
LOG = Path.home() / 'Documents/Heroes of Newerth/cnoh-bot-items-validation/game/console.log'
REQUEST = SCRIPTS / 'cnoh-bot-items-request.cfg'
TOKEN = 'ITEM_TEST_' + uuid.uuid4().hex[:10]
report = {'reference': 'honteam/Heroes-of-Newerth-Bots Community 566be1a8', 'checks': {}, 'cases': {}}

def read():
    if not LOG.exists(): return ''
    b = LOG.read_bytes()
    # Native console writes incrementally; parse completed log lines only.
    text = b.decode('utf-16' if b[:2] == b'\xff\xfe' else 'utf-8', errors='replace')
    return text[:text.rfind('\n')+1]

def fields(line):
    return {m[0]: m[1].strip() for m in re.findall(r'(\w+)=([^=]*?)(?= \w+=|$)', line)}

def records(text, prefix):
    return [fields(x) for x in text.splitlines() if x.startswith(prefix)]

def last(text, prefix):
    values = records(text, prefix)
    return values[-1] if values else {}

def request(commands, key):
    key = '_item_' + TOKEN + '_' + key
    data = f'If #{key}# Goto done\nSet {key} true\n' + commands + '\nFlushLogs\n@done\n'
    tmp = REQUEST.with_suffix('.tmp'); tmp.write_text(data); tmp.replace(REQUEST)

def wait(label, predicate, timeout=120):
    until = time.monotonic() + timeout
    next_update = 0
    while time.monotonic() < until:
        s = read()
        if TOKEN in s and predicate(s): return s
        if time.monotonic() > next_update:
            print('Waiting:', label, last(s, 'LocalBot: client=30 '), flush=True)
            next_update = time.monotonic() + 30
        time.sleep(.1)
    raise AssertionError('Timeout: ' + label + '\n' + read()[-9000:])

def check(name, value):
    report['checks'][name] = bool(value)
    print(('PASS ' if value else 'FAIL ') + name, flush=True)
    if not value: raise AssertionError(name)

def case(name, duration=1.2, expect=None):
    commands = 'LocalBotItemTest 30 ' + name
    if name == 'hex':
        commands += '\nSet cg_lockCameraGame true\nSet cg_altLockCamera false\nSet host_screenshotFormat png\nSleep 350\nAction Screenshot'
    request(commands, name)
    marker = 'LocalBotItemTest: case=' + name + ' '
    wait(name, lambda s: marker in s)
    if expect:
        wait(name + ' executes ' + expect, lambda s: any(x.get('success') == '1' and x.get('reason') == expect
             for x in records(s[s.rfind(marker):], 'LocalBotItem: ')), timeout=5)
    time.sleep(duration)
    s = read(); section = s[s.rfind(marker):]
    report['cases'][name] = {
        'fixture': last(section, 'LocalBotItemTest: '),
        'events': records(section, 'LocalBotItem: '),
        'orders': records(section, 'LocalBotItemOrder: '),
        'state': last(section, 'LocalBot: client=30 '),
        'probe': last(section, 'LocalBotItemProbe: '),
        'inventory': records(section[section.rfind('LocalBot: client=30 '):], 'LocalBotInventory: '),
    }
    (OUT / ('bot-items-' + name + '.log')).write_text(section, encoding='utf-8')
    return report['cases'][name]

def event(c, reason):
    return next(x for x in c['events'] if x.get('success') == '1' and x.get('reason') == reason)

def vec(s): return [float(x) for x in s.split()[:2]]
def dist(a, b): return math.dist(vec(a), vec(b))

cfg = SCRIPTS / 'cnoh-bot-items-validation.cfg'
cfg.write_text(f'''Sleep 4000
Echo {TOKEN}
Set sv_localHeroBot true
StartGame practice "LocalBotItemsValidation" "map:caldavar mode:normal teamsize:1 spectators:0 referees:0 cheats:true"
Set sv_localHeroBotTests true
LocalBotItemTest 30 log
Echo {TOKEN}
Set sv_preMatchTime 5000
Set sv_heroSelectTime 10000
@poll
LocalBotPlay Hero_Hammerstorm
LocalBotStatus
LocalGameStatus
FlushLogs
Exec /scripts/cnoh-bot-items-request.cfg
Sleep 200
Goto poll
''')
REQUEST.write_text('')
launcher = ROOT/'scripts/windows/start-validation.ps1'
proc = subprocess.run(['powershell.exe','-NoProfile','-File',str(launcher),'-Profile','cnoh-bot-items-validation'],capture_output=True,text=True)
if proc.returncode: raise RuntimeError(proc.stdout + proc.stderr)
print(proc.stdout.strip(), flush=True)
try:
    wait('normal starting/lane shop still completes', lambda s: last(s, 'LocalBot: client=30 ').get('shop_goal') == '9'
         and last(s, 'LocalBot: client=30 ').get('stash_access') == '0', timeout=180)
    check('normal_starting_shop_regression', True)
    c = case('invisible', duration=1.0)
    check('invisibility_fixture_is_hidden', c['probe'].get('visible') == '0' and c['probe'].get('target_stealth') == '1')
    check('guard_invisible', not c['events'] and not c['orders'] and c['state']['item_uses'] == '0')
    c = case('hex', expect='hex')
    e = event(c, 'hex')
    check('hex_real_state_mana_cooldown', e['target_hex'] == '1' and 90 < float(e['mana_before'])-float(e['mana']) <= 101 and int(e['cooldown']) > 33000)
    check('hex_no_repeat_during_cooldown', c['state']['hexes'] == '1')
    c = case('silence', expect='silence'); e = event(c, 'silence')
    check('silence_real_state_and_cooldown', e['target_silenced'] == '1' and int(e['cooldown']) > 23000)
    c = case('chain', duration=4.2, expect='hex')
    h, s = event(c, 'hex'), event(c, 'silence')
    check('hex_then_silence_without_overlap', int(s['time'])-int(h['time']) >= 3300 and s['target_hex'] == '0')
    c = case('retreat_hex', expect='retreat_hex')
    check('retreat_controls_pursuer', event(c, 'retreat_hex')['target_hex'] == '1')
    c = case('blink_engage', duration=.4, expect='blink_engage'); e = event(c, 'blink_engage')
    check('blink_real_displacement_and_range', 200 <= float(e['moved']) <= 1201 and int(e['cooldown']) > 12000)
    check('blink_reserves_mana_for_followup', 65 < float(e['mana_before'])-float(e['mana']) <= 76)
    check('blink_keeps_distance_from_melee', 460 < dist(e['pos'], c['fixture']['target_pos']) < 560)
    c = case('blink_healthy_melee', duration=.7)
    check('keep_blink_for_escape_against_healthy_melee', not c['orders'] and not c['events'])
    c = case('blink_escape', duration=.4, expect='blink_escape'); e = event(c, 'blink_escape')
    home = '14128.0430 13206.9512'
    check('escape_blink_toward_own_fountain', dist(e['pos'], home) < dist(e['origin'], home)-200)
    c = case('damage_lock', duration=1.2)
    check('damage_really_locks_blink', not c['events'] and any(x['item'] == 'Item_PortalKey' and int(x['cooldown']) > 0 for x in c['inventory']))
    marker = 'LocalBotItemTest: case=damage_lock '
    wait('blink becomes usable after damage lock', lambda s: any(x.get('success') == '1' and x.get('reason') == 'blink_escape'
         for x in records(s[s.rfind(marker):], 'LocalBotItem: ')), timeout=5)
    check('blink_resumes_after_damage_lock', True)
    for name in ['no_mana', 'cooldown', 'stash', 'recipe', 'stunned_self', 'perplexed_self', 'stunned_target', 'magic_immune', 'ally', 'illusion', 'out_of_range', 'close', 'battery_empty', 'battery_full']:
        c = case(name, duration=1.0)
        check('guard_' + name, not c['events'] and not c['orders'] and c['state']['item_uses'] == '0')
    c = case('unsafe_tower', duration=.7)
    check('no_blink_into_enemy_tower', not any(x.get('reason') == 'blink_engage' for x in c['orders']))
    c = case('channel', duration=.7)
    check('does_not_interrupt_existing_channel', c['probe'].get('channeling') == '1' and not c['orders'])
    for name in ['battery', 'mana_battery']:
        c = case(name, duration=.3, expect='restore'); e = event(c, 'restore')
        check(name + '_real_charge_consumption_and_heal', e['charges'] == '0' and float(e['health'])-float(e['health_before']) >= 74)
        check(name + '_real_mana_restore', float(e['mana'])-float(e['mana_before']) >= 74)
    camera = records(read(), 'LocalGame: ')
    camera = [x for x in camera if x.get('camera_lock') in ('true', '1') and x.get('hero_index') != '4294967295' and float(x.get('camera_error','-1')) >= 0]
    check('camera_tracks_hero_after_relocation', len(camera) > 5 and sum(float(x.get('camera_error', '99999')) < 100 for x in camera) >= len(camera) * .8)
    controls = last(read(), 'LocalInput: ')
    check('mouse_buttons_and_camera_keys', controls == {'left': 'CommanderPrimary', 'right': 'CommanderSecondary', 'space': 'Center', 'y': 'ToggleCvar'})
    report['camera_samples'] = camera
    report['input_bindings'] = controls
    check('no_rejected_casts_in_positive_cases', not any(e['success'] != '1' for c in report['cases'].values() for e in c['events']))
    report['passed'] = True
except Exception as exc:
    report['passed'] = False; report['error'] = str(exc)
    raise
finally:
    (OUT/'bot-items-runtime-validation.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    (OUT/'bot-items-runtime-final.log').write_text(read(), encoding='utf-8')
    request('Set sv_localHeroBotTests false\nQuit', 'quit')
    print('Report:', OUT/'bot-items-runtime-validation.json', flush=True)
