// Local practice hero controller. Strategic policies follow the same separation
// as honteam's behaviorLib: recover, fight, then advance along the lane.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "../hon_shared/c_player.h"
#include "../hon_shared/c_gameinfo.h"
#include "../hon_shared/c_herodefinition.h"
#include "../hon_shared/c_replaymanager.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_buildingentity.h"
#include "../hon_shared/i_creepentity.h"
#include "../hon_shared/i_entityability.h"
#include "../hon_shared/i_entityitem.h"
#include "../hon_shared/c_entitycreepspawner.h"
#include "../k2/c_hostserver.h"
#include "../k2/c_clientconnection.h"

CVAR_BOOLF(sv_localHeroBot, true, CVAR_SAVECONFIG);
CVAR_STRING(sv_localHeroBotHero, "Hero_Pyromancer");

namespace
{
enum ELocalBotMode { BOT_WAIT, BOT_ADVANCE, BOT_FIGHT, BOT_RETREAT, BOT_HEAL, BOT_DEAD, BOT_EVADE, BOT_SHOP, BOT_SUPPLY, BOT_THREAT };
const TCHAR *s_asBotModes[] = { _T("waiting"), _T("advance"), _T("fight"),
    _T("retreat"), _T("heal"), _T("dead"), _T("evade_tower"), _T("shop"), _T("recover_supply"), _T("evade_threat") };

bool UseHammerstormOpponent()
{
    return CompareNoCase(sv_localHeroBotHero, _T("Hero_Hammerstorm")) == 0;
}

bool CanPyromancerStun(const IEntityAbility *pStun, IUnitEntity *pTarget)
{
    return !pTarget->IsStunned() && !pTarget->IsImmobilized() && !pTarget->IsPerplexed() &&
        !Game.IsImmune(pStun->GetCastEffectType(), pTarget->GetAdjustedImmunityType());
}

bool AimPyromancerWave(IHeroEntity *pHero, IEntityAbility *pWave, const UnitList &lUnits, CVec2f &v2Aim)
{
    const CVec2f v2Position(pHero->GetPosition().xy());
    const uint uiEnemyTeam(pHero->GetTeam() == TEAM_1 ? TEAM_2 : TEAM_1);
    // The damaging affector travels forward after the cast. Score the central
    // part of its path so near-edge or out-of-range units do not justify a cast.
    const float fReach(MIN(pWave->GetRange(), 650.0f));
    vector<CVec2f> vCreeps;
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
    {
        IUnitEntity *pUnit(*it);
        if (!pUnit->IsCreep() || pUnit->GetTeam() != uiEnemyTeam || pUnit->GetStatus() != ENTITY_STATUS_ACTIVE)
            continue;
        const CVec2f v2Offset(pUnit->GetPosition().xy() - v2Position);
        if (v2Offset == V2_ZERO || DotProduct(v2Offset, v2Offset) > SQR(fReach) ||
            !pHero->CanSee(pUnit) ||
            !Game.IsValidTarget(pWave->GetTargetScheme(), pWave->GetCastEffectType(), pHero, pUnit, false))
            continue;
        vCreeps.push_back(v2Offset);
    }

    uint uiBest(2);
    bool bFound(false);
    for (vector<CVec2f>::const_iterator it(vCreeps.begin()); it != vCreeps.end(); ++it)
    {
        const CVec2f v2Direction(Normalize(*it));
        uint uiHits(0);
        for (vector<CVec2f>::const_iterator creep(vCreeps.begin()); creep != vCreeps.end(); ++creep)
        {
            const float fForward(DotProduct(*creep, v2Direction));
            if (fForward > 0.0f && DistanceSq(*creep, v2Direction * fForward) <= SQR(90.0f))
                ++uiHits;
        }
        if (uiHits > uiBest)
        {
            uiBest = uiHits;
            v2Aim = v2Position + *it;
            bFound = true;
        }
    }
    return bFound;
}

int ChooseHammerstormSpell(IHeroEntity *pHero, IUnitEntity *pTarget, bool bClearOfEnemyHeroes)
{
    IEntityAbility *pHammer(pHero->GetAbility(0));
    const float fDistanceSq(DistanceSq(pHero->GetPosition().xy(), pTarget->GetPosition().xy()));
    const bool bHeroFight(pTarget->IsHero() && !pTarget->IsIllusion());
    if (bHeroFight && pHammer != nullptr && pHammer->GetLevel() > 0 &&
        pHammer->CanActivate() && pHammer->IsValidTarget(pTarget) &&
        !pTarget->IsStunned() && fDistanceSq <= SQR(pHammer->GetRange()))
        return 0;

    IEntityAbility *pUltimate(pHero->GetAbility(3));
    if (pUltimate == nullptr || pUltimate->GetLevel() == 0 || !pUltimate->CanActivate())
        return -1;
    const float fMeleeReach(pHero->GetAttackRange() +
        (pHero->GetBounds().GetDim(X) + pTarget->GetBounds().GetDim(X)) * DIAG);
    if (bHeroFight && fDistanceSq <= SQR(fMeleeReach + 100.0f))
        return 3;
    const float fReserve(pHammer != nullptr && pHammer->GetLevel() > 0 ?
        pHammer->GetCurrentManaCost() : 0.0f);
    if (pTarget->IsBuilding() && pTarget->GetHealthPercent() > 0.25f && bClearOfEnemyHeroes &&
        fDistanceSq <= SQR(fMeleeReach) &&
        pHero->GetMana() >= pUltimate->GetCurrentManaCost() + fReserve)
        return 3;
    return -1;
}
}

bool CGameServer::IsLocalHeroBotGame() const
{
    return m_pHostServer != nullptr && (m_pHostServer->GetLocal() || m_pHostServer->GetPractice()) &&
        !ReplayManager.IsPlaying();
}

bool CGameServer::AddLocalHeroBot(uint uiTeam, const tstring &sHero)
{
    // Fake players have no transport connection. Restrict this controller to
    // local practice rather than reserving network client IDs on public games.
    CTeamInfo *pTeam(GetTeam(uiTeam));
    if (!IsLocalHeroBotGame() ||
        GetGamePhase() < GAME_PHASE_WAITING_FOR_PLAYERS || GetGamePhase() >= GAME_PHASE_ENDED ||
        (uiTeam != TEAM_1 && uiTeam != TEAM_2) || pTeam == nullptr || pTeam->IsFull())
        return false;

    // Reserve from the high end of the five-bit player ID space so a bot never
    // competes with the local host's still-connecting low-numbered client.
    int iClientNum(30);
    while (iClientNum > 0 && (GetPlayer(iClientNum) != nullptr || m_pHostServer->GetClient(iClientNum) != nullptr))
        --iClientNum;
    if (iClientNum == 0)
        return false;

    ushort unHero(EntityRegistry.LookupID(sHero));
    if (EntityRegistry.GetDefinition<CHeroDefinition>(unHero) == nullptr)
    {
        Console.Warn << _T("LocalBot: unknown hero ") << sHero << newl;
        return false;
    }

    IGameEntity *pEntity(AllocateEntity(Player));
    CPlayer *pPlayer(pEntity != nullptr ? pEntity->GetAsPlayer() : nullptr);
    if (pPlayer == nullptr)
        return false;
    const tstring sHeroName(EntityRegistry.LookupName(unHero));
    const tstring sBotName(_T("Bot_") +
        (sHeroName.compare(0, 5, _T("Hero_")) == 0 ? sHeroName.substr(5) : sHeroName));
    pPlayer->FakeInitialize(m_pHostServer, iClientNum, sBotName);
    m_mapClients[iClientNum] = pPlayer;
    ChangeTeam(iClientNum, uiTeam);
    if (pPlayer->GetTeam() != uiTeam)
    {
        m_mapClients.erase(iClientNum);
        DeleteEntity(pPlayer);
        return false;
    }
    pPlayer->SelectHero(unHero);
    pPlayer->SetFlags(PLAYER_FLAG_READY | PLAYER_FLAG_WAS_CONNECTED | PLAYER_FLAG_LOADED_HEROES);
    pPlayer->RemoveFlags(PLAYER_FLAG_LOADING);
    pPlayer->SetLoadingProgress(1.0f);

    SLocalHeroBot &bot(m_mapLocalHeroBots[iClientNum]);
    bot.uiPlayerUID = pPlayer->GetUniqueID();
    if (GetGamePhase() >= GAME_PHASE_PRE_MATCH)
    {
        pPlayer->GiveGold(GetGameInfo()->GetStartingGold(), nullptr);
        pPlayer->SpawnHero();
    }
    Console << _T("LocalBot: joined team=") << uiTeam << _T(" client=") << iClientNum
        << _T(" hero=") << sHero << newl;
    return true;
}

void CGameServer::UpdateLocalHeroBots()
{
    if (!IsLocalHeroBotGame() || GetGamePhase() < GAME_PHASE_WAITING_FOR_PLAYERS || GetGamePhase() >= GAME_PHASE_ENDED)
        return;

    // Wait for a real player to choose a team; never occupy their requested slot.
    if (sv_localHeroBot && m_mapLocalHeroBots.empty())
    {
        for (PlayerMap_cit it(m_mapClients.begin()); it != m_mapClients.end(); ++it)
        {
            CPlayer *pHuman(it->second);
            if (pHuman == nullptr || m_pHostServer->GetClient(it->first) == nullptr ||
                pHuman->IsDisconnected() || (pHuman->GetTeam() != TEAM_1 && pHuman->GetTeam() != TEAM_2))
                continue;
            uint uiEnemyTeam(pHuman->GetTeam() == TEAM_1 ? TEAM_2 : TEAM_1);
            CTeamInfo *pEnemy(GetTeam(uiEnemyTeam));
            if (pEnemy != nullptr && pEnemy->GetNumClients() == 0)
                AddLocalHeroBot(uiEnemyTeam, UseHammerstormOpponent() ? _T("Hero_Hammerstorm") : _T("Hero_Pyromancer"));
            break;
        }
    }

    for (map<int, SLocalHeroBot>::iterator it(m_mapLocalHeroBots.begin()); it != m_mapLocalHeroBots.end(); )
    {
        CPlayer *pPlayer(GetPlayer(it->first));
        if (pPlayer == nullptr || pPlayer->GetUniqueID() != it->second.uiPlayerUID ||
            pPlayer->HasFlags(PLAYER_FLAG_TERMINATED))
        {
            it = m_mapLocalHeroBots.erase(it);
            continue;
        }
        pPlayer->SetFlags(PLAYER_FLAG_READY | PLAYER_FLAG_WAS_CONNECTED | PLAYER_FLAG_LOADED_HEROES);
        pPlayer->RemoveFlags(PLAYER_FLAG_LOADING | PLAYER_FLAG_DISCONNECTED);
        pPlayer->SetLoadingProgress(1.0f);
        pPlayer->SetLastInteractionTime(GetGameTime());
        ++it;
    }
}

void CGameServer::ThinkLocalHeroBots()
{
    if (!IsLocalHeroBotGame() || GetGamePhase() < GAME_PHASE_PRE_MATCH || GetGamePhase() >= GAME_PHASE_ENDED)
        return;

    for (map<int, SLocalHeroBot>::iterator it(m_mapLocalHeroBots.begin()); it != m_mapLocalHeroBots.end(); ++it)
    {
        SLocalHeroBot &bot(it->second);
        if (GetGameTime() < bot.uiNextThink)
            continue;
        bot.uiNextThink = GetGameTime() + 250;
        CPlayer *pPlayer(GetPlayer(it->first));
        if (pPlayer == nullptr || pPlayer->GetUniqueID() != bot.uiPlayerUID)
            continue;
        IHeroEntity *pHero(pPlayer->GetHero());
        CTeamInfo *pTeam(GetTeam(pPlayer->GetTeam()));
        if (pHero == nullptr || pTeam == nullptr)
            continue;

        UpdateLocalHeroBotItemResult(pHero, bot);

        uint uiOldMode(bot.uiMode);
        if (pHero->GetStatus() != ENTITY_STATUS_ACTIVE)
        {
            if (bot.bWasAlive)
                ++bot.uiDeaths;
            bot.bWasAlive = false;
            bot.uiActionLockUntil = 0;
            bot.uiPendingItemUID = INVALID_INDEX;
            bot.bRetreating = false;
            bot.bThreatRetreating = false;
            bot.sThreatReason = _T("none");
            bot.vThreatDamage.clear();
            bot.fThreatLastHealth = bot.fThreatLastMaxHealth = 0.0f;
            bot.uiChaseTargetUID = bot.uiBlockedTargetUID = INVALID_INDEX;
            bot.uiChaseStart = INVALID_TIME;
            bot.sReturnReason = _T("none");
            bot.fLastSupplyHealth = 0.0f;
            bot.uiLastSupplyDamage = INVALID_TIME;
            bot.uiShopStoreUID = INVALID_INDEX;
            bot.uiShopTripItem = INVALID_ENT_TYPE;
            bot.bShopReturning = false;
            bot.uiMode = BOT_DEAD;
            bot.uiTargetUID = INVALID_INDEX;
            bot.v2Waypoint = V2_ZERO;
            continue;
        }
        if (!bot.bWasAlive || bot.uiHeroUID != pHero->GetUniqueID())
        {
            if (bot.uiHeroUID != pHero->GetUniqueID())
            {
                bot.uiShopGoal = 0;
                bot.uiNextShop = 0;
                bot.bShopInitialized = false;
            }
            if (bot.uiHeroUID != INVALID_INDEX)
                ++bot.uiRespawns;
            bot.uiHeroUID = pHero->GetUniqueID();
            bot.bWasAlive = true;
            bot.uiLastOrder = INVALID_TIME;
            bot.v2Waypoint = V2_ZERO;
            bot.uiMode = BOT_WAIT;
            Console << _T("LocalBot: spawned hero_index=") << pHero->GetIndex() << newl;
        }
        // Keep normal item/spell orders alive through their cast/action frame.
        if (GetGameTime() < bot.uiActionLockUntil || pHero->GetBrain().IsCurrentBehaviorChanneling())
            continue;

        // Prefer ultimate, stun, wave, passive, then attributes. The engine checks
        // required hero levels and remaining points; no free skill levels.
        const tstring &sHero(pHero->GetTypeName());
        const bool bHammerstorm(sHero == _T("Hero_Hammerstorm"));
        const int aiSkills[] = { 3, bHammerstorm ? 0 : 1, bHammerstorm ? 1 : 0, 2, 4 };
        for (uint uiPoint(0); uiPoint < 25 && pHero->GetAvailablePoints() > 0; ++uiPoint)
        {
            bool bLearned(false);
            for (uint ui(0); ui < 5; ++ui)
            {
                IEntityAbility *pAbility(pHero->GetAbility(aiSkills[ui]));
                if (pAbility == nullptr || !pAbility->CanLevelUp())
                    continue;
                pAbility->LevelUp();
                bLearned = true;
                break;
            }
            if (!bLearned)
                break;
        }

        const CVec2f v2Position(pHero->GetPosition().xy());
        const CVec2f v2Home(pTeam->GetHeroSpawnPosition().xy());
        UpdateLocalHeroBotDanger(pHero, v2Home, bot);
        if (pHero->GetStashAccess()) bot.uiNextBaseReturn = GetGameTime() + 45000;
        if (!bot.bThreatRetreating && ShopLocalHeroBot(pPlayer, pHero, bot))
        {
            if (bot.uiMode != BOT_SHOP && bot.sShopStatus != _T("travel_store") && bot.sShopStatus != _T("return_base"))
                pHero->PlayerCommand(SUnitCommand(UNITCMD_STOP));
            bot.uiMode = BOT_SHOP;
            bot.uiLastOrder = INVALID_TIME;
            bot.uiTargetUID = INVALID_INDEX;
            bot.v2Waypoint = V2_ZERO;
            continue;
        }

        if (SustainLocalHeroBot(pPlayer, pHero, v2Home, bot))
        {
            bot.uiMode = BOT_SUPPLY;
            continue;
        }

        IUnitEntity *pTarget(nullptr);
        CVec2f v2Goal(v2Home);
        bool bTowerDanger(bot.bThreatRetreating);
        const UnitList &lUnits(GetUnitList());
        if (bot.bThreatRetreating)
        {
            bot.uiMode = bot.sThreatReason.find(_T("tower")) == 0 ? BOT_EVADE : BOT_THREAT;
            v2Goal = bot.v2ThreatGoal;
        }
        else if (bot.bRetreating)
            bot.uiMode = DistanceSq(v2Position, v2Home) < SQR(350.0f) ? BOT_HEAL : BOT_RETREAT;
        else
        {
            const uint uiEnemyTeam(pHero->GetTeam() == TEAM_1 ? TEAM_2 : TEAM_1);
            CEntityCreepSpawner *pSpawner(GetEntityFromNameAs<CEntityCreepSpawner>(
                pHero->GetTeam() == TEAM_1 ? _T("good_creep2") : _T("bad_creep2")));
            const CEntityCreepSpawner *pEnemySpawner(pSpawner != nullptr ?
                GetEntityFromUniqueIDAs<CEntityCreepSpawner>(pSpawner->GetTargetUID(3)) : nullptr);
            float fBestScore(-FAR_AWAY);
            for (UnitList_cit unit(lUnits.begin()); unit != lUnits.end(); ++unit)
            {
                IUnitEntity *pEnemy(*unit);
                if (pEnemy->GetTeam() != uiEnemyTeam || pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE)
                    continue;
                const float fDistanceSq(DistanceSq(v2Position, pEnemy->GetPosition().xy()));
                if (fDistanceSq > SQR(1000.0f))
                    continue;

                const IBuildingEntity *pBuilding(pEnemy->GetAsBuilding());
                const bool bBase(pBuilding != nullptr && pBuilding->GetIsBase());
                // Some original barracks definitions have no IsRax flag. Lane
                // spawners already link the actual structures used by each wave.
                const bool bBarracks(pBuilding != nullptr && pEnemySpawner != nullptr &&
                    (pEnemy->GetUniqueID() == pEnemySpawner->GetTargetUID(1) ||
                    pEnemy->GetUniqueID() == pEnemySpawner->GetTargetUID(2)));
                if (!pEnemy->IsHero() && !pEnemy->IsCreep() && !pEnemy->IsTower() && !bBarracks && !bBase)
                    continue;
                if (!CanLocalHeroBotEngage(pHero, pEnemy, bot)) continue;
                if (pEnemy->IsTower() && !LocalHeroBotTowerCovered(pHero, pEnemy, v2Position))
                    continue;

                // An exposed base can end the match. Attackability and defenses
                // have already been checked by CanLocalHeroBotEngage.
                float fPriority(300.0f);
                if (bBase) fPriority = 1900.0f;
                else if (pEnemy->IsHero()) fPriority = 1000.0f;
                else if (pEnemy->IsCreep()) fPriority = 800.0f;
                else if (bBarracks) fPriority = 350.0f;
                float fScore(fPriority - sqrt(fDistanceSq));
                if (pEnemy->GetUniqueID() == bot.uiTargetUID)
                    fScore += 100.0f;
                if (fScore > fBestScore)
                {
                    fBestScore = fScore;
                    pTarget = pEnemy;
                }
            }
            if (pTarget != nullptr)
            {
                bot.uiMode = BOT_FIGHT;
                if (pTarget->IsHero() && bot.uiChaseTargetUID != pTarget->GetUniqueID() &&
                    DistanceSq(v2Position, pTarget->GetPosition().xy()) > SQR(pHero->GetAttackRange() + 75.0f))
                {
                    bot.uiChaseTargetUID = pTarget->GetUniqueID();
                    bot.uiChaseStart = GetGameTime();
                    bot.v2ChaseOrigin = v2Position;
                }
            }
            else
            {
                if (pSpawner == nullptr)
                {
                    bot.uiMode = BOT_WAIT;
                    continue; // Do not invent a route for unsupported maps.
                }
                bot.v2Waypoint = pSpawner->GetLane().GetNextWaypoint(v2Position, bot.v2Waypoint);
                v2Goal = bot.v2Waypoint;
                bot.uiMode = BOT_ADVANCE;
            }
            if (pTarget == nullptr)
            {
                bool bAdjusted(false);
                v2Goal = LocalHeroBotSafeAdvance(pHero, v2Goal, bAdjusted);
                if (bAdjusted)
                {
                    if (uiOldMode != BOT_EVADE)
                    {
                        ++bot.uiTowerAvoids;
                        Console << _T("LocalBotDanger: client=") << it->first << _T(" tower_approach_clipped") << newl;
                    }
                    bot.uiMode = BOT_EVADE;
                }
            }
        }

        bool bCasting(UseLocalHeroBotItems(pHero, pTarget, bTowerDanger, v2Home, bot));
        const bool bPyromancer(sHero == _T("Hero_Pyromancer"));
        const bool bPeel(bPyromancer && pTarget == nullptr && bot.uiThreatEnemies > 0 &&
            (bot.sThreatReason == _T("heroes") || bot.sThreatReason == _T("recent_damage") ||
            (bot.bRetreating && !bot.bThreatRetreating)));
        if (!bCasting && ((pTarget != nullptr && (bPyromancer || bHammerstorm)) || bPeel) &&
            !pHero->GetBrain().IsCurrentBehaviorChanneling() &&
            (bot.uiLastOrder == INVALID_TIME || GetGameTime() - bot.uiLastOrder >= 1250))
        {
            int iSlot(-1);
            CVec2f v2Aim(pTarget != nullptr ? pTarget->GetPosition().xy() : v2Position);
            uint uiTarget(INVALID_INDEX);
            IEntityAbility *pStun(bPyromancer ? pHero->GetAbility(1) : nullptr);
            const float fStunCost(pStun != nullptr && pStun->GetLevel() > 0 ? pStun->GetCurrentManaCost() : 0.0f);
            // Leave room above the 18% mana-return threshold after the escape stun.
            const float fManaFloor(pHero->GetMaxMana() * 0.22f);
            if (bHammerstorm)
            {
                iSlot = ChooseHammerstormSpell(pHero, pTarget, bot.uiThreatEnemies == 0);
                if (iSlot == 0) uiTarget = pTarget->GetIndex();
                if (iSlot == 3) v2Aim = v2Position;
            }
            else if (bPeel)
            {
                if (pStun != nullptr && pStun->GetLevel() > 0 && pStun->CanActivate())
                {
                    float fClosest(SQR(pStun->GetRange()));
                    for (IUnitEntity *pEnemy : lUnits)
                    {
                        if (!pEnemy->IsHero() || pEnemy->IsIllusion() || !pHero->IsEnemy(pEnemy) ||
                            pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->CanSee(pEnemy) ||
                            !pHero->ShouldTarget(pEnemy) || !CanPyromancerStun(pStun, pEnemy)) continue;
                        const CVec2f v2Enemy(pEnemy->GetPosition().xy());
                        const float fDistance(DistanceSq(v2Position, v2Enemy));
                        if (fDistance > fClosest || (fDistance > SQR(350.0f) &&
                            pEnemy->GetCurrentAttackBehaviorTarget() != pHero->GetIndex() &&
                            DotProduct(pEnemy->GetVelocity().xy(), v2Position - v2Enemy) <= 0.0f)) continue;
                        fClosest = fDistance;
                        v2Aim = v2Enemy;
                        iSlot = 1;
                    }
                }
            }
            else if (pTarget->IsHero())
            {
                // Pyromancer's stun and wave target a position. Its ultimate needs an entity.
                const int aiCastSlots[] = { 1, 0, 3 };
                for (uint ui(0); ui < 3; ++ui)
                {
                    IEntityAbility *pAbility(pHero->GetAbility(aiCastSlots[ui]));
                    if (pAbility == nullptr || pAbility->GetLevel() == 0 || !pAbility->CanActivate() ||
                        (aiCastSlots[ui] == 1 && !CanPyromancerStun(pAbility, pTarget)) ||
                        pHero->GetMana() < pAbility->GetCurrentManaCost() + fManaFloor +
                            (aiCastSlots[ui] == 1 ? 0.0f : fStunCost) ||
                        DistanceSq(v2Position, v2Aim) > SQR(pAbility->GetRange()))
                        continue;
                    iSlot = aiCastSlots[ui];
                    uiTarget = iSlot == 3 ? pTarget->GetIndex() : INVALID_INDEX;
                    break;
                }
            }
            else if (pTarget->IsCreep() && bot.uiThreatEnemies == 0 &&
                LocalHeroBotTowerSafe(pHero, v2Position, true))
            {
                IEntityAbility *pWave(pHero->GetAbility(0));
                if (pWave != nullptr && pWave->GetLevel() > 0 && pWave->CanActivate() &&
                    pHero->GetMana() >= pWave->GetCurrentManaCost() + fStunCost + fManaFloor &&
                    AimPyromancerWave(pHero, pWave, lUnits, v2Aim))
                    iSlot = 0;
            }
            if (iSlot != -1)
            {
                IEntityAbility *pAbility(pHero->GetAbility(iSlot));
                SUnitCommand cmd(UNITCMD_ABILITY);
                cmd.iClientNumber = it->first;
                cmd.uiParam = iSlot;
                cmd.v2Dest = v2Aim;
                cmd.uiIndex = uiTarget;
                pHero->PlayerCommand(cmd);
                bot.uiLastOrder = GetGameTime();
                // The escape order can cancel the backswing once the stun has fired.
                bot.uiActionLockUntil = GetGameTime() + (bPeel ? pAbility->GetAdjustedActionTime() + 200 :
                    MAX(1250u, pAbility->GetAdjustedCastTime() + 150));
                bot.uiTargetUID = INVALID_INDEX;
                ++bot.uiCasts;
                if (bPeel)
                    Console << _T("LocalBotDanger: client=") << it->first << _T(" defensive_stun") << newl;
                bCasting = true;
            }
        }

        if (!bCasting && !pHero->GetBrain().IsCurrentBehaviorChanneling())
        {
            bool bChanged(bot.uiMode != uiOldMode || bot.uiLastOrder == INVALID_TIME);
            if (pTarget != nullptr)
                bChanged = bChanged || pTarget->GetUniqueID() != bot.uiTargetUID ||
                    (pHero->IsIdle() && GetGameTime() - bot.uiLastOrder > 1500);
            else
                bChanged = bChanged || DistanceSq(v2Goal, bot.v2LastGoal) > SQR(128.0f) ||
                    (pHero->IsIdle() && GetGameTime() - bot.uiLastOrder > 1500 && DistanceSq(v2Position, v2Goal) > SQR(180.0f));
            if (bChanged && (bot.uiLastOrder == INVALID_TIME || GetGameTime() - bot.uiLastOrder >= 1250 ||
                bot.uiMode == BOT_RETREAT || bot.uiMode == BOT_HEAL || bot.uiMode == BOT_EVADE || bot.uiMode == BOT_THREAT))
            {
                SUnitCommand cmd(pTarget != nullptr ? UNITCMD_ATTACK : UNITCMD_MOVE);
                cmd.iClientNumber = it->first;
                cmd.uiIndex = pTarget != nullptr ? pTarget->GetIndex() : INVALID_INDEX;
                cmd.v2Dest = v2Goal;
                pHero->PlayerCommand(cmd);
                bot.uiLastOrder = GetGameTime();
                bot.uiTargetUID = pTarget != nullptr ? pTarget->GetUniqueID() : INVALID_INDEX;
                bot.v2LastGoal = v2Goal;
            }
        }
        if (bot.uiMode != uiOldMode)
            Console << _T("LocalBot: state=") << s_asBotModes[bot.uiMode] << _T(" health=") << pHero->GetHealthPercent() << newl;
    }
}

void CGameServer::PrintLocalHeroBots()
{
    Console << _T("LocalBot: count=") << uint(m_mapLocalHeroBots.size()) << _T(" phase=") << GetGamePhase()
        << _T(" local=") << IsLocalHeroBotGame() << _T(" time=") << GetGameTime() << newl;
    for (map<int, SLocalHeroBot>::const_iterator it(m_mapLocalHeroBots.begin()); it != m_mapLocalHeroBots.end(); ++it)
    {
        CPlayer *pPlayer(GetPlayer(it->first));
        IHeroEntity *pHero(pPlayer != nullptr ? pPlayer->GetHero() : nullptr);
        const SLocalHeroBot &bot(it->second);
        Console << _T("LocalBot: client=") << it->first << _T(" mode=") << s_asBotModes[bot.uiMode]
            << _T(" team=") << (pPlayer != nullptr ? pPlayer->GetTeam() : TEAM_INVALID)
            << _T(" hero=") << (pHero != nullptr ? pHero->GetTypeName() : _T("none"))
            << _T(" hero_index=") << (pHero != nullptr ? pHero->GetIndex() : INVALID_INDEX)
            << _T(" pos=") << (pHero != nullptr ? pHero->GetPosition() : V3_ZERO)
            << _T(" health=") << (pHero != nullptr ? pHero->GetHealth() : 0.0f)
            << _T(" mana=") << (pHero != nullptr ? pHero->GetMana() : 0.0f)
            << _T(" level=") << (pHero != nullptr ? pHero->GetLevel() : 0)
            << _T(" deaths=") << bot.uiDeaths << _T(" respawns=") << bot.uiRespawns
            << _T(" retreats=") << bot.uiRetreats << _T(" recoveries=") << bot.uiRecoveries
            << _T(" casts=") << bot.uiCasts
            << _T(" item_uses=") << bot.uiItemUses << _T(" blink_engages=") << bot.uiBlinkEngages
            << _T(" blink_escapes=") << bot.uiBlinkEscapes << _T(" hexes=") << bot.uiHexes
            << _T(" silences=") << bot.uiSilences << _T(" restores=") << bot.uiRestores
            << _T(" runes_used=") << bot.uiRuneUses << _T(" health_potions=") << bot.uiHealthPotions
            << _T(" mana_potions=") << bot.uiManaPotions << _T(" supply_purchases=") << bot.uiSupplyPurchases
            << _T(" base_returns=") << bot.uiBaseReturns << _T(" gold_returns=") << bot.uiGoldReturns
            << _T(" mana_returns=") << bot.uiManaReturns << _T(" return_reason=") << bot.sReturnReason
            << _T(" next_item_cost=") << bot.uiNextItemCost
            << _T(" threat_retreats=") << bot.uiThreatRetreats << _T(" threat_recoveries=") << bot.uiThreatRecoveries
            << _T(" threat_reason=") << bot.sThreatReason << _T(" threat_ratio=") << bot.fThreatRatio
            << _T(" threat_enemies=") << bot.uiThreatEnemies << _T(" threat_creeps=") << bot.uiThreatCreeps
            << _T(" tower_projectiles=") << bot.uiThreatProjectiles << _T(" recent_damage=") << bot.fThreatDamage
            << _T(" tower_avoids=") << bot.uiTowerAvoids << _T(" chase_breaks=") << bot.uiChaseBreaks
            << _T(" chase_blocked=") << (GetGameTime() < bot.uiBlockedTargetUntil ? bot.uiBlockedTargetUID : INVALID_INDEX)
            << _T(" threat_goal=") << bot.v2ThreatGoal
            << _T(" creep_kills=") << (pPlayer != nullptr ? pPlayer->GetStat(PLAYER_STAT_CREEP_KILLS) : 0)
            << _T(" hero_damage=") << (pPlayer != nullptr ? pPlayer->GetFloatStat(PLAYER_STAT_HERO_DAMAGE) : 0)
            << _T(" building_damage=") << (pPlayer != nullptr ? pPlayer->GetFloatStat(PLAYER_STAT_BUILDING_DAMAGE) : 0)
            << _T(" gold=") << (pPlayer != nullptr ? pPlayer->GetGold() : 0)
            << _T(" shop_goal=") << bot.uiShopGoal << _T(" shop_next=") << bot.sShopNext
            << _T(" shop_status=") << bot.sShopStatus << _T(" purchases=") << bot.uiPurchases
            << _T(" gold_spent=") << bot.uiGoldSpent << _T(" sales=") << bot.uiSales
            << _T(" stash_access=") << (pHero != nullptr && pHero->GetStashAccess()) << newl;
        if (pHero != nullptr)
        {
            for (int iSlot(INVENTORY_START_BACKPACK); iSlot <= INVENTORY_END_STASH; ++iSlot)
            {
                IEntityItem *pItem(pHero->GetItem(iSlot));
                if (IS_PROVISIONAL_SLOT(iSlot) || pItem == nullptr)
                    continue;
                Console << _T("LocalBotInventory: client=") << it->first << _T(" slot=") << iSlot
                    << _T(" item=") << pItem->GetTypeName() << _T(" recipe=") << pItem->IsRecipe()
                    << _T(" level=") << pItem->GetLevel() << _T(" charges=") << uint(pItem->GetCharges())
                    << _T(" cooldown=") << pItem->GetRemainingCooldownTime() << newl;
            }
            IUnitEntity *pTestTarget(GetUnitFromUniqueID(bot.uiItemTestTargetUID));
            if (pTestTarget != nullptr)
                Console << _T("LocalBotItemProbe: client=") << it->first << _T(" time=") << GetGameTime()
                    << _T(" pos=") << pHero->GetPosition() << _T(" mana=") << pHero->GetMana()
                    << _T(" max_mana=") << pHero->GetMaxMana() << _T(" health=") << pHero->GetHealth()
                    << _T(" max_health=") << pHero->GetMaxHealth() << _T(" target=") << pTestTarget->GetIndex()
                    << _T(" target_pos=") << pTestTarget->GetPosition() << _T(" visible=") << pHero->CanSee(pTestTarget)
                    << _T(" distance=") << Distance(pHero->GetPosition().xy(), pTestTarget->GetPosition().xy())
                    << _T(" target_hex=") << pTestTarget->HasState(EntityRegistry.LookupID(_T("State_Item4K")))
                    << _T(" target_silenced=") << pTestTarget->IsSilenced()
                    << _T(" target_status=") << pTestTarget->GetStatus()
                    << _T(" target_health=") << pTestTarget->GetHealth()
                    << _T(" target_max_health=") << pTestTarget->GetMaxHealth()
                    << _T(" target_stealth=") << pTestTarget->IsStealth()
                    << _T(" target_stealth_bits=") << pTestTarget->GetStealthBits()
                    << _T(" target_fade=") << pTestTarget->GetMaxStealthFade()
                    << _T(" target_visibility=") << pTestTarget->GetVisibilityFlags()
                    << _T(" channeling=") << pHero->GetBrain().IsCurrentBehaviorChanneling() << newl;
            Console << _T("LocalBotSupplyProbe: client=") << it->first << _T(" time=") << GetGameTime()
                << _T(" health=") << pHero->GetHealth() << _T(" mana=") << pHero->GetMana()
                << _T(" max_health=") << pHero->GetMaxHealth() << _T(" max_mana=") << pHero->GetMaxMana()
                << _T(" rune_state=") << pHero->HasState(EntityRegistry.LookupID(_T("State_RunesOfTheBlight")))
                << _T(" health_state=") << pHero->HasState(EntityRegistry.LookupID(_T("State_HealthPotion")))
                << _T(" mana_state=") << pHero->HasState(EntityRegistry.LookupID(_T("State_ManaPotion")))
                << _T(" tree_status=") << (GetUnitEntity(bot.uiSupplyTestTreeIndex) != nullptr ? GetUnitEntity(bot.uiSupplyTestTreeIndex)->GetStatus() : -1)
                << _T(" next_return=") << bot.uiNextBaseReturn << newl;
            IUnitEntity *pTestTower(GetUnitFromUniqueID(bot.uiDangerTestTowerUID));
            Console << _T("LocalBotDangerProbe: client=") << it->first << _T(" time=") << GetGameTime()
                << _T(" attack_target=") << pHero->GetCurrentAttackBehaviorTarget()
                << _T(" chase_target=") << bot.uiChaseTargetUID
                << _T(" chase_age=") << (bot.uiChaseStart != INVALID_TIME ? GetGameTime() - bot.uiChaseStart : 0)
                << _T(" hold_remaining=") << (bot.uiThreatHoldUntil > GetGameTime() ? bot.uiThreatHoldUntil - GetGameTime() : 0)
                << _T(" tower=") << (pTestTower != nullptr ? pTestTower->GetIndex() : INVALID_INDEX)
                << _T(" tower_target=") << (pTestTower != nullptr ? pTestTower->GetCurrentAttackBehaviorTarget() : INVALID_INDEX)
                << _T(" tower_distance=") << (pTestTower != nullptr ? Distance(pHero->GetPosition().xy(), pTestTower->GetPosition().xy()) : 0.0f)
                << _T(" tower_range=") << (pTestTower != nullptr ? pTestTower->GetAttackRange() : 0.0f)
                << _T(" tower_covered=") << (pTestTower != nullptr && LocalHeroBotTowerCovered(pHero, pTestTower, pHero->GetPosition().xy())) << newl;
        }
    }
}

// A retry-safe console entry point for the one-click local match launcher.
// It uses normal selection/ready transitions and waits for the real connection
// to finish loading; fixed sleeps cannot predict the initial resource load.
void CGameServer::PrepareLocalBotMatch(const tstring &sHero)
{
    if (!IsLocalHeroBotGame() || GetGamePhase() < GAME_PHASE_WAITING_FOR_PLAYERS || GetGamePhase() >= GAME_PHASE_PRE_MATCH)
        return;
    for (PlayerMap_cit it(m_mapClients.begin()); it != m_mapClients.end(); ++it)
    {
        CPlayer *pPlayer(it->second);
        CClientConnection *pConnection(m_pHostServer->GetClient(it->first));
        if (pPlayer == nullptr || pConnection == nullptr || !pConnection->IsConnected() ||
            pPlayer->HasFlags(PLAYER_FLAG_LOADING))
            continue;
        if (pPlayer->GetTeam() != TEAM_1 && pPlayer->GetTeam() != TEAM_2)
            ChangeTeam(it->first, TEAM_1);
        if (GetGamePhase() == GAME_PHASE_WAITING_FOR_PLAYERS)
        {
            if (GetPhaseEndTime() == INVALID_TIME)
                RequestStartGame(-1);
            return;
        }
        if (GetGamePhase() == GAME_PHASE_HERO_SELECT)
        {
            if (!pPlayer->HasSelectedHero())
            {
                const tstring sPlayerHero(sHero.empty() ?
                    (UseHammerstormOpponent() ? _T("Hero_Pyromancer") : _T("Hero_Hammerstorm")) : sHero);
                SelectHero(it->first, EntityRegistry.LookupID(sPlayerHero), false, false);
            }
            if (pPlayer->HasSelectedHero())
                pPlayer->SetFlags(PLAYER_FLAG_READY);
        }
        return;
    }
}

bool CGameServer::SetLocalHeroBotControl(int iClientNumber, bool bEnable)
{
    CPlayer *pPlayer(GetPlayer(iClientNumber));
    if (!IsLocalHeroBotGame() || !m_pHostServer->GetPractice() || pPlayer == nullptr ||
        m_pHostServer->GetClient(iClientNumber) == nullptr || pPlayer->GetHero() == nullptr)
        return false;
    if (bEnable)
    {
        if (m_mapLocalHeroBots.find(iClientNumber) == m_mapLocalHeroBots.end())
            m_mapLocalHeroBots[iClientNumber].uiPlayerUID = pPlayer->GetUniqueID();
    }
    else
    {
        m_mapLocalHeroBots.erase(iClientNumber);
        pPlayer->GetHero()->PlayerCommand(SUnitCommand(UNITCMD_STOP));
    }
    Console << _T("LocalBot: autopilot client=") << iClientNumber << _T(" enabled=") << bEnable << newl;
    return true;
}
