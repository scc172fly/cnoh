# Local practice bot

The local/practice server fills an empty opposing team with Pyromancer by
default and can use Hammerstorm instead. Both bots follow Caldavar's middle
lane, attack creeps, heroes and objectives, recover at the fountain, and
return after respawning. They use the native C++ controller with individual
spell and equipment priorities.

Pyromancer's shopping policy follows `pyromancer_main.lua` and `behaviorLib.lua` from
[honteam's bot scripts](https://github.com/honteam/Heroes-of-Newerth-Bots/tree/566be1a8bcf9458c68ccae7e07380392ba948ed5/bots).
It reuses owned components, chooses the cheapest remaining recipe variant, waits
until the next goal is affordable, and uses normal shop transactions and recipe
assembly. It shops at the fountain, walks to its side's secret shop for restricted
components, then returns home to combine and organize equipment. It makes
backpack space before leaving and buys multiple parts of the current recipe
when the shop has them. It finishes recovering at the fountain before setting
out for the secret shop.
Shopping progress
survives death; the most useful six assembled items are carried, with boots and
Portal Key prioritized. Obsolete cheap items can be sold if all storage is full;
reserved components and expensive gear are protected. Purchases obey normal gold,
stock and inventory restrictions. Hammerstorm buys a buckler, Steam Boots,
Helm of the Black Legion, Abyssal Skull and Shieldbreaker using the same shop
and recovery logic.
The older asset set also needs Mana Battery and Power Supply registered in its
existing accessories and recipes shops; their original definitions/prices are used.

Active-item decisions follow the same Lua hero script and `itemBehaviors.lua`.
Portal Key closes a gap with a 250-unit target offset when a stun/hex follow-up
and its mana are available, or blinks toward the fountain during retreat. Landing
checks reject blocked terrain, enemy tower range and outnumbered initiations.
Morph controls visible enemy heroes; Silence follows after existing control ends.
Mana Battery and Power Supply restore missing resources when charges are useful.
Items must be assembled, carried in the backpack, and ready under the engine's
normal mana, shared cooldown, immunity and disable rules. Casting and channeling
are preserved rather than overwritten by movement orders. `LocalBotItemOrder`
logs requests; `LocalBotItem` records observed execution/effects and only then
increments the item-use counters.
Mana Battery's original mana-recovery XML used an ignored `a` parameter; it now
uses `amount`, so spending charges restores both health and mana as intended.

Pyromancer also uses Runes of the Blight, Health Potions and Mana Potions. It
chooses a visible tree in the cone toward home, drinks outside visible attack
threats/recent damage, avoids duplicate regeneration buffs, and stays back while
recovering. Consumables use normal cast orders, charge consumption, tree death
and regeneration states; using the last charge is still observed correctly when
the item entity disappears. Early fountain visits stock at most one health and
one mana potion, after affordable equipment purchases, with no equipment sales
for supplies. Early inventory sorting keeps these consumables available.

Low health or depleted mana can commit a fountain trip. Sufficient saved gold
can also trigger a trip when the next build goal is affordable (at least 1200
gold), outside immediate threats and a 45-second shopping-trip cooldown. The
price calculation reuses the same owned-component/recipe planner as shopping.
Once committed, the bot finishes the trip, shops, and waits for at least 95%
health and 90% mana before resuming its lane. A heal halfway home does not cancel
the shopping trip. Emergency recovery can still return home during the cooldown.

Shared threat decisions follow `RetreatFromThreat`, `PositionSelfBackUp`, and
`core.lua`'s tower logic. Visible enemy health, mana, capped level differences and
distance are weighed against nearby living allied heroes. Illusions, dead allies,
and distant support do not make a fight safe. Tower focus/incoming projectiles,
several attacking creeps, and substantial health lost over two seconds can cause
a tactical retreat. This retreat waits for two safe seconds before resuming the
lane; critical fountain trips retain their separate recovery/shopping policy.
Recent damage is sampled from health loss, not a full Lua combat-event host.

Attacks and offensive items check the expected approach position and the route
segment against visible enemy defenses, including fountain attackers. Tower
approaches stop outside range without healthy allied creep cover. Attacking a
hero from tower range remains unsafe even with cover, and actual tower focus
overrides cover. Hero pursuits stop after 1000 units or eight seconds spent
outside attack range, with a six-second target cooldown. Defensive control and
blink remain available while escaping. Both heroes share these threat checks.
Ranged siege approaches account for both units' footprints, matching the attack
behavior's reach while retaining a margin for movement.
In melee, the bot can stand alongside a healthy wave while a creep has the
tower's attention. It backs out when that cover disappears or the tower turns
on the hero.

The mid-lane spawners identify the opposing melee and ranged barracks. The bot
can attack them once their protections fall. The exposed enemy base has the
highest target priority within the bot's search range. Ordinary attackability,
visibility, tower aggro and safe approach checks still apply.
Pyromancer aims its flame wave along groups of at least three visible enemy
creeps. It skips wave clear when an enemy hero is nearby or the casting
position is inside enemy defenses. Waves and offensive ultimates leave mana
for a stun and a recovery buffer. Against close melee pressure, Pyromancer
backs away earlier and can spend the reserved stun to stop a pursuer. Portal
Key stays available for escape against healthy melee heroes. If Pyromancer
blinks to finish a wounded melee target, it lands at a distance where it can
follow up with control.
Hammerstorm learns his hammer first and uses it on nearby enemy heroes. He
activates his ultimate in close hero fights and while sieging a healthy
structure when he has enough mana left for the hammer.

After building, launch `NoH` with `-autoexec "Exec /scripts/local-bot-match.cfg"`
for a one-player Hammerstorm versus Pyromancer match. On this Windows workspace,
`Start-Bot-Match.cmd` in this repository uses the prepared build.
Pass `-BotHero Hero_Hammerstorm` to play Pyromancer against Hammerstorm.

In-game controls: right-click moves/attacks and left-click selects. F10 toggles
the menu and Escape closes it. F1 selects your hero. The camera follows your own
hero by default, independently of which unit is selected; Y toggles persistent
following, and Space or C temporarily centers/follows. Alt+Space focuses the last
event; Shift+Y is lane voice chat. The Windows launchers also enable following
(`cg_lockCameraGame true`) with mouse offsets/edge scrolling disabled.
Right-click restores hero control if the control selection is empty. `HideMenu`
closes the overlay, and `LocalGameStatus` prints camera tracking error and active
mouse/camera key bindings for native verification.

Developer console commands:

- `LocalBotStatus`: print bot state, combat/lifecycle/item-use counters, gold, next
  shopping goal, purchase totals, and backpack/stash items with shared cooldowns.
- `AddLocalBot 2 Hero_Pyromancer`: add a bot to a free slot in a local game. Pass
  `Hero_Hammerstorm` to add Hammerstorm.
- `Set sv_localHeroBotHero Hero_Hammerstorm`: pick the automatically spawned bot
  for the next local match.
- `LocalBotControl 0 true` / `LocalBotControl 0 false`: enable/disable practice
  autopilot for the local player, useful for scripted combat verification.
- `Set sv_localHeroBot false`: disable automatic opponent creation for new games.
- In a private practice test, `Set sv_localHeroBotTests true` explicitly enables
  `LocalBotItemTest 30 <scenario>`. This resets the bot's items/cooldowns and the
  local opponent's position/state for native integration checks. Scenarios include
  `hex`, `silence`, `chain`, `blink_engage`, `blink_escape`, `damage_lock`, `battery`,
  `no_mana`, `cooldown`, `stash`, `recipe`, `magic_immune`, `invisible`, and `channel`.
  Fixtures are disabled by default; they do not activate the item being tested.
  The `log` subcommand reopens the log in the selected `-config` profile so native
  game tests and a model viewer can keep separate logs.
- With the same opt-in fixture flag, `LocalBotSustainTest 30 <scenario>` prepares
  consumable and return-trip checks, such as `rune_last`, `health`, `mana`,
  `threatened`, `refill`, `health_return`, `mana_return`, and `gold_return`.
  `LocalBotStatus` also reports consumption counts, return reasons, shopping
  costs, and regeneration states through `LocalBotSupplyProbe`.
- With the same private-practice flag, `LocalBotDangerTest 30 <scenario>` prepares
  `duel`, `low_health`, `high_level`, `outnumbered`, `ally_support`, `creep_aggro`,
  `tower_chase`, `tower_cover`, `tower_aggro`, `tower_projectile`, `chase_distance`,
  `chase_time`, `retreat_hex`, and `retreat_blink` checks using actual units.
  `clear`, `drop_cover`, `hit`, and `flee` change the fixture environment without
  resetting the controller. `LocalBotStatus` reports threat reasons/ratios,
  retreat/resume counts, rejected tower approaches, chase breaks, and probes.
  Run `python -X utf8 scripts/validation/validate-bot-danger.py --melee` to check
  a Hammerstorm tower attack and retreat after losing creep cover.

The controller is restricted to local/practice hosting and is inactive in replays.

## Full-match validation

After building, run the match validator from the repository root.

```powershell
python -X utf8 scripts/validation/validate-bot-match.py
python -X utf8 scripts/validation/validate-bot-match.py --opponent auto --label bot-match-active
python -X utf8 scripts/validation/validate-bot-match.py --bot-hero hammerstorm --opponent auto --label bot-match-hammerstorm
python -X utf8 scripts/validation/validate-bot-match.py --bot-hero hammerstorm --label bot-match-hammerstorm-idle
```

The default run keeps Hammerstorm in the fountain and requires Pyromancer to
damage the enemy base and win through the normal match result. The auto run
enables the practice controller for the player side and accepts either team as
the winner. The Hammerstorm run checks his equipment purchases and native
ability activations. All runs use a private validation profile on port 11985.
An idle-opponent run with `--bot-hero hammerstorm` also checks that the two
Helm of the Black Legion components are bought during one secret shop visit.
The report includes phase changes, hero activity, objective damage and the
engine's winner.
Game and console logs are saved under `.local/logs/`. A full run can take
several minutes with the test time scale. The validation uses the normal
battlefield renderer, leaves the cursor free to move between windows and
disables camera edge scrolling.
