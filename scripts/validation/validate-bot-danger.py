"""Real-engine threat/retreat/anti-dive integration checks, without UI control."""
from pathlib import Path
import argparse
from hashlib import sha256
import json, math, re, subprocess, time, uuid
from control_heroes import (
    AIRBORNE_CONTROL_HEROES, CONTROL_EFFECTS, CORE_ABILITIES, DAMAGE_ABILITIES, DEDICATED_HEROES,
    MOVEMENT_CORE_HEROES, RANGED_CORE_HEROES, SPECIAL_ABILITIES, SUMMON_COUNTS, SUPPORT_ABILITIES, bundled_heroes,
)
from native_validation import read_log, read_log_chunk, write_game_request

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT/'Heroes of Newerth/game/scripts'
PROFILE = 'cnoh-bot-danger-validation'
LOG = Path.home()/'Documents/Heroes of Newerth'/PROFILE/'game/console.log'
REQUEST = SCRIPTS/'cnoh-bot-danger-request.cfg'
TOKEN = 'DANGER_'+uuid.uuid4().hex[:10]
OUT = ROOT/'.local/logs'
STARTUP_TIMEOUT = 12 * 60
OUT.mkdir(parents=True,exist_ok=True)
parser = argparse.ArgumentParser(description=__doc__)
hero_group = parser.add_mutually_exclusive_group()
hero_group.add_argument('--melee', action='store_true', help='check Hammerstorm attacking a tower with creep cover')
hero_group.add_argument('--control-hero', choices=tuple(CORE_ABILITIES), metavar='HERO',
                        help='check a hero using the primary skill and respecting towers')
hero_group.add_argument('--control-batch', nargs='+', choices=tuple(CORE_ABILITIES), metavar='HERO',
                        help='check several hero profiles in one private practice session')
hero_group.add_argument('--all-core', action='store_true',
                        help='check every shared-controller hero profile in one private practice session')
hero_group.add_argument('--siege-hero', metavar='HERO', choices=tuple(name for name in CORE_ABILITIES
                                                 if name not in ('Legionnaire', 'Pestilence')),
                        help='check how a shared-profile hero uses a short covered tower window')
hero_group.add_argument('--reentry', action='store_true',
                        help='check Armadon returning to lane against a higher-level Jereziah')
hero_group.add_argument('--neutral-retreat', action='store_true',
                        help='check how Chronos escapes a nearby attacking Kongor')
hero_group.add_argument('--wave-batch', nargs='+', metavar='HERO',
                        choices=('Admiral', 'Armadon', 'Bubbles', 'Centaur', 'Defiler', 'Electrician', 'Gladiator',
                                 'Sordit', 'Ursa'),
                        help='check the shared wave-clear policy in one practice session')
hero_group.add_argument('--buff-batch', nargs='+', metavar='HERO',
                        choices=('Maliken', 'Predator', 'Scar', 'Windrunner', 'WolfMan'),
                        help='check self buffs in close fights and covered sieges')
hero_group.add_argument('--last-hit-batch', nargs='+', metavar='HERO',
                        choices=('Behemoth', 'Predator', 'Scout', 'Soulstealer'),
                        help='check whether a nearby last hit takes priority over a healthy creep')
hero_group.add_argument('--farm-pressure-batch', nargs='+', metavar='HERO',
                        choices=('Sniper', 'Soulstealer', 'Vindicator'),
                        help='check last-hit priority beside a healthy opponent and attacks on a weakened one')
hero_group.add_argument('--stealth-escape-batch', nargs='+', metavar='HERO',
                        choices=('BountyHunter', 'PhantomLancer', 'Scout'),
                        help='check whether a defensive stealth ability breaks hero pursuit')
hero_group.add_argument('--mobility-escape-batch', nargs='+', metavar='HERO', choices=('Chronos', 'Javaras'),
                        help='check a native mobility ability escaping a pursuing hero')
hero_group.add_argument('--follow-up-batch', nargs='+', metavar='HERO',
                        choices=('Armadon', 'CorruptedDisciple', 'Hellbringer', 'PuppetMaster',
                                 'Shaman', 'Sordit', 'Voodoo', 'WitchSlayer'),
                        help='check targeted follow-up abilities and their guards')
hero_group.add_argument('--siege-support-batch', nargs='+', metavar='HERO',
                        choices=('Accursed', 'Jereziah', 'Shaman'),
                        help='check healing and shielding the allied creep that tanks the tower')
hero_group.add_argument('--pet-tower-batch', nargs='+', metavar='HERO', choices=('WolfMan', 'Yogi'),
                        help='check that summoned pets siege with cover and retreat from tower focus')
hero_group.add_argument('--recruit-batch', nargs='+', metavar='HERO', choices=('Ophelia', 'Tempest'),
                        help='check that recruited units join the lane and keep mana for the next control spell')
parser.add_argument('--volume', type=int, default=15, metavar='PERCENT')
parser.add_argument('--label', help='override the validation report label')
args = parser.parse_args()
if not 0 <= args.volume <= 100:
    parser.error('volume must be between 0 and 100')
if args.label and not re.fullmatch(r'[a-zA-Z0-9_-]+', args.label):
    parser.error('label may only contain letters, digits, underscores and hyphens')
if args.all_core:
    roster = bundled_heroes(SCRIPTS.parent/'heroes')
    covered = {*CORE_ABILITIES, *DEDICATED_HEROES}
    if roster != covered:
        parser.error(f'roster coverage mismatch: uncovered={sorted(roster-covered)}, unknown={sorted(covered-roster)}')
batch_heroes = (args.control_batch or args.wave_batch or args.buff_batch or args.last_hit_batch or args.farm_pressure_batch or
                args.stealth_escape_batch or args.mobility_escape_batch or args.follow_up_batch or args.siege_support_batch or
                args.pet_tower_batch or args.recruit_batch or ())
control_batch = sorted(CORE_ABILITIES) if args.all_core else list(dict.fromkeys(batch_heroes))
control_hero = control_batch[0] if control_batch else args.control_hero or args.siege_hero
if args.reentry:
    control_hero = 'Armadon'
if args.neutral_retreat:
    control_hero = 'Chronos'
if control_batch:
    name = ('wave' if args.wave_batch else 'buff' if args.buff_batch else 'last-hit' if args.last_hit_batch else
            'farm-pressure' if args.farm_pressure_batch else 'stealth-escape' if args.stealth_escape_batch else
            'mobility-escape' if args.mobility_escape_batch else 'follow-up' if args.follow_up_batch else
            'siege-support' if args.siege_support_batch else 'pet-tower' if args.pet_tower_batch else
            'recruit' if args.recruit_batch else 'control')
    default_label = f'bot-{name}-batch-danger-runtime'
elif control_hero:
    scenario = ('siege' if args.siege_hero else 'reentry' if args.reentry else
                'neutral-retreat' if args.neutral_retreat else 'danger')
    default_label = f'bot-{control_hero.lower()}-{scenario}-runtime'
else:
    default_label = 'bot-melee-danger-runtime' if args.melee else 'bot-danger-runtime'
result_name = args.label or default_label
hero = f'Hero_{control_hero}' if control_hero else (
    'Hero_Hammerstorm' if args.melee else 'Hero_Pyromancer')
player = 'Hero_Pyromancer' if 'Pestilence' in [control_hero, *control_batch] else ''
if args.reentry:
    player = 'Hero_Jereziah'
# Mummy's interrupts and Scar's out-and-back leap need faster samples.
status_interval = 75 if {'Mumra', 'Scar'}.intersection([control_hero, *control_batch]) else 150
report = {'reference':'honteam Community 566be1a8 RetreatFromThreat / core tower logic',
          'checks':{},'cases':{}}
current = ''
case_anchor = ''
request_count = 0
log_revision = None
log_text = ''
log_offset = 0
session_seen = False

def read():
    global log_revision, log_text, log_offset, session_seen
    try:
        info = LOG.stat()
    except FileNotFoundError:
        return ''
    revision = (info.st_size, info.st_mtime_ns)
    if revision == log_revision:
        return log_text
    if not session_seen or info.st_size < log_offset:
        text, log_offset = read_log_chunk(LOG)
        session_seen = TOKEN in text
        log_text = text if session_seen else ''
    else:
        text, log_offset = read_log_chunk(LOG, log_offset)
        log_text += text
    if case_anchor and (start := log_text.rfind(case_anchor)) > 0:
        log_text = log_text[start:]
    log_revision = revision
    return log_text
def fields(line): return {k:v.strip() for k,v in re.findall(r'(\w+)=([^=]*?)(?= \w+=|$)',line)}
def records(s,p): return [fields(x) for x in s.splitlines() if x.startswith(p)]
def last(s,p):
    index = s.rfind('\n' + p)
    if index < 0 and not s.startswith(p):
        return {}
    start = index + 1
    end = s.find('\n', start)
    return fields(s[start:] if end < 0 else s[start:end])
def section():
    s=read()
    if case_anchor:
        anchor=s.rfind(case_anchor)
        if anchor<0: return ''
        s=s[anchor:]
    marker='LocalBotDangerTest: case='+current+' '
    return s[s.rfind(marker):] if marker in s else ''
def request(commands,key):
    global request_count
    request_count += 1
    key=f'_danger_{TOKEN}_{request_count}_{key}'
    write_game_request(REQUEST, f'If #{key}# Goto done\nSet {key} true\n'+commands+'\nFlushLogs\n@done\n')
def wait(label,predicate,timeout=10):
    end=time.monotonic()+timeout;update=0
    while time.monotonic()<end:
        s=read()
        if session_seen and predicate(s): return s
        if time.monotonic()>update:
            print('Waiting:',label,last(s,'LocalBot: client=30 '),flush=True);update=time.monotonic()+30
        time.sleep(.12)
    raise AssertionError('Timeout: '+label+' '+str(last(section(),'LocalBot: client=30 ')))
def check(name,ok):
    report['checks'][name]=bool(ok);print(('PASS ' if ok else 'FAIL ')+name,flush=True)
    if not ok: raise AssertionError(name)
def snap():
    s=section()
    c={'fixture':last(s,'LocalBotDangerTest: '),'state':last(s,'LocalBot: client=30 '),
       'probe':last(s,'LocalBotDangerProbe: '),'target':last(s,'LocalBotItemProbe: '),
       'danger':records(s,'LocalBotDanger: '),'item_orders':records(s,'LocalBotItemOrder: '),
       'item_events':records(s,'LocalBotItem: '),
       'samples':records(s,'LocalBot: client=30 '),'probes':records(s,'LocalBotDangerProbe: ')}
    report['cases'][current]=c
    case_prefix = f'bot-{control_hero.lower()}-danger-' if control_hero else 'bot-danger-'
    (OUT/(case_prefix+current+'.log')).write_text(s,encoding='utf-8')
    return c
def setup(name,scale=1):
    global current, case_anchor
    current=name
    case_anchor=f'BotDangerCase_{TOKEN}_{request_count+1}'
    request(f'Echo {case_anchor}\nSet host_timeScale {scale}\nLocalBotDangerTest 30 {name}',name)
    wait(name,lambda s: bool(section()))
def elapsed(ms):
    f=last(section(),'LocalBotDangerTest: ');p=last(section(),'LocalBotDangerProbe: ')
    return f and p and int(p['time'])-int(f['time'])>=ms
def retreats():
    s=section()
    # The event may be flushed before the next status sample is printed.
    if int(last(s,'LocalBot: client=30 ').get('threat_retreats','0'))==0: return []
    return [x for x in records(s,'LocalBotDanger: ') if 'retreat' in x]
def vec(s): return [float(x) for x in s.split()[:2]]
def dist(a,b): return math.dist(vec(a),vec(b))

(SCRIPTS/'cnoh-bot-danger-validation.cfg').write_text(f'''Sleep 4000
Set sv_localHeroBot true
Set sv_localHeroBotHero {hero}
StartGame practice "BotDangerValidation" "map:caldavar mode:normal teamsize:1 spectators:0 referees:0 cheats:true"
Set sv_localHeroBotTests true
LocalBotItemTest 30 log
Echo {TOKEN}
Set sv_preMatchTime 5000
Set sv_heroSelectTime 10000
@poll
LocalBotPlay {player}
LocalBotStatus
FlushLogs
Exec /scripts/cnoh-bot-danger-request.cfg
Sleep {status_interval}
Goto poll
''')
REQUEST.write_text('')
launcher=ROOT/'scripts/windows/start-validation.ps1'
validation_started = time.monotonic()
server_sha256 = sha256((SCRIPTS/'server.dll').read_bytes()).hexdigest()
result=subprocess.run(['powershell.exe','-NoProfile','-File',str(launcher),'-Profile',PROFILE,
                       '-VolumePercent',str(args.volume)],capture_output=True,text=True)
if result.returncode: raise RuntimeError(result.stdout+result.stderr)
launch_pid = re.search(r'process ID: (\d+)', result.stdout)
if not launch_pid: raise RuntimeError(f'NoH launcher did not report its process ID: {result.stdout!r}')
print(result.stdout.strip(),flush=True)
def run_control_checks():
    setup('melee_control')
    fixture = last(section(), 'LocalBotDangerTest: ')
    target = fixture['target']
    attack_start = int(fixture['time'])
    if control_hero in SUPPORT_ABILITIES:
        wait('hero stats settle before applying the test injury', lambda s: elapsed(850))
        request('LocalBotDangerTest 30 apply_practice_injury', 'injure')
        wait('injured hero is ready for the support check', lambda s:
             last(section(), 'LocalBotDangerTestAction: ').get('action') == 'apply_practice_injury')
        injured_health = float(last(section(), 'LocalBotDangerTestAction: ')['health'])
        if control_hero in ('Accursed', 'Treant'):
            wait('the defensive shield is applied to the hero', lambda s:
                 any(row.get('self_primary_state') == '1'
                     for row in records(section(), 'LocalBotItemProbe: ')), timeout=12)
            check('primary_ability_applies_self_shield', True)
        else:
            wait('the primary spell restores health', lambda s:
                 int(last(section(), 'LocalBot: client=30 ').get('casts', 0)) > 0 and
                 float(last(section(), 'LocalBot: client=30 ').get('health', 0)) >
                     injured_health + 45, timeout=12)
            check('primary_ability_restores_own_health', True)
        controlled_health = float(last(section(), 'LocalBotItemProbe: ')['target_health'])
        request('LocalBotDangerTest 30 resume_practice_duel', 'resume_duel')
    elif control_hero in SPECIAL_ABILITIES:
        if control_hero == 'Javaras':
            wait('the approach spell moves the hero toward the target', lambda s:
                 int(last(section(), 'LocalBot: client=30 ').get('casts', 0)) > 0 and
                 any(dist(fixture['origin'], row['pos']) >= 200
                     for row in records(section(), 'LocalBotItemProbe: ')), timeout=12)
            check('primary_ability_closes_distance', True)
        elif control_hero in SUMMON_COUNTS:
            expected = SUMMON_COUNTS[control_hero]
            wait('all summoned pets attack the opponent', lambda s:
                 any(int(row.get('primary_pets', 0)) == expected and
                     int(row.get('pets_attacking', 0)) == expected
                     for row in records(section(), 'LocalBotItemProbe: ')), timeout=12)
            check('primary_ability_summons_pets_and_sends_them_to_attack', True)
        else:
            wait('the hero gains the primary buff', lambda s:
                 any(row.get('self_primary_state') == '1'
                     for row in records(section(), 'LocalBotItemProbe: ')), timeout=12)
            check('primary_ability_applies_buff', True)
        controlled_health = float(last(section(), 'LocalBotItemProbe: ')['target_health'])
    elif control_hero in DAMAGE_ABILITIES:
        wait('primary ability damages the enemy without basic attacks', lambda s:
             int(last(section(), 'LocalBot: client=30 ').get('casts', 0)) > 0 and
             last(section(), 'LocalBotItemProbe: ').get('disarmed') == '1' and
             float(last(section(), 'LocalBot: client=30 ').get('hero_damage', 0)) >
                 float(fixture['hero_damage']) + 1, timeout=12)
        check('primary_ability_damages_enemy_hero', True)
        if control_hero in ('Hiro', 'Valmont'):
            wait('chain movement finishes before checking attacks', lambda s:
                 elapsed(4800) and last(section(), 'LocalBotItemProbe: ').get('self_primary_state') == '0')
        controlled_health = float(last(section(), 'LocalBotItemProbe: ')['target_health'])
        request('LocalBotDangerTest 30 release_practice_disarm', 'release_disarm')
        wait('basic attacks are enabled again', lambda s:
             last(section(), 'LocalBotDangerTestAction: ').get('action') == 'release_practice_disarm')
        attack_start = int(last(section(), 'LocalBotDangerTestAction: ')['time'])
    else:
        effect = CONTROL_EFFECTS.get(control_hero, 'target_stunned')
        wait('control affects the opposing hero', lambda s:
             any(probe.get(effect) == '1' for probe in records(section(), 'LocalBotItemProbe: ')), timeout=12)
        controlled_health = next(float(probe['target_health'])
                                 for probe in records(section(), 'LocalBotItemProbe: ')
                                 if probe.get(effect) == '1')
        check('control_affects_enemy_hero', True)
    wait('hero follows the primary spell with attacks', lambda s:
         any(probe.get('attack_target') == target and int(probe['time']) >= attack_start
             for probe in records(section(), 'LocalBotDangerProbe: ')) and
         float(last(section(), 'LocalBotItemProbe: ').get('target_health', 'inf')) < controlled_health - 1,
         timeout=12)
    snap()
    check('control_is_followed_by_attacks', True)
    if control_hero in MOVEMENT_CORE_HEROES:
        check('primary_ability_moves_caster', any(
            dist(fixture['origin'], probe['pos']) >= 100
            for probe in records(section(), 'LocalBotItemProbe: ')))
    if control_hero in AIRBORNE_CONTROL_HEROES:
        ground_z = float(last(section(), 'LocalBotDangerTest: ')['target_pos'].split()[2])
        wait('target lands before repositioning the tower fixture', lambda s:
             last(section(), 'LocalBotItemProbe: ').get('target_stunned') == '0' and
             abs(float(last(section(), 'LocalBotItemProbe: ')['target_pos'].split()[2]) - ground_z) < 5)
    if control_hero == 'Zephyr':
        check('gust_pushes_the_opponent', any(dist(fixture['target_pos'], probe['target_pos']) >= 100
              for probe in records(section(), 'LocalBotItemProbe: ')))
        wait('gust finishes before changing the fixture', lambda s:
             last(section(), 'LocalBotItemProbe: ').get('target_immobilized') == '0')
    setup('tower_melee_control', 3)
    wait('protected hero observation', lambda s: elapsed(3500))
    c = snap()
    # Track issued orders and actual positioning. The native brain can still
    # acquire a target on its own from outside the tower's attack range.
    fixture_time = int(c['fixture']['time'])
    active = [probe for probe in c['probes']
              if int(probe['time']) >= fixture_time + 1500]
    check('hero_stays_out_of_enemy_tower', c['state']['casts'] == '0' and
          any(probe.get('visible') == '1' and float(probe['distance']) < 270
              for probe in records(section(), 'LocalBotItemProbe: ')) and
          any(probe.get('tower_visible') == '1' for probe in active) and
          all(float(probe['tower_distance']) >= float(probe['tower_range']) + 175 for probe in active) and
          (control_hero in RANGED_CORE_HEROES or
           all(probe['order_target'] != c['fixture']['target'] for probe in active)) and
          all(float(probe['tower_distance']) >= float(probe['tower_range'])
              for probe in c['probes']))
    if control_hero == 'Pestilence':
        setup('pestilence_wave')
        fixture = last(section(), 'LocalBotDangerTest: ')
        wait('Pestilence clears multiple creeps with the stun', lambda s:
             last(section(), 'LocalBot: client=30 ').get('casts') == '1' and
             int(last(section(), 'LocalBot: client=30 ').get('creep_kills', 0)) >=
                 int(fixture['creep_kills']) + 2, timeout=12)
        snap()
        check('pestilence_clears_a_wave_with_control', True)
        setup('pestilence_wave_reserve')
        wait('observe a wave with mana reserved', lambda s: elapsed(2000))
        check('pestilence_saves_last_stun_for_a_fight', snap()['state']['casts'] == '0')
        setup('tower_pestilence_siege', 2)
        fixture = last(section(), 'LocalBotDangerTest: ')
        wait('Pestilence damages a covered tower', lambda s:
             float(last(section(), 'LocalBot: client=30 ').get('building_damage', 0)) >
                 float(fixture['building_damage']), timeout=16)
        check('pestilence_uses_the_covered_tower_window', any(
            probe['attack_target'] == fixture['tower'] and probe['tower_covered'] == '1'
            for probe in snap()['probes']))
        request('LocalBotDangerTest 30 drop_cover', 'pestilence_cover_removed')
        wait('Pestilence backs off after cover falls', lambda s: bool(retreats()) and
             last(section(), 'LocalBotDangerProbe: ').get('attack_target') != fixture['tower'], timeout=12)
        check('pestilence_stops_sieging_without_cover', any(
            event.get('retreat', '').startswith('tower') for event in snap()['danger']))
        setup('pestilence_range')
        wait('observe distant Pyromancer', lambda s: elapsed(1400))
        c = snap()
        check('pestilence_farms_under_distant_pyromancer_pressure', c['state']['threat_retreats'] == '0' and
              any(row['threat_enemies'] == '1' and float(row['threat_ratio']) >= 1.20 for row in c['samples']))
        request('LocalBotDangerTest 30 pressure_close', 'pyromancer_closes')
        wait('Pestilence retreats from close Pyromancer', lambda s:
             any(event.get('retreat') == 'heroes' for event in retreats()))
        check('pestilence_retreats_when_pyromancer_closes', True)
        request('LocalBotDangerTest 30 pressure_back_off', 'pyromancer_backs_off')
        wait('Pestilence resumes with a recovery guard', lambda s:
             last(section(), 'LocalBot: client=30 ').get('threat_recoveries') == '1' and
             int(last(section(), 'LocalBotDangerProbe: ').get('ranged_guard_remaining', 0)) > 0)
        resumed = int(last(section(), 'LocalBotDangerProbe: ')['time'])
        wait('observe guarded return', lambda s:
             int(last(section(), 'LocalBotDangerProbe: ').get('time', 0)) >= resumed + 1800)
        c = snap()
        check('pestilence_resumes_without_rushing_back_into_pyromancer', c['state']['threat_retreats'] == '1' and
              c['probe']['attack_target'] != c['fixture']['target'])


def run_siege_checks():
    setup('tower_profile_siege', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    start_damage = float(fixture['building_damage'])
    wait('covered tower and nearby creep observed', lambda s: elapsed(2200))
    c = snap()
    check('hero_prioritizes_a_covered_tower', any(
        probe['attack_target'] == fixture['tower'] and probe['tower_covered'] == '1'
        for probe in c['probes']))
    wait('hero deals actual tower damage', lambda s:
         float(last(section(), 'LocalBot: client=30 ').get('building_damage', 0)) > start_damage, timeout=10)
    check('tower_takes_damage_before_any_creep_is_killed',
          snap()['state']['creep_kills'] == fixture['creep_kills'])
    request('LocalBotDangerTest 30 drop_cover', 'shared_cover_removed')

    def out_of_tower(_):
        log = section()
        action = last(log, 'LocalBotDangerTestAction: ')
        probe = last(log, 'LocalBotDangerProbe: ')
        return (action.get('action') == 'drop_cover' and probe and
                int(probe['time']) > int(action['time']) and probe['attack_target'] != fixture['tower'] and
                float(probe['tower_distance']) >= float(probe['tower_range']) + 175)

    wait('hero withdraws from the tower once cover drops', out_of_tower, timeout=12)
    check('hero_stops_sieging_without_cover', True)


def run_reentry_checks():
    setup('armadon_reentry')
    fixture = last(section(), 'LocalBotDangerTest: ')
    wait('level advantage is set before pressure starts', lambda s: elapsed(700))
    request('LocalBotDangerTest 30 reentry_close', 'close')
    wait('Armadon retreats from strong hero pressure', lambda s:
         any(event.get('retreat') == 'heroes' for event in retreats()))
    check('armadon_retreats_while_pressured', True)
    request('LocalBotDangerTest 30 reentry_far', 'far')
    wait('Armadon resumes once the pressure is gone', lambda s: 'resumed_lane' in section())
    previous_retreats = sum(event.get('retreat') == 'heroes' for event in retreats())
    request('LocalBotDangerTest 30 reentry_near', 'near')
    wait('Jereziah moves just inside normal pursuit range', lambda s:
         last(section(), 'LocalBotDangerTestAction: ').get('action') == 'reentry_near')
    near_time = int(last(section(), 'LocalBotDangerTestAction: ')['time'])
    wait('first moments after lane reentry are observed', lambda s:
         int(last(section(), 'LocalBotDangerProbe: ').get('time', 0)) >= near_time + 1400)
    c = snap()
    check('armadon_does_not_immediately_pursue_the_threat', all(
        probe['chase_target'] != fixture['target'] and probe['attack_target'] != fixture['target']
        for probe in c['probes'] if int(probe['time']) > near_time))
    check('armadon_does_not_retreat_again_from_a_distant_sighting',
          sum(event.get('retreat') == 'heroes' for event in c['danger']) == previous_retreats)
    request('LocalBotDangerTest 30 reentry_close', 'presses_again')
    wait('genuine close pressure still makes Armadon retreat', lambda s:
         sum(event.get('retreat') == 'heroes' for event in retreats()) > previous_retreats)
    check('armadon_still_retreats_from_close_pressure_during_reentry', True)


def run_neutral_retreat_checks():
    setup('neutral_retreat')
    fixture = last(section(), 'LocalBotDangerTest: ')
    origin = vec(fixture['origin'])
    camp = vec(fixture['target_pos'])
    away = [x - y for x, y in zip(origin, camp)]
    length = math.hypot(*away)

    def away_distance(position):
        return sum((x - y) * component for x, y, component in zip(vec(position), origin, away)) / length

    wait('the attacking neutral triggers a retreat', lambda s:
         any(event.get('retreat') == 'neutral_camp' for event in retreats()), timeout=8)
    check('attacking_kongor_triggers_a_tactical_retreat', True)
    wait('Chronos moves away from the camp', lambda s:
         any(row.get('mode') == 'evade_threat' and away_distance(row['pos']) > 180
             for row in records(section(), 'LocalBot: client=30 ')), timeout=8)
    c = snap()
    check('chronos_escapes_away_from_the_camp', int(c['state']['deaths']) == 0 and
          any(row.get('threat_reason') == 'neutral_camp' and away_distance(row['threat_goal']) > 200
              for row in c['samples']))


def run_wave_checks():
    cases = ['wave_sparse', 'wave_low_mana', 'wave_enemy']
    if control_hero in ('Admiral', 'Bubbles', 'Centaur', 'Gladiator', 'Ursa'):
        cases.append('wave_healthy')
    if control_hero in ('Admiral', 'Gladiator'):
        cases.extend(('wave_spread', 'wave_moving'))
    for name in cases:
        setup(name, 2)
        wait(name + ' is observed', lambda s: elapsed(1600))
        result = snap()
        if name == 'wave_enemy':
            check('enemy_hero_was_visible', int(result['state']['threat_enemies']) > 0)
        if name == 'wave_moving':
            start = vec(result['fixture']['target_pos'])
            end = vec(result['target']['target_pos'])
            check('wave_creep_was_moving', math.hypot(*(b - a for a, b in zip(start, end))) > 100)
        check(name + '_preserves_the_spell', result['state']['casts'] == '0')
    setup('wave_cluster', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    target_kills = int(fixture['creep_kills']) + int(fixture['wave_size'])
    wait('one spell clears the clustered wave', lambda s:
         int(last(section(), 'LocalBot: client=30 ').get('creep_kills', 0)) >= target_kills and
         int(last(section(), 'LocalBot: client=30 ').get('casts', 0)) == 1, timeout=12)
    check('one_spell_clears_the_clustered_wave', True)


def run_recruit_checks():
    for case in ('recruit_enemy', 'recruit_low_mana'):
        setup(case, 2)
        observe_ms = 2600 if case == 'recruit_enemy' else 1500
        wait(case + ' is observed', lambda _: elapsed(observe_ms))
        result = snap()
        if case == 'recruit_enemy':
            check('recruit_checks_visible_hero_pressure', int(result['state']['threat_enemies']) > 0)
        check(case + '_preserves_the_spell',
              result['state']['casts'] == '0' and result['target']['primary_pets'] == '0')

    setup('recruit_wave', 2)
    expected_pets = 3 if control_hero == 'Tempest' else 1
    wait('native recruits attack the second lane creep', lambda _:
         any(int(row.get('primary_pets', 0)) >= expected_pets and int(row.get('pets_attacking', 0)) > 0
             for row in records(section(), 'LocalBotItemProbe: ')), timeout=12)
    check('native_recruits_receive_lane_attack_orders', snap()['state']['casts'] == '1')


def run_buff_checks():
    setup('tower_buff', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    wait('hero buffs itself within the covered tower window', lambda s:
         last(section(), 'LocalBotItemProbe: ').get('self_attack_buff') == '1', timeout=12)
    start_damage = float(last(section(), 'LocalBot: client=30 ')['building_damage'])
    wait('hero actually hits the covered tower after buffing', lambda s:
         last(section(), 'LocalBotDangerProbe: ').get('attack_target') == fixture['tower'] and
         float(last(section(), 'LocalBot: client=30 ').get('building_damage', 0)) > start_damage, timeout=12)
    check('self_buff_is_followed_by_covered_tower_damage', snap()['probe']['tower_covered'] == '1')

    setup('tower_buff_low_mana', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    wait('hero attacks a covered tower with low mana', lambda s:
         last(section(), 'LocalBotDangerProbe: ').get('attack_target') == fixture['tower'] and elapsed(2200), timeout=12)
    check('self_buff_saves_mana_for_the_primary_ability',
          not any(row.get('self_attack_buff') == '1' for row in records(section(), 'LocalBotItemProbe: ')))

    setup('tower_buff_uncovered', 2)
    wait('uncovered tower is observed', lambda s: elapsed(2000))
    c = snap()
    check('self_buff_is_saved_without_cover', c['probe']['tower_visible'] == '1' and
          c['probe']['tower_covered'] == '0' and
          not any(row.get('self_attack_buff') == '1' for row in records(section(), 'LocalBotItemProbe: ')))

    setup('buff_duel', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    wait('hero buffs itself in the nearby duel', lambda s:
         last(section(), 'LocalBotItemProbe: ').get('self_attack_buff') == '1', timeout=12)
    start_damage = float(last(section(), 'LocalBot: client=30 ')['hero_damage'])
    wait('hero keeps attacking the nearby opponent after buffing', lambda s:
         last(section(), 'LocalBotDangerProbe: ').get('attack_target') == fixture['target'] and
         float(last(section(), 'LocalBot: client=30 ').get('hero_damage', 0)) > start_damage, timeout=12)
    check('self_buff_is_followed_by_hero_damage', True)


def run_last_hit_checks():
    for case, expected in (('last_hit_out_of_range', 'healthy_creep'), ('last_hit_in_range', 'weak_creep')):
        setup(case, 2)
        fixture = last(section(), 'LocalBotDangerTest: ')
        creep_ids = {fixture['healthy_creep'], fixture['weak_creep']}

        def attacked_creep():
            return next((row['order_target'] for row in records(section(), 'LocalBotDangerProbe: ')
                         if row.get('order_target') in creep_ids), None)

        wait('hero chooses a lane creep', lambda s: attacked_creep() is not None)
        check(case + '_selects_expected_creep', attacked_creep() == fixture[expected])
    wait('hero secures the available last hit', lambda s:
         int(last(section(), 'LocalBot: client=30 ').get('creep_kills', 0)) > int(fixture['creep_kills']))
    check('weak_creep_last_hit_is_awarded', True)


def run_farm_pressure_checks():
    for case, field in (('last_hit_healthy_opponent', 'weak_creep'), ('last_hit_low_opponent', 'target')):
        setup(case, 2)
        fixture = last(section(), 'LocalBotDangerTest: ')
        candidates = {fixture['weak_creep'], fixture['healthy_creep'], fixture['target']}

        def first_attack():
            return next((row['order_target'] for row in records(section(), 'LocalBotDangerProbe: ')
                         if row['order_target'] in candidates), None)

        wait('the bot selects an attack while the opposing hero is nearby', lambda s: first_attack() is not None)
        check(case + '_selects_the_expected_unit', first_attack() == fixture[field])
        if field == 'weak_creep':
            wait('the bot receives the creep last hit', lambda s:
                 int(last(section(), 'LocalBot: client=30 ').get('creep_kills', 0)) > int(fixture['creep_kills']))
        else:
            wait('the bot damages the weakened hero', lambda s:
                 float(last(section(), 'LocalBot: client=30 ').get('hero_damage', 0)) > float(fixture['hero_damage']))
        check(case + '_commits_the_attack', True)


def run_stealth_escape_checks():
    for case in ('stealth_escape_safe', 'tower_stealth_escape', 'stealth_escape_low_mana'):
        setup(case, 2)
        observation_ms = 1100 if case == 'stealth_escape_low_mana' else 2100
        wait(case + ' is observed', lambda s: elapsed(observation_ms))
        if case == 'tower_stealth_escape':
            check('tower_pressure_is_detected', any(row['retreat'].startswith('tower') for row in retreats()))
        elif case == 'stealth_escape_low_mana':
            check('low_mana_hero_still_retreats', any(row['retreat'] in ('heroes', 'recent_damage') for row in retreats()))
        check(case + '_preserves_stealth',
              not any(row.get('self_escape_state') == '1' for row in records(section(), 'LocalBotItemProbe: ')))

    def escaping_under_stealth(origin, direction, reach):
        for row in records(section(), 'LocalBotItemProbe: '):
            if (row.get('self_escape_state') == '1' and row.get('self_stealth') == '1' and
                    row.get('target_sees_hero') == '0'):
                distance_away = sum((position - start) * delta
                                    for position, start, delta in zip(vec(row['pos']), origin, direction)) / reach
                if distance_away >= 260:
                    return True
        return False

    for case in ('stealth_escape_threat', 'stealth_escape_emergency'):
        setup(case, 2)
        fixture = last(section(), 'LocalBotDangerTest: ')
        origin, opponent = vec(fixture['origin']), vec(fixture['target_pos'])
        direction = [a - b for a, b in zip(origin, opponent)]
        reach = math.hypot(*direction)
        wait('the pursuer loses sight as the bot moves away',
             lambda s: escaping_under_stealth(origin, direction, reach), timeout=12)
        check(case + '_triggers_stealth_and_flight',
              any(row['retreat'] in ('heroes', 'recent_damage') for row in retreats()))


def run_mobility_escape_checks():
    setup('mobility_escape_terrain', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    route = last(read(), 'LocalBotEscapeRoute: ')
    origin, home, old_goal = (vec(fixture['origin']), vec(fixture['home']), vec(route['old_goal']))
    check('terrain_fixture_places_the_old_landing_off_the_route_home',
          math.dist(origin, home) - math.dist(old_goal, home) < 180)
    check('mobility_skips_the_terrain_pocket',
          route['found'] == '0' or math.dist(vec(route['landing']), old_goal) > 150)

    for case in ('mobility_escape_safe', 'tower_mobility_escape'):
        setup(case, 2)
        wait(case + ' is observed', lambda s: elapsed(2100))
        if case == 'tower_mobility_escape':
            check('tower_pressure_is_detected', any(row['retreat'].startswith('tower') for row in retreats()))
        check(case + '_preserves_mobility', snap()['state']['casts'] == '0')

    setup('mobility_escape_threat', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    origin, opponent = vec(fixture['origin']), vec(fixture['target_pos'])
    direction = [a - b for a, b in zip(origin, opponent)]
    reach = math.hypot(*direction)

    def jumped_away():
        if int(last(section(), 'LocalBot: client=30 ').get('casts', 0)) == 0:
            return False
        for sample in records(section(), 'LocalBotItemProbe: '):
            if int(sample['time']) > int(fixture['time']) + 1600:
                break
            away = sum((x - start) * delta for x, start, delta in zip(vec(sample['pos']), origin, direction)) / reach
            if away >= 420:
                return True
        return False

    wait('the mobility spell gets the bot away from the pursuing hero', lambda s: jumped_away(), timeout=12)
    check('hero_pressure_triggers_a_mobility_escape',
          any(row['retreat'] in ('heroes', 'recent_damage') for row in retreats()))
    order = last(section(), 'LocalBotDanger: client=30 mobility_escape ')
    home = vec(fixture['home'])
    check('mobility_landing_moves_toward_the_base',
          math.dist(vec(order['origin']), home) - math.dist(vec(order['landing']), home) >= 179.0)


def run_follow_up_checks():
    setup('follow_up_low_mana', 2)
    wait('low mana duel is observed', lambda s: elapsed(1800))
    check('follow_up_leaves_mana_for_the_primary_spell', snap()['state']['casts'] == '0')

    if control_hero in ('PuppetMaster', 'WitchSlayer'):
        setup('follow_up_already_controlled', 2)
        wait('the stunned target is observed', lambda s: elapsed(1600))
        c = snap()
        check('follow_up_waits_for_the_existing_control',
              c['target']['target_stunned'] == '1' and c['state']['casts'] == '0')

    setup('follow_up_duel', 2)
    wait('the follow-up state is applied to the opponent', lambda s:
         any(row.get('target_follow_up_state') == '1' for row in records(section(), 'LocalBotItemProbe: ')),
         timeout=12)
    check('follow_up_cast_uses_its_native_effect', int(snap()['state']['casts']) > 0)


def run_siege_support_checks():
    for case in ('tower_support_low_mana', 'tower_support_healthy', 'tower_support_uncovered'):
        setup(case, 2)
        wait(case + ' is observed', lambda s: elapsed(1250))
        c = snap()
        check(case + '_preserves_the_spell', c['state']['casts'] == '0')
        if case != 'tower_support_uncovered':
            check(case + '_has_a_creep_tanking', c['probe']['tower_covered'] == '1' and
                  c['probe']['tower_target'] == c['target']['target'])
        else:
            check('a_single_creep_does_not_provide_cover', c['probe']['tower_covered'] == '0')

    setup('tower_support', 2)

    def native_effect():
        rows = records(section(), 'LocalBotItemProbe: ')
        if control_hero == 'Accursed':
            return any(row.get('target_primary_state') == '1' for row in rows)
        return any(float(after['target_health']) - float(before['target_health']) >= 40
                   for before, after in zip(rows, rows[1:]))

    wait('the creep receives the native heal or shield', lambda s: native_effect(), timeout=10)
    check('siege_cover_receives_a_native_effect', int(snap()['state']['casts']) > 0)


def run_pet_tower_checks():
    setup('melee_control', 2)
    expected = SUMMON_COUNTS[control_hero]
    wait('the hero summons native pets', lambda s:
         any(int(row.get('primary_pets', 0)) == expected for row in records(section(), 'LocalBotItemProbe: ')))
    check('hero_summons_the_expected_pets', True)

    setup('tower_pet_covered', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    wait('the pet attacks the covered tower', lambda s:
         any(row.get('target_attack_order') == fixture['tower'] for row in records(section(), 'LocalBotItemProbe: ')))
    check('pet_joins_the_covered_siege', any(row.get('tower_covered') == '1' for row in snap()['probes']))

    setup('tower_pet_focus', 2)
    fixture = last(section(), 'LocalBotDangerTest: ')
    wait('the tower focuses the pet', lambda s:
         any(row.get('tower_target') == fixture['target'] for row in records(section(), 'LocalBotDangerProbe: ')))
    tower_range = float(last(section(), 'LocalBotDangerProbe: ')['tower_range'])
    wait('the focused pet gets outside the tower range alive', lambda s:
         any(float(row['target_health']) > 0 and dist(row['target_pos'], fixture['tower_pos']) >= tower_range + 170
             for row in records(section(), 'LocalBotItemProbe: ')), timeout=10)
    check('focused_pet_retreats_to_safety', True)


try:
    if control_hero:
        wait('control hero completes starting purchases', lambda s:
             last(s, 'LocalBot: client=30 ').get('hero') == hero and
             last(s, 'LocalBot: client=30 ').get('stash_access') == '0', timeout=STARTUP_TIMEOUT)
        if args.siege_hero:
            run_siege_checks()
            report['passed'] = True
            raise SystemExit(0)
        if args.reentry:
            run_reentry_checks()
            report['passed'] = True
            raise SystemExit(0)
        if args.neutral_retreat:
            run_neutral_retreat_checks()
            report['passed'] = True
            raise SystemExit(0)
        if not control_batch:
            run_control_checks()
            report['passed'] = True
            raise SystemExit(0)

        wait('practice match is active before switching fixture heroes', lambda s:
             last(s, 'LocalBot: count=').get('phase') == '6', timeout=90)
        results = {}
        batch_started = time.monotonic()
        for index, control_hero in enumerate(control_batch):
            print(f'Checking {control_hero}', flush=True)
            report = {'checks': {}, 'cases': {}}
            current = ''
            started = time.monotonic()
            try:
                if index:
                    request(f'LocalBotDangerTest 30 switch_Hero_{control_hero}', 'switch')
                    wait(f'{control_hero} joins the practice fixture', lambda s:
                         last(s, 'LocalBot: client=30 ').get('hero') == f'Hero_{control_hero}', timeout=35)
                if args.wave_batch:
                    run_wave_checks()
                elif args.buff_batch:
                    run_buff_checks()
                elif args.last_hit_batch:
                    run_last_hit_checks()
                elif args.farm_pressure_batch:
                    run_farm_pressure_checks()
                elif args.stealth_escape_batch:
                    run_stealth_escape_checks()
                elif args.mobility_escape_batch:
                    run_mobility_escape_checks()
                elif args.follow_up_batch:
                    run_follow_up_checks()
                elif args.siege_support_batch:
                    run_siege_support_checks()
                elif args.pet_tower_batch:
                    run_pet_tower_checks()
                elif args.recruit_batch:
                    run_recruit_checks()
                else:
                    run_control_checks()
                report['passed'] = True
            except AssertionError as exc:
                print(f'FAIL {control_hero}: {exc}', flush=True)
                report['passed'] = False
                report['error'] = str(exc)
            finally:
                if current: snap()
                report['wall_seconds'] = round(time.monotonic() - started, 2)
                results[control_hero] = report
        current = ''
        passed = all(item['passed'] for item in results.values())
        report = {'passed': passed, 'heroes': results,
                  'batch_wall_seconds': round(time.monotonic() - batch_started, 2),
                  'wall_seconds': round(time.monotonic() - validation_started, 2)}
        raise SystemExit(0 if passed else 1)

    if args.melee:
        wait('Hammerstorm leaves the fountain', lambda s:
             last(s, 'LocalBot: client=30 ').get('hero') == hero and
             last(s, 'LocalBot: client=30 ').get('stash_access') == '0', timeout=STARTUP_TIMEOUT)
        setup('tower_melee_cover', 3)
        fixture = last(section(), 'LocalBotDangerTest: ')
        start_damage = float(fixture['building_damage'])
        wait('melee siege under creep cover', lambda s:
             float(last(section(), 'LocalBot: client=30 ').get('building_damage','0')) > start_damage,
             timeout=20)
        c = snap()
        check('hammerstorm_prefers_covered_tower_to_protected_hero_and_creep', all(
            probe['attack_target'] != fixture['target'] for probe in c['probes'])
            and c['state']['casts'] == '0')
        check('melee_hero_damages_tower_with_creep_cover', any(
            probe['tower_covered'] == '1' and probe['attack_target'] == fixture['tower'] and
            probe['tower_target'] not in ('4294967295', c['state']['hero_index'])
            for probe in c['probes']))
        request('LocalBotDangerTest 30 drop_cover','melee_cover_removed')
        wait('melee hero retreats when creep cover is lost', lambda s:
             bool(retreats()) and last(section(), 'LocalBot: client=30 ').get('mode') == 'evade_tower' and
             last(section(), 'LocalBotDangerProbe: ').get('attack_target') != fixture['tower'], timeout=12)
        c = snap()
        check('melee_hero_stops_siege_without_creep_cover',
              any(event.get('retreat','').startswith('tower') for event in c['danger']))
        dropped = int(last(section(), 'LocalBotDangerTestAction: ')['time'])
        wait('Hammerstorm waits outside for another wave', lambda s:
             int(last(section(), 'LocalBotDangerProbe: ').get('time', '0')) >= dropped+6000, timeout=12)
        c = snap()
        tower_retreats = [event for event in c['danger'] if
                          event.get('retreat', '').startswith('tower') and int(event['time']) >= dropped]
        check('hammerstorm_stays_out_after_cover_loss', len(tower_retreats) == 1 and
              float(c['probe']['tower_distance']) >= float(c['probe']['tower_range'])+175 and
              c['probe']['attack_target'] != fixture['tower'])
        setup('hammer_duel', 2)
        target = last(section(), 'LocalBotDangerTest: ')['target']
        wait('Hammerstorm follows up an open-lane stun', lambda s:
             int(last(section(), 'LocalBot: client=30 ').get('casts', '0')) > 0 and
             last(section(), 'LocalBotDangerProbe: ').get('attack_target') == target and
             float(last(section(), 'LocalBotItemProbe: ').get('target_health', 'inf')) <
                 0.59*float(last(section(), 'LocalBotItemProbe: ').get('target_max_health', '0')), timeout=12)
        check('hammerstorm_chases_a_safe_target_after_stun', True)
        report['passed'] = True
        raise SystemExit(0)

    wait('normal start and shopping',lambda s:last(s,'LocalBot: client=30 ').get('shop_goal')=='9'
         and last(s,'LocalBot: client=30 ').get('stash_access')=='0',timeout=STARTUP_TIMEOUT)
    check('normal_start_and_supply_stock',last(read(),'LocalBot: client=30 ')['supply_purchases']=='2')
    for name in ['duel','weak_enemy','ally_support','ally','illusion','invisible']:
        setup(name);wait(name+' observed',lambda s:elapsed(1000))
        c=snap()
        if name=='invisible': check('hidden_fixture_not_visible',c['target']['visible']=='0')
        check('guard_'+name,c['state']['threat_retreats']=='0')
        if name=='ally_support': check('nearby_ally_balances_two_enemies',c['state']['threat_enemies']=='2' and float(c['state']['threat_ratio'])<1.2)
        if name in ('duel','weak_enemy'): check(name+'_still_attacks',c['probe']['attack_target']==c['fixture']['target'])
    setup('duel_reserve')
    wait('low-mana duel stays active',lambda s:elapsed(1250))
    c=snap()
    check('low_mana_duel_preserves_escape_stun',int(c['state']['casts'])==0 and int(c['state']['mana_returns'])==0
          and c['probe']['attack_target']==c['fixture']['target'])
    setup('melee_pressure')
    wait('early retreat and defensive stun',lambda s:
         'defensive_stun' in section() and int(last(section(),'LocalBot: client=30 ').get('casts','0'))>0
         and float(last(section(),'LocalBotItemProbe: ').get('target_health','inf')) <
             float(last(section(),'LocalBotItemProbe: ').get('target_max_health','0')))
    c=snap()
    check('pyromancer_stuns_close_melee_before_critical_health',
          any(x.get('retreat')=='heroes' and float(x['health'])>0.70 and float(x['ratio'])<1.55 for x in c['danger']))
    for name in ['low_health','high_level','outnumbered','dead_support','distant_support']:
        setup(name)
        wait(name+' retreats',lambda s:bool(retreats()),timeout=5)
        wait(name+' moves',lambda s:elapsed(1200))
        c=snap()
        check(name+'_retreats_from_heroes',any(x['retreat']=='heroes' for x in c['danger'] if 'retreat' in x))
        check(name+'_cancels_attack_and_moves',c['probe']['attack_target']=='4294967295'
              and dist(c['target']['pos'],c['fixture']['origin'])>80)
    setup('outnumbered')
    wait('threat enters retreat',lambda s:bool(retreats()))
    request('LocalBotDangerTest 30 clear','clear_hysteresis')
    wait('threat removed',lambda s:'action=clear ' in section())
    time.sleep(.5);c=snap()
    check('retreat_does_not_immediately_reengage',c['state']['threat_recoveries']=='0' and int(c['probe']['hold_remaining'])>0)
    wait('safe retreat resumes',lambda s:last(section(),'LocalBot: client=30 ').get('threat_recoveries')=='1',timeout=6)
    c=snap()
    check('safe_retreat_resumes_lane_without_fountain_trip',c['state']['base_returns']=='0' and c['state']['mode'] in ('advance','fight','evade_tower'))
    setup('recent_damage');wait('initial damage sample',lambda s:elapsed(700))
    request('LocalBotDangerTest 30 hit','damage')
    wait('real burst triggers retreat',lambda s:bool(retreats()))
    c=snap();check('real_recent_damage_triggers_retreat',any(x.get('retreat')=='recent_damage' for x in c['danger']) and float(c['state']['recent_damage'])>0)
    setup('creep_aggro');wait('creep aggro retreats',lambda s:bool(retreats()))
    c=snap();check('three_real_creeps_force_backoff',any(x.get('retreat')=='creeps' for x in c['danger']) and any(int(x['threat_creeps'])>=3 for x in c['samples']))
    for name in ['tower_approach','tower_chase']:
        setup(name);wait(name+' observed',lambda s:elapsed(1300))
        c=snap()
        check(name+'_stays_outside_range',float(c['probe']['tower_distance'])>=float(c['probe']['tower_range'])+175)
        check(name+'_does_not_chase_protected_hero',c['probe']['attack_target']!=c['fixture']['target'] and not c['item_orders'])
    setup('tower_cover');wait('covered tower observed',lambda s:elapsed(800));c=snap()
    check('healthy_creep_cover_allows_tower_attack',c['probe']['tower_covered']=='1' and c['state']['threat_retreats']=='0'
          and c['probe']['attack_target']==c['fixture']['tower']
          and c['probe']['tower_target'] not in ('4294967295',c['state']['hero_index']))
    request('LocalBotDangerTest 30 drop_cover','cover_removed')
    wait('lost cover triggers retreat',lambda s:bool(retreats()));c=snap()
    check('lost_creep_cover_forces_retreat',any(x.get('retreat','').startswith('tower') for x in c['danger']))
    setup('tower_edge_cover',3)
    fixture = last(section(),'LocalBotDangerTest: ')
    start_damage = float(fixture['building_damage'])
    wait('attack from ranged siege position',
        lambda s:last(section(),'LocalBotDangerProbe: ').get('attack_target')==fixture['tower']
        and float(last(section(),'LocalBot: client=30 ').get('building_damage','0'))>start_damage,
        timeout=14)
    c=snap();check('ranged_attack_respects_forward_creep_cover',c['probe']['tower_covered']=='1')
    setup('tower_aggro');wait('tower aggro observed',lambda s:bool(retreats()));c=snap()
    check('tower_focus_overrides_creep_cover',any(x.get('retreat') in ('tower_aggro','tower_projectile') for x in c['danger']))
    setup('tower_projectile')
    wait('real incoming tower projectile',lambda s:any(int(x.get('tower_projectiles','0'))>0 for x in records(section(),'LocalBot: client=30 ')),timeout=6)
    c=snap();check('incoming_tower_projectile_detected',any(int(x['tower_projectiles'])>0 for x in c['samples']))
    setup('chase_distance',3);wait('chase starts',lambda s:last(section(),'LocalBotDangerProbe: ').get('chase_target','4294967295')!='4294967295')
    request('LocalBotDangerTest 30 flee','target_flee')
    wait('distance leash breaks chase',lambda s:int(last(section(),'LocalBot: client=30 ').get('chase_breaks','0'))>0,timeout=12)
    c=snap();check('chase_distance_leash_cancels_attack',c['probe']['attack_target']!=c['fixture']['target'] and int(c['state']['chase_blocked'])!=4294967295)
    time.sleep(.45);c=snap();check('leash_does_not_immediately_reselect_target',c['probe']['attack_target']!=c['fixture']['target'])
    setup('chase_time',3)
    wait('time leash breaks chase',lambda s:int(last(section(),'LocalBot: client=30 ').get('chase_breaks','0'))>0,timeout=20)
    c=snap();check('chase_time_limit_cancels_attack',c['probe']['attack_target']!=c['fixture']['target'])
    for name,reason in [('retreat_hex','retreat_hex'),('retreat_blink','blink_escape')]:
        setup(name)
        wait(name+' defensive item',lambda s:any(x.get('reason')==reason and x.get('success')=='1' for x in records(section(),'LocalBotItem: ')),timeout=5)
        c=snap();check(name+'_uses_real_defensive_item',any(x.get('reason')==reason and x.get('success')=='1' for x in c['item_events']))
        check(name+'_no_offensive_blink',not any(x.get('reason')=='blink_engage' for x in c['item_orders']))
    setup('channel');time.sleep(.7);c=snap()
    check('does_not_interrupt_channel',c['target']['channeling']=='1')
    setup('base_return',3)
    wait('critical health still returns home',lambda s:'completed_return reason=health' in section()
         and int(last(section(),'LocalBot: client=30 ').get('recoveries','0'))>=1
         and last(section(),'LocalBot: client=30 ').get('return_reason')=='none',timeout=60)
    c=snap();check('critical_recovery_still_completes',int(c['state']['recoveries'])>=1 and c['state']['return_reason']=='none')
    check('defensive_item_orders_all_executed',all(x['success']=='1' for c in report['cases'].values() for x in c['item_events']))

    for name in ['wave_sparse','wave_low_mana','wave_enemy']:
        setup(name,3)
        wait(name+' observed',lambda s:elapsed(1800))
        c=snap()
        check(name+'_preserves_spell',c['state']['casts']=='0')
        if name == 'wave_enemy':
            check('visible_enemy_blocks_wave_clear',int(c['state']['threat_enemies'])>0)
    setup('wave_cluster',3)
    initial_kills = int(last(section(),'LocalBotDangerTest: ')['creep_kills'])
    wait('flame wave clears a real enemy wave',
        lambda s:int(last(section(),'LocalBot: client=30 ').get('creep_kills','0'))>=initial_kills+3
        and int(last(section(),'LocalBot: client=30 ').get('casts','0'))>0,timeout=14)
    c=snap()
    check('wave_cast_spends_mana_and_kills_creeps',
          c['state']['casts']=='1' and float(c['target']['mana'])<float(c['target']['max_mana'])-40)

    setup('protected_base')
    wait('base protection remains active',lambda s:elapsed(1500))
    c=snap()
    check('protected_base_is_not_attacked',
          all(p['attack_target'] != c['fixture']['target'] for p in c['probes'])
          and c['target']['target_health'] == c['target']['target_max_health'])

    def objective_damaged(_):
        log = section()
        fixture = last(log,'LocalBotDangerTest: ')
        state = last(log,'LocalBot: client=30 ')
        return (state and float(state['building_damage']) > float(fixture['building_damage']) and
                any(probe['attack_target'] == fixture['target'] for probe in records(log,'LocalBotDangerProbe: ')) and
                any(float(probe['target_health']) < float(probe['target_max_health'])
                    for probe in records(log,'LocalBotItemProbe: ')))

    for name in ['exposed_barracks','exposed_base']:
        previous_damage = float(c['state']['building_damage'])
        setup(name,3)
        wait(name+' takes attacks',objective_damaged,timeout=10)
        c=snap()
        check(name+'_takes_normal_hero_damage',float(c['state']['building_damage'])>previous_damage)
    report['passed']=True
except Exception as exc:
    report['passed']=False;report['error']=str(exc);raise
finally:
    if current:snap()
    report['volume_percent'] = args.volume
    report['server_sha256'] = server_sha256
    report.setdefault('wall_seconds', round(time.monotonic() - validation_started, 2))
    (OUT/f'{result_name}-validation.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    (OUT/f'{result_name}-final.log').write_text(read_log(LOG),encoding='utf-8')
    request('Set host_timeScale 1\nSet sv_localHeroBotTests false\nQuit','quit')
    print('Report:',OUT/f'{result_name}-validation.json',flush=True)
    cleanup = subprocess.run(['powershell.exe','-NoProfile','-Command',
        f'$game = Get-Process -Id {int(launch_pid[1])} -ErrorAction SilentlyContinue; '
        "if ($game -and $game.ProcessName -eq 'NoH') { try { if (!$game.WaitForExit(35000)) { throw 'The validation process is still running.' } } "
        f"catch {{ if (Get-Process -Id {int(launch_pid[1])} -ErrorAction SilentlyContinue) {{ throw }} }} }}"],
        capture_output=True, text=True)
    if cleanup.returncode:
        raise RuntimeError('NoH did not exit after the validation run. ' + cleanup.stderr.strip())
