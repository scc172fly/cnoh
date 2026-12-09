// Opt-in fixtures prepare real units/orders; the controller makes every decision.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "c_localherobotprofile.h"
#include "../hon_shared/c_player.h"
#include "../hon_shared/c_herodefinition.h"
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
    const tstring sSwitchPrefix(_T("switch_"));
    if (sScenario.compare(0, sSwitchPrefix.size(), sSwitchPrefix) == 0)
    {
        const tstring sNewHero(sScenario.substr(sSwitchPrefix.size()));
        const ushort unHero(EntityRegistry.LookupID(sNewHero));
        if (iClientNumber == 0 || FindLocalHeroAbilityProfile(sNewHero) == nullptr ||
            EntityRegistry.GetDefinition<CHeroDefinition>(unHero) == nullptr ||
            GetGamePhase() != GAME_PHASE_ACTIVE)
            return false;
        SLocalHeroBot &oldBot(m_mapLocalHeroBots[iClientNumber]);
        const ushort unOldHero(pHero->GetType());
        pPlayer->SelectHero(unHero);
        if (!pPlayer->SpawnHero())
        {
            pPlayer->SelectHero(unOldHero);
            return false;
        }
        for (uint uiUID : oldBot.vDangerTestEntities)
            if (IGameEntity *pUnit = GetEntityFromUniqueID(uiUID))
                DeleteEntity(pUnit);
        const uivector vPreviousPets(pPlayer->GetPets());
        for (uint uiUID : vPreviousPets)
            if (IGameEntity *pPet = GetEntityFromUniqueID(uiUID))
                DeleteEntity(pPet);
        DeleteEntity(pHero);
        oldBot = SLocalHeroBot();
        oldBot.uiPlayerUID = pPlayer->GetUniqueID();
        return true;
    }
    const bool bPestilenceDuel(pHero->GetTypeName() == _T("Hero_Pestilence") &&
        pTarget->GetTypeName() == _T("Hero_Pyromancer"));
    const bool bArmadonDuel(pHero->GetTypeName() == _T("Hero_Armadon") &&
        pTarget->GetTypeName() == _T("Hero_Jereziah"));
    auto Place = [&](IUnitEntity *pUnit, const CVec2f &v2Pos)
    {
        pUnit->Unlink(); pUnit->SetPosition(GetTerrainPosition(v2Pos)); pUnit->Link();
    };
    const bool bPressureClose(sScenario == _T("pressure_close"));
    const bool bPressureBackOff(sScenario == _T("pressure_back_off"));
    const bool bReleaseDisarm(sScenario == _T("release_practice_disarm"));
    const bool bResumeDuel(sScenario == _T("resume_practice_duel"));
    const bool bSupportInjury(sScenario == _T("apply_practice_injury"));
    const bool bReentryClose(sScenario == _T("reentry_close"));
    const bool bReentryFar(sScenario == _T("reentry_far"));
    const bool bReentryNear(sScenario == _T("reentry_near"));
    if (sScenario == _T("clear") || sScenario == _T("drop_cover") ||
        sScenario == _T("hit") || sScenario == _T("flee") || bPressureClose || bPressureBackOff ||
        bReleaseDisarm || bResumeDuel || bSupportInjury || bReentryClose || bReentryFar || bReentryNear)
    {
        SLocalHeroBot &bot(m_mapLocalHeroBots[iClientNumber]);
        if (bReleaseDisarm)
        {
            const ushort unDisarm(EntityRegistry.LookupID(_T("State_LocalBotPracticeDisarm")));
            for (int i(INVENTORY_START_STATES); i <= INVENTORY_END_STATES; ++i)
            {
                IEntityState *pState(pHero->GetState(i));
                if (pState != nullptr && pState->GetType() == unDisarm)
                    pHero->RemoveState(i);
            }
        }
        if (bPressureClose || bPressureBackOff)
        {
            if (!bPestilenceDuel) return false;
            Place(pTarget, pHero->GetPosition().xy() - CVec2f(bPressureClose ? 500.0f : 975.0f, 0.0f));
            pTarget->GetBrain().Killed(); pTarget->GetBrain().Init();
            pTarget->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
        }
        if (bReentryClose || bReentryFar || bReentryNear)
        {
            if (!bArmadonDuel) return false;
            const float fGap(bReentryClose ? 240.0f : bReentryNear ? 900.0f : 1400.0f);
            Place(pTarget, pHero->GetPosition().xy() - CVec2f(fGap, 0.0f));
            pTarget->SetHealth(pTarget->GetMaxHealth());
            pTarget->SetMana(pTarget->GetMaxMana());
            pTarget->GetBrain().Killed(); pTarget->GetBrain().Init();
            pTarget->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
        }
        if (bResumeDuel)
        {
            Place(pTarget, pHero->GetPosition().xy() - CVec2f(225.0f, 0.0f));
            pTarget->GetBrain().Killed(); pTarget->GetBrain().Init();
            pTarget->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
        }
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
        if (bSupportInjury)
        {
            // Trigger the shield in a duel that remains safe to follow up.
            pHero->SetHealth(pHero->GetMaxHealth() * 0.62f);
            // Start incoming-damage sampling at the fixture's wounded health.
            bot.fThreatLastHealth = pHero->GetHealth();
        }
        Console << _T("LocalBotDangerTestAction: action=") << sScenario << _T(" time=") << GetGameTime()
            << _T(" health=") << pHero->GetHealth() << newl;
        return true;
    }
    const tstring sCases(_T(" duel duel_reserve melee_pressure low_health weak_enemy high_level outnumbered ally_support dead_support distant_support invisible illusion ally recent_damage creep_aggro tower_approach tower_chase tower_cover tower_edge_cover tower_aggro tower_projectile chase_distance chase_time retreat_hex retreat_blink channel base_return "));
    const bool bBuffDuel(sScenario == _T("buff_duel"));
    const bool bBuffLowMana(sScenario == _T("tower_buff_low_mana"));
    const bool bBuffUncovered(sScenario == _T("tower_buff_uncovered"));
    const bool bBuffCovered(sScenario == _T("tower_buff") || bBuffLowMana);
    const bool bBuffTest(bBuffDuel || bBuffLowMana || bBuffUncovered || sScenario == _T("tower_buff"));
    const bool bSupportLowMana(sScenario == _T("tower_support_low_mana"));
    const bool bSupportHealthy(sScenario == _T("tower_support_healthy"));
    const bool bSupportUncovered(sScenario == _T("tower_support_uncovered"));
    const bool bSupport(bSupportLowMana || bSupportHealthy || bSupportUncovered || sScenario == _T("tower_support"));
    const bool bPetTowerFocus(sScenario == _T("tower_pet_focus"));
    const bool bPetTower(bPetTowerFocus || sScenario == _T("tower_pet_covered"));
    const bool bEdgeCover(sScenario == _T("tower_edge_cover"));
    const bool bPestilenceSiege(sScenario == _T("tower_pestilence_siege"));
    const bool bProfileSiege(sScenario == _T("tower_profile_siege") || bBuffCovered || bSupport || bPetTower);
    const bool bMeleeCover(sScenario == _T("tower_melee_cover") || bPestilenceSiege || bProfileSiege);
    const bool bHammerDuel(sScenario == _T("hammer_duel"));
    const bool bHammerTest(sScenario == _T("tower_melee_cover") || bHammerDuel);
    const bool bMeleeControl(sScenario == _T("melee_control"));
    const bool bMultiHitDuel(bMeleeControl &&
        (pHero->GetTypeName() == _T("Hero_Hiro") || pHero->GetTypeName() == _T("Hero_Valmont")));
    const bool bMeleeProtected(sScenario == _T("tower_melee_control") || bBuffUncovered);
    const bool bMeleeProfileTest(bMeleeControl || bMeleeProtected || bProfileSiege);
    const bool bPestilence(pHero->GetTypeName() == _T("Hero_Pestilence"));
    const SLocalHeroAbilityProfile *pProfile(FindLocalHeroAbilityProfile(pHero->GetTypeName()));
    const bool bPestilenceWave(sScenario == _T("pestilence_wave") || sScenario == _T("pestilence_wave_reserve"));
    const bool bPestilencePush(bPestilenceWave || bPestilenceSiege);
    const bool bPestilenceRange(sScenario == _T("pestilence_range"));
    const bool bArmadonReentry(sScenario == _T("armadon_reentry"));
    const bool bNeutralRetreat(sScenario == _T("neutral_retreat"));
    const bool bProtectedBase(sScenario == _T("protected_base"));
    const bool bExposedBarracks(sScenario == _T("exposed_barracks"));
    const bool bObjective(bProtectedBase || bExposedBarracks || sScenario == _T("exposed_base"));
    const bool bWaveHealthy(sScenario == _T("wave_healthy"));
    const bool bWaveSpread(sScenario == _T("wave_spread"));
    const bool bWaveMoving(sScenario == _T("wave_moving"));
    const bool bWave(bWaveHealthy || sScenario == _T("wave_cluster") || sScenario == _T("wave_sparse") ||
        sScenario == _T("wave_low_mana") || sScenario == _T("wave_enemy") || bWaveSpread || bWaveMoving);
    const bool bRecruitLowMana(sScenario == _T("recruit_low_mana"));
    const bool bRecruitEnemy(sScenario == _T("recruit_enemy"));
    const bool bRecruit(sScenario == _T("recruit_wave") || bRecruitLowMana || bRecruitEnemy);
    const bool bLowFarmOpponent(sScenario == _T("last_hit_low_opponent"));
    const bool bFarmPressure(bLowFarmOpponent || sScenario == _T("last_hit_healthy_opponent"));
    const bool bLastHit(bFarmPressure || sScenario == _T("last_hit_in_range") || sScenario == _T("last_hit_out_of_range"));
    const bool bEscapeLowMana(sScenario == _T("stealth_escape_low_mana"));
    const bool bEscapeEmergency(sScenario == _T("stealth_escape_emergency"));
    const bool bMobilityThreat(sScenario == _T("mobility_escape_threat"));
    const bool bMobilitySafe(sScenario == _T("mobility_escape_safe"));
    const bool bMobilityTower(sScenario == _T("tower_mobility_escape"));
    const bool bMobilityTerrain(sScenario == _T("mobility_escape_terrain"));
    const bool bEscapeThreat(sScenario == _T("stealth_escape_threat") || bEscapeLowMana || bEscapeEmergency || bMobilityThreat);
    const bool bEscapeSafe(sScenario == _T("stealth_escape_safe") || bMobilitySafe);
    const bool bEscapeTower(sScenario == _T("tower_stealth_escape") || bMobilityTower);
    const bool bEscapeTest(bEscapeThreat || bEscapeSafe || bEscapeTower || bMobilityTerrain);
    const bool bFollowUpLowMana(sScenario == _T("follow_up_low_mana"));
    const bool bFollowUpControl(sScenario == _T("follow_up_already_controlled"));
    const bool bFollowUpTest(sScenario == _T("follow_up_duel") || bFollowUpLowMana || bFollowUpControl);
    const SLocalHeroEscapeProfile *pEscapeProfile(bEscapeTest ? FindLocalHeroEscapeProfile(pHero->GetTypeName()) : nullptr);
    const SLocalHeroWaveProfile *pWaveProfile(bWave ? FindLocalHeroWaveProfile(pHero->GetTypeName()) : nullptr);
    const SLocalHeroRecruitProfile *pRecruitProfile(bRecruit ? FindLocalHeroRecruitProfile(pHero->GetTypeName()) : nullptr);
    if ((bHammerTest && pHero->GetTypeName() != _T("Hero_Hammerstorm")) ||
        (bMeleeProfileTest && pProfile == nullptr) ||
        (bBuffTest && (pProfile == nullptr || pProfile->sAttackBuffState == nullptr)) ||
        (bSupport && !pProfile->bProtectSiegeCreep) ||
        (bPetTower && pProfile->sPrimaryPet == nullptr) ||
        (bPestilencePush && !bPestilence) ||
        (bPestilenceRange && !bPestilenceDuel) ||
        (bArmadonReentry && !bArmadonDuel) ||
        (bNeutralRetreat && pHero->GetTypeName() != _T("Hero_Chronos")) ||
        (bLastHit && (pProfile == nullptr || pHero->GetTypeName() == _T("Hero_Legionnaire") || bPestilence)) ||
        (bFarmPressure && !pProfile->bSecureEarlyLastHits) ||
        (bEscapeTest && pEscapeProfile == nullptr) ||
        (bRecruit && (pProfile == nullptr || pRecruitProfile == nullptr)) ||
        ((bMobilityThreat || bMobilitySafe || bMobilityTower || bMobilityTerrain) && pEscapeProfile->sState != nullptr) ||
        (bFollowUpTest && (pProfile == nullptr || pProfile->iFollowUpSlot < 0 || pProfile->sFollowUpDebuff == nullptr)) ||
        (bFollowUpControl && !pProfile->bFollowUpDisables) ||
        (!bHammerTest && !bMeleeProfileTest && !bPestilencePush && !bPestilenceRange && !bArmadonReentry &&
            !bNeutralRetreat && !bObjective && !bWave && !bRecruit && !bBuffDuel && !bLastHit && !bEscapeTest && !bFollowUpTest &&
            sCases.find(SPACE + sScenario + SPACE) == tstring::npos))
        return false;
    SLocalHeroBot &oldBot(m_mapLocalHeroBots[iClientNumber]);
    for (uivector_cit it(oldBot.vDangerTestEntities.begin()); it != oldBot.vDangerTestEntities.end(); ++it)
    { IGameEntity *pUnit(GetEntityFromUniqueID(*it)); if (pUnit != nullptr) DeleteEntity(pUnit); }
    if (!SetupLocalHeroBotItemTest(iClientNumber,
        bHammerTest || bMeleeProfileTest || bPestilencePush || bPestilenceRange || bArmadonReentry ||
            bNeutralRetreat || pWaveProfile != nullptr || bRecruit || bBuffDuel || bLastHit || bEscapeTest || bFollowUpTest ?
            _T("reset") : _T("hex"))) return false;
    SLocalHeroBot &bot(m_mapLocalHeroBots[iClientNumber]);
    const uint uiFixtureLevel(bBuffTest ? 11 : (bMeleeControl && pProfile->iPrimarySlot == 3) ? 6 : 5);
    pHero->SetExperience(pHero->GetExperienceForLevel(uiFixtureLevel));
    pTarget->SetExperience(pTarget->GetExperienceForLevel((bArmadonReentry || bEscapeThreat) ?
        uiFixtureLevel + 4 : uiFixtureLevel));
    if (bMeleeControl && pProfile->ePrimaryMode == ELocalHeroCoreMode::Summon)
    {
        const uivector vPreviousPets(pPlayer->GetPets());
        for (uint uiUID : vPreviousPets)
            if (IGameEntity *pPet = GetEntityFromUniqueID(uiUID))
                DeleteEntity(pPet);
    }
    pPlayer->SetGold(0);
    for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_STASH; ++i)
        if (!IS_PROVISIONAL_SLOT(i)) pHero->RemoveItem(i);
    pHero->ResetCooldowns();
    if (bFarmPressure)
    {
        IEntityAbility *pLearn(pHero->GetAbility(pProfile->iLearnSlot >= 0 ? pProfile->iLearnSlot : pProfile->iPrimarySlot));
        if (pLearn != nullptr && pLearn->GetLevel() == 0 && pLearn->CanLevelUp()) pLearn->LevelUp();
        IEntityAbility *pPrimary(pHero->GetAbility(pProfile->iPrimarySlot));
        if (pPrimary == nullptr) return false;
        pPrimary->StartCooldown(GetGameTime(), 60000);
    }
    IEntityAbility *pTestControl(nullptr);
    if (bHammerDuel || bMeleeProfileTest || bPestilenceWave || bBuffDuel)
    {
        pTestControl = pHero->GetAbility(bHammerDuel ? 0 : pProfile->iPrimarySlot);
        if (pTestControl == nullptr) return false;
        IEntityAbility *pLearn(!bHammerDuel && pProfile->iLearnSlot >= 0 ?
            pHero->GetAbility(pProfile->iLearnSlot) : pTestControl);
        if (pLearn != nullptr && pLearn->GetLevel() == 0 && pLearn->CanLevelUp()) pLearn->LevelUp();
        pTestControl->ResetCooldown();
    }
    IEntityAbility *pBuff(bBuffTest ? pHero->GetAbility(3) : nullptr);
    if (bBuffTest)
    {
        if (pBuff == nullptr) return false;
        if (pBuff->GetLevel() == 0 && pBuff->CanLevelUp()) pBuff->LevelUp();
        if (pBuff->GetLevel() == 0) return false;
        pBuff->ResetCooldown();
    }
    IEntityAbility *pEscape(pEscapeProfile != nullptr ? pHero->GetAbility(pEscapeProfile->iSlot) : nullptr);
    if (pEscapeProfile != nullptr)
    {
        if (pEscape == nullptr) return false;
        if (pEscape->GetLevel() == 0 && pEscape->CanLevelUp()) pEscape->LevelUp();
        if (pEscape->GetLevel() == 0) return false;
        pEscape->ResetCooldown();
    }
    IEntityAbility *pTestFollowUp(bFollowUpTest ? pHero->GetAbility(pProfile->iFollowUpSlot) : nullptr);
    if (bFollowUpTest)
    {
        pTestControl = pHero->GetAbility(pProfile->iPrimarySlot);
        if (pTestControl == nullptr || pTestFollowUp == nullptr) return false;
        if (pTestControl->GetLevel() == 0 && pTestControl->CanLevelUp()) pTestControl->LevelUp();
        if (pTestFollowUp->GetLevel() == 0 && pTestFollowUp->CanLevelUp()) pTestFollowUp->LevelUp();
        if (pTestControl->GetLevel() == 0 || pTestFollowUp->GetLevel() == 0) return false;
        pTestControl->StartCooldown(GetGameTime(), 60000);
        pTestFollowUp->ResetCooldown();
    }
    IEntityAbility *pRecruit(bRecruit ? pHero->GetAbility(pRecruitProfile->iSlot) : nullptr);
    if (bRecruit)
    {
        const uivector vPreviousPets(pPlayer->GetPets());
        for (uint uiUID : vPreviousPets)
        {
            IUnitEntity *pPrevious(GetUnitFromUniqueID(uiUID));
            if (pPrevious != nullptr && (pPrevious->IsCreep() || pPrevious->GetTypeName() == _T("Pet_Tempest_Ability2")))
                DeleteEntity(pPrevious);
        }
        pTestControl = pHero->GetAbility(pProfile->iPrimarySlot);
        if (pTestControl == nullptr || pRecruit == nullptr) return false;
        if (pTestControl->GetLevel() == 0 && pTestControl->CanLevelUp()) pTestControl->LevelUp();
        if (pRecruit->GetLevel() == 0 && pRecruit->CanLevelUp()) pRecruit->LevelUp();
        if (pTestControl->GetLevel() == 0 || pRecruit->GetLevel() == 0) return false;
        pRecruit->ResetCooldown();
    }
    bot.uiNextBaseReturn = GetGameTime() + 120000;
    bot.sShopNext = _T("complete");
    const CVec2f v2Home(GetTeam(pHero->GetTeam())->GetHeroSpawnPosition().xy());
    CVec2f v2Origin(8200.0f, 8200.0f);
    CVec2f v2Enemy(7650.0f, 8200.0f);
    const CVec2f v2Stuck(9774.0f, 7696.0f);
    if (bMobilityTerrain)
    {
        // Recreate the approach to the terrain pocket seen in a full Chronos match.
        v2Origin = CVec2f(9230.0f, 8010.0f);
        v2Enemy = v2Origin - Normalize(v2Stuck - v2Origin) * 325.0f;
    }
    if (bMeleeControl)
    {
        const bool bRangeBased(pTestControl->GetActionType() == TOOL_ACTION_TARGET_ENTITY ||
            pTestControl->GetActionType() == TOOL_ACTION_TARGET_POSITION ||
            pTestControl->GetActionType() == TOOL_ACTION_TARGET_DUAL);
        const float fDistance(bRangeBased ?
            (pHero->GetTypeName() == _T("Hero_Scar") ? pTestControl->GetRange() * 0.90f :
                MIN(225.0f, pTestControl->GetRange() * 0.80f)) : 225.0f);
        v2Enemy = v2Origin - CVec2f(pProfile->ePrimaryMode == ELocalHeroCoreMode::Approach ? 550.0f : fDistance, 0.0f);
        if (pProfile->ePrimaryMode == ELocalHeroCoreMode::Sustain && pProfile->sPrimaryState == nullptr)
            v2Enemy = v2Origin - CVec2f(1600.0f, 0.0f);
    }
    if (bPestilenceWave || bLastHit || bEscapeSafe) v2Enemy = CVec2f(2500.0f, 12000.0f);
    if (bFarmPressure) v2Enemy = v2Origin - CVec2f(260.0f, 0.0f);
    if (bEscapeThreat) v2Enemy = v2Origin - CVec2f(325.0f, 0.0f);
    if (bFollowUpTest) v2Enemy = v2Origin - CVec2f(310.0f, 0.0f);
    if (bRecruit) v2Enemy = bRecruitEnemy ? v2Origin + CVec2f(0.0f, 1050.0f) : CVec2f(2500.0f, 12000.0f);
    if (bBuffDuel)
    {
        const float fReach(pHero->GetAttackRange() +
            (pHero->GetBounds().GetDim(X) + pTarget->GetBounds().GetDim(X)) * DIAG);
        v2Enemy = v2Origin - CVec2f(MIN(170.0f, fReach - 15.0f), 0.0f);
    }
    if (bNeutralRetreat) v2Enemy = CVec2f(2500.0f, 12000.0f);
    if (bPestilenceRange) v2Enemy = v2Origin - CVec2f(950.0f, 0.0f);
    if (bArmadonReentry) v2Enemy = v2Origin - CVec2f(1400.0f, 0.0f);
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
        const float fOffset(bEdgeCover || bMeleeProtected ? 260.0f : bMeleeCover ? 240.0f :
            (sScenario == _T("tower_approach") || sScenario == _T("tower_chase")) ? 300.0f : -200.0f);
        v2Origin = pTower->GetPosition().xy() + v2Front * (pTower->GetAttackRange() + fOffset);
        if (bBuffCovered || bSupport)
        {
            const float fAttackReach(pHero->GetAttackRange() +
                (pHero->GetBounds().GetDim(X) + pTower->GetBounds().GetDim(X)) * DIAG);
            v2Origin = pTower->GetPosition().xy() + v2Front * (fAttackReach - 15.0f);
        }
        v2Enemy = sScenario == _T("tower_chase") ? pTower->GetPosition().xy() :
            pTower->GetPosition().xy() - v2Front * 2000.0f;
        if (bMeleeCover && !bBuffCovered && !bSupport && !bPetTower)
            v2Enemy = pTower->GetPosition().xy() + v2Front * (pTower->GetAttackRange() - 200.0f);
        if (bMeleeProtected)
            v2Enemy = pTower->GetPosition().xy() + v2Front * (pTower->GetAttackRange() - 5.0f);
        pTower->GetBrain().Killed(); pTower->GetBrain().Init();
    }
    if (sScenario == _T("chase_distance") || sScenario == _T("chase_time")) v2Enemy = v2Origin - CVec2f(900.0f, 0.0f);
    if (sScenario == _T("melee_pressure")) v2Enemy = v2Origin - CVec2f(320.0f, 0.0f);
    if (sScenario == _T("base_return")) { v2Origin = CVec2f(12000.0f, 12000.0f); v2Enemy = CVec2f(5000.0f, 12000.0f); }
    IEntityAbility *pWave(nullptr);
    if (bWave)
    {
        v2Enemy = CVec2f(2500.0f, 12000.0f);
        if (sScenario == _T("wave_enemy"))
        {
            const bool bAreaWave(pWaveProfile != nullptr && pWaveProfile->eAim == ELocalHeroWaveAim::Area);
            v2Enemy = bAreaWave ? v2Origin + CVec2f(0.0f, 1050.0f) : v2Origin - CVec2f(950.0f, 0.0f);
        }
        pWave = pHero->GetAbility(pWaveProfile != nullptr ? pWaveProfile->iSlot : 0);
        if (pWave == nullptr) return false;
        if (pWave->GetLevel() == 0 && pWave->CanLevelUp()) pWave->LevelUp();
        pWave->ResetCooldown();
    }
    Place(pHero, v2Origin); Place(pTarget, v2Enemy);
    pHero->SetHealth(pHero->GetMaxHealth()); pHero->SetMana(pHero->GetMaxMana());
    if (bEscapeThreat)
    {
        pHero->SetHealth(pHero->GetMaxHealth() * (bEscapeEmergency ? 0.42f : bMobilityThreat ? 0.48f : 0.62f));
        if (bEscapeLowMana || bEscapeEmergency)
            pHero->SetMana(pEscape->GetCurrentManaCost() + 10.0f);
        SUnitCommand cmd(UNITCMD_ATTACK);
        cmd.uiIndex = pHero->GetIndex();
        pTarget->PlayerCommand(cmd);
    }
    if (bMobilityTower) pHero->SetHealth(pHero->GetMaxHealth() * 0.48f);
    if (bBuffLowMana)
        pHero->SetMana(pBuff->GetCurrentManaCost() + pTestControl->GetCurrentManaCost() * 0.5f);
    if (bSupportLowMana)
        pHero->SetMana(pTestControl->GetCurrentManaCost() + 10.0f);
    if (bFollowUpLowMana)
        pHero->SetMana(pTestFollowUp->GetCurrentManaCost() + 10.0f);
    if (bRecruitLowMana)
        pHero->SetMana(pRecruit->GetCurrentManaCost() + 10.0f);
    if (sScenario == _T("pestilence_wave_reserve"))
        pHero->SetMana(pHero->GetAbility(1)->GetCurrentManaCost() + 10.0f);
    if (bMultiHitDuel)
    {
        // Keep the same opponent alive for the follow-up after the full burst.
        IEntityTool *pTool(pTarget->GiveItem(INVENTORY_START_BACKPACK,
            EntityRegistry.LookupID(_T("Item_BehemothsHeart")), true));
        IEntityItem *pHeart(pTool != nullptr ? pTool->GetAsItem() : nullptr);
        if (pHeart == nullptr) return false;
        pHeart->SetPurchaserClientNumber(pOther->GetClientNumber());
    }
    pTarget->SetHealth(pTarget->GetMaxHealth()); pTarget->SetMana(pTarget->GetMaxMana());
    if (bLowFarmOpponent) pTarget->SetHealth(pTarget->GetMaxHealth() * 0.32f);
    if (bFollowUpControl &&
        pTarget->ApplyState(EntityRegistry.LookupID(_T("State_Stunned")), 1, GetGameTime(), 3000) == nullptr)
        return false;
    if (bPestilenceRange) pHero->SetHealth(pHero->GetMaxHealth() * 0.48f);
    if (bNeutralRetreat) pHero->SetHealth(pHero->GetMaxHealth() * 0.80f);
    if ((bMeleeControl && pProfile->ePrimaryMode == ELocalHeroCoreMode::Damage) || pWaveProfile != nullptr)
    {
        // Block basic attacks so primary damage and wave kills come from spells.
        if (pHero->ApplyState(EntityRegistry.LookupID(_T("State_LocalBotPracticeDisarm")),
            1, GetGameTime(), 15000) == nullptr)
            return false;
    }
    if ((bMeleeCover || bHammerDuel || bMeleeProfileTest) && !bMultiHitDuel)
        pTarget->SetHealth(pTarget->GetMaxHealth() * 0.60f);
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
    if (sScenario == _T("wave_low_mana"))
        pHero->SetMana(pWaveProfile != nullptr ? pWave->GetCurrentManaCost() + 10.0f : pHero->GetMaxMana() * 0.35f);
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
    IUnitEntity *pNeutral(nullptr), *pSiegeCreep(nullptr), *pSiegePet(nullptr), *pMovingWaveCreep(nullptr);
    IUnitEntity *pRecruitOpponent(nullptr);
    uint uiHealthyCreep(INVALID_INDEX), uiWeakCreep(INVALID_INDEX);
    if (bLastHit)
    {
        // Let the controller choose the first attack from a stationary unit.
        pHero->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
        IUnitEntity *pHealthy(Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(),
            v2Origin - CVec2f(72.0f, 34.0f)));
        if (pHealthy == nullptr) return false;
        const float fReach(pHero->GetAttackRange() +
            (pHero->GetBounds().GetDim(X) + pHealthy->GetBounds().GetDim(X)) * DIAG);
        const float fOffset(bFarmPressure || sScenario == _T("last_hit_in_range") ? fReach * 0.78f : fReach + 250.0f);
        IUnitEntity *pWeak(Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(), v2Origin - CVec2f(fOffset, -32.0f)));
        if (pWeak == nullptr) return false;
        pWeak->SetHealth(15.0f);
        uiHealthyCreep = pHealthy->GetIndex();
        uiWeakCreep = pWeak->GetIndex();
        bot.uiItemTestTargetUID = pWeak->GetUniqueID();
    }
    if (bNeutralRetreat)
    {
        const CVec2f v2Camp(v2Origin + Normalize(v2Home - v2Origin) * 320.0f);
        pNeutral = Spawn(_T("Neutral_Kongor"), TEAM_NEUTRAL, v2Camp);
        if (pNeutral == nullptr) return false;
        SUnitCommand cmd(UNITCMD_ATTACK);
        cmd.uiIndex = pHero->GetIndex();
        pNeutral->PlayerCommand(cmd);
        bot.uiItemTestTargetUID = pNeutral->GetUniqueID();
    }
    if (bWave)
    {
        const uint uiWaveSize(pWaveProfile != nullptr ? pWaveProfile->uiMinimumCreeps : 3);
        const uint uiCreeps(sScenario == _T("wave_sparse") ? uiWaveSize - 1 : uiWaveSize);
        for (uint ui(0); ui < uiCreeps; ++ui)
        {
            const bool bCentered(pWaveProfile != nullptr && pWaveProfile->eAim == ELocalHeroWaveAim::Centered);
            const float fOffset(bCentered ? 180.0f + 20.0f * ui : 400.0f + 60.0f * ui);
            const float fLateral((float(ui) - 1.0f) * (bWaveSpread ? 210.0f : 24.0f));
            const CVec2f v2Spawn(v2Origin - CVec2f(fOffset, fLateral));
            IUnitEntity *pCreep(Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(),
                v2Spawn));
            if (pCreep == nullptr) return false;
            if (!bWaveHealthy)
                pCreep->SetHealth(pWaveProfile != nullptr ? 15.0f : 45.0f);
            if (bWaveMoving)
            {
                SUnitCommand cmd(UNITCMD_MOVE);
                cmd.v2Dest = v2Spawn + CVec2f(0.0f, 1200.0f);
                pCreep->PlayerCommand(cmd);
                if (pMovingWaveCreep == nullptr)
                {
                    pMovingWaveCreep = pCreep;
                    bot.uiItemTestTargetUID = pCreep->GetUniqueID();
                }
            }
        }
    }
    if (bRecruit)
    {
        // Use a second creep to observe the new units receive genuine attack orders.
        IUnitEntity *pCandidate(Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(),
            v2Origin - CVec2f(330.0f, 0.0f)));
        pRecruitOpponent = Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(),
            v2Origin - CVec2f(550.0f, 24.0f));
        if (pCandidate == nullptr || pRecruitOpponent == nullptr) return false;
        bot.uiItemTestTargetUID = pRecruitOpponent->GetUniqueID();
    }
    if (bPestilenceWave)
    {
        for (uint ui(0); ui < 3; ++ui)
        {
            IUnitEntity *pCreep(Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(),
                v2Origin - CVec2f(200.0f, (float(ui) - 1.0f) * 70.0f)));
            if (pCreep == nullptr) return false;
            pCreep->SetHealth(35.0f);
        }
    }
    if (bPestilenceRange)
    {
        // Give the bot a reason to hold its ground and farm at the lane edge.
        if (Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(), v2Origin + CVec2f(30.0f, 110.0f)) == nullptr)
            return false;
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
    if (bMeleeProtected)
    {
        // One observing creep gives the bot vision without meeting the
        // two-creep requirement for tower cover.
        const CVec2f v2Front(Normalize(v2Home - pTower->GetPosition().xy()));
        if (Spawn(_T("Creep_HellbourneMelee"), pHero->GetTeam(),
            pTower->GetPosition().xy() + v2Front * 450.0f) == nullptr)
            return false;
    }
    if (pTower != nullptr && !bMeleeProtected && sScenario != _T("tower_approach") && sScenario != _T("tower_chase"))
    {
        const CVec2f v2Front(Normalize(v2Home - pTower->GetPosition().xy()));
        if (bMeleeCover && !bBuffCovered && !bSupport && !bPetTower)
            Spawn(_T("Creep_LegionMelee"), pTarget->GetTeam(), v2Origin + CVec2f(160.0f, -75.0f));
        const float fCoverDistance(bEdgeCover ? 470.0f : bMeleeCover && !bSupport ? 240.0f : 170.0f);
        IUnitEntity *pFirstCover(nullptr);
        const uint uiCoverCount(bSupportUncovered ? 1 : 3);
        for (uint ui(0); ui < uiCoverCount; ++ui)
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
        if (bSupport)
        {
            if (pFirstCover == nullptr) return false;
            pSiegeCreep = pFirstCover;
            pSiegeCreep->SetHealth(pSiegeCreep->GetMaxHealth() * (bSupportHealthy ? 1.0f : 0.60f));
            bot.uiItemTestTargetUID = pSiegeCreep->GetUniqueID();
        }
        if (bPetTower)
        {
            for (uint uiUID : pPlayer->GetPets())
            {
                IUnitEntity *pPet(GetUnitFromUniqueID(uiUID));
                if (pPet != nullptr && pPet->GetStatus() == ENTITY_STATUS_ACTIVE &&
                    pPet->GetTypeName() == pProfile->sPrimaryPet)
                {
                    pSiegePet = pPet;
                    break;
                }
            }
            if (pSiegePet == nullptr) return false;
            const float fDistance(pTower->GetAttackRange() - 250.0f);
            Place(pSiegePet, pTower->GetPosition().xy() + v2Front * fDistance);
            pSiegePet->SetHealth(pSiegePet->GetMaxHealth());
            pSiegePet->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
            bot.uiItemTestTargetUID = pSiegePet->GetUniqueID();
        }
        if (sScenario == _T("tower_aggro") || sScenario == _T("tower_projectile") || bEscapeTower)
        { SUnitCommand cmd(UNITCMD_ATTACK); cmd.uiIndex = pHero->GetIndex(); pTower->PlayerCommand(cmd); }
        else if (bPetTowerFocus)
        { SUnitCommand cmd(UNITCMD_ATTACK); cmd.uiIndex = pSiegePet->GetIndex(); pTower->PlayerCommand(cmd); }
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
    // Visibility immediately after teleporting may still reflect the previous duel.
    const bool bDuelWaitingForVision(bMeleeControl || ((bFarmPressure || bRecruitEnemy) && !pHero->CanSee(pTarget)));
    if (bDuelWaitingForVision)
        pHero->PlayerCommand(SUnitCommand(UNITCMD_HOLD));
    bot.uiNextThink = GetGameTime() + (bRecruitEnemy ? 1750 :
        (sScenario == _T("tower_projectile") || bMeleeProtected || bDuelWaitingForVision ? 1000 : 250));
    IUnitEntity *pObserved(pTarget);
    if (pObjective != nullptr) pObserved = pObjective;
    if (pNeutral != nullptr) pObserved = pNeutral;
    if (pSiegeCreep != nullptr) pObserved = pSiegeCreep;
    if (pSiegePet != nullptr) pObserved = pSiegePet;
    if (pMovingWaveCreep != nullptr) pObserved = pMovingWaveCreep;
    if (pRecruitOpponent != nullptr) pObserved = pRecruitOpponent;
    if (bMobilityTerrain)
    {
        CVec2f v2Landing(V2_ZERO);
        const bool bLanding(FindLocalHeroBotEscapeLanding(pHero, pEscape, pTarget, v2Stuck, v2Home, bot, v2Landing));
        Console << _T("LocalBotEscapeRoute: old_goal=") << v2Stuck << _T(" found=") << bLanding
            << _T(" landing=") << v2Landing << newl;
    }
    Console << _T("LocalBotDangerTest: case=") << sScenario << _T(" time=") << GetGameTime()
        << _T(" origin=") << pHero->GetPosition() << _T(" target=") << pObserved->GetIndex()
        << _T(" target_pos=") << pObserved->GetPosition() << _T(" home=") << v2Home
        << _T(" creep_kills=") << pPlayer->GetStat(PLAYER_STAT_CREEP_KILLS)
        << _T(" hero_damage=") << pPlayer->GetFloatStat(PLAYER_STAT_HERO_DAMAGE)
        << _T(" health=") << pHero->GetHealth()
        << _T(" target_health=") << pObserved->GetHealth()
        << _T(" building_damage=") << pPlayer->GetFloatStat(PLAYER_STAT_BUILDING_DAMAGE)
        << _T(" wave_size=") << (bWave ? (pWaveProfile != nullptr ? pWaveProfile->uiMinimumCreeps : 3) : 0)
        << _T(" healthy_creep=") << uiHealthyCreep << _T(" weak_creep=") << uiWeakCreep
        << _T(" tower=") << (pTower != nullptr ? pTower->GetIndex() : INVALID_INDEX)
        << _T(" tower_pos=") << (pTower != nullptr ? pTower->GetPosition() : V3_ZERO) << newl;
    return true;
}
