// Opt-in native integration fixtures. These prepare a private practice arena;
// they never call the item policy or activate the item under test themselves.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "../hon_shared/c_player.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_entityitem.h"
#include "../hon_shared/i_entityability.h"
#include "../hon_shared/i_entitystate.h"
#include "../hon_shared/i_projectile.h"
#include "../k2/c_hostserver.h"

CVAR_BOOL(sv_localHeroBotTests, false);

bool CGameServer::SetupLocalHeroBotItemTest(int iClientNumber, const tstring &sScenario)
{
    if (sv_localHeroBotTests && IsLocalHeroBotGame() && m_pHostServer->GetPractice() && sScenario == _T("log"))
    {
        // The engine opens its initial log before processing -config. Reopen
        // after selecting the test profile to isolate concurrent native tools.
        Console.CloseLog();
        Console.OpenLog();
        Console << _T("LocalBotItemTest: isolated_profile_log") << newl;
        return true;
    }
    CPlayer *pPlayer(GetPlayer(iClientNumber));
    CPlayer *pOpponent(GetPlayer(0));
    IHeroEntity *pHero(pPlayer != nullptr ? pPlayer->GetHero() : nullptr);
    IHeroEntity *pTarget(pOpponent != nullptr ? pOpponent->GetHero() : nullptr);
    const bool bResetOnly(sScenario == _T("reset"));
    if (!sv_localHeroBotTests || !IsLocalHeroBotGame() || !m_pHostServer->GetPractice() ||
        GetGamePhase() < GAME_PHASE_PRE_MATCH || GetGamePhase() >= GAME_PHASE_ENDED ||
        pHero == nullptr || pTarget == nullptr || pHero == pTarget ||
        (!bResetOnly && pHero->GetTypeName() != _T("Hero_Pyromancer")) ||
        m_mapLocalHeroBots.find(iClientNumber) == m_mapLocalHeroBots.end())
        return false;
    const tstring sCases(_T(" blink_engage blink_healthy_melee blink_escape hex silence chain retreat_hex no_mana cooldown stash recipe stunned_self perplexed_self stunned_target magic_immune invisible ally illusion out_of_range close damage_lock battery battery_empty battery_full mana_battery channel unsafe_tower "));
    if (!bResetOnly && sCases.find(SPACE + sScenario + SPACE) == tstring::npos)
        return false;

    m_mapLocalHeroBots.erase(0); // The fixture target receives no bot controller.
    if (pHero->GetStatus() != ENTITY_STATUS_ACTIVE) pHero->Respawn();
    if (pTarget->GetStatus() != ENTITY_STATUS_ACTIVE) pTarget->Respawn();
    // Cancel previous orders/action states before changing inventory or buffs.
    pHero->GetBrain().Killed();
    pHero->GetBrain().Init();
    pTarget->GetBrain().Killed();
    pTarget->GetBrain().Init();
    // Teleporting/resetting a fixture must not carry an earlier tower shot or
    // hero attack into the next case. New case projectiles are still simulated.
    uivector vOldProjectiles;
    for (IGameEntity *pEntity(GetFirstEntity()); pEntity != nullptr; pEntity = GetNextEntity(pEntity))
    {
        IProjectile *pProjectile(pEntity->GetAsProjectile());
        if (pProjectile != nullptr && (pProjectile->GetTarget() == pHero || pProjectile->GetTarget() == pTarget))
            vOldProjectiles.push_back(pEntity->GetUniqueID());
    }
    for (uivector_cit it(vOldProjectiles.begin()); it != vOldProjectiles.end(); ++it)
    {
        IGameEntity *pEntity(GetEntityFromUniqueID(*it));
        if (pEntity != nullptr) DeleteEntity(pEntity);
    }
    for (int i(INVENTORY_START_STATES); i <= INVENTORY_END_STATES; ++i)
    {
        pHero->RemoveState(i);
        pTarget->RemoveState(i);
    }
    for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_STASH; ++i)
        if (!IS_PROVISIONAL_SLOT(i)) { pHero->RemoveItem(i); pTarget->RemoveItem(i); }
    pHero->ResetCooldowns(); // New items still inherit the owner's shared cooldown.
    pTarget->ResetCooldowns();
    pHero->RemoveUnitFlags(UNIT_FLAG_ILLUSION);
    pTarget->RemoveUnitFlags(UNIT_FLAG_ILLUSION);
    pTarget->SetTeam(pOpponent->GetTeam());
    // Heroes derive their real level/stats from experience, not the unit level.
    // Item fixtures exercise balanced duels. Level-disadvantage retreat has its
    // own fixtures; a level-25 opponent would turn positive casts into escapes.
    pTarget->SetExperience(pTarget->GetExperienceForLevel(pHero->GetLevel()));
    pHero->PlayerCommand(SUnitCommand(UNITCMD_STOP));
    pTarget->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
    for (int i(INVENTORY_START_ABILITIES); i <= INVENTORY_END_ABILITIES; ++i)
    {
        IEntityAbility *pAbility(pHero->GetAbility(i));
        if (pAbility != nullptr) pAbility->StartCooldown(GetGameTime(), 60000);
    }

    SLocalHeroBot &bot(m_mapLocalHeroBots[iClientNumber]);
    bot = SLocalHeroBot();
    bot.uiPlayerUID = pPlayer->GetUniqueID();
    bot.uiHeroUID = pHero->GetUniqueID();
    bot.bWasAlive = true;
    bot.uiShopGoal = 18;
    bot.bShopInitialized = true;
    bot.uiItemTestTargetUID = pTarget->GetUniqueID();
    bot.uiNextThink = GetGameTime() + 250;
    if (bResetOnly)
        return true;

    CVec2f v2Origin(8200.0f, 8200.0f);
    const bool bBlinkDuel(sScenario == _T("blink_engage") || sScenario == _T("blink_healthy_melee"));
    float fDistance(bBlinkDuel ? 1100.0f :
        sScenario == _T("out_of_range") ? 3000.0f : sScenario == _T("close") ? 150.0f : 550.0f);
    const bool bBattery(sScenario.find(_T("battery")) == 0 || sScenario == _T("mana_battery"));
    if (bBattery) fDistance = 5000.0f;
    if (sScenario == _T("invisible"))
    {
        // Stay outside allied true-sight towers: a revealed invisible target is
        // legitimately castable and cannot exercise the hidden-target guard.
        const CVec2f avOrigins[] = { CVec2f(7400.0f, 7400.0f), CVec2f(6800.0f, 7800.0f), CVec2f(6000.0f, 8200.0f) };
        for (uint ui(0); ui < 3; ++ui)
        {
            bool bRevealed(false);
            const UnitList &lUnits(GetUnitList());
            for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
                if ((*it)->GetTeam() == pHero->GetTeam() && (*it)->GetStatus() == ENTITY_STATUS_ACTIVE &&
                    (*it)->GetRevealType() != 0 && (*it)->GetRevealRange() > 0.0f &&
                    DistanceSq(avOrigins[ui] + CVec2f(fDistance, 0.0f), (*it)->GetPosition().xy()) < SQR((*it)->GetRevealRange() + 150.0f))
                    bRevealed = true;
            if (!bRevealed) { v2Origin = avOrigins[ui]; break; }
        }
    }
    if (sScenario == _T("unsafe_tower"))
    {
        const UnitList &lUnits(GetUnitList());
        for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
            if ((*it)->IsTower() && pHero->IsEnemy(*it) && (*it)->GetStatus() == ENTITY_STATUS_ACTIVE)
            { v2Origin = (*it)->GetPosition().xy() + CVec2f(1300.0f, 0.0f); fDistance = -1050.0f; break; }
    }
    auto Place = [&](IHeroEntity *pUnit, const CVec2f &v2Pos)
    {
        pUnit->Unlink();
        pUnit->SetPosition(GetTerrainPosition(v2Pos));
        pUnit->Link();
    };
    Place(pHero, v2Origin);
    Place(pTarget, v2Origin + CVec2f(fDistance, 0.0f));
    if (bBattery)
    {
        // The restoration check compares health immediately before and after
        // the cast. Keep a normal lane wave from damaging the hero in between.
        const UnitList &lUnits(GetUnitList());
        for (IUnitEntity *pUnit : lUnits)
            if (pUnit->IsCreep() && pHero->IsEnemy(pUnit) && pUnit->GetStatus() == ENTITY_STATUS_ACTIVE &&
                DistanceSq(pUnit->GetPosition().xy(), v2Origin) < SQR(1800.0f))
                pUnit->Kill();
    }

    int iSlot(INVENTORY_START_BACKPACK);
    auto Give = [&](const tstring &sItem, bool bAssembled = true, bool bStash = false) -> IEntityItem*
    {
        IEntityTool *pTool(pHero->GiveItem(bStash ? INVENTORY_START_STASH + iSlot++ - INVENTORY_START_BACKPACK : iSlot++,
            EntityRegistry.LookupID(sItem), bAssembled));
        IEntityItem *pItem(pTool != nullptr ? pTool->GetAsItem() : nullptr);
        if (pItem != nullptr) pItem->SetPurchaserClientNumber(iClientNumber);
        return pItem;
    };
    const bool bSimpleHex(sScenario == _T("hex") || sScenario == _T("retreat_hex"));
    if (bBattery)
    {
        IEntityItem *pItem(Give(sScenario == _T("mana_battery") ? _T("Item_ManaBattery") : _T("Item_PowerSupply")));
        if (pItem != nullptr) pItem->SetCharges(sScenario == _T("battery_empty") ? 0 : sScenario == _T("battery_full") ? 15 : 5);
    }
    else if (sScenario == _T("silence")) Give(_T("Item_Silence"));
    else if (bSimpleHex) Give(_T("Item_Morph"));
    else if (sScenario == _T("recipe")) Give(_T("Item_Morph"), false);
    else
    {
        const bool bStash(sScenario == _T("stash"));
        if (bBlinkDuel || sScenario == _T("blink_escape") ||
            sScenario == _T("damage_lock") || sScenario == _T("close") || sScenario == _T("unsafe_tower"))
            Give(_T("Item_PortalKey"), true, bStash);
        if (sScenario != _T("blink_escape") && sScenario != _T("damage_lock")) Give(_T("Item_Morph"), true, bStash);
        if (!bBlinkDuel && sScenario != _T("blink_escape") && sScenario != _T("damage_lock") &&
            sScenario != _T("close") && sScenario != _T("unsafe_tower")) Give(_T("Item_Silence"), true, bStash);
    }
    if (sScenario == _T("chain"))
    {
        // Keep the balanced-level dummy alive through the entire control chain.
        // This changes only the fixture; item/spell execution remains normal.
        pTarget->GiveItem(INVENTORY_START_BACKPACK, EntityRegistry.LookupID(_T("Item_BehemothsHeart")), true);
    }
    pHero->SetHealth(pHero->GetMaxHealth());
    pHero->SetMana(pHero->GetMaxMana());
    pTarget->SetHealth(pTarget->GetMaxHealth());
    if (sScenario == _T("blink_engage") || sScenario == _T("unsafe_tower"))
        pTarget->SetHealth(pTarget->GetMaxHealth() * 0.40f);
    pTarget->SetMana(0.0f);
    if (sScenario == _T("blink_escape") || sScenario == _T("retreat_hex") || sScenario == _T("damage_lock"))
        pHero->SetHealth(pHero->GetMaxHealth() * 0.25f);
    if (sScenario == _T("no_mana")) pHero->SetMana(0.0f);
    if (sScenario == _T("battery") || sScenario == _T("battery_empty") || sScenario == _T("mana_battery"))
    {
        pHero->SetHealth(pHero->GetMaxHealth() * 0.50f);
        pHero->SetMana(pHero->GetMaxMana() * 0.10f);
    }
    if (sScenario == _T("cooldown") || sScenario == _T("close"))
    {
        for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_BACKPACK; ++i)
        {
            IEntityItem *pItem(pHero->GetItem(i));
            if (pItem != nullptr && (sScenario != _T("close") || pItem->GetTypeName() != _T("Item_PortalKey")))
                pItem->StartCooldown(GetGameTime(), sScenario == _T("damage_lock") ? 3000 : 30000);
        }
    }
    if (sScenario == _T("damage_lock"))
    {
        CDamageEvent damage;
        damage.SetAmount(1.0f);
        damage.SetAttackerIndex(pTarget->GetIndex());
        damage.SetTargetIndex(pHero->GetIndex());
        damage.ApplyDamage(); // Exercise Portal Key's real on-damaged script.
    }
    if (sScenario == _T("stunned_self")) pHero->ApplyState(EntityRegistry.LookupID(_T("State_Stunned")), 1, GetGameTime(), 5000);
    if (sScenario == _T("perplexed_self")) pHero->ApplyState(EntityRegistry.LookupID(_T("State_Item5K")), 1, GetGameTime(), 5000);
    if (sScenario == _T("stunned_target")) pTarget->ApplyState(EntityRegistry.LookupID(_T("State_Stunned")), 1, GetGameTime(), 5000);
    if (sScenario == _T("magic_immune")) pTarget->ApplyState(EntityRegistry.LookupID(_T("State_Item3E")), 1, GetGameTime(), 10000);
    if (sScenario == _T("invisible"))
    {
        Precache(_T("State_PowerupStealth"), PRECACHE_ALL, TSNULL);
        IEntityState *pStealth(pTarget->ApplyState(EntityRegistry.LookupID(_T("State_PowerupStealth")), 1, GetGameTime(), 10000));
        if (pStealth != nullptr) pStealth->SetFadeStartTime(GetGameTime() - 1000);
    }
    if (sScenario == _T("ally")) pTarget->SetTeam(pHero->GetTeam());
    if (sScenario == _T("illusion")) pTarget->SetUnitFlags(UNIT_FLAG_ILLUSION);
    if (sScenario == _T("channel"))
    {
        IEntityItem *pStone(Give(_T("Item_HomecomingStone")));
        if (pStone != nullptr)
        {
            SUnitCommand cmd(UNITCMD_ABILITY);
            cmd.iClientNumber = iClientNumber;
            cmd.uiParam = pStone->GetSlot();
            cmd.v2Dest = GetTeam(pHero->GetTeam())->GetHeroSpawnPosition().xy();
            pHero->PlayerCommand(cmd);
        }
    }
    Console << _T("LocalBotItemTest: case=") << sScenario << _T(" client=") << iClientNumber
        << _T(" time=") << GetGameTime() << _T(" hero_index=") << pHero->GetIndex()
        << _T(" origin=") << pHero->GetPosition() << _T(" target=") << pTarget->GetIndex()
        << _T(" target_pos=") << pTarget->GetPosition() << newl;
    return true;
}
