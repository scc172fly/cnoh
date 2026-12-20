# Local practice bot

The local/practice server fills an empty opposing team with Pyromancer by
default. The configured opponent can use any of the 85 heroes registered in
the bundled roster. The bots follow Caldavar's middle
lane, attack creeps, heroes and objectives, recover at the fountain, and
return after respawning. They use the native C++ controller with individual
primary abilities and shared equipment plans.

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
After the general profiles finish their lane purchases, their primary attribute
determines the mid- and late-game shopping goals. They buy and assemble these
items through the same shops and recipes. Once the first mid-game goal is
complete, the inventory sort favors equipped gear over opening consumables.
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

Pyromancer, Hammerstorm and the 81 general hero profiles use Runes of the Blight,
Health Potions and Mana Potions. The controller chooses a visible tree toward
home, drinks outside visible attack threats and recent damage, avoids duplicate
regeneration buffs, and stays back while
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

General hero profiles give a recently sighted opponent space for a few seconds
after returning to the lane. A nearby attack, significant damage, or a second
opponent can still trigger a retreat. Retreat scoring also steers around visible
neutral camps, and an attacking Kongor triggers an immediate escape attempt.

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
The general hero profiles prioritize a covered tower over nearby creeps long
enough to land an attack. Fights with reachable heroes still compete for that
window, and the defense and cover checks apply before the tower is considered.
While farming, these profiles favor a creep already in attack reach that the
minimum normal attack is expected to finish. The estimate accounts for the
creep's armor and leaves a margin for regeneration. The preference waits for
a swing at another target to finish.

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
Armadon, Defiler, Electrician and Sordit use a wave spell when it can hit at
least three visible creeps. They save mana for their primary hero ability, and
hold the wave spell when a visible enemy hero or unsafe tower approach makes
the cast risky. Electrician needs four creeps and reserves at least 30 percent
of his maximum mana after using his wave spell.
Hammerstorm learns his hammer first and uses it on nearby enemy heroes. He
ends distant pursuits after four seconds or 650 units outside melee range.
When a fleeing target enters tower protection, Hammerstorm stops following
and looks for a covered tower or enemy creeps. An active tower in reach of a
safe approach outranks nearby creeps. To enter its range, Hammerstorm needs
a healthy allied creep drawing tower fire, and waits at least 3.5 seconds
after losing cover or drawing tower fire before trying to enter again.
Hammerstorm activates his ultimate in close hero fights and while sieging a healthy
structure when he has enough mana left for the hammer.
Maliken, Predator and WolfMan activate their attack buffs once a hero or a
healthy, covered tower is in attack reach. They save mana for their primary
ability. They hold the buff while chasing, clearing a wave or facing an
uncovered tower.
Legionnaire and Pestilence share close-range control and follow-up attack logic.
Legionnaire taunts nearby heroes and reserves Cull for targets below its
execute threshold. Pestilence stuns nearby heroes and applies Swarm to eligible
targets while leaving enough mana for his stun. When it is safe, Pestilence
uses the stun to clear clustered enemy creeps if he can still afford his next
stun. He favors the wave over pursuing a healthy hero out of reach and takes
available tower hits under the general tower safety rules. Both buy lane
supplies, Power Supply and Steam Boots.
Against a lone Pyromancer, Pestilence checks whether the enemy is in striking
range, attacking, or has just landed a hit before retreating on the threat
ratio. On returning, he briefly farms from the safe side of the wave and
avoids moving back into Pyromancer's range. Tower aggro and burst damage still
trigger immediate defensive decisions.

Andromeda, Centaur, Dragon Knight, Dwarf Magi, Leechking and Leoric use control
profiles for their primary stun, follow-up attacks and lane shopping. The
controller checks the ability's own targeting rules for targeted and
self-centered stuns. Dwarf Magi also uses his slow while reserving enough mana
for another stun.
Admiral, Behemoth, Deadwood, Forsaken Archer, Gladiator and Witch Slayer aim
their ground control at opposing heroes. The controller accounts for their
movement before impact. It reserves long-delay casts for slow or stationary
targets.

After building, launch `NoH` with `-autoexec "Exec /scripts/local-bot-match.cfg"`
for a one-player Hammerstorm versus Pyromancer match. On this Windows workspace,
`Start-Bot-Match.cmd` in this repository uses the prepared build.
Pass `-BotHero Hero_Hammerstorm` to play Pyromancer against Hammerstorm.
Pass `-BotHero Hero_Legionnaire` or `-BotHero Hero_Pestilence` to play
Hammerstorm against either of the melee bots.
Use the same option with the registered hero name, such as `Hero_DwarfMagi`,
to select another supported opponent.
The default Windows 1v1 launch uses Easy Mode at normal speed. It targets
25–35 minutes with faster income, experience, lighter tower defenses and
earlier formation upgrades. With default lane settings, every sixth wave
includes siege creeps. `-Quick` remains an explicit alias. Use `-Classic` for
the original rules, including `-FiveVsFive -Classic` for standard team waves.
The default local 5v5 keeps the economy and tower defenses intact. From
wave 30 (15:30 by default), each additional wave advances formation
progression by three instead of one. Siege creeps spawn every fifth wave
unless disabled or already more frequent. Both teams use the same schedule.
All full matches continue until a base falls. The validator keeps the
original rules unless given `--quick` for either match size. Its `pace`
field distinguishes early finishes, 25–35 minutes and longer matches.

### Combat spells

`c_localherobotspells.cpp` selects optional casts after escape and self-care.
Single-target bursts use unboosted first-impact damage and current armor.
Bounces need another nearby target unless the first hit should finish.
Area controls check projected range and existing disables. Channel and
position spells have separate range and health checks. In 5v5, support
heroes can heal or shield wounded teammates in range during combat.
These checks do not issue movement or change lane assignments.

Valkyrie can also fire at a visible enemy attacking an ally beyond ordinary
combat range. The bot checks mana, target movement and predicted blockers.
The validator records these orders separately in `cover_shots`. A shot does
not count as arrival. The `support_summary` field separates starts, arrivals,
trips with hero damage, immediate returns and missed contacts. A same-tick
return is still excluded from the strict return-to-lane check.

The match validator enables `sv_localHeroBotSpellTrace` for its private session.
`ultimate_orders` and `rescue_orders` list decisions from the new selectors.
Each `activated_ms` is the native match timestamp of a matching activation
by the same client within four seconds, or null if unmatched. Use each
participant's `ability_activations` for total casts, including existing
hero-specific logic. Activations do not confirm hits or channel completion.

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
  Run `python -X utf8 scripts/validation/validate-bot-sustain.py --shared-hero Electrician --volume 5`
  to check actual consumable effects and safety guards for a roster hero.
- Run `python -X utf8 scripts/validation/validate-bot-shop.py --roster-hero Electrician --volume 5`
  to check the strength shopping plan. Use Chronos or Defiler to check agility
  or intelligence. Each case verifies shop access, paid purchases, recipe
  assembly and the equipment carried in the active backpack.
- With the same private-practice flag, `LocalBotDangerTest 30 <scenario>` prepares
  `duel`, `low_health`, `high_level`, `outnumbered`, `ally_support`, `creep_aggro`,
  `tower_chase`, `tower_cover`, `tower_aggro`, `tower_projectile`, `chase_distance`,
  `chase_time`, `retreat_hex`, and `retreat_blink` checks using actual units.
  `clear`, `drop_cover`, `hit`, and `flee` change the fixture environment without
  resetting the controller. `LocalBotStatus` reports threat reasons/ratios,
  retreat/resume counts, rejected tower approaches, chase breaks, and probes.
  Run `python -X utf8 scripts/validation/validate-bot-danger.py --melee` to check
  a Hammerstorm tower attack and retreat after losing creep cover.
  Run `python -X utf8 scripts/validation/validate-bot-danger.py --control-hero Legionnaire`
  or pass another control-profile hero to verify the actual control effect,
  follow-up attacks and respect for an enemy tower. Pestilence's checks also
  cover clearing a wave, saving one stun's worth of mana, using creep cover to
  attack a tower, backing off when that cover is lost, and returning to the
  lane after pressure from Pyromancer.
  Use `--control-batch Andromeda Centaur DragonKnight DwarfMagi Leechking Leoric`
  to run those short checks in one practice session. The fixture spawns a fresh
  bot hero before each set of checks. Full-match validation still starts with
  ordinary hero selection on each side.
  Use `--siege-hero Electrician` to check that a roster hero hits the tower with
  creep cover and backs off when the cover goes away.
  Use `--reentry` for the Armadon lane-return scenario, or `--neutral-retreat`
  to verify that Chronos retreats away from an attacking Kongor.
  Use `--wave-batch Armadon Defiler Electrician Sordit` to check a spell clearing
  the target group and saving the cast for sparse waves, low mana and visible heroes.
  Use `--wave-batch Bubbles Centaur Ursa` to check that these heroes spend the
  spell on groups of low-health creeps and save it when the wave is healthy.
  Use `--wave-batch Admiral Gladiator` to check delayed area spells against
  weakened, tightly grouped creeps. The bot saves the spell when the creeps
  are still moving, a visible hero is nearby, or mana is low.
  Use `--buff-batch Maliken Predator WolfMan` to check self buffs and follow-up
  damage in duels and at covered towers, with guards for low mana and lost cover.
  `--buff-batch Scar Windrunner` checks the same guards. Scar buffs first when
  the opponent is already in attack range and the bot can still afford its leap.
  Use `--last-hit-batch Behemoth Predator Scout Soulstealer` to check which
  target the controller orders, and whether the bot receives the last hit.
  Use `--farm-pressure-batch Sniper Soulstealer Vindicator` to check early
  last-hit decisions near a healthy opponent and against a weakened opponent.
  Use `--stealth-escape-batch Scout BountyHunter PhantomLancer` to check that
  a retreat breaks enemy hero vision, reserves mana during ordinary retreats,
  and can spend its remaining mana when the hero is in immediate danger.
  Use `--mobility-escape-batch Chronos Javaras` to check that these heroes can
  break pursuit with their movement abilities and can continue toward base
  from the landing point.
  Use `--follow-up-batch Hellbringer Voodoo WitchSlayer` to check targeted
  follow-ups, reserve mana for the primary spell and avoid overlapping disables.
  The same suite checks Armadon's slow, Corrupted Disciple's damage link, and
  Sordit's accuracy debuff with `--follow-up-batch Armadon CorruptedDisciple Sordit`.
  `--follow-up-batch PuppetMaster Shaman` checks Puppet Master's follow-up
  control and Shaman's slow while preserving mana for the primary ability.
  Use `--siege-support-batch Accursed Jereziah Shaman` to check native shielding
  and healing on the allied creep tanking the tower. The bot reserves mana for
  its own recovery and waits for a covered tower attack window.
  Use `--pet-tower-batch WolfMan Yogi` to check that pets join a covered siege
  and leave the tower's range when it starts attacking them.
  Use `--recruit-batch Ophelia Tempest` to check that captured creeps and
  elementals join lane attacks. The bot saves the spell in the presence of an
  enemy hero and reserves mana for its primary ability.

The controller is restricted to local/practice hosting and is inactive in replays.

## Hero profiles and roster checks

The shared profiles give each hero a primary ability for damage, control,
recovery, a buff, an approach or a summon. Pyromancer and Hammerstorm use
dedicated decisions. Add or update a shared profile in
`src/hon_server/c_localherobotprofile.h` and record the expected ability and
effect in `scripts/validation/control_heroes.py`. The controller uses the
native ability's targeting rules and range. Ground abilities can specify an
impact delay. Abilities that move their caster are also checked against the
enemy tower boundary along the route.
Some abilities grant separate cast buttons when learned. Soulstealer and
Zephyr specify the slot to learn as well as the slot to cast.

Techies can place a mine within cast range toward an approaching hero or creep.
He checks tower safety and spacing from existing allied mines before planting.
Chipper keeps enough mana for at least one rocket and favors a tower shot when
his wave covers the tower, the tower is already in attack range, and pressure
from the enemy is low.

Run the relevant profiles together with `--control-batch`. The checks verify
the primary ability's effect, follow-up attacks and the tower boundary.
The roster runner checks all 85 heroes and writes one summary under `.local/logs/`.
Its shared-profile sweep uses one practice session. Pyromancer and Hammerstorm
run through their dedicated checks in separate sessions.

```powershell
python -X utf8 scripts/validation/validate-bot-roster.py --volume 5
```

Pair representative heroes for full matches with `--swap`. The short checks
cover the primary ability and shared safety behavior. Full matches show how
the heroes move through the lane, recover, and pressure objectives over time.

## Full-match validation

`Start-Bot-Match.cmd -FiveVsFive` starts a local five-player-per-side practice
match on Caldavar with preset lineups. You control the first team's mid hero. The
other nine slots use the local bot controller and their assigned lane routes.
Use `Build-Run-cNoH.cmd -FiveVsFive` to build before launching.

Both launchers accept `-Lineup` after `-FiveVsFive`. The match validator uses
`--five-v-five --lineup NAME` and checks each hero's team and assigned lane.
Add `--reverse-lineup` to the validator to run one return leg with the teams
exchanged. The mid and side-lane assignments travel with each roster. Give
each leg a distinct `--label` and use the same time scale for both legs.
Each side lists mid, the top pair, then the bottom pair.

| Preset | Legion | Hellbourne |
| --- | --- | --- |
| balanced (default) | Hammerstorm / Jereziah Arachna / Legionnaire Shaman | Pyromancer / Behemoth Voodoo / Pestilence WitchSlayer |
| melee | Deadwood / Rampage Andromeda / Predator Armadon | Magmar / Kraken Frosty / Electrician Chronos |
| ranged | Chipper / Behemoth Valkyrie / Engineer PollywogPriest | Soulstealer / Pestilence WitchSlayer / ForsakenArcher Voodoo |
| summons | Defiler / Jereziah Ophelia / Legionnaire Tempest | Pyromancer / WolfMan Hellbringer / Zephyr Yogi |

After the opening, an available bot can briefly rotate to another lane when
visible enemies keep pressuring an ally and the route is short and safe. One bot
responds to a contact. It returns toward its departure point when contact ends,
its own safety requires a retreat, or its support window expires.
If the helper reaches its stash or spends 35 seconds trying to return, it
resumes normal lane navigation. The report records this as a cancelled
return, separate from reaching the original departure point.

Nearby allies favor a visible hero that teammates are already attacking.
If several targets qualify, bots favor the one with more attackers, then the
one with less remaining health. Existing pursuit and tower limits still apply.
A bot can fall back with an ally retreating under hero pressure when its own
position is also contested. Cross-lane support keeps its separate return route.
When nearby enemy heroes are gone, a healthy bot can join an ally attacking a
tower under creep cover. Losing that cover cancels the tower attack order, and
the existing tower-danger policy handles the retreat.
When cover returns, a bot leaving tower avoidance can join a teammate's attack
without waiting for the usual order interval if it has no attack in progress.
Bots near a friendly tower prioritize enemy creeps attacking it when hero
pressure is low. Siege creeps get the highest defensive priority.
A defender checks the current attack state and remembers the siege creep's
last tower target for up to two seconds between shots. It can respond to
a threatened tower within 1,500 units without interrupting an active attack.
The validation still requires a matching kill within nine seconds.

After the first enemy high-ground tower falls, the team uses that breach
for subsequent advances, including trips back from the fountain. A surviving
tower can force a detour. Helpers may take short fights along the route.
Nearby defenders can return to protect their own base.

With at most one base tower left, healthy attackers within 2300 units of
the enemy crystal defer new equipment trips. With both towers down, a bot
that can safely attack the crystal can keep firing without a creep wave
or a team withdrawal order interrupting it. Personal danger, health and
mana checks still apply.

To compare the endgame, record the winning team's first high-ground tower
kill, second base tower kill and crystal kill from each game log. Compare
both intervals separately. Console entries named `LocalBotRally` mark the
chosen lane. `LocalBotBase` entries with `action=finish` record attack orders.
Use game damage records to confirm that attacks landed.

The ranged lineup can finish a full match without a qualifying cross-lane
support trip. The support checks still fail if no helper reaches live combat
and returns. Review the support events alongside the crystal result.

### Movement diagnostics

A stationary hero can be attacking, casting, disabled or waiting for creep
cover. Check the console log before interpreting a pause as a path failure.
For example, use the following command on a saved validation run.

```powershell
Select-String -Path .local/logs/bot-match-five-v-five.console.log -Pattern 'LocalBotWalk:|LocalBotStep:'
```

For an ordinary clipped advance, compare `pos`, `raw`, `goal` and `tower`.
The bot can hold when the safe endpoint is within 55 units. An absent path
at that endpoint is expected. With no normal advance to clip, the raw and
tower fields may be zero. Path and blocked flags describe the current
behavior before the next command.

The movement watchdog requires a continuing move order, a distant goal and
three seconds within 48 units of the anchor. Attacking, holding, channeling,
stuns, immobilization and gaps in movement sampling break the observation.
A stall triggers a replan. Short lateral and backward steps must pass collision,
tower safety and navigation checks. Retries are spaced at least six seconds
apart. A `LocalBotStep` entry records a selected detour. Confirm displacement
in subsequent player samples, since a selected step can still be interrupted.

### Full-match validation

The native 5v5 validation controls both teams and verifies ten distinct heroes,
the opening lane assignments, lane farming, building damage and the native
result at crystal destruction.

```powershell
python -X utf8 scripts/validation/validate-bot-match.py --five-v-five --check-support --check-teamfight --check-siege --check-defense --scale 4 --minutes 115 --volume 5 --label bot-match-five-v-five
```

Eligible bots check for cross-lane fights every 250 ms. They prioritize
mutual exchanges, then enemies attacking an ally, then the ally's own target.
The last attack target remains relevant for 500 ms after the attack ends.
Helpers approach from their side of the fight, aiming slightly closer to the
ally. They anticipate up to half a second of movement, capped at 150 units.
If a tower blocks this approach, the helper checks both sides of the ally.
If the original opponent moves out of reach, a helper near the ally can
switch to a visible attacker already in range.

Travel estimates use navigable path length and discount the final stretch
inside both arrival radii (1,050 units from the enemy and 1,250 from the ally).
A helper can respond immediately to an incoming attack within five seconds
of travel. If only the ally is attacking, this window is four seconds, the
pair must be within 700 units and the ally and enemy need at least 45% and
25% health respectively. Regrouping helpers must still be heading toward
the breach and have less than three seconds of travel.

When a tower blocks the return point, the helper tries a safe point 350
units short of it inside the existing 450-unit return radius before falling
back toward home. Approaches over five seconds require an attacker and
one second of persistent pressure. Normally this means a mutual exchange
or multiple enemies. A single pursuer within 750 units also qualifies for
a trip of up to six seconds if the ally has 30% to 82% health and is not
moving away from the helper. Bots skip trips requiring seven or more seconds.
These departures are logged as `sustained_pressure`. While traveling, bots can
move the rally with the ally or switch to another visible enemy fighting that
ally. They turn back if tower coverage blocks the route or the fight ends.

On arrival, the helper prioritizes the visible enemy involved in the fight
over farming within the 1,050-unit arrival radius. Shared focus, retreat and
tower safety checks still apply.
While approaching the support target, bots check spell range on each decision
tick, respecting existing cast locks and attack windups.

The support report records departures, rally updates, contact switches,
arrivals, cancelled attempts and returns. For completed assists,
`assist_hero_damage` measures the helper's total hero damage increase from
arrival until the return order or death. It includes damage to any hero
and can include delayed hits. Older logs omit this field.
The additional checks require one cross-lane arrival within 15 game seconds of
departure and a return within 35 seconds of the bot starting back.
The teamfight checks pair issued orders with later samples of shared targets
and movement toward the withdrawal point.
The siege checks look for two allied bots targeting and damaging the same tower,
including a push shortly after hero contact, and verify that a bot stops
targeting the tower and clears its range when creep cover is lost.
The defense checks confirm the bot's creep target through a status sample or
an observed native attack target within 4.5 seconds of the order. The latter
records `lock_ms` on the next decision tick that observes the target.
The checks match nearby deaths in
the native kill log. An allied tower or creep can finish the siege creep.
The report also records when the defending bot lands the last hit.

After building, run the match validator from the repository root.

```powershell
python -X utf8 scripts/validation/validate-bot-match.py
python -X utf8 scripts/validation/validate-bot-match.py --opponent auto --label bot-match-active
python -X utf8 scripts/validation/validate-bot-match.py --bot-hero hammerstorm --opponent auto --label bot-match-hammerstorm
python -X utf8 scripts/validation/validate-bot-match.py --bot-hero hammerstorm --label bot-match-hammerstorm-idle
python -X utf8 scripts/validation/validate-bot-match.py --bot-hero pestilence --player-hero pyromancer --opponent auto --swap --scale 4 --minutes 60 --volume 5 --label pestilence-push
python -X utf8 scripts/validation/validate-bot-match.py --bot-hero pestilence --player-hero pyromancer --opponent auto --swap --scale 4 --minutes 60 --volume 5 --label pestilence-reentry --compare-to pestilence-push
python -X utf8 scripts/validation/validate-bot-match.py --bot-hero scout --player-hero soulstealer --opponent auto --swap --scale 4 --lane-window 10 --volume 5 --label lane-opening
python -X utf8 scripts/validation/validate-bot-match.py --opponent auto --quick --scale 1 --volume 5 --label quick-match
```

The default run keeps Hammerstorm in the fountain and requires Pyromancer to
damage the enemy base and win through the normal match result. The auto run
enables the practice controller for the player side and accepts either team as
the winner. The Hammerstorm run checks his equipment purchases and native
ability activations. All runs use a private validation profile on port 11985.
The validator opens the development hero pool when the requested player hero
belongs to it and checks the actual draft in the native game log.
An explicitly requested bundled hero from a disabled pool can be drafted in
the private practice fixture. The fixture flag turns off when play begins.
An idle-opponent run with `--bot-hero hammerstorm` also checks that the two
Helm of the Black Legion components are bought during one secret shop visit.
The report includes phase changes, hero activity, objective damage and the
engine's winner. With `--swap`, the additional `*-swaps.json` report puts
both sides' results together, including primary ability activations,
tower damage, deaths, assembled items and the reason for each retreat counted
in the match. The report also counts retreats within four game seconds of
returning to the lane. For summoned pets it records tower damage, deaths,
and how often a tower killed the pet.
The report records lane-creep damage from logged spell effects by source.
It also reports the longest time a hero stayed in place while returning to
base, with time spent recovering or shopping at the base excluded.
`--compare-to` pairs the same heroes and sides from an earlier swap report and
writes changes in direct tower damage, deaths, retreats and other match metrics.
It reports tower damage and return rates per ten game minutes alongside totals.
Full-match runs verify from the native game log that the losing team's base was
destroyed when the game declared the winner. `--quick` also checks the faster
economy, the earlier siege wave and target duration. Use `--scale 1` to measure
the pace at normal play speed. If a full-match run reaches the `--minutes`
observation limit before the base falls, the validation fails. `--lane-window`
measures a fixed opening segment and reports early creep kills from the native
game log.
Older console logs only have sampled timestamps, so their rapid-retreat counts
have lower timing precision.
Game and console logs are saved under `.local/logs/`. A full run can take
several minutes with the test time scale. The validation uses the normal
battlefield renderer, leaves the cursor free to move between windows and
disables camera edge scrolling.
