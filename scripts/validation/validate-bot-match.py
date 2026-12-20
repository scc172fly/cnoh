"""Run a native local 1v1 from hero selection through the ordinary match result."""

import argparse
from collections import Counter
import ctypes
from ctypes import wintypes
from hashlib import sha256
import json
from math import dist
import msvcrt
from pathlib import Path
import re
import subprocess
import time
import uuid

from control_heroes import CORE_ABILITIES, DEDICATED_HEROES, bundled_hero_definitions
from native_validation import read_log, read_log_chunk, write_game_request


ROOT = Path(__file__).resolve().parents[2]
PROFILE = "cnoh-bot-match-validation"
SCRIPTS = ROOT / "Heroes of Newerth/game/scripts"
REQUEST = SCRIPTS / "cnoh-bot-match-request.cfg"
PROFILE_DIR = Path.home() / "Documents/Heroes of Newerth" / PROFILE / "game"
OUT = ROOT / ".local/logs"
SAMPLE = re.compile(r"^LocalBot: count=\d+ phase=(\d+) local=1 time=(\d+)$")
FIELD = re.compile(r"(\w+)=([^=]*?)(?= \w+=|$)")
GAME_END = re.compile(r'^GAME_END time:(\d+) winner:"([12])"$')
PLAYER_DRAFT = re.compile(r'^PLAYER_(SELECT|RANDOM) player:0 hero:"Hero_([^"]+)"', re.MULTILINE)
BASE_DESTROYED = re.compile(r'^KILL time:(\d+)\b.*\bteam:([12])\b.*\btarget:"Building_(Legion|Hellbourne)Base"')
FIRST_SHORT_SIEGE = re.compile(r'^LocalBotShortMatch: siege_wave=(\d+) time=(\d+)\r?$', re.MULTILINE)
SHORT_FORMATION = re.compile(r'^LocalBotShortMatch: formation=(\d+) wave=(\d+) time=(\d+)\r?$', re.MULTILINE)
OBJECTIVE_EVENT = re.compile(
    r'^(?:DAMAGE|KILL)\b.*\btarget:"Building_[^"]*(?:Tower|Barracks|Base)"'
)
BOT_BASE_DAMAGE = re.compile(r'^DAMAGE\b.*\bplayer:30\b.*\btarget:"Building_LegionBase"')
ABILITY_USE = re.compile(r'^ABILITY_ACTIVATE\b.*\bplayer:(\d+)\b.*\bname:"([^"]+)"')
LANE_CREEP_TARGET = re.compile(r'\btarget:"Creep_(?:Legion|Hellbourne)[^"]*"')
SPELL_CREEP_DAMAGE = re.compile(
    r'^DAMAGE player:(\d+)\b.*\battacker:"Hero_[^"]+" '
    r'inflictor:"(Ability_[^"]+|(?:Affector|Projectile|State)_[^"]+_Ability\d[^"]*)" '
    r'target:"Creep_(?:Legion|Hellbourne)[^"]+" damage:([.\d]+)$'
)
TOWER_DAMAGE = re.compile(r'^DAMAGE player:(\d+) .*target:"Building_\w+Tower" damage:([.\d]+)$')
PET_ENTITY = r'(?:Pet_|Creep_(?:Legion|Hellbourne))[^"]+'
PET_ATTACKER = re.compile(rf'\battacker:"{PET_ENTITY}"')
PET_DEATH = re.compile(rf'^KILL\b.*\btarget:"{PET_ENTITY}".*\bowner:(\d+)\b')
TOWER_ATTACKER = re.compile(r'\battacker:"Building_\w+Tower"')
THREAT_EVENT = re.compile(r"^LocalBotDanger: client=(\d+) (?:retreat=(\w+)|resumed_lane)\b")
MOBILITY_ESCAPE_ORDER = re.compile(r"^LocalBotDanger: client=(\d+) mobility_escape time=\d+\b")
SUPPORT_EVENT = re.compile(
    r"^LocalBotSupport: client=(\d+) team=([12]) event=(\w+) from=([123]) to=([123]) time=(\d+)"
    r"(?: reason=(\w+))?(?: hero_damage=(\d+(?:\.\d+)?))?$"
)
EVENT_TIME = re.compile(r"\btime=(\d+)$")
ASSEMBLED_ITEM = re.compile(r'^ITEM_ASSEMBLE\b.*\bplayer:(\d+)\b.*\bitem:"([^"]+)"')
LANE_CREEP_KILL = re.compile(r'^KILL time:(\d+)\b.*\bplayer:(\d+)\b.*'
                            r'\btarget:"Creep_(?:Legion|Hellbourne)(?:Melee|Ranged|Siege)"')
DEFENSE_CREEP_KILL = re.compile(
    r'^KILL time:(\d+) x:(-?\d+) y:(-?\d+) z:-?\d+ (?:player:(\d+) )?team:([12]) '
    r'target:"(Creep_(?:Legion|Hellbourne)(?:Melee|Ranged|Siege))"'
)
BASE_RETURN_STALL_FIELD = "longest_active_base_return_stall_seconds"
COMPARE_FIELDS = ("creep_kills", "deaths", "hero_damage", "building_damage", "tower_damage",
                  "pet_tower_damage", "pet_deaths", "pet_deaths_to_towers",
                  "mobility_escape_orders", BASE_RETURN_STALL_FIELD,
                  "base_returns", "mana_returns", "gold_returns", "gold_spent", "gold",
                  "runes_used", "health_potions", "mana_potions", "core_activations", "lane_creep_kills_at_10")
RATE_FIELDS = ("creep_kills", "tower_damage", "hero_retreats", "base_returns", "mana_returns")
HEROES = {name.lower(): name for name in (*DEDICATED_HEROES, *CORE_ABILITIES)}
ACTIVE = 6
LINEUPS = {
    "balanced": ("Hammerstorm Jereziah Arachna Legionnaire Shaman",
                 "Pyromancer Behemoth Voodoo Pestilence WitchSlayer"),
    "melee": ("Deadwood Rampage Andromeda Predator Armadon",
              "Magmar Kraken Frosty Electrician Chronos"),
    "ranged": ("Chipper Behemoth Valkyrie Engineer PollywogPriest",
               "Soulstealer Pestilence WitchSlayer ForsakenArcher Voodoo"),
    "summons": ("Defiler Jereziah Ophelia Legionnaire Tempest",
                "Pyromancer WolfMan Hellbringer Zephyr Yogi"),
}
ENDED = 7
QUICK_TARGET_MS = 35 * 60000
MATCH_START_TIMEOUT_SECONDS = 12 * 60
SYNCHRONIZE = 0x00100000
WAIT_TIMEOUT = 258


def open_game_process(launcher_output):
    started = re.search(r"process ID: (\d+)", launcher_output)
    if not started:
        raise RuntimeError(f"Missing game process ID in {launcher_output!r}")
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    kernel.WaitForSingleObject.restype = wintypes.DWORD
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    process = kernel.OpenProcess(SYNCHRONIZE, False, int(started[1]))
    if not process:
        raise ctypes.WinError(ctypes.get_last_error())
    return kernel, process


def send(token, name, *commands):
    guard = f"_{token}_{name}"
    write_game_request(REQUEST,
        "\n".join((f"If #{guard}# Goto done", f"Set {guard} true",
                   *commands, "FlushLogs", "@done", "")),
    )


def match_log(token):
    for path in sorted((PROFILE_DIR / "logs").glob("game_*.log"), reverse=True):
        text = read_log(path)
        if f'INFO_MATCH name:"{token}"' in text:
            return text
    return ""


def secret_shop_purchases(console):
    purchases = None
    for line in console.splitlines():
        if not line.startswith("LocalBotShop: client=30 "):
            continue
        if " travel_store item=" in line:
            purchases = set()
        elif purchases is not None and " returned_from_store" in line:
            yield purchases
            purchases = None
        elif purchases is not None and " bought=" in line:
            purchases.add(line.split(" bought=", 1)[1].split(" ", 1)[0])


def lineup_sides(args):
    sides = LINEUPS[args.lineup]
    return sides[::-1] if args.reverse_lineup else sides


def player_hero_key(args):
    if args.five_v_five:
        return lineup_sides(args)[0].split()[0].lower()
    return args.player_hero or ("hammerstorm" if args.bot_hero == "pyromancer" else "pyromancer")


def spell_orders(console, start_marker, events, prefix):
    """Pair orders with native activations, not damage or confirmed kills."""
    marker = start_marker.search(console)
    if not marker:
        return []
    orders = []
    pending = {}
    for line in console[marker.end():].splitlines():
        if not line.startswith(prefix):
            continue
        fields = dict(re.findall(r"(\w+)=(\S+)", line))
        if not fields.get("match", "").isdigit() or not all(
                key in fields for key in ("client", "ability", "reason", "target")):
            continue
        fields["match"] = int(fields["match"])
        fields["activated_ms"] = None
        orders.append(fields)
        pending.setdefault((fields["client"], fields["ability"]), []).append(fields)

    for line in events:
        use = ABILITY_USE.match(line)
        if not use or use.groups() not in pending:
            continue
        timestamp = re.search(r"\btime:(\d+)", line)
        if not timestamp:
            continue
        when = int(timestamp[1])
        # A canceled cast may have been retried. Credit only the latest
        # preceding order, allowing time for Sniper's three-second channel.
        for order in reversed(pending[use.groups()]):
            if order["match"] > when:
                continue
            if order["activated_ms"] is None and when - order["match"] <= 4000:
                order["activated_ms"] = when
            break
    return orders


def threat_summary(console, clients, start_marker=None):
    """Count tactical retreats and returns followed by another retreat within four seconds."""
    reasons = {client: Counter() for client in clients}
    repeats = {client: Counter() for client in clients}
    mobility_orders = Counter()
    last_resume = {}
    sample_time = None
    precision = set()
    start = start_marker.search(console) if start_marker else None
    if start_marker and not start:
        console = ""
    elif start:
        console = console[start.end():]
    for line in console.splitlines():
        if sample := SAMPLE.match(line):
            sample_time = int(sample[2]) if int(sample[1]) == ACTIVE else None
        if sample_time is None:
            continue
        if order := MOBILITY_ESCAPE_ORDER.match(line):
            mobility_orders[order[1]] += 1
        if not (event := THREAT_EVENT.match(line)):
            continue
        client, reason = event.groups()
        if client not in reasons:
            continue
        native_time = EVENT_TIME.search(line)
        event_time = int(native_time[1]) if native_time else sample_time
        precision.add("game" if native_time else "sample")
        if reason is None:
            last_resume[client] = event_time
            continue
        reasons[client][reason] += 1
        if client in last_resume and 0 <= event_time - last_resume[client] <= 4000:
            repeats[client][reason] += 1
    timing = "mixed" if len(precision) > 1 else next(iter(precision), None)
    return {
        client: {"retreat_reasons": dict(reasons[client]), "retreats_within_4s": dict(repeats[client]),
                 "retreat_timing": timing, "mobility_escape_orders": mobility_orders[client]}
        for client in clients
    }


def first_ten_minute_creep_kills(events):
    counts = Counter()
    for line in events:
        event = LANE_CREEP_KILL.match(line)
        if event and int(event[1]) <= 600000:
            counts[event[2]] += 1
    return counts


def support_rotations(console, start_marker):
    marker = start_marker.search(console)
    active = {}
    rotations = []
    routes = {}
    for line in console[marker.end():].splitlines() if marker else ():
        if line.startswith(("LocalBotSupportRoute: ", "LocalBotSupportStop: ")):
            fields = dict(re.findall(r"(\w+)=(\S+)", line))
            client = fields.pop("client", None)
            if line.startswith("LocalBotSupportRoute: "):
                routes[client] = fields
            elif client in active:
                active[client]["stop"] = fields
            continue
        event = SUPPORT_EVENT.match(line)
        if not event:
            continue
        client, team, action, home, destination, stamp, reason, damage = event.groups()
        if action == "start":
            rotation = {"client": int(client), "team": int(team), "home_lane": int(home),
                        "support_lane": int(destination), "start_ms": int(stamp)}
            if reason and reason != "none":
                rotation["start_reason"] = reason
            if client in routes:
                rotation["route"] = routes.pop(client)
            active[client] = rotation
            rotations.append(rotation)
        elif client in active and action in ("reroute", "retarget"):
            key = "rally_updates" if action == "reroute" else "contact_switches"
            active[client][key] = active[client].get(key, 0) + 1
        elif client in active:
            active[client][f"{action}_ms"] = int(stamp)
            trip = active[client]
            if damage is not None and action == "arrive":
                trip["arrival_hero_damage"] = float(damage)
            if damage is not None and action in ("return", "death") and "arrival_hero_damage" in trip:
                trip.setdefault("assist_hero_damage", float(damage) - trip["arrival_hero_damage"])
            if reason and reason != "none":
                active[client][f"{action}_reason"] = reason
            if action in ("back", "death", "cancel"):
                active.pop(client)
    return rotations


def team_fight_events(console, start_marker, samples):
    marker = start_marker.search(console)
    orders = []
    for line in console[marker.end():].splitlines() if marker else ():
        if not line.startswith("LocalBotTeamFight: "):
            continue
        event = dict(FIELD.findall(line))
        client, ally = event["client"], event["ally"]
        timestamp = int(event["time"])
        nearby = (s["players"] for s in samples if s["phase"] == ACTIVE and
                  timestamp <= s["time"] <= timestamp + 4500)
        if event["event"] == "focus":
            event["confirmed"] = any(
                players.get(client, {}).get("combat_target") == event["target"] and
                players.get(ally, {}).get("combat_target") == event["target"]
                for players in nearby
            )
        else:
            origin = tuple(map(float, event["origin"].split()))
            goal = tuple(map(float, event["goal"].split()))
            event["confirmed"] = any(
                client in players and
                dist(tuple(map(float, players[client]["pos"].split()[:2])), goal) <= dist(origin, goal) - 150
                for players in nearby
            )
        orders.append(event)
    return orders


def team_siege_events(console, start_marker, samples):
    marker = start_marker.search(console)
    active = [s for s in samples if s["phase"] == ACTIVE]
    events = []
    for line in console[marker.end():].splitlines() if marker else ():
        if not line.startswith("LocalBotTeamSiege: "):
            continue
        event = dict(FIELD.findall(line))
        client, tower = event["client"], event["tower"]
        timestamp = int(event["time"])
        nearby = [s["players"] for s in active if timestamp <= s["time"] <= timestamp + 6500]
        if event["event"] == "join":
            ally = event["ally"]
            baseline = next((s["players"] for s in reversed(active) if s["time"] < timestamp), {})
            shared = [players for players in nearby if all(
                players.get(player, {}).get("tower_target") == tower for player in (client, ally))]
            event["confirmed"] = any(all(
                player in baseline and float(players[player]["building_damage"]) > float(baseline[player]["building_damage"])
                for player in (client, ally)
            ) for players in shared)
        else:
            center = tuple(map(float, event["center"].split()))
            origin = tuple(map(float, event["pos"].split()))
            safe_distance = float(event["range"])
            event["started_in_range"] = dist(origin, center) < safe_distance
            event["confirmed"] = any(
                client in players and players[client].get("tower_target") != tower and
                dist(tuple(map(float, players[client]["pos"].split()[:2])), center) >= safe_distance
                for players in nearby
            )
        events.append(event)
    return events


def team_defense_events(console, start_marker, samples, game_events):
    marker = start_marker.search(console)
    teams = {client: row["team"] for sample in samples for client, row in sample["players"].items()}
    defenses = []
    pending = {}
    for line in console[marker.end():].splitlines() if marker else ():
        if line.startswith("LocalBotDefenseLock: "):
            lock = dict(FIELD.findall(line))
            order = pending.get(lock["client"])
            if order and order["target"] == lock["target"] and 0 <= int(lock["time"]) - int(order["time"]) <= 4500:
                order["lock_ms"] = int(lock["time"])
                order["target_confirmed"] = True
            continue
        if not line.startswith("LocalBotTeamDefense: "):
            continue
        event = dict(FIELD.findall(line))
        client = event["client"]
        timestamp = int(event["time"])
        event["target_confirmed"] = any(
            s["phase"] == ACTIVE and timestamp <= s["time"] <= timestamp + 4500 and
            s["players"].get(client, {}).get("creep_target") == event["target"] for s in samples
        )
        event["creep_killed_near_tower"] = False
        event["team_cleared_creep"] = False
        defenses.append(event)
        pending[client] = event
    for line in game_events:
        kill = DEFENSE_CREEP_KILL.match(line)
        if not kill:
            continue
        stamp, x, y, client, team, creep = kill.groups()
        # The kill log lacks a target entity ID. Attribute each kill once to
        # a nearby order from the same team, preferring the killer's own order.
        candidates = (e for e in reversed(defenses)
                      if teams.get(e["client"]) == team and e["creep"] == creep and
                      0 <= int(stamp) - int(e["match"]) <= 9000 and
                      dist(tuple(map(float, e["pos"].split())), (int(x), int(y))) <= 300)
        order = max(candidates, key=lambda e: (e["client"] == client, e["target_confirmed"]), default=None)
        if order:
            order["team_cleared_creep"] = True
            if order["client"] == client:
                order["creep_killed_near_tower"] = True
    return defenses


def pet_summary(events, clients):
    summary = {client: {"pet_tower_damage": 0.0, "pet_deaths": 0, "pet_deaths_to_towers": 0}
               for client in clients}
    for line in events:
        match = PET_DEATH.match(line)
        if match and match[1] in summary:
            summary[match[1]]["pet_deaths"] += 1
            if TOWER_ATTACKER.search(line):
                summary[match[1]]["pet_deaths_to_towers"] += 1
        elif PET_ATTACKER.search(line):
            damage = TOWER_DAMAGE.match(line)
            if damage and damage[1] in summary:
                summary[damage[1]]["pet_tower_damage"] += float(damage[2])
    for stats in summary.values():
        stats["pet_tower_damage"] = round(stats["pet_tower_damage"], 2)
    return summary


def spell_creep_damage(events, clients):
    by_client = {client: Counter() for client in clients}
    for line in events:
        match = SPELL_CREEP_DAMAGE.match(line)
        if match and match[1] in by_client:
            by_client[match[1]][match[2]] += float(match[3])
    return {client: {spell: round(damage, 2) for spell, damage in totals.items()}
            for client, totals in by_client.items()}


def base_return_stalls(samples, clients):
    anchors = {}
    longest = dict.fromkeys(clients, 0)
    for sample in samples:
        if sample["phase"] != ACTIVE:
            continue
        for client in clients:
            player = sample["players"].get(client, {})
            if (player.get("mode") not in ("retreat", "recover_supply") or
                    player.get("return_reason") in (None, "none") or player.get("stash_access") != "0"):
                anchors.pop(client, None)
                continue
            position = tuple(float(axis) for axis in player["pos"].split()[:2])
            time_ms = sample["time"]
            since, origin = anchors.get(client, (time_ms, position))
            if dist(position, origin) >= 125:
                since, origin = time_ms, position
            anchors[client] = since, origin
            longest[client] = max(longest[client], time_ms - since)
    return {client: round(ms / 1000, 1) for client, ms in longest.items()}


def run(args):
    token = "Match_" + uuid.uuid4().hex[:10]
    start_marker = re.compile(rf"(?m)^{token}\r*$")
    bot_hero = HEROES[args.bot_hero]
    player_hero = HEROES[player_hero_key(args)]
    report = {
        "opponent": args.opponent, "scale": args.scale, "volume_percent": args.volume, "samples": [],
        "bot_hero": bot_hero, "player_hero": player_hero,
        "lane_minutes": args.lane_window,
        "quick": args.quick,
        "five_v_five": args.five_v_five,
        "server_sha256": sha256((SCRIPTS / "server.dll").read_bytes()).hexdigest(),
    }
    OUT.mkdir(parents=True, exist_ok=True)
    quick_option = " easymode:true" if args.quick and not args.five_v_five else ""
    hero_definitions = bundled_hero_definitions(SCRIPTS.parent / "heroes")
    hero_pool = hero_definitions[player_hero].get("team", "").lower()
    draft_option = " devheroes:true" if hero_pool.startswith("dev_") else ""
    test_draft = "true" if hero_pool.startswith("dis_") else "false"
    short_match = "true" if args.quick else "false"
    team_match = "true" if args.five_v_five else "false"
    team_size = 5 if args.five_v_five else 1
    (SCRIPTS / f"{PROFILE}.cfg").write_text(f'''Sleep 4000
Set sv_localHeroBot true
Set sv_localHeroBotHero Hero_{bot_hero}
Set sv_autosaveGameLog true
StartGame practice "{token}" "map:caldavar mode:normal teamsize:{team_size} spectators:0 referees:0 cheats:false{quick_option}{draft_option}"
Set cnohLocalShortMatch {short_match}
Set sv_localHeroBotSpellTrace true
Set sv_localHeroBotSupportTrace {team_match}
Set sv_localHeroBotFiveVsFive {team_match}
Set sv_localHeroBotLineup {args.lineup or "balanced"}
Set sv_localHeroBotReverseLineup {str(args.reverse_lineup).lower()}
Set sv_localHeroBotTests true
LocalBotItemTest 30 log
Set sv_localHeroBotTests {test_draft}
Echo {token}
Set sv_preMatchTime 5000
Set sv_heroSelectTime 10000
@poll
LocalBotPlay Hero_{player_hero}
LocalBotStatus
FlushLogs
Exec /scripts/cnoh-bot-match-request.cfg
Sleep 2500
Goto poll
''', encoding="ascii")
    REQUEST.write_text("", encoding="ascii")

    launcher = ROOT / "scripts/windows/start-validation.ps1"
    launched = subprocess.run(
        ["powershell.exe", "-NoProfile", "-File", str(launcher), "-Profile", PROFILE,
         "-VolumePercent", str(args.volume)],
        capture_output=True, text=True, check=False,
    )
    if launched.returncode:
        raise RuntimeError(launched.stdout + launched.stderr)
    print(launched.stdout.strip(), flush=True)
    kernel, process = open_game_process(launched.stdout)

    started = time.monotonic()
    deadline = started + MATCH_START_TIMEOUT_SECONDS
    target_minutes = args.lane_window or args.minutes
    first_match_time = None
    last_minute = -1
    console_offset = 0
    found_match = False
    try:
        while time.monotonic() < deadline:
            if kernel.WaitForSingleObject(process, 0) != WAIT_TIMEOUT:
                report["process_exited_early"] = True
                return report
            console_tail, console_offset = read_log_chunk(PROFILE_DIR / "console.log",
                                                          console_offset if found_match else 0)
            for line in console_tail.splitlines():
                if not found_match:
                    found_match = line == token
                    continue
                match = SAMPLE.match(line)
                if match:
                    report["samples"].append({
                        "phase": int(match[1]), "time": int(match[2]), "players": {},
                    })
                elif line.startswith("LocalBot: client=") and report["samples"]:
                    data = {key: value.strip() for key, value in FIELD.findall(line)}
                    report["samples"][-1]["players"][data.pop("client")] = data
            if report["samples"]:
                sample = report["samples"][-1]
                bot = sample["players"].get("30")
                if sample["phase"] == ENDED:
                    for line in match_log(token).splitlines():
                        end = GAME_END.match(line)
                        if end:
                            report["match_ms"] = int(end[1])
                            report["winner"] = int(end[2])
                            return report
                if sample["phase"] == ACTIVE and bot and int(bot["hero_index"]) != 4294967295:
                    if first_match_time is None:
                        if args.five_v_five and len(sample["players"]) != 9:
                            time.sleep(1)
                            continue
                        if not args.five_v_five and bot.get("hero") != f"Hero_{bot_hero}":
                            report["error"] = f"Expected Hero_{bot_hero}, got {bot.get('hero')}"
                            return report
                        pick = PLAYER_DRAFT.search(match_log(token))
                        if pick is None:
                            time.sleep(1)
                            continue
                        if pick.groups() != ("SELECT", player_hero):
                            report["error"] = f"Player draft was {pick[1]} Hero_{pick[2]}, expected SELECT Hero_{player_hero}"
                            return report
                        first_match_time = sample["time"]
                        deadline = time.monotonic() + 180 + target_minutes * 60
                        commands = [
                            f"Set host_timeScale {args.scale}",
                            "Set svr_maxFramesPerHostFrame 5",
                            "Set sv_localHeroBotTests false",
                        ]
                        if args.opponent == "auto":
                            commands.append("LocalBotControl 0 true")
                        send(token, "play", *commands)
                    elapsed = sample["time"] - first_match_time
                    report["elapsed_ms"] = elapsed
                    minute = elapsed // 60000
                    if minute > last_minute:
                        last_minute = minute
                        stats = " ".join(f"{name}={bot[name]}" for name in (
                            "mode", "level", "creep_kills", "deaths", "respawns",
                            "hero_damage", "building_damage", "base_returns", "recoveries",
                        ))
                        print(f"{minute:02d}m {stats}", flush=True)
                    if elapsed >= target_minutes * 60000:
                        report["limit_reached"] = True
                        return report
            time.sleep(1)
        report["timed_out"] = True
        return report
    finally:
        report["wall_seconds"] = round(time.monotonic() - started)
        native = match_log(token)
        console = read_log(PROFILE_DIR / "console.log")
        events = native.splitlines()
        report["objectives"] = [line for line in events if OBJECTIVE_EVENT.match(line)]
        report["abilities"] = {}
        report["participants"] = {
            "0": {"hero": player_hero, "team": 1, "tower_damage": 0.0},
            "30": {"hero": bot_hero, "team": 2, "tower_damage": 0.0},
        }
        if args.five_v_five:
            report["lineup"] = args.lineup
            report["reverse_lineup"] = args.reverse_lineup
            spawned = max((s["players"] for s in report["samples"] if s["phase"] == ACTIVE),
                          key=len, default={})
            report["participants"] = {client: {"hero": row["hero"].removeprefix("Hero_"),
                                              "team": int(row["team"]), "lane": int(row["lane"]),
                                              "tower_damage": 0.0}
                                      for client, row in spawned.items() if row["hero"].startswith("Hero_")}
        creep_casts = {client: Counter() for client in report["participants"]}
        for line in events:
            ability = ABILITY_USE.match(line)
            if ability:
                player, name = ability.groups()
                counts = report["abilities"].setdefault(player, {})
                counts[name] = counts.get(name, 0) + 1
                if player in creep_casts and LANE_CREEP_TARGET.search(line):
                    creep_casts[player][name] += 1
        report["ultimate_orders"] = spell_orders(console, start_marker, events, "LocalBotUltimate: ")
        report["cover_shots"] = spell_orders(console, start_marker, events, "LocalBotCoverShot: ")
        report["rescue_orders"] = spell_orders(console, start_marker, events, "LocalBotRescue: ")
        threat = threat_summary(console, report["participants"], start_marker)
        pets = pet_summary(events, report["participants"])
        creep_spell_damage = spell_creep_damage(events, report["participants"])
        stalled_returns = base_return_stalls(report["samples"], report["participants"])
        duration = report.get("match_ms") or report.get("elapsed_ms", 0)
        opening_kills = first_ten_minute_creep_kills(events) if duration >= 600000 else None
        assemblies = {client: Counter() for client in report["participants"]}
        for line in events:
            item = ASSEMBLED_ITEM.match(line)
            if item and item[1] in assemblies:
                assemblies[item[1]][item[2]] += 1
        for line in report["objectives"]:
            match = TOWER_DAMAGE.match(line)
            if match and match[1] in report["participants"]:
                report["participants"][match[1]]["tower_damage"] += float(match[2])
        for client, participant in report["participants"].items():
            participant["tower_damage"] = round(participant["tower_damage"], 2)
            participant.update(pets[client])
            participant.update(threat[client])
            participant["assembled_items"] = dict(assemblies[client])
            participant["ability_activations"] = report["abilities"].get(client, {})
            participant["lane_creep_ability_activations"] = dict(creep_casts[client])
            participant["lane_creep_spell_damage"] = creep_spell_damage[client]
            participant[BASE_RETURN_STALL_FIELD] = stalled_returns[client]
            if opening_kills is not None:
                participant["lane_creep_kills_at_10"] = opening_kills[client]
            core_ability = CORE_ABILITIES.get(participant["hero"])
            if core_ability:
                participant["core_ability"] = core_ability
                participant["core_activations"] = participant["ability_activations"].get(core_ability, 0)
            for sample in reversed(report["samples"]):
                stats = sample["players"].get(client)
                if sample["phase"] in (ACTIVE, ENDED) and stats and stats.get("hero") == f'Hero_{participant["hero"]}':
                    for field in ("creep_kills", "deaths", "hero_damage", "building_damage", "base_returns",
                                  "threat_retreats", "mana_returns", "runes_used", "health_potions",
                                  "mana_potions", "gold", "gold_spent", "gold_returns"):
                        participant[field] = int(stats[field])
                    break
        report["checks"] = {
            "player_uses_expected_hero": f'PLAYER_SELECT player:0 hero:"Hero_{player_hero}"' in events,
            "bot_uses_expected_hero": any(
                line.startswith("ABILITY_UPGRADE ") and ' player:30 ' in line and
                f' name:"Ability_{bot_hero}' in line for line in events
            ),
        }
        if args.five_v_five:
            participants = report["participants"]
            expected = {(team, lane, hero) for team, side in enumerate(lineup_sides(args), 1)
                        for lane, hero in zip((2, 1, 1, 3, 3), side.split())}
            report["checks"]["lineup_matches_teams_and_lanes"] = expected == {
                (p["team"], p["lane"], p["hero"]) for p in participants.values()}
            report["checks"].pop("bot_uses_expected_hero")
            report["checks"]["ten_distinct_heroes_spawned"] = (
                len(participants) == 10 and len({p["hero"] for p in participants.values()}) == 10)
            report["checks"]["both_teams_use_two_one_two_lanes"] = all(
                Counter(p["lane"] for p in participants.values() if p["team"] == team) == {1: 2, 2: 1, 3: 2}
                for team in (1, 2)
            )
            report["checks"]["bots_farm_creeps_in_all_three_lanes"] = {
                p["lane"] for p in participants.values() if p.get("creep_kills", 0) > 0} == {1, 2, 3}
            report["support_rotations"] = support_rotations(console, start_marker)
            trips = report["support_rotations"]
            report["support_summary"] = {
                "starts": len(trips),
                "arrivals": sum("arrive_ms" in trip for trip in trips),
                "with_hero_damage": sum(trip.get("assist_hero_damage", 0) > 0 for trip in trips),
                "already_home": sum("return_ms" in trip and trip["return_ms"] == trip.get("back_ms")
                                    for trip in trips),
                "misses": dict(Counter(trip["missed_reason"] for trip in trips if "missed_reason" in trip)),
            }
            report["team_fight_orders"] = team_fight_events(console, start_marker, report["samples"])
            report["team_siege_orders"] = team_siege_events(console, start_marker, report["samples"])
            report["team_defense_orders"] = team_defense_events(console, start_marker, report["samples"], events)
            if args.check_defense:
                defenses = report["team_defense_orders"]
                report["checks"]["bots_target_creeps_attacking_friendly_towers"] = any(
                    e["target_confirmed"] for e in defenses)
                report["checks"]["team_clears_siege_creep_after_defense"] = any(
                    e["creep"].endswith("Siege") and e["team_cleared_creep"] and
                    (e["target_confirmed"] or e["creep_killed_near_tower"]) for e in defenses)
            if args.check_siege:
                siege = report["team_siege_orders"]
                report["checks"]["allies_damage_same_covered_tower"] = any(
                    e["event"] == "join" and e["confirmed"] for e in siege)
                report["checks"]["allies_convert_combat_to_tower_pressure"] = any(
                    e["event"] == "join" and e["post_fight"] == "1" and e["confirmed"] for e in siege)
                report["checks"]["bot_leaves_tower_when_cover_is_lost"] = any(
                    e["event"] == "cover_lost" and e["confirmed"] for e in siege)
            if args.check_teamfight:
                team_fights = report["team_fight_orders"]
                focus = [order for order in team_fights if order["event"] == "focus" and order["confirmed"]]
                report["checks"]["allies_focus_same_hero"] = bool(focus)
                report["checks"]["allies_follow_up_shared_target"] = any(order["follow"] == "1" for order in focus)
                report["checks"]["allies_fall_back_after_ally_retreat"] = any(
                    order["event"] == "withdraw" and order["confirmed"] for order in team_fights)
            if args.check_support:
                trips = report["support_rotations"]
                arrived = [trip for trip in trips if trip["home_lane"] != trip["support_lane"] and
                           0 < trip.get("arrive_ms", 0) - trip["start_ms"] <= 15000]
                report["checks"]["cross_lane_support_arrives_during_combat"] = bool(arrived)
                report["checks"]["support_returns_to_original_lane"] = any(
                    0 < trip.get("back_ms", 0) - trip["return_ms"] <= 35000
                    for trip in arrived if "return_ms" in trip)
        if args.lane_window:
            report["checks"]["lane_window_completed"] = bool(report.get("limit_reached")) or report.get("winner") in (1, 2)
        else:
            report["checks"]["match_finished"] = report.get("winner") in (1, 2)
            finish = next((match for line in events if (match := BASE_DESTROYED.match(line))), None)
            if finish:
                report["base_destroyed"] = {"time": int(finish[1]), "attacking_team": int(finish[2]),
                                            "faction": finish[3]}
            report["checks"]["winner_destroys_the_enemy_base"] = bool(
                finish and int(finish[2]) == report.get("winner") and int(finish[1]) == report.get("match_ms") and
                finish[3] == ("Hellbourne" if finish[2] == "1" else "Legion"))
            if any(row["mobility_escape_orders"] for row in report["participants"].values()):
                report["checks"]["mobility_does_not_stall_a_base_return"] = all(
                    row[BASE_RETURN_STALL_FIELD] < 120
                    for row in report["participants"].values() if row["mobility_escape_orders"])
        if (args.quick or args.five_v_five) and report.get("match_ms"):
            # Report stomps separately. Never stop a live game at either boundary.
            elapsed = report["match_ms"]
            report["pace"] = ("early" if elapsed < 25 * 60000 else
                              "late" if elapsed > QUICK_TARGET_MS else "on_target")
        if args.quick and not args.five_v_five:
            report["checks"]["short_match_uses_faster_economy"] = any(
                line.startswith("INFO_SETTINGS ") and "Option_EasyMode" in line for line in events)
            siege = FIRST_SHORT_SIEGE.search(console)
            if siege:
                report["first_siege_wave"] = {"wave": int(siege[1]), "time": int(siege[2])}
            report["wave_formations"] = [{"index": int(index), "wave": int(wave), "time": int(timestamp)}
                                         for index, wave, timestamp in SHORT_FORMATION.findall(console)]
            report["checks"]["short_match_spawns_earlier_siege_creeps"] = bool(siege and 0 < int(siege[1]) <= 6)
            report["checks"]["match_finishes_within_target_time"] = (
                0 < report.get("match_ms", 0) <= QUICK_TARGET_MS)
        elif args.five_v_five:
            if args.quick:
                report["checks"]["team_preserves_normal_economy"] = any(
                    line.startswith("INFO_SETTINGS ") and "Option_EasyMode" not in line for line in events)
                if report.get("match_ms", 0) > 16 * 60000:
                    report["checks"]["team_late_push"] = "LocalBotTeamPush: wave=30 " in console
            report["checks"]["both_teams_attack_buildings"] = all(
                any(p["team"] == team and p.get("building_damage", 0) > 0 for p in report["participants"].values())
                for team in (1, 2)
            )
        elif not args.lane_window:
            report["checks"]["bot_dealt_building_damage"] = any(
                float(sample["players"].get("30", {}).get("building_damage", 0)) > 0
                for sample in report["samples"]
            )
        if args.opponent == "idle":
            report["checks"]["bot_won_against_idle_opponent"] = report.get("winner") == 2
            if not args.quick:
                report["checks"]["bot_attacked_enemy_base"] = any(
                    BOT_BASE_DAMAGE.match(line) for line in report["objectives"]
                )
        else:
            report["checks"]["opponent_controller_active"] = any(
                "0" in sample["players"] for sample in report["samples"]
            )
            if not (args.lane_window or args.quick):
                report["checks"]["heroes_engaged"] = any(
                    float(player["hero_damage"]) > 0
                    for sample in report["samples"] for player in sample["players"].values()
                )
                for client, hero in (() if args.five_v_five else (("30", bot_hero), ("0", player_hero))):
                    if hero in CORE_ABILITIES:
                        report["checks"][f"{hero.lower()}_uses_core_ability"] = (
                            report["participants"][client]["core_activations"] > 0
                        )
        if args.bot_hero == "hammerstorm" and not (args.five_v_five or args.lane_window or args.quick):
            report["checks"]["hammerstorm_equips_own_build"] = all(
                any(line.startswith(event) and " player:30 " in line and f' item:"{item}"' in line
                    for line in events)
                for event, item in (("ITEM_PURCHASE ", "Item_IronBuckler"), ("ITEM_ASSEMBLE ", "Item_Steamboots"))
            )
            report["checks"]["hammerstorm_casts_ultimate_on_self"] = any(
                ' player:30 ' in line and ' name:"Ability_Hammerstorm4" ' in line and
                line.endswith(' target:"Hero_Hammerstorm" owner:30')
                for line in events if line.startswith("ABILITY_ACTIVATE ")
            )
            if args.opponent == "auto":
                report["checks"]["hammerstorm_casts_stun_on_opponent"] = any(
                    ' player:30 ' in line and ' name:"Ability_Hammerstorm1" ' in line and
                    line.endswith(f' target:"Hero_{player_hero}" owner:0')
                    for line in events if line.startswith("ABILITY_ACTIVATE ")
                )
            else:
                visits = list(secret_shop_purchases(console))
                report["secret_shop_purchases"] = [sorted(items) for items in visits]
                report["checks"]["hammerstorm_buys_both_helm_parts_in_one_trip"] = any(
                    {"Item_Lifetube", "Item_Beastheart"} <= items for items in visits
                )
                report["checks"]["hammerstorm_assembles_helm"] = any(
                    line.startswith("ITEM_ASSEMBLE ") and ' player:30 ' in line and
                    ' item:"Item_Shield2"' in line for line in events
                )
        report["passed"] = all(report["checks"].values())
        stem = OUT / args.label
        try:
            stem.with_suffix(".json").write_text(json.dumps(report, indent=2), encoding="utf-8")
            stem.with_suffix(".console.log").write_text(console, encoding="utf-8")
            stem.with_suffix(".game.log").write_text(native, encoding="utf-8")
        finally:
            try:
                if kernel.WaitForSingleObject(process, 0) == WAIT_TIMEOUT:
                    send(token, "quit", "Set host_timeScale 1", "Quit")
                    kernel.WaitForSingleObject(process, 20000)
            finally:
                kernel.CloseHandle(process)
        print(f"Report: {stem.with_suffix('.json')}", flush=True)


def load_swaps(label):
    path = OUT / f"{label}-swaps.json"
    return json.loads(path.read_text(encoding="utf-8"))


def save_swaps(label, report_names, reports):
    first = reports[0]
    hashes = {report["server_sha256"] for report in reports}
    summary = {
        "passed": len(hashes) == 1 and all(report["passed"] for report in reports),
        "same_server_build": len(hashes) == 1,
        "volume_percent": first["volume_percent"],
        "scale": first["scale"],
        "lane_minutes": first["lane_minutes"],
        "quick": first["quick"],
        "matches": [
            {"report": name, "winner": report.get("winner"),
             "match_ms": report.get("match_ms"), "elapsed_ms": report.get("elapsed_ms"),
             "base_destroyed": report.get("base_destroyed"),
             "server_sha256": report["server_sha256"], "wall_seconds": report["wall_seconds"],
             "participants": list(report["participants"].values()), "checks": report["checks"]}
            for name, report in zip(report_names, reports)
        ],
    }
    path = OUT / f"{label}-swaps.json"
    path.write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(f"Swap comparison: {path}", flush=True)
    return summary


def check_baseline(args, baseline):
    if baseline["volume_percent"] != args.volume:
        raise ValueError("comparison reports use different volume settings")
    if baseline.get("scale", args.scale) != args.scale:
        raise ValueError("comparison reports use different game time scales")
    if baseline.get("lane_minutes") != args.lane_window:
        raise ValueError("comparison requires the same lane window")
    if baseline.get("quick", False) != args.quick:
        raise ValueError("comparison requires the same match rules")
    heroes = HEROES[args.bot_hero], HEROES[player_hero_key(args)]
    matches = baseline["matches"]
    if len(matches) != 2:
        raise ValueError("comparison requires both sides of the same matchup")
    for match, expected in zip(matches, (heroes, heroes[::-1])):
        actual = {(row["hero"], row["team"]) for row in match["participants"]}
        if actual != {(expected[0], 2), (expected[1], 1)}:
            raise ValueError("comparison requires the same heroes on the same teams")


def matchup_stats(match):
    players = {(row["hero"], row["team"]): dict(row) for row in match["participants"]}
    if len(players) != 2:
        raise ValueError("Expected two participants in each match")
    report_path = OUT / match["report"]
    if any("ability_activations" not in row for row in players.values()):
        abilities = json.loads(report_path.read_text(encoding="utf-8")).get("abilities", {})
        for (_, team), row in players.items():
            row["ability_activations"] = abilities.get("0" if team == 1 else "30", {})
    if any(BASE_RETURN_STALL_FIELD not in row for row in players.values()):
        samples = json.loads(report_path.read_text(encoding="utf-8")).get("samples", [])
        stalled_returns = base_return_stalls(samples, ("0", "30"))
        for (_, team), row in players.items():
            row[BASE_RETURN_STALL_FIELD] = stalled_returns["0" if team == 1 else "30"]
    if any("retreat_reasons" not in row for row in players.values()):
        console = report_path.with_suffix(".console.log").read_text(encoding="utf-8")
        report["ultimate_orders"] = spell_orders(console, start_marker, events, "LocalBotUltimate: ")
        report["cover_shots"] = spell_orders(console, start_marker, events, "LocalBotCoverShot: ")
        report["rescue_orders"] = spell_orders(console, start_marker, events, "LocalBotRescue: ")
        threat = threat_summary(console, ("0", "30"))
        for (_, team), row in players.items():
            row.update(threat["0" if team == 1 else "30"])
    duration = match.get("match_ms") or match.get("elapsed_ms")
    game_log = report_path.with_suffix(".game.log")
    needs_opening_kills = (duration and duration >= 600000 and
                          any("lane_creep_kills_at_10" not in row for row in players.values()))
    needs_pet_stats = any("pet_tower_damage" not in row for row in players.values()) and game_log.is_file()
    needs_spell_damage = any("lane_creep_spell_damage" not in row for row in players.values()) and game_log.is_file()
    if needs_opening_kills or needs_pet_stats or needs_spell_damage:
        events = game_log.read_text(encoding="utf-8").splitlines()
    if needs_opening_kills:
        opening_kills = first_ten_minute_creep_kills(events)
        for (_, team), row in players.items():
            row["lane_creep_kills_at_10"] = opening_kills["0" if team == 1 else "30"]
    if needs_pet_stats:
        pets = pet_summary(events, ("0", "30"))
        for (_, team), row in players.items():
            row.update(pets["0" if team == 1 else "30"])
    if needs_spell_damage:
        creep_spell_damage = spell_creep_damage(events, ("0", "30"))
        for (_, team), row in players.items():
            row["lane_creep_spell_damage"] = creep_spell_damage["0" if team == 1 else "30"]
    for row in players.values():
        row["hero_retreats"] = row["retreat_reasons"].get("heroes", 0)
        row["rapid_hero_retreats"] = row["retreats_within_4s"].get("heroes", 0)
        if duration:
            for field in RATE_FIELDS:
                if field in row:
                    row[f"{field}_per_10_min"] = round(row[field] * 600000 / duration, 2)
    return players


def compare_swaps(before_label, before, after_label, after):
    if before["volume_percent"] != after["volume_percent"]:
        raise ValueError("Comparison reports use different volume settings")
    if len(before["matches"]) != 2 or len(after["matches"]) != 2:
        raise ValueError("Comparison requires two sides in both reports")
    paired = []
    for old_match, new_match in zip(before["matches"], after["matches"]):
        old, new = matchup_stats(old_match), matchup_stats(new_match)
        if old.keys() != new.keys():
            raise ValueError("Comparison requires the same heroes on the same teams")
        rows = []
        for (hero, team), current in new.items():
            previous = old[(hero, team)]
            tracked = (*COMPARE_FIELDS, "hero_retreats", "rapid_hero_retreats",
                       *(f"{field}_per_10_min" for field in RATE_FIELDS))
            delta = {field: round(current[field] - previous[field], 2)
                     for field in tracked if field in current and field in previous}
            if "ability_activations" in previous and "ability_activations" in current:
                previous_abilities = previous["ability_activations"]
                current_abilities = current["ability_activations"]
                delta["ability_activations"] = {
                    name: current_abilities.get(name, 0) - previous_abilities.get(name, 0)
                    for name in sorted(previous_abilities.keys() | current_abilities.keys())
                }
            rows.append({"hero": hero, "team": team, "before": previous, "after": current, "delta": delta})
        paired.append({"before": old_match, "after": new_match, "participants": rows})
    path = OUT / f"{after_label}-vs-{before_label}.json"
    path.write_text(json.dumps({"volume_percent": after["volume_percent"], "matches": paired}, indent=2),
                    encoding="utf-8")
    print(f"Before/after report: {path}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--opponent", choices=("idle", "auto"), default="idle")
    parser.add_argument("--bot-hero", choices=tuple(HEROES), default="pyromancer", metavar="HERO")
    parser.add_argument("--player-hero", choices=tuple(HEROES), metavar="HERO", help="override the other side's hero")
    parser.add_argument("--swap", action="store_true", help="run both sides of an automated matchup")
    parser.add_argument("--compare-to", metavar="BASELINE_LABEL",
                        help="compare both sides to a saved swap report")
    parser.add_argument("--scale", type=int, choices=range(1, 5), default=3)
    parser.add_argument("--minutes", type=int, default=55)
    parser.add_argument("--lane-window", type=int, metavar="MINUTES",
                        help="measure the opening lane for this many game minutes")
    parser.add_argument("--quick", action="store_true", help="use faster 1v1 economy or late 5v5 waves")
    parser.add_argument("--five-v-five", action="store_true", help="validate a full 5v5 bot match")
    parser.add_argument("--lineup", choices=LINEUPS, help="5v5 roster preset (default balanced)")
    parser.add_argument("--reverse-lineup", action="store_true", help="exchange 5v5 teams and keep each hero's lane")
    parser.add_argument("--check-support", action="store_true", help="also require a complete 5v5 support rotation")
    parser.add_argument("--check-teamfight", action="store_true", help="also require shared focus, follow-up and withdrawal")
    parser.add_argument("--check-siege", action="store_true", help="also require coordinated 5v5 tower pressure and disengagement")
    parser.add_argument("--check-defense", action="store_true", help="also require successful 5v5 tower defense")
    parser.add_argument("--volume", type=int, default=15, metavar="PERCENT")
    parser.add_argument("--label", default="bot-match-runtime-validation")
    args = parser.parse_args()
    if (args.lineup or args.reverse_lineup) and not args.five_v_five:
        parser.error("--lineup and --reverse-lineup require --five-v-five")
    if (args.check_support or args.check_teamfight or args.check_siege or args.check_defense) and not args.five_v_five:
        parser.error("5v5 behavior checks require --five-v-five")
    if args.five_v_five:
        if args.swap or args.lane_window or args.player_hero or args.bot_hero != 'pyromancer':
            parser.error('--five-v-five uses preset teams and a full match')
        args.opponent = 'auto'
        args.lineup = args.lineup or "balanced"
        args.bot_hero = lineup_sides(args)[1].split()[0].lower()
    if args.swap and args.opponent != "auto":
        parser.error("--swap requires --opponent auto")
    if args.lane_window is not None and (args.lane_window <= 0 or args.opponent != "auto" or args.quick):
        parser.error("--lane-window requires positive minutes and --opponent auto and is separate from --quick")
    if args.compare_to and (not args.swap or args.compare_to == args.label or
                            not re.fullmatch(r"[a-zA-Z0-9_-]+", args.compare_to)):
        parser.error("--compare-to requires --swap and a distinct baseline label")
    if not 0 <= args.volume <= 100:
        parser.error("volume must be between 0 and 100")
    if args.minutes <= 0 or not re.fullmatch(r"[a-zA-Z0-9_-]+", args.label):
        parser.error("provide positive minutes and a report label of letters, digits, underscores or hyphens")
    OUT.mkdir(parents=True, exist_ok=True)
    baseline = None
    if args.compare_to:
        try:
            baseline = load_swaps(args.compare_to)
            check_baseline(args, baseline)
        except (OSError, ValueError, KeyError, TypeError) as error:
            parser.error(f"cannot read baseline report: {error}")
    with (OUT / "bot-match-validation.lock").open("a+b") as lock:
        lock.seek(0)
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError:
            parser.exit(1, "A local match validation is already running.\n")
        runs = [args]
        if args.swap:
            player_hero = player_hero_key(args)
            runs = [
                argparse.Namespace(**{**vars(args), "player_hero": player_hero,
                                      "label": f"{args.label}-hellbourne"}),
                argparse.Namespace(**{**vars(args), "bot_hero": player_hero, "player_hero": args.bot_hero,
                                      "label": f"{args.label}-legion"}),
            ]
        reports = [run(config) for config in runs]
        passed = all(report["passed"] for report in reports)
        if args.swap:
            summary = save_swaps(args.label, [f"{config.label}.json" for config in runs], reports)
            passed = summary["passed"]
            if baseline:
                try:
                    compare_swaps(args.compare_to, baseline, args.label, summary)
                except (OSError, ValueError, KeyError) as error:
                    parser.exit(1, f"Cannot compare swap reports: {error}\n")
    if not passed:
        for config, report in zip(runs, reports):
            failures = [name for name, ok in report["checks"].items() if not ok]
            if failures:
                print(f'{config.label} failed {", ".join(failures)}', flush=True)
        parser.exit(1, "See the validation report for details.\n")


if __name__ == "__main__":
    main()
