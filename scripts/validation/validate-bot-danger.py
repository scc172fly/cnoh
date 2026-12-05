"""Real-engine threat/retreat/anti-dive integration checks, without UI control."""
from pathlib import Path
import argparse
import json, math, re, subprocess, time, uuid

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT/'Heroes of Newerth/game/scripts'
PROFILE = 'cnoh-bot-danger-validation'
LOG = Path.home()/'Documents/Heroes of Newerth'/PROFILE/'game/console.log'
REQUEST = SCRIPTS/'cnoh-bot-danger-request.cfg'
TOKEN = 'DANGER_'+uuid.uuid4().hex[:10]
OUT = ROOT/'.local/logs'
OUT.mkdir(parents=True,exist_ok=True)
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--melee', action='store_true', help='check Hammerstorm attacking a tower with creep cover')
args = parser.parse_args()
result_name = 'bot-melee-danger-runtime' if args.melee else 'bot-danger-runtime'
hero = 'Hero_Hammerstorm' if args.melee else 'Hero_Pyromancer'
report = {'reference':'honteam Community 566be1a8 RetreatFromThreat / core tower logic',
          'checks':{},'cases':{}}
current = ''

def read():
    if not LOG.exists(): return ''
    b=LOG.read_bytes()
    # Native console writes incrementally; parse completed log lines only.
    text = b.decode('utf-16' if b[:2]==b'\xff\xfe' else 'utf-8',errors='replace')
    return text[:text.rfind('\n')+1]
def fields(line): return {k:v.strip() for k,v in re.findall(r'(\w+)=([^=]*?)(?= \w+=|$)',line)}
def records(s,p): return [fields(x) for x in s.splitlines() if x.startswith(p)]
def last(s,p):
    rows=records(s,p)
    return rows[-1] if rows else {}
def section():
    s=read();marker='LocalBotDangerTest: case='+current+' '
    return s[s.rfind(marker):] if marker in s else ''
def request(commands,key):
    key='_danger_'+TOKEN+'_'+key
    tmp=REQUEST.with_suffix('.tmp')
    tmp.write_text(f'If #{key}# Goto done\nSet {key} true\n'+commands+'\nFlushLogs\n@done\n')
    tmp.replace(REQUEST)
def wait(label,predicate,timeout=10):
    end=time.monotonic()+timeout;update=0
    while time.monotonic()<end:
        s=read()
        if TOKEN in s and predicate(s): return s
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
    (OUT/('bot-danger-'+current+'.log')).write_text(s,encoding='utf-8')
    return c
def setup(name,scale=1):
    global current
    current=name
    request(f'Set host_timeScale {scale}\nLocalBotDangerTest 30 {name}',name)
    wait(name,lambda s:'LocalBotDangerTest: case='+name+' ' in s)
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
LocalBotPlay
LocalBotStatus
FlushLogs
Exec /scripts/cnoh-bot-danger-request.cfg
Sleep 150
Goto poll
''')
REQUEST.write_text('')
launcher=ROOT/'scripts/windows/start-validation.ps1'
result=subprocess.run(['powershell.exe','-NoProfile','-File',str(launcher),'-Profile',PROFILE],capture_output=True,text=True)
if result.returncode: raise RuntimeError(result.stdout+result.stderr)
print(result.stdout.strip(),flush=True)
try:
    if args.melee:
        wait('Hammerstorm leaves the fountain', lambda s:
             last(s, 'LocalBot: client=30 ').get('hero') == hero and
             last(s, 'LocalBot: client=30 ').get('stash_access') == '0', timeout=180)
        setup('tower_melee_cover', 3)
        fixture = last(section(), 'LocalBotDangerTest: ')
        start_damage = float(fixture['building_damage'])
        wait('melee siege under creep cover', lambda s:
             float(last(section(), 'LocalBot: client=30 ').get('building_damage','0')) > start_damage,
             timeout=20)
        c = snap()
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
        report['passed'] = True
        raise SystemExit(0)

    wait('normal start and shopping',lambda s:last(s,'LocalBot: client=30 ').get('shop_goal')=='9'
         and last(s,'LocalBot: client=30 ').get('stash_access')=='0',timeout=360)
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
        target = last(log,'LocalBotItemProbe: ')
        fixture = last(log,'LocalBotDangerTest: ')
        probe = last(log,'LocalBotDangerProbe: ')
        return (probe.get('attack_target') == fixture.get('target') and bool(target)
                and float(target['target_health']) < float(target['target_max_health']))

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
    (OUT/f'{result_name}-validation.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    (OUT/f'{result_name}-final.log').write_text(read(),encoding='utf-8')
    request('Set host_timeScale 1\nSet sv_localHeroBotTests false\nQuit','quit')
    print('Report:',OUT/f'{result_name}-validation.json',flush=True)
