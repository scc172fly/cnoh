// Opt-in fixtures prepare real units/orders; the controller makes every decision.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "../hon_shared/c_player.h"
#include "../hon_shared/c_entitycreepspawner.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_buildingentity.h"
#include "../hon_shared/i_entityability.h"
#include "../hon_shared/i_entityitem.h"
#include "../hon_shared/i_entitystate.h"
#include "../k2/c_hostserver.h"

EXTERN_CVAR_BOOL(sv_localHeroBotTests);

bool CGameServer::SetupLocalHeroBotDangerTest(int iClientNumber, const tstring &sScenario)
{
    if (!sv_localHeroBotTests || !IsLocalHeroBotGame() || !m_pHostServer->GetPractice() ||
        m_mapLocalHeroBots.find(iClientNumber) == m_mapLocalHeroBots.end()) return false;
    CPlayer *pPlayer(GetPlayer(iClientNumber));
    CPlayer *pOther(GetPlayer(0));
    IHeroEntity *pHero(pPlayer != nullptr ? pPlayer->GetHero() : nullptr);
    IHeroEntity *pTarget(pOther != nullptr ? pOther->GetHero() : nullptr);
    if (pHero == nullptr || pTarget == nullptr) return false;
    auto Place = [&](IUnitEntity *pUnit, const CVec2f &v2Pos)
    {
        pUnit->Unlink(); pUnit->SetPosition(GetTerrainPosition(v2Pos)); pUnit->Link();
    };
    if (sScenario == _T("clear") || sScenario == _T("drop_cover") ||
        sScenario == _T("hit") || sScenario == _T("flee"))
    {
        SLocalHeroBot &bot(m_mapLocalHeroBots[iClientNumber]);
        if (sScenario == _T("clear") || sScenario == _T("drop_cover"))
        {
            for (uivector_cit it(bot.vDangerTestEntities.begin()); it != bot.vDangerTestEntities.end(); ++it)
            { IGameEntity *pUnit(GetEntityFromUniqueID(*it)); if (pUnit != nullptr) DeleteEntity(pUnit); }
            bot.vDangerTestEntities.clear();
            if (sScenario == _T("clear"))
            {
                Place(pTarget, CVec2f(2500.0f, 12000.0f));
                pTarget->GetBrain().Killed(); pTarget->GetBrain().Init();
                pTarget->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
            }
        }
        if (sScenario == _T("hit"))
        {
            CDamageEvent damage;
            damage.SetAmount(pHero->GetMaxHealth() * 0.22f);
            damage.SetTargetIndex(pHero->GetIndex()); damage.SetAttackerIndex(pTarget->GetIndex());
            damage.ApplyDamage();
        }
        if (sScenario == _T("flee"))
        {
            SUnitCommand cmd(UNITCMD_MOVE);
            cmd.iClientNumber = 0; cmd.v2Dest = pTarget->GetPosition().xy() - CVec2f(2400.0f, 0.0f);
            pTarget->PlayerCommand(cmd);
        }
        Console << _T("LocalBotDangerTestAction: action=") << sScenario << _T(" time=") << GetGameTime() << newl;
        return true;
    }
    const tstring sCases(_T(" duel duel_reserve melee_pressure low_health weak_enemy high_level outnumbered ally_support dead_support distant_support invisible illusion ally recent_damage creep_aggro tower_approach tower_chase tower_cover tower_edge_cover tower_aggro tower_projectile chase_distance chase_time retreat_hex retreat_blink channel base_return "));
    const bool bEdgeCover(sScenario == _T("tower_edge_cover"));
    const bool bMeleeCover(sScenario == _T("tower_melee_cover"));
    const bool bProtectedBase(sScenario == _T("protected_base"));
    const bool bExposedBarracks(sScenario == _T("exposed_barracks"));
    const bool bObjective(bProtectedBase || bExposedBarracks || sScenario == _T("exposed_base"));
    const bool bWave(sScenario == _T("wave_cluster") || sScenario == _T("wave_sparse") ||
        sScenario == _T("wave_low_mana") || sScenario == _T("wave_enemy"));
    if ((bMeleeCover && pHero->GetTypeName() != _T("Hero_Hammerstorm")) ||
        (!bMeleeCover && !bObjective && !bWave && sCases.find(SPACE + sScenario + SPACE) == tstring::npos))
        return false;
    SLocalHeroBot &oldBot(m_mapLocalHeroBots[iClientNumber]);
    for (uivector_cit it(oldBot.vDangerTestEntities.begin()); it != oldBot.vDangerTestEntities.end(); ++it)
    { IGameEntity *pUnit(GetEntityFromUniqueID(*it)); if (pUnit != nullptr) DeleteEntity(pUnit); }
    if (!SetupLocalHeroBotItemTest(iClientNumber, bMeleeCover ? _T("reset") : _T("hex"))) return false;
    SLocalHeroBot &bot(m_mapLocalHeroBots[iClientNumber]);
    pHero->SetExperience(pHero->GetExperienceForLevel(5));
    pTarget->SetExperience(pTarget->GetExperienceForLevel(5));
    pPlayer->SetGold(0);
    for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_STASH; ++i)
        if (!IS_PROVISIONAL_SLOT(i)) pHero->RemoveItem(i);
    pHero->ResetCooldowns();
    bot.uiNextBaseReturn = GetGameTime() + 120000;
    bot.sShopNext = _T("complete");
    const CVec2f v2Home(GetTeam(pHero->GetTeam())->GetHeroSpawnPosition().xy());
    CVec2f v2Origin(8200.0f, 8200.0f);
    CVec2f v2Enemy(7650.0f, 8200.0f);
    IUnitEntity *pTower(nullptr);
    IUnitEntity *pObjective(nullptr);
    if (bObjective)
    {
        CTeamInfo *pEnemyTeam(GetTeam(pTarget->GetTeam()));
        IBuildingEntity *pEnemyBase(pEnemyTeam != nullptr ?
            GetBuildingEntity(pEnemyTeam->GetBaseBuildingIndex()) : nullptr);
        if (pEnemyBase == nullptr) return false;
        pObjective = pEnemyBase;
        CVec2f v2Front(Normalize(v2Home - pEnemyBase->GetPosition().xy()));
        if (bExposedBarracks)
        {
            const CEntityCreepSpawner *pEnemySpawner(GetEntityFromNameAs<CEntityCreepSpawner>(
                pTarget->GetTeam() == TEAM_1 ? _T("good_creep2") : _T("bad_creep2")));
            if (pEnemySpawner == nullptr) return false;
            pObjective = GetUnitFromUniqueID(pEnemySpawner->GetTargetUID(1));
            if (pObjective == nullptr) return false;
            v2Front = Normalize(pObjective->GetPosition().xy() - pEnemyBase->GetPosition().xy());
        }
        if (!bProtectedBase)
        {
            // Open the objective through the usual map protection links.
            // Leave fountains and all target selection to the live game.
            const UnitList &lUnits(GetUnitList());
            for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
                if ((*it)->IsTower() && pHero->IsEnemy(*it) && (*it)->GetStatus() == ENTITY_STATUS_ACTIVE)
                    (*it)->Kill();
        }
        v2Origin = pObjective->GetPosition().xy() + v2Front * (pHero->GetAttackRange() * 0.78f);
        v2Enemy = CVec2f(2500.0f, 12000.0f);
        bot.uiItemTestTargetUID = pObjective->GetUniqueID();
    }
    if (sScenario.find(_T("tower")) == 0)
    {
        float fBest(FAR_AWAY);
        const UnitList &lUnits(GetUnitList());
        for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
        {
            if (!(*it)->IsTower() || (*it)->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->IsEnemy(*it)) continue;
            const float fDistance(DistanceSq((*it)->GetPosition().xy(), v2Origin));
            if (fDistance < fBest) { fBest = fDistance; pTower = *it; }
        }
        if (pTower == nullptr) return false;
        bot.uiDangerTestTowerUID = pTower->GetUniqueID();
        const CVec2f v2Front(Normalize(v2Home - pTower->GetPosition().xy()));
        const float fOffset(bEdgeCover ? 260.0f : bMeleeCover ? 100.0f :
            (sScenario == _T("tower_approach") || sScenario == _T("tower_chase")) ? 300.0f : -200.0f);
        v2Origin = pTower->GetPosition().xy() + v2Front * (pTower->GetAttackRange() + fOffset);
        v2Enemy = sScenario == _T("tower_chase") ? pTower->GetPosition().xy() :
            pTower->GetPosition().xy() - v2Front * 2000.0f;
        pTower->GetBrain().Killed(); pTower->GetBrain().Init();
    }
    if (sScenario == _T("chase_distance") || sScenario == _T("chase_time")) v2Enemy = v2Origin - CVec2f(900.0f, 0.0f);
    if (sScenario == _T("melee_pressure")) v2Enemy = v2Origin - CVec2f(320.0f, 0.0f);
    if (sScenario == _T("base_return")) { v2Origin = CVec2f(12000.0f, 12000.0f); v2Enemy = CVec2f(5000.0f, 12000.0f); }
    if (bWave)
    {
        v2Enemy = sScenario == _T("wave_enemy") ? v2Origin - CVec2f(950.0f, 0.0f) : CVec2f(2500.0f, 12000.0f);
        IEntityAbility *pWave(pHero->GetAbility(0));
        if (pWave == nullptr) return false;
        if (pWave->GetLevel() == 0 && pWave->CanLevelUp()) pWave->LevelUp();
        pWave->ResetCooldown();
    }
    Place(pHero, v2Origin); Place(pTarget, v2Enemy);
    pHero->SetHealth(pHero->GetMaxHealth()); pHero->SetMana(pHero->GetMaxMana());
    pTarget->SetHealth(pTarget->GetMaxHealth()); pTarget->SetMana(pTarget->GetMaxMana());
    if (sScenario == _T("duel_reserve") || sScenario == _T("melee_pressure"))
    {
        IEntityAbility *pStun(pHero->GetAbility(1));
        if (pStun == nullptr) return false;
        if (pStun->GetLevel() == 0 && pStun->CanLevelUp()) pStun->LevelUp();
        pStun->ResetCooldown();
        if (sScenario == _T("duel_reserve"))
            pHero->SetMana(pStun->GetCurrentManaCost() + 10.0f);
        else
            pHero->SetHealth(pHero->GetMaxHealth() * 0.80f);
    }
    if (sScenario == _T("wave_low_mana")) pHero->SetMana(pHero->GetMaxMana() * 0.35f);
    if (sScenario == _T("low_health") || sScenario == _T("weak_enemy")) pHero->SetHealth(pHero->GetMaxHealth() * 0.55f);
    if (sScenario == _T("weak_enemy") || sScenario == _T("recent_damage")) pTarget->SetHealth(pTarget->GetMaxHealth() * 0.20f);
    if (sScenario == _T("high_level")) pTarget->SetExperience(pTarget->GetExperienceForLevel(15));
    if (sScenario == _T("ally")) pTarget->SetTeam(pHero->GetTeam());
    if (sScenario == _T("illusion")) pTarget->SetUnitFlags(UNIT_FLAG_ILLUSION);
    if (sScenario == _T("invisible"))
    {
        Precache(_T("State_PowerupStealth"), PRECACHE_ALL, TSNULL);
        IEntityState *pState(pTarget->ApplyState(EntityRegistry.LookupID(_T("State_PowerupStealth")), 1, GetGameTime(), 30000));
        if (pState != nullptr) pState->SetFadeStartTime(GetGameTime() - 1000);
    }
    // Clear live lane waves from the arena, without fabricating threat values.
    const UnitList &lUnits(GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
        if ((*it)->IsCreep() && (*it)->GetStatus() == ENTITY_STATUS_ACTIVE &&
            DistanceSq((*it)->GetPosition().xy(), v2Origin) < SQR(1800.0f)) (*it)->Kill();
    auto Spawn = [&](const TCHAR *sName, uint uiTeam, const CVec2f &v2Pos) -> IUnitEntity*
    {
        Precache(sName, PRECACHE_ALL, TSNULL);
        IGameEntity *pEntity(AllocateEntity(sName));
        IUnitEntity *pUnit(pEntity != nullptr ? pEntity->GetAsUnit() : nullptr);
        if (pUnit == nullptr) return nullptr;
        pUnit->SetTeam(uiTeam); pUnit->SetPosition(GetTerrainPosition(v2Pos)); pUnit->SetLevel(1);
        pUnit->Spawn();
        if (pUnit->IsHero()) pUnit->GetAsHero()->SetExperience(pHero->GetExperienceForLevel(5));
        pUnit->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
        bot.vDangerTestEntities.push_back(pUnit->GetUniqueID());
        return pUnit;
    };
    if (bWave)
    {
        const uint uiCreeps(sScenario == _T("wave_sparse") ? 2 : 3);
        for (uint ui(0); ui < uiCreeps; ++ui)
        {
            IUnitEntity *pCreep(Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(),
                v2Origin - CVec2f(400.0f + 60.0f * ui, (float(ui) - 1.0f) * 24.0f)));
            if (pCreep != nullptr) pCreep->SetHealth(45.0f);
        }
    }
    if (sScenario == _T("outnumbered") || sScenario == _T("ally_support") ||
        sScenario == _T("dead_support") || sScenario == _T("distant_support") ||
        sScenario == _T("retreat_hex") || sScenario == _T("retreat_blink"))
        Spawn(_T("Hero_Hammerstorm"), pTarget->GetTeam(), v2Enemy + CVec2f(50.0f, 150.0f));
    if (sScenario == _T("ally_support") || sScenario == _T("dead_support") || sScenario == _T("distant_support"))
    {
        IUnitEntity *pSupport(Spawn(_T("Hero_Hammerstorm"), pHero->GetTeam(),
            v2Origin + CVec2f(sScenario == _T("distant_support") ? 1800.0f : 150.0f, 100.0f)));
        if (pSupport != nullptr && sScenario == _T("dead_support")) pSupport->Kill();
    }
    if (sScenario == _T("creep_aggro"))
    {
        pHero->SetHealth(pHero->GetMaxHealth() * 0.65f);
        Place(pTarget, CVec2f(2500.0f, 12000.0f));
        for (uint ui(0); ui < 3; ++ui)
        {
            IUnitEntity *pCreep(Spawn(_T("Creep_LegionMelee"), pOther->GetTeam(), v2Origin - CVec2f(90.0f, 45.0f * ui)));
            if (pCreep != nullptr)
            { SUnitCommand cmd(UNITCMD_ATTACK); cmd.uiIndex = pHero->GetIndex(); pCreep->PlayerCommand(cmd); }
        }
    }
    if (pTower != nullptr && sScenario != _T("tower_approach") && sScenario != _T("tower_chase"))
    {
        const CVec2f v2Front(Normalize(v2Home - pTower->GetPosition().xy()));
        const float fCoverDistance(bEdgeCover ? 470.0f : bMeleeCover ? 240.0f : 170.0f);
        IUnitEntity *pFirstCover(nullptr);
        for (uint ui(0); ui < 3; ++ui)
        {
            IUnitEntity *pCreep(Spawn(_T("Creep_HellbourneMelee"), pHero->GetTeam(),
                pTower->GetPosition().xy() + v2Front * fCoverDistance + CVec2f(45.0f * ui, -45.0f * ui)));
            if (pCreep != nullptr)
            {
                if (pFirstCover == nullptr) pFirstCover = pCreep;
                IEntityTool *pTool(pCreep->GiveItem(INVENTORY_START_BACKPACK, EntityRegistry.LookupID(_T("Item_BehemothsHeart")), true));
                if (pTool != nullptr) pCreep->SetHealth(pCreep->GetMaxHealth());
            }
        }
        if (sScenario == _T("tower_aggro") || sScenario == _T("tower_projectile"))
        { SUnitCommand cmd(UNITCMD_ATTACK); cmd.uiIndex = pHero->GetIndex(); pTower->PlayerCommand(cmd); }
        else if (pFirstCover != nullptr)
        {
            // The positive cover case starts with the tower actually attacking
            // a creep; negative cases explicitly focus the hero instead.
            SUnitCommand cmd(UNITCMD_ATTACK); cmd.uiIndex = pFirstCover->GetIndex(); pTower->PlayerCommand(cmd);
        }
    }
    auto Give = [&](const TCHAR *sName) -> IEntityItem*
    {
        IEntityTool *pTool(pHero->GiveItem(INVENTORY_START_BACKPACK, EntityRegistry.LookupID(sName), true));
        IEntityItem *pItem(pTool != nullptr ? pTool->GetAsItem() : nullptr);
        if (pItem != nullptr) pItem->SetPurchaserClientNumber(iClientNumber);
        return pItem;
    };
    if (sScenario == _T("retreat_hex")) Give(_T("Item_Morph"));
    if (sScenario == _T("retreat_blink")) Give(_T("Item_PortalKey"));
    if (sScenario == _T("chase_time")) pHero->ApplyState(EntityRegistry.LookupID(_T("State_Stunned")), 1, GetGameTime(), 9500);
    if (sScenario == _T("channel"))
    {
        Give(_T("Item_HomecomingStone"));
        SUnitCommand cmd(UNITCMD_ABILITY); cmd.iClientNumber = iClientNumber;
        cmd.uiParam = INVENTORY_START_BACKPACK; cmd.v2Dest = v2Home; pHero->PlayerCommand(cmd);
    }
    if (sScenario == _T("base_return")) pHero->SetHealth(pHero->GetMaxHealth() * 0.20f);
    // Projectiles are produced by a real tower attack during the delay.
    bot.uiNextThink = GetGameTime() + (sScenario == _T("tower_projectile") ? 1000 : 250);
    IUnitEntity *pObserved(pObjective != nullptr ? pObjective : pTarget);
    Console << _T("LocalBotDangerTest: case=") << sScenario << _T(" time=") << GetGameTime()
        << _T(" origin=") << pHero->GetPosition() << _T(" target=") << pObserved->GetIndex()
        << _T(" target_pos=") << pObserved->GetPosition() << _T(" home=") << v2Home
        << _T(" creep_kills=") << pPlayer->GetStat(PLAYER_STAT_CREEP_KILLS)
        << _T(" building_damage=") << pPlayer->GetFloatStat(PLAYER_STAT_BUILDING_DAMAGE)
        << _T(" tower=") << (pTower != nullptr ? pTower->GetIndex() : INVALID_INDEX) << newl;
    return true;
}
