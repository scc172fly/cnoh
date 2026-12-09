#ifndef __C_LOCALHEROBOTPROFILE_H__
#define __C_LOCALHEROBOTPROFILE_H__

enum class ELocalHeroCoreMode { Control, Damage, Sustain, Buff, Approach, Summon };

struct SLocalHeroAbilityProfile
{
    const TCHAR *sHero;
    int iPrimarySlot;
    int iFollowUpSlot;
    const TCHAR *sFollowUpDebuff;
    uint uiPrimaryImpactDelay{0};
    ELocalHeroCoreMode ePrimaryMode{ELocalHeroCoreMode::Control};
    const TCHAR *sPrimaryState{nullptr};
    bool bPrimaryMovesCaster{false};
    const TCHAR *sPrimaryPet{nullptr};
    int iLearnSlot{-1};
    float fPrimaryLandingClearance{0.0f};
    const TCHAR *sAttackBuffState{nullptr};
    bool bFollowUpDisables{false};
    bool bProtectSiegeCreep{false};
    bool bPreferCloseAttackBuff{false};
    bool bSecureEarlyLastHits{false};
};

inline const SLocalHeroAbilityProfile *FindLocalHeroAbilityProfile(const tstring &sHero)
{
    static const SLocalHeroAbilityProfile aProfiles[] = {
        { _T("Hero_Accursed"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Sustain, _T("State_Accursed_Ability2"),
            false, nullptr, -1, 0.0f, nullptr, false, true },
        { _T("Hero_Admiral"), 0, -1, nullptr, 2000 },
        { _T("Hero_Andromeda"), 0, -1, nullptr },
        { _T("Hero_Arachna"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Arachna_Ability1") },
        { _T("Hero_Armadon"), 1, 0, _T("State_Armadon_Ability1"), 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_BabaYaga"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Behemoth"), 0, -1, nullptr },
        { _T("Hero_Bephelgor"), 1, -1, nullptr },
        { _T("Hero_BountyHunter"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Bubbles"), 1, -1, nullptr },
        { _T("Hero_Centaur"), 0, -1, nullptr },
        { _T("Hero_Chipper"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Chronos"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage, nullptr, true },
        { _T("Hero_CorruptedDisciple"), 0, 1, _T("State_CorruptedDisciple_Ability2_Enemy"), 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Deadwood"), 0, -1, nullptr, 1350 },
        { _T("Hero_Defiler"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Devourer"), 0, -1, nullptr },
        { _T("Hero_DiseasedRider"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_DragonKnight"), 1, -1, nullptr },
        { _T("Hero_DwarfMagi"), 0, 1, _T("State_DwarfMagi_Ability2") },
        { _T("Hero_Ebulus"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Electrician"), 0, -1, nullptr },
        { _T("Hero_Engineer"), 0, -1, nullptr },
        { _T("Hero_Fade"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Fade_Ability1") },
        { _T("Hero_Fairy"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_ForsakenArcher"), 0, -1, nullptr, 700 },
        { _T("Hero_Frosty"), 1, -1, nullptr },
        { _T("Hero_Gauntlet"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Buff, _T("State_Gauntlet_Ability1") },
        { _T("Hero_Gladiator"), 0, -1, nullptr, 2000 },
        { _T("Hero_Hantumon"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Hantumon_Ability1") },
        { _T("Hero_HellDemon"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Hellbringer"), 0, 1, _T("State_Hellbringer_Ability2"), 0, ELocalHeroCoreMode::Control, _T("State_Hellbringer_Ability1") },
        { _T("Hero_Hiro"), 3, -1, nullptr, 0, ELocalHeroCoreMode::Damage, _T("State_Hiro_Ability4"), true, nullptr, -1, 450.0f },
        { _T("Hero_Hunter"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Hunter_Ability1") },
        { _T("Hero_Javaras"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Approach, nullptr, true },
        { _T("Hero_Jedi"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Buff, _T("State_Jedi_Ability1") },
        { _T("Hero_Jereziah"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Sustain, nullptr,
            false, nullptr, -1, 0.0f, nullptr, false, true },
        { _T("Hero_Kraken"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Damage, nullptr, true },
        { _T("Hero_Krixi"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Kunas"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Leechking"), 0, -1, nullptr },
        { _T("Hero_Legionnaire"), 0, 3, nullptr },
        { _T("Hero_Leoric"), 0, -1, nullptr },
        { _T("Hero_Magmar"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Magmar_Ability1_Enemy"), true },
        { _T("Hero_Magnataur"), 0, -1, nullptr },
        { _T("Hero_Maliken"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage, nullptr, false, nullptr, -1, 0.0f,
            _T("State_Maliken_Ability4") },
        { _T("Hero_Mortred"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Mumra"), 0, -1, nullptr },
        { _T("Hero_Nomad"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Nomad_Ability2_DamageOverTime") },
        { _T("Hero_Ophelia"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Ophelia_Ability1_Enemy") },
        { _T("Hero_Panda"), 2, -1, nullptr, 0, ELocalHeroCoreMode::Control, nullptr, true },
        { _T("Hero_Pestilence"), 1, 3, _T("State_Pestilence_Ability4") },
        { _T("Hero_PhantomLancer"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_PhantomLancer_Ability1") },
        { _T("Hero_PollywogPriest"), 1, -1, nullptr },
        { _T("Hero_Predator"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage, nullptr, true, nullptr, -1, 0.0f,
            _T("State_Predator_Ability4") },
        { _T("Hero_PuppetMaster"), 0, 1, _T("State_PuppetMaster_Ability2_Expire"), 0, ELocalHeroCoreMode::Control,
            _T("State_PuppetMaster_Ability1"), false, nullptr, -1, 0.0f, nullptr, true },
        { _T("Hero_Rampage"), 3, -1, nullptr, 900, ELocalHeroCoreMode::Control, _T("State_Rampage_Ability4"), true },
        { _T("Hero_Rocky"), 0, -1, nullptr },
        { _T("Hero_SandWraith"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Scar"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Control, nullptr, true, nullptr, -1, 0.0f,
            _T("State_Scar_Ability4"), false, false, true },
        { _T("Hero_Scout"), 3, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Scout_Ability4_Slow") },
        { _T("Hero_Shaman"), 2, 0, _T("State_Shaman_Ability1_Snare"), 0, ELocalHeroCoreMode::Sustain, nullptr,
            false, nullptr, -1, 0.0f, nullptr, false, true },
        { _T("Hero_Sniper"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage, nullptr, false, nullptr, -1, 0.0f,
            nullptr, false, false, false, true },
        { _T("Hero_Sordit"), 1, 2, _T("State_Sordit_Ability3"), 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Soulstealer"), 5, -1, nullptr, 0, ELocalHeroCoreMode::Damage, nullptr, false, nullptr, 0, 0.0f,
            nullptr, false, false, false, true },
        { _T("Hero_Succubis"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Techies"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Tempest"), 0, -1, nullptr },
        { _T("Hero_Treant"), 2, -1, nullptr, 0, ELocalHeroCoreMode::Sustain, _T("State_Treant_Ability3") },
        { _T("Hero_Troll"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Troll_Ability2") },
        { _T("Hero_Tundra"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Ursa"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Valkyrie"), 1, -1, nullptr },
        { _T("Hero_Valmont"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Damage, _T("State_Valmont_Ability2"), true, nullptr, -1, 450.0f },
        { _T("Hero_Vanya"), 1, -1, nullptr, 0, ELocalHeroCoreMode::Damage },
        { _T("Hero_Vindicator"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, _T("State_Vindicator_Ability1"),
            false, nullptr, -1, 0.0f, nullptr, false, false, false, true },
        { _T("Hero_Voodoo"), 0, 1, _T("State_Voodoo_Ability2_Debuff") },
        { _T("Hero_Windrunner"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Control, nullptr, false, nullptr, -1, 0.0f,
            _T("State_Windrunner_Ability4") },
        { _T("Hero_WitchSlayer"), 0, 1, _T("State_WitchSlayer_Ability2"), 0, ELocalHeroCoreMode::Control,
            nullptr, false, nullptr, -1, 0.0f, nullptr, true },
        { _T("Hero_WolfMan"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Summon, nullptr, false, _T("Pet_WolfMan_Ability1"), -1, 0.0f,
            _T("State_WolfMan_Ability4") },
        { _T("Hero_Xalynx"), 0, -1, nullptr },
        { _T("Hero_Yogi"), 0, -1, nullptr, 0, ELocalHeroCoreMode::Summon, nullptr, false, _T("Pet_Yogi_Ability1") },
        { _T("Hero_Zephyr"), 5, -1, nullptr, 0, ELocalHeroCoreMode::Control, nullptr, false, nullptr, 0 }
    };
    for (const SLocalHeroAbilityProfile &profile : aProfiles)
        if (sHero == profile.sHero)
            return &profile;
    return nullptr;
}

enum class ELocalHeroWaveAim { Centered, Linear, Area };

struct SLocalHeroWaveProfile
{
    const TCHAR *sHero;
    int iSlot;
    ELocalHeroWaveAim eAim;
    uint uiMinimumCreeps{3};
    float fManaReservePercent{0.0f};
    float fCreepHealthLimit{0.0f};
};

inline const SLocalHeroWaveProfile *FindLocalHeroWaveProfile(const tstring &sHero)
{
    static const SLocalHeroWaveProfile aProfiles[] = {
        { _T("Hero_Admiral"), 0, ELocalHeroWaveAim::Area, 3, 0.28f, 40.0f },
        { _T("Hero_Armadon"), 1, ELocalHeroWaveAim::Centered },
        { _T("Hero_Bubbles"), 1, ELocalHeroWaveAim::Centered, 3, 0.28f, 45.0f },
        { _T("Hero_Centaur"), 0, ELocalHeroWaveAim::Centered, 3, 0.28f, 70.0f },
        { _T("Hero_Defiler"), 0, ELocalHeroWaveAim::Linear },
        { _T("Hero_Electrician"), 2, ELocalHeroWaveAim::Centered, 4, 0.30f },
        { _T("Hero_Gladiator"), 0, ELocalHeroWaveAim::Area, 3, 0.28f, 40.0f },
        { _T("Hero_Sordit"), 1, ELocalHeroWaveAim::Centered },
        { _T("Hero_Ursa"), 0, ELocalHeroWaveAim::Centered, 3, 0.28f, 50.0f }
    };
    for (const SLocalHeroWaveProfile &profile : aProfiles)
        if (sHero == profile.sHero)
            return &profile;
    return nullptr;
}

struct SLocalHeroRecruitProfile
{
    const TCHAR *sHero;
    int iSlot;
    // Ophelia keeps the original creep type when its ownership changes.
    const TCHAR *sPetType;
};

inline const SLocalHeroRecruitProfile *FindLocalHeroRecruitProfile(const tstring &sHero)
{
    static const SLocalHeroRecruitProfile aProfiles[] = {
        { _T("Hero_Ophelia"), 2, nullptr },
        { _T("Hero_Tempest"), 1, _T("Pet_Tempest_Ability2") }
    };
    for (const SLocalHeroRecruitProfile &profile : aProfiles)
        if (sHero == profile.sHero)
            return &profile;
    return nullptr;
}

struct SLocalHeroEscapeProfile
{
    const TCHAR *sHero;
    int iSlot;
    const TCHAR *sState;
};

inline const SLocalHeroEscapeProfile *FindLocalHeroEscapeProfile(const tstring &sHero)
{
    static const SLocalHeroEscapeProfile aProfiles[] = {
        { _T("Hero_BountyHunter"), 2, _T("State_BountyHunter_Ability3") },
        { _T("Hero_Chronos"), 0, nullptr },
        { _T("Hero_Javaras"), 1, nullptr },
        { _T("Hero_PhantomLancer"), 1, _T("State_PhantomLancer_Ability2") },
        { _T("Hero_Scout"), 0, _T("State_Scout_Ability1") }
    };
    for (const SLocalHeroEscapeProfile &profile : aProfiles)
        if (sHero == profile.sHero)
            return &profile;
    return nullptr;
}

#endif
