"""Real NoH consumable and fountain-trip integration checks; no UI automation."""
import argparse
from hashlib import sha256
from pathlib import Path
import json, re, subprocess, time, uuid
from control_heroes import CORE_ABILITIES

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--shared-hero', metavar='HERO', choices=tuple(name for name in CORE_ABILITIES
                                                  if name not in ('Legionnaire', 'Pestilence')),
                    help='run the consumable scenarios with the selected shared-profile hero')
parser.add_argument('--volume', type=int, default=15, metavar='PERCENT')
parser.add_argument('--label', help='override the validation report label')
args = parser.parse_args()
if not 0 <= args.volume <= 100:
    parser.error('volume must be between 0 and 100')
if args.label and not re.fullmatch(r'[a-zA-Z0-9_-]+', args.label):
    parser.error('label may only contain letters, digits, underscores and hyphens')
hero = args.shared_hero or 'Pyromancer'
label = args.label or (f'bot-sustain-{hero.lower()}-runtime' if args.shared_hero else 'bot-sustain-runtime')

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT/'Heroes of Newerth/game/scripts'
PROFILE = 'cnoh-bot-sustain-validation'
LOG = Path.home()/'Documents/Heroes of Newerth'/PROFILE/'game/console.log'
REQUEST = SCRIPTS/'cnoh-bot-sustain-request.cfg'
TOKEN = 'SUSTAIN_' + uuid.uuid4().hex[:10]
OUT = ROOT/'.local/logs'
OUT.mkdir(parents=True,exist_ok=True)
report = {'reference': 'honteam Community 566be1a8 itemBehaviors.lua / HealAtWell',
          'hero': hero, 'volume_percent': args.volume,
          'server_sha256': sha256((SCRIPTS/'server.dll').read_bytes()).hexdigest(),
          'checks': {}, 'cases': {}}
current = ''

def read():
    if not LOG.exists(): return ''
    b=LOG.read_bytes()
    # Native console writes incrementally; parse completed log lines only.
    text = b.decode('utf-16' if b[:2]==b'\xff\xfe' else 'utf-8', errors='replace')
    return text[:text.rfind('\n')+1]
def fields(line): return {k:v.strip() for k,v in re.findall(r'(\w+)=([^=]*?)(?= \w+=|$)',line)}
def records(s,prefix): return [fields(x) for x in s.splitlines() if x.startswith(prefix)]
def last(s,prefix):
    rows=records(s,prefix)
    return rows[-1] if rows else {}
def section():
    s=read(); marker='LocalBotSustainTest: case='+current+' '
    return s[s.rfind(marker):] if marker in s else ''
def request(commands,key):
    key='_sustain_'+TOKEN+'_'+key
    tmp=REQUEST.with_suffix('.tmp')
    tmp.write_text(f'If #{key}# Goto done\nSet {key} true\n'+commands+'\nFlushLogs\n@done\n')
    tmp.replace(REQUEST)
def wait(label,predicate,timeout=10):
    end=time.monotonic()+timeout; next_update=0
    while time.monotonic()<end:
        s=read()
        if TOKEN in s and predicate(s): return s
        if time.monotonic()>next_update:
            print('Waiting:',label,last(s,'LocalBot: client=30 '),flush=True);next_update=time.monotonic()+30
        time.sleep(.15)
    raise AssertionError('Timeout: '+label+' '+str(last(section(),'LocalBot: client=30 ')))
def check(name,value):
    report['checks'][name]=bool(value);print(('PASS ' if value else 'FAIL ')+name,flush=True)
    if not value: raise AssertionError(name)
def snap():
    s=section();st=last(s,'LocalBot: client=30 ')
    value={'fixture':last(s,'LocalBotSustainTest: '),'state':st,'probe':last(s,'LocalBotSupplyProbe: '),
        'events':records(s,'LocalBotItem: '),'orders':records(s,'LocalBotItemOrder: '),
        'returns':records(s,'LocalBotSustain: '),'supply_buys':records(s,'LocalBotSupplyBuy: '),
        'inventory':records(s[s.rfind('LocalBot: client=30 '):],'LocalBotInventory: ')}
    report['cases'][current]=value
    prefix = f'bot-sustain-{hero.lower()}' if args.shared_hero else 'bot-sustain'
    (OUT/f'{prefix}-{current}.log').write_text(s,encoding='utf-8')
    return value
def setup(name,scale=1):
    global current
    current=name
    request(f'Set host_timeScale {scale}\nLocalBotSustainTest 30 {name}',name)
    wait(name,lambda s:'LocalBotSustainTest: case='+name+' ' in s)
    return last(section(),'LocalBotSustainTest: ')
def used(reason): return any(x.get('success')=='1' and x.get('reason')==reason for x in records(section(),'LocalBotItem: '))
def wait_used(reason):
    wait(current+' executes '+reason,lambda s:used(reason),timeout=8)
    return next(x for x in records(section(),'LocalBotItem: ') if x.get('success')=='1' and x.get('reason')==reason)
def elapsed(ms):
    f=last(section(),'LocalBotSustainTest: ');p=last(section(),'LocalBotSupplyProbe: ')
    return f and p and int(p['time'])-int(f['time'])>=ms

(SCRIPTS/'cnoh-bot-sustain-validation.cfg').write_text(f'''Sleep 4000
Set sv_localHeroBot true
Set sv_localHeroBotHero Hero_{hero}
StartGame practice "BotSustainValidation" "map:caldavar mode:normal teamsize:1 spectators:0 referees:0 cheats:true"
Set sv_localHeroBotTests true
LocalBotItemTest 30 log
Echo {TOKEN}
Set sv_preMatchTime 5000
Set sv_heroSelectTime 10000
@poll
LocalBotPlay Hero_Hammerstorm
LocalBotStatus
FlushLogs
Exec /scripts/cnoh-bot-sustain-request.cfg
Sleep 200
Goto poll
''')
REQUEST.write_text('')
launcher=ROOT/'scripts/windows/start-validation.ps1'
result=subprocess.run(['powershell.exe','-NoProfile','-File',str(launcher),'-Profile',PROFILE,
                       '-VolumePercent',str(args.volume)],capture_output=True,text=True)
if result.returncode: raise RuntimeError(result.stdout+result.stderr)
print(result.stdout.strip(),flush=True)
try:
    min_shop_goal = 6 if args.shared_hero else 9
    s=wait('normal shop and consumable stock',lambda s:
           int(last(s,'LocalBot: client=30 ').get('shop_goal', 0)) >= min_shop_goal and
           last(s,'LocalBot: client=30 ').get('stash_access')=='0',timeout=180)
    st=last(s,'LocalBot: client=30 ')
    check('normal_start_stocks_two_potions',st['supply_purchases']=='2' and
          (args.shared_hero is not None or st['gold_spent']=='2771'))
    for name,reason,statekey in [('rune','rune','rune_state'),('rune_last','rune','rune_state'),('health','health_potion','health_state'),('health_last','health_potion','health_state'),('mana','mana_potion','mana_state'),('mana_last','mana_potion','mana_state')]:
        setup(name);e=wait_used(reason);time.sleep(.4);c=snap()
        check(name+'_real_state_and_charge',e['supply_state']=='1' and c['probe'][statekey]=='1' and int(e['charges_before'])>int(e['charges']))
        if reason=='rune': check(name+'_real_tree_consumed',e['target_status']=='0' and c['probe']['tree_status']=='0')
        if name=='rune_last':
            hp=float(e['health']);request('Set host_timeScale 3','rune_elapsed')
            wait('rune heals for its duration',lambda s:elapsed(17500),timeout=12);c=snap()
            check('rune_last_restores_health_over_time',float(c['probe']['health'])-hp>=105 and c['state']['runes_used']=='1')
        if name=='health':
            before=float(e['health']);time.sleep(1.0);c=snap()
            check('health_potion_regenerates_without_stacking',float(c['probe']['health'])>before+25 and c['state']['health_potions']=='1')
            request('LocalBotSustainTest 30 hit','health_break')
            wait('health potion interrupted',lambda s:'LocalBotSupplyDamage:' in section(),timeout=3);time.sleep(.7);c=snap()
            check('enemy_damage_breaks_potion_no_immediate_redrink',c['probe']['health_state']=='0' and c['state']['health_potions']=='1')
        if name=='mana':
            before=float(e['mana']);request('Set host_timeScale 3','mana_elapsed')
            wait('mana potion regenerates',lambda s:elapsed(6500),timeout=6);c=snap()
            check('mana_potion_regenerates_without_stacking',float(c['probe']['mana'])>before+18 and c['state']['mana_potions']=='1')
    for name in ['healthy','health_active','mana_active','threatened','recent_damage','no_tree','stash','zero','well','channel']:
        setup(name);time.sleep(.85);c=snap()
        check('guard_'+name,not c['orders'] and c['state']['runes_used']=='0' and c['state']['health_potions']=='0' and c['state']['mana_potions']=='0')
    if args.shared_hero:
        check('no_rejected_supply_casts',all(x.get('success')=='1' for c in report['cases'].values() for x in c['events']))
        report['passed']=True
        raise SystemExit(0)
    for name in ['low_gold','expensive_goal','gold_threat','return_cooldown']:
        setup(name);time.sleep(1.2);c=snap()
        check('no_unnecessary_trip_'+name,c['state']['gold_returns']=='0' and c['state']['base_returns']=='0')
    for name in ['refill','refill_existing','refill_no_gold','refill_full']:
        setup(name);time.sleep(2.4);c=snap()
        if name=='refill':
            check('refill_normal_shop_deducts_gold',c['state']['supply_purchases']=='2' and sum(int(x['cost']) for x in c['supply_buys'])==150)
            check('refill_keeps_potions_carried',{'Item_HealthPotion','Item_ManaPotion'}<={x['item'] for x in c['inventory'] if int(x['slot'])<=33})
        else: check('refill_guard_'+name,c['state']['supply_purchases']=='0' and c['state']['sales']=='0')
    for name,reason in [('health_return','health'),('mana_return','mana'),('gold_return','equipment')]:
        setup(name,3)
        wait(name+' commits',lambda s:last(section(),'LocalBot: client=30 ').get('return_reason')==reason,timeout=6)
        wait(name+' completes recovery and shopping',lambda s:('completed_return reason='+reason) in section(),timeout=60)
        wait(name+' resumes lane',lambda s:last(section(),'LocalBot: client=30 ').get('stash_access')=='0' and last(section(),'LocalBot: client=30 ').get('return_reason')=='none',timeout=15)
        c=snap();check(name+'_returns_and_resumes',int(c['state']['recoveries'])>=1 and c['state']['mode'] in ('advance','fight','evade_tower'))
        m=re.search(r'completed_return reason='+reason+r' health=([\d.]+) mana=([\d.]+)',section())
        check(name+'_waits_for_both_resources',m is not None and float(m[1])>=.95 and float(m[2])>=.90)
        if name=='gold_return':
            check('gold_return_actually_buys_equipment',int(c['state']['purchases'])>2 and int(c['state']['gold_spent'])>150)
            count=c['state']['gold_returns'];time.sleep(1.5);c=snap();check('gold_return_has_cooldown',c['state']['gold_returns']==count)
    check('no_rejected_supply_casts',all(x.get('success')=='1' for c in report['cases'].values() for x in c['events']))
    report['passed']=True
except Exception as exc:
    report['passed']=False;report['error']=str(exc);raise
finally:
    if current:snap()
    (OUT/f'{label}-validation.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    (OUT/f'{label}-final.log').write_text(read(),encoding='utf-8')
    request('Set host_timeScale 1\nSet sv_localHeroBotTests false\nQuit','quit')
    print('Report:',OUT/f'{label}-validation.json',flush=True)
