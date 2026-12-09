"""Hero names and the abilities exercised by the native control checks."""

from xml.etree import ElementTree


def bundled_hero_definitions(root):
    definitions = (ElementTree.parse(path).getroot() for path in root.glob('*/*.entity'))
    return {hero.attrib['name'][5:]: hero for hero in definitions if hero.tag == 'hero'}


def bundled_heroes(root):
    """Return hero IDs without the engine's Hero_ prefix."""
    return set(bundled_hero_definitions(root))


DEDICATED_HEROES = ('Pyromancer', 'Hammerstorm')

CONTROL_ABILITIES = {
    "Admiral": "Ability_Admiral1",
    "Andromeda": "Ability_Andromeda1",
    "Arachna": "Ability_Arachna1",
    "Behemoth": "Ability_Behemoth1",
    "Bephelgor": "Ability_Bephelgor1",
    "Bubbles": "Ability_Bubbles2",
    "Centaur": "Ability_Centaur1",
    "Deadwood": "Ability_Deadwood1",
    "Devourer": "Ability_Devourer1",
    "DragonKnight": "Ability_DragonKnight2",
    "DwarfMagi": "Ability_DwarfMagi1",
    "Electrician": "Ability_Electrician1",
    "Engineer": "Ability_Engineer1",
    "Fade": "Ability_Fade2",
    "ForsakenArcher": "Ability_ForsakenArcher1",
    "Frosty": "Ability_Frosty2",
    "Hantumon": "Ability_Hantumon1",
    "Gladiator": "Ability_Gladiator1",
    "Hellbringer": "Ability_Hellbringer1",
    "Hunter": "Ability_Hunter1",
    "Leechking": "Ability_Leechking1",
    "Leoric": "Ability_Leoric1",
    "Legionnaire": "Ability_Legionnaire1",
    "Magmar": "Ability_Magmar1",
    "Magnataur": "Ability_Magnataur1",
    "Mumra": "Ability_Mumra1",
    "Nomad": "Ability_Nomad2",
    "Ophelia": "Ability_Ophelia1",
    "Panda": "Ability_Panda3",
    "Pestilence": "Ability_Pestilence2",
    "PhantomLancer": "Ability_PhantomLancer1",
    "PollywogPriest": "Ability_PollywogPriest2",
    "PuppetMaster": "Ability_PuppetMaster1",
    "Rampage": "Ability_Rampage4",
    "Rocky": "Ability_Rocky1",
    "Scar": "Ability_Scar2",
    "Scout": "Ability_Scout4",
    "Tempest": "Ability_Tempest1",
    "Troll": "Ability_Troll2",
    "Voodoo": "Ability_Voodoo1",
    "Valkyrie": "Ability_Valkyrie2",
    "Vindicator": "Ability_Vindicator1",
    "Windrunner": "Ability_Windrunner1",
    "WitchSlayer": "Ability_WitchSlayer1",
    "Xalynx": "Ability_Xalynx1",
    "Zephyr": "Ability_Zephyr1_push",
}

DAMAGE_ABILITIES = {
    "Armadon": "Ability_Armadon2",
    "BabaYaga": "Ability_BabaYaga1",
    "BountyHunter": "Ability_BountyHunter1",
    "Chipper": "Ability_Chipper1",
    "Chronos": "Ability_Chronos1",
    "CorruptedDisciple": "Ability_CorruptedDisciple1",
    "Defiler": "Ability_Defiler1",
    "DiseasedRider": "Ability_DiseasedRider1",
    "Ebulus": "Ability_Ebulus1",
    "Fairy": "Ability_Fairy1",
    "HellDemon": "Ability_HellDemon1",
    "Hiro": "Ability_Hiro4",
    "Kraken": "Ability_Kraken2",
    "Krixi": "Ability_Krixi1",
    "Kunas": "Ability_Kunas1",
    "Maliken": "Ability_Maliken1",
    "Mortred": "Ability_Mortred1",
    "Predator": "Ability_Predator1",
    "SandWraith": "Ability_SandWraith1",
    "Sniper": "Ability_Sniper1",
    "Sordit": "Ability_Sordit2",
    "Soulstealer": "Ability_Soulstealer1a",
    "Succubis": "Ability_Succubis2",
    "Techies": "Ability_Techies1",
    "Tundra": "Ability_Tundra1",
    "Ursa": "Ability_Ursa1",
    "Vanya": "Ability_Vanya2",
    "Valmont": "Ability_Valmont2",
}
SUPPORT_ABILITIES = {
    "Accursed": "Ability_Accursed2",
    "Jereziah": "Ability_Jereziah1",
    "Shaman": "Ability_Shaman3",
    "Treant": "Ability_Treant3",
}
SPECIAL_ABILITIES = {
    "Gauntlet": "Ability_Gauntlet1",
    "Javaras": "Ability_Javaras2",
    "Jedi": "Ability_Jedi1",
    "WolfMan": "Ability_WolfMan1",
    "Yogi": "Ability_Yogi1",
}
SUMMON_COUNTS = {"WolfMan": 2, "Yogi": 1}
CORE_ABILITIES = {**CONTROL_ABILITIES, **DAMAGE_ABILITIES, **SUPPORT_ABILITIES, **SPECIAL_ABILITIES}
RANGED_CORE_HEROES = {
    "Andromeda", "Arachna", "BabaYaga", "Bubbles", "Chipper", "CorruptedDisciple", "Defiler",
    "DiseasedRider", "Ebulus", "Engineer", "Fairy", "ForsakenArcher", "Frosty",
    "Hellbringer", "HellDemon", "Krixi", "Kunas", "Ophelia", "PollywogPriest",
    "PuppetMaster", "Shaman", "Sniper", "Soulstealer", "Succubis", "Techies", "Tempest", "Troll",
    "Valkyrie", "Vindicator", "Voodoo", "Windrunner", "WitchSlayer", "Xalynx", "Yogi",
}
AIRBORNE_CONTROL_HEROES = {"Admiral", "Gladiator", "Magmar", "Panda", "WitchSlayer"}
MOVEMENT_CORE_HEROES = {"Chronos", "Hiro", "Javaras", "Kraken", "Magmar", "Panda", "Predator", "Rampage", "Scar", "Valmont"}
CONTROL_EFFECTS = {
    "Arachna": "target_primary_state",
    "Bephelgor": "target_silenced",
    "Bubbles": "target_silenced",
    "Deadwood": "target_immobilized",
    "Fade": "target_primary_state",
    "ForsakenArcher": "target_immobilized",
    "Frosty": "target_immobilized",
    "Hellbringer": "target_primary_state",
    "Hantumon": "target_primary_state",
    "Hunter": "target_primary_state",
    "Legionnaire": "target_taunted",
    "Magmar": "target_primary_state",
    "Nomad": "target_primary_state",
    "PollywogPriest": "target_silenced",
    "PuppetMaster": "target_primary_state",
    "PhantomLancer": "target_primary_state",
    "Rampage": "target_primary_state",
    "Scout": "target_primary_state",
    "Troll": "target_primary_state",
    "Ophelia": "target_primary_state",
    "Vindicator": "target_primary_state",
    "Zephyr": "target_immobilized",
}
