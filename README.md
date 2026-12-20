# cNoH

[English](README.md) | [简体中文](README.zh-CN.md)

cNoH continues development of NoH with local hero bots, Chinese UI improvements, and familiar mouse and camera controls. It is intended for local play, engine study, and continued development.

The original NoH source remains a separate upstream reference. Work on this cNoH checkout. Engine source, game data, Beatopia data, and supplied SDKs are versioned together in this repository. Fixed upstream versions are recorded in [upstream.json](upstream.json).

## Quick start on Windows

On 64-bit Windows, double-click [Build-Run-cNoH.cmd](Build-Run-cNoH.cmd) in the checkout. It prepares the missing build tools, builds the game, and starts a local Hammerstorm versus Pyromancer match on Caldavar. After editing code, run the same file again. Close any running cNoH game before rebuilding.

The first run needs internet access. The script downloads CMake, Ninja, vcpkg, and portable Git if needed, and vcpkg installs the libraries declared in `vcpkg.json`. If MSVC v143 or the Windows SDK is missing, the script opens the Microsoft Visual Studio Build Tools installer. Approve the Windows administrator prompt if shown. If the installer asks for a restart, run the same file again after restarting. Later runs reuse installed tools and cached dependencies.

| Entry point | Purpose |
| --- | --- |
| `Build-Run-cNoH.cmd` | Prepare dependencies, build, and start a local 1v1 match |
| `Build-cNoH.cmd` | Build with the prepared tools |
| `Start-Bot-Match.cmd` | Start a local 1v1 match using the last build |
| `Start-cNoH.cmd` | Open the main menu using the last build |

To play Pyromancer against the Hammerstorm bot, run
`.\Start-Bot-Match.cmd -BotHero Hero_Hammerstorm` from the checkout after building.
Use `-BotHero Hero_Legionnaire` or `-BotHero Hero_Pestilence` to play Hammerstorm
against either melee bot.
Use any of the 85 bundled hero IDs, such as `Hero_DwarfMagi`, to select an opponent.
Both launchers now start 1v1 at normal speed with a target of 25–35 minutes.
Faster income and experience, lighter tower defenses and earlier siege waves
help lanes advance. A match ends when a base falls, even if it runs past 35 minutes.
5v5 keeps normal income and towers. From wave 30 (about 15:30) both teams
get faster formation upgrades and siege creeps every fifth wave.
Use `-Classic` with either launcher to restore the original rules for 1v1
or 5v5. `-Quick` remains an explicit alias for the default 1v1.
Run `.\Start-Bot-Match.cmd -FiveVsFive` for a local practice match on Caldavar.
By default you play Hammerstorm with four allies against five bots. The opening assigns
two heroes to each side lane and one to mid on both teams.
Use `-FiveVsFive -Lineup melee` for Deadwood, `-Lineup ranged` for Chipper or
`-Lineup summons` for Defiler. Both launchers accept these 5v5 presets.
Run `python -X utf8 scripts/validation/validate-bot-roster.py --volume 5` to check the full roster.
The [local bot guide](docs/development/local-bot.md) covers primary abilities and native tests.

Use `git switch dev` for development and `git switch main` for the main branch in the same checkout. Both branches reuse its `.local` directory.

If a step fails, the one-click window stays open with the error. Preparation and launcher messages are in `.local/logs/build-and-run.log`. CMake and compiler output are in `.local/logs/configure.log` and `.local/logs/build.log`.

### Build requirements

The Windows helper uses Visual Studio C++ tools with MSVC v143 (14.3x or 14.4x), a Windows SDK, CMake 3.22 or newer, Ninja, and vcpkg. The supplied SDK files remain under `lib/`.

By default, the helper looks for the toolchain in `.local/tools/` and stores dependency caches in `.local/cache/`. CMake and Ninja can also be found on `PATH`, and vcpkg can be supplied through `VCPKG_ROOT`. To choose another tool directory:

```powershell
powershell.exe -NoProfile -File .\scripts\windows\build.ps1 -ToolRoot C:\cnoh-tools
```

The prepared tool directory contains `tools/vcpkg` and may contain `tools/cmake-3.31.10-windows-x86_64` and `tools/ninja-1.13.2`. The helper detects Visual Studio through `vswhere.exe`.

Build output and dependency installations go to `.local/build/win64/`. Logs and generated validation reports go to `.local/logs/`. These files are ignored by Git. Runtime binaries copied into the game directories are also ignored; supplied SDK libraries remain tracked.

The engine's internal NoH target and game identifiers remain unchanged. The current development workflow is validated on Windows; historical macOS/Linux build notes are preserved in the [upstream README](docs/upstream/README.md).

## Current features

- **Local hero opponent:** Pyromancer and Hammerstorm follow the middle lane, farm, use their own spells, push towers, barracks and the exposed base, and resume after respawning.
- **Equipment:** a four-stage build reuses components, assembles recipes, visits the secret shop, and organizes the six carried items. Shopping progress survives death.
- **Active items:** Portal Key can initiate or escape; Morph and Silence chain control; Mana Battery and Power Supply restore resources.
- **Consumables and recovery:** Runes of the Blight, health potions and mana potions use normal cast orders and charges. Early fountain visits replenish potions after equipment purchases. Low resources or sufficient equipment gold can trigger a fountain trip.
- **Threat decisions:** visible enemy health, mana, levels and numbers are weighed against nearby living allies. Tower focus, incoming tower projectiles, creep aggression and recent health loss can trigger retreat.
- **Pursuit limits:** attack routes are checked against enemy defenses. Long pursuits are stopped, followed by a short target cooldown. Retreat waits for a safe interval before resuming the lane.
- **UI and controls:** Chinese interface improvements, menu closing fixes, right-click orders, and camera following.

The bot controller runs in native C++, with policies adapted from [honteam's Lua bot scripts](https://github.com/honteam/Heroes-of-Newerth-Bots/tree/566be1a8bcf9458c68ccae7e07380392ba948ed5/bots). Detailed behavior and developer fixture commands are documented in [local bot notes](docs/development/local-bot.md).

Pyromancer and Hammerstorm each have a skill and shopping policy. Local 5v5
bots can rotate, focus targets, withdraw together and help push or defend towers.
After breaking a high-ground tower they regroup along that lane, respond to
base attacks and prioritize the exposed crystal when safe.
The controller runs in local/practice games and
is inactive during replay playback.

## Controls

| Input | Action |
| --- | --- |
| Right-click | Move or attack |
| Left-click | Select |
| `Y` | Toggle camera following |
| `Space` / `C` | Temporarily center/follow your hero |
| `F1` | Select your hero |
| `F10` | Toggle the menu |
| `Escape` | Close the menu |
| `Alt+Space` | Focus the last event |
| `Shift+Y` | Lane voice chat |

The camera follows your own hero by default, independently of the selected unit. The Windows launchers disable edge scrolling and mouse camera offsets.

## Native validation

Build first, then run a suite from the repository root:

```powershell
python -X utf8 scripts/validation/validate-bot-danger.py
python -X utf8 scripts/validation/validate-bot-items.py
python -X utf8 scripts/validation/validate-bot-sustain.py
python -X utf8 scripts/validation/validate-bot-shop.py
```

Run suites sequentially. They launch real game instances with private profiles on port `11985`, prepare opt-in practice fixtures, and inspect native logs and effects. Generated configurations are excluded from Git.

| Suite | Coverage |
| --- | --- |
| `roster` | Native primary ability and shared safety checks for all 85 heroes |
| `danger` | Threat balance, tower approaches, retreat recovery, pursuit limits |
| `items` | Real item effects, cooldown/mana guards, control chaining, input/camera regression |
| `sustain` | Tree consumption, potion regeneration, replenishment, fountain trips |
| `shop` | Component reuse, recipes, secret-shop travel, inventory and respawn continuity |

Reports are written to `.local/logs/`. Fixture commands require `sv_localHeroBotTests true` in a private practice game; this flag is disabled by default.

Useful developer commands include `LocalBotStatus`, `LocalGameStatus`, and `HideMenu`.

## Repository layout

| Path | Contents |
| --- | --- |
| `src/` | Engine, server, client, and editor source |
| `Heroes of Newerth/` | HoN game data and runtime destination |
| `Beatopia/` | Upstream sample game data |
| `lib/` | Supplied third-party SDKs and libraries |
| `cmake/` | CMake modules and Windows build helpers |
| `scripts/windows/` | Build and launch scripts |
| `scripts/validation/` | Native bot validation scripts |
| `docs/` | Behavior notes and preserved upstream documentation |
| `.local/` | Ignored build output, caches, logs and reports |
| `upstream.json` | Upstream repository URLs and fixed revisions |

Update both README language versions when changing setup instructions or supported features.

## Upstream and attribution

cNoH is based on [shawwn/noh](https://github.com/shawwn/noh) and its game/SDK repositories. Exact revisions and the Lua bot reference are recorded in [upstream.json](upstream.json). The original [upstream README](docs/upstream/README.md), license statements, and third-party notices are preserved.
