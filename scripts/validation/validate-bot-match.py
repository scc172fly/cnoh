"""Run a native local 1v1 from hero selection through the ordinary match result."""

import argparse
import ctypes
from ctypes import wintypes
from hashlib import sha256
import json
import msvcrt
from pathlib import Path
import re
import subprocess
import time
import uuid


ROOT = Path(__file__).resolve().parents[2]
PROFILE = "cnoh-bot-match-validation"
SCRIPTS = ROOT / "Heroes of Newerth/game/scripts"
REQUEST = SCRIPTS / "cnoh-bot-match-request.cfg"
PROFILE_DIR = Path.home() / "Documents/Heroes of Newerth" / PROFILE / "game"
OUT = ROOT / ".local/logs"
SAMPLE = re.compile(r"^LocalBot: count=\d+ phase=(\d+) local=1 time=(\d+)$")
FIELD = re.compile(r"(\w+)=([^=]*?)(?= \w+=|$)")
GAME_END = re.compile(r'^GAME_END time:(\d+) winner:"([12])"$')
OBJECTIVE_EVENT = re.compile(
    r'^(?:DAMAGE|KILL)\b.*\btarget:"Building_[^"]*(?:Tower|Barracks|Base)"'
)
BOT_BASE_DAMAGE = re.compile(r'^DAMAGE\b.*\bplayer:30\b.*\btarget:"Building_LegionBase"')
ABILITY_USE = re.compile(r'^ABILITY_ACTIVATE\b.*\bplayer:(\d+)\b.*\bname:"([^"]+)"')
HEROES = {"pyromancer": "Pyromancer", "hammerstorm": "Hammerstorm"}
ACTIVE = 6
ENDED = 7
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


def read_log(path):
    try:
        data = path.read_bytes()
    except FileNotFoundError:
        return ""
    encoding = "utf-16" if data.startswith(b"\xff\xfe") else "utf-8"
    text = data.decode(encoding, errors="replace")
    return text[:text.rfind("\n") + 1]


def send(token, name, *commands):
    guard = f"_{token}_{name}"
    pending = REQUEST.with_suffix(".tmp")
    pending.write_text(
        "\n".join((f"If #{guard}# Goto done", f"Set {guard} true",
                   *commands, "FlushLogs", "@done", "")),
        encoding="ascii",
    )
    pending.replace(REQUEST)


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


def run(args):
    token = "Match_" + uuid.uuid4().hex[:10]
    start_marker = re.compile(rf"(?m)^{token}\r*$")
    bot_hero = HEROES[args.bot_hero]
    player_hero = "Pyromancer" if args.bot_hero == "hammerstorm" else "Hammerstorm"
    report = {
        "opponent": args.opponent, "scale": args.scale, "samples": [],
        "bot_hero": bot_hero, "player_hero": player_hero,
        "server_sha256": sha256((SCRIPTS / "server.dll").read_bytes()).hexdigest(),
    }
    OUT.mkdir(parents=True, exist_ok=True)
    (SCRIPTS / f"{PROFILE}.cfg").write_text(f'''Sleep 4000
Set sv_localHeroBot true
Set sv_localHeroBotHero Hero_{bot_hero}
Set sv_autosaveGameLog true
StartGame practice "{token}" "map:caldavar mode:normal teamsize:1 spectators:0 referees:0 cheats:false"
Set sv_localHeroBotTests true
LocalBotItemTest 30 log
Set sv_localHeroBotTests false
Echo {token}
Set sv_preMatchTime 5000
Set sv_heroSelectTime 10000
@poll
LocalBotPlay
LocalBotStatus
FlushLogs
Exec /scripts/cnoh-bot-match-request.cfg
Sleep 2500
Goto poll
''', encoding="ascii")
    REQUEST.write_text("", encoding="ascii")

    launcher = ROOT / "scripts/windows/start-validation.ps1"
    launched = subprocess.run(
        ["powershell.exe", "-NoProfile", "-File", str(launcher), "-Profile", PROFILE],
        capture_output=True, text=True, check=False,
    )
    if launched.returncode:
        raise RuntimeError(launched.stdout + launched.stderr)
    print(launched.stdout.strip(), flush=True)
    kernel, process = open_game_process(launched.stdout)

    started = time.monotonic()
    deadline = started + 450
    first_match_time = None
    last_minute = -1
    indexed = 0
    try:
        while time.monotonic() < deadline:
            if kernel.WaitForSingleObject(process, 0) != WAIT_TIMEOUT:
                report["process_exited_early"] = True
                return report
            console = read_log(PROFILE_DIR / "console.log")
            marker = start_marker.search(console)
            if not marker:
                time.sleep(1)
                continue
            lines = console[marker.end():].splitlines()
            for line in lines[indexed:]:
                match = SAMPLE.match(line)
                if match:
                    report["samples"].append({
                        "phase": int(match[1]), "time": int(match[2]), "players": {},
                    })
                elif line.startswith("LocalBot: client=") and report["samples"]:
                    data = {key: value.strip() for key, value in FIELD.findall(line)}
                    report["samples"][-1]["players"][data.pop("client")] = data
            indexed = len(lines)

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
                        if bot.get("hero") != f"Hero_{bot_hero}":
                            report["error"] = f"Expected Hero_{bot_hero}, got {bot.get('hero')}"
                            return report
                        first_match_time = sample["time"]
                        deadline = time.monotonic() + 180 + args.minutes * 60
                        commands = [
                            f"Set host_timeScale {args.scale}",
                            "Set svr_maxFramesPerHostFrame 5",
                        ]
                        if args.opponent == "auto":
                            commands.append("LocalBotControl 0 true")
                        send(token, "play", *commands)
                    elapsed = sample["time"] - first_match_time
                    minute = elapsed // 60000
                    if minute > last_minute:
                        last_minute = minute
                        stats = " ".join(f"{name}={bot[name]}" for name in (
                            "mode", "level", "creep_kills", "deaths", "respawns",
                            "hero_damage", "building_damage", "base_returns", "recoveries",
                        ))
                        print(f"{minute:02d}m {stats}", flush=True)
                    if elapsed >= args.minutes * 60000:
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
        for line in events:
            ability = ABILITY_USE.match(line)
            if ability:
                player, name = ability.groups()
                counts = report["abilities"].setdefault(player, {})
                counts[name] = counts.get(name, 0) + 1
        report["checks"] = {
            "match_finished": report.get("winner") in (1, 2),
            "player_uses_expected_hero": f'PLAYER_SELECT player:0 hero:"Hero_{player_hero}"' in events,
            "bot_uses_expected_hero": any(
                line.startswith("ABILITY_UPGRADE ") and ' player:30 ' in line and
                f' name:"Ability_{bot_hero}' in line for line in events
            ),
            "bot_dealt_building_damage": any(
                float(sample["players"].get("30", {}).get("building_damage", 0)) > 0
                for sample in report["samples"]
            ),
        }
        if args.opponent == "idle":
            report["checks"]["bot_won_against_idle_opponent"] = report.get("winner") == 2
            report["checks"]["bot_attacked_enemy_base"] = any(
                BOT_BASE_DAMAGE.match(line) for line in report["objectives"]
            )
        else:
            report["checks"]["opponent_controller_active"] = any(
                "0" in sample["players"] for sample in report["samples"]
            )
            report["checks"]["heroes_engaged"] = any(
                float(player["hero_damage"]) > 0
                for sample in report["samples"] for player in sample["players"].values()
            )
        if args.bot_hero == "hammerstorm":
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--opponent", choices=("idle", "auto"), default="idle")
    parser.add_argument("--bot-hero", choices=tuple(HEROES), default="pyromancer")
    parser.add_argument("--scale", type=int, choices=range(1, 5), default=3)
    parser.add_argument("--minutes", type=int, default=55)
    parser.add_argument("--label", default="bot-match-runtime-validation")
    args = parser.parse_args()
    if args.minutes <= 0 or not re.fullmatch(r"[a-zA-Z0-9_-]+", args.label):
        parser.error("provide positive minutes and a report label of letters, digits, underscores or hyphens")
    OUT.mkdir(parents=True, exist_ok=True)
    with (OUT / "bot-match-validation.lock").open("a+b") as lock:
        lock.seek(0)
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError:
            parser.exit(1, "A local match validation is already running.\n")
        report = run(args)
    if not report["passed"]:
        parser.exit(1, "The match did not reach the expected result. See the validation report.\n")


if __name__ == "__main__":
    main()
