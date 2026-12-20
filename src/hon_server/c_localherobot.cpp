// Local practice hero controller. Strategic policies follow the same separation
// as honteam's behaviorLib: recover, fight, then advance along the lane.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "c_localherobotprofile.h"
#include "c_localherobotspells.h"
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
#include "../k2/c_path.h"
#include "../k2/s_traceinfo.h"
#include "../hon_shared/i_behavior.h"
#include "../hon_shared/c_asmoving.h"

CVAR_BOOLF(sv_localHeroBot, true, CVAR_SAVECONFIG);
CVAR_BOOL(sv_localHeroBotFiveVsFive, false);
CVAR_BOOL(sv_localHeroBotSpellTrace, false);
CVAR_BOOL(sv_localHeroBotSupportTrace, false);
CVAR_STRING(sv_localHeroBotLineup, "balanced");
CVAR_BOOL(sv_localHeroBotReverseLineup, false);
CVAR_STRING(sv_localHeroBotHero, "Hero_Pyromancer");
EXTERN_CVAR_BOOL(sv_localHeroBotTests);

namespace
{
enum ELocalBotMode { BOT_WAIT, BOT_ADVANCE, BOT_FIGHT, BOT_RETREAT, BOT_HEAL, BOT_DEAD, BOT_EVADE, BOT_SHOP, BOT_SUPPLY, BOT_THREAT, BOT_SUPPORT, BOT_REJOIN, BOT_TEAM_WITHDRAW };
const TCHAR *s_asBotModes[] = { _T("waiting"), _T("advance"), _T("fight"),
    _T("retreat"), _T("heal"), _T("dead"), _T("evade_tower"), _T("shop"), _T("recover_supply"), _T("evade_threat"),
    _T("support"), _T("return_lane"), _T("team_withdraw") };

bool UseHammerstormOpponent()
{
    return CompareNoCase(sv_localHeroBotHero, _T("Hero_Hammerstorm")) == 0;
}

bool LocalHeroBotCanSpendRocket(IHeroEntity *pHero, IEntityAbility *pRocket)
{
    if (pRocket == nullptr || pRocket->GetLevel() == 0)
        return false;
    const float fCost(pRocket->GetCurrentManaCost());
    return pHero->GetMana() >= fCost + MAX(fCost, pHero->GetMaxMana() * 0.28f);
}

bool CanUsePrimaryAbility(const SLocalHeroAbilityProfile &profile, IEntityAbility *pControl, IUnitEntity *pTarget,
    float fDistanceSq)
{
    if (profile.ePrimaryMode == ELocalHeroCoreMode::Sustain || profile.ePrimaryMode == ELocalHeroCoreMode::Summon ||
        pControl == nullptr || pControl->GetLevel() == 0 || !pControl->CanActivate() || !pTarget->IsHero() ||
        (profile.ePrimaryMode == ELocalHeroCoreMode::Control && (pTarget->IsStunned() || pTarget->IsImmobilized())) ||
        (profile.bFollowUpDisables && pTarget->HasState(EntityRegistry.LookupID(profile.sFollowUpDebuff))))
        return false;
    IUnitEntity *pOwner(pControl->GetOwner());
    if (pOwner == nullptr) return false;
    if (profile.ePrimaryMode == ELocalHeroCoreMode::Buff)
        return fDistanceSq <= SQR(pOwner->GetAttackRange() + 150.0f) &&
            !pOwner->HasState(EntityRegistry.LookupID(profile.sPrimaryState));
    if (pControl->GetActionType() == TOOL_ACTION_TARGET_ENTITY || pControl->GetActionType() == TOOL_ACTION_TARGET_DUAL)
        return fDistanceSq <= SQR(pControl->GetRange()) && pControl->IsValidTarget(pTarget);
    if (pControl->GetActionType() == TOOL_ACTION_ATTACK)
    {
        const float fReach(pOwner->GetAttackRange() +
            (pOwner->GetBounds().GetDim(X) + pTarget->GetBounds().GetDim(X)) * DIAG);
        return fDistanceSq <= SQR(fReach) && pControl->IsValidTarget(pTarget);
    }
    if (pControl->GetActionType() == TOOL_ACTION_TARGET_POSITION)
    {
        // Long telegraphs are practical against stationary targets. Shorter
        // casts can lead ordinary movement during the cast and projectile.
        return fDistanceSq <= SQR(pControl->GetRange()) &&
            (profile.ePrimaryMode != ELocalHeroCoreMode::Approach || fDistanceSq >= SQR(380.0f)) &&
            (profile.uiPrimaryImpactDelay < 1200 || pTarget->GetVelocity().xy().LengthSq() <= SQR(100.0f)) &&
            !Game.IsImmune(pControl->GetCastEffectType(), pTarget->GetAdjustedImmunityType());
    }
    if (pControl->GetActionType() == TOOL_ACTION_FACING)
        return fDistanceSq <= SQR(MAX(pControl->GetRange(), pControl->GetTargetRadius())) &&
            !Game.IsImmune(pControl->GetCastEffectType(), pTarget->GetAdjustedImmunityType());
    const bool bCentered(pControl->GetActionType() == TOOL_ACTION_SELF_POSITION ||
        pControl->GetActionType() == TOOL_ACTION_TARGET_SELF);
    return bCentered && pControl->GetTargetRadius() > 30.0f &&
        fDistanceSq <= SQR(pControl->GetTargetRadius() - 30.0f) &&
        Game.IsValidTarget(pControl->GetTargetScheme(), pControl->GetCastEffectType(),
            pControl->GetOwner(), pTarget, false);
}

IUnitEntity *GetLocalBotPet(uint uiUID, const TCHAR *sType)
{
    IGameEntity *pEntity(Game.GetEntityFromUniqueID(uiUID));
    IUnitEntity *pPet(pEntity != nullptr ? pEntity->GetAsUnit() : nullptr);
    return pPet != nullptr && pPet->GetStatus() == ENTITY_STATUS_ACTIVE &&
        (sType != nullptr ? pPet->GetTypeName() == sType : pPet->IsCreep()) ? pPet : nullptr;
}

bool CanClearCenteredWave(IHeroEntity *pHero, IEntityAbility *pControl, const UnitList &lUnits,
    uint uiMinimumCreeps, float fManaReserve, float fCreepHealthLimit = 0.0f)
{
    if (pControl == nullptr || pControl->GetLevel() == 0 || !pControl->CanActivate() ||
        pHero->GetMana() < pControl->GetCurrentManaCost() + fManaReserve)
        return false;

    const CVec2f v2Position(pHero->GetPosition().xy());
    const float fRadius(pControl->GetTargetRadius());
    uint uiCreeps(0);
    for (IUnitEntity *pEnemy : lUnits)
    {
        if (!pHero->IsEnemy(pEnemy) || pEnemy->GetTeam() == TEAM_NEUTRAL ||
            pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->CanSee(pEnemy))
            continue;
        const float fDistanceSq(DistanceSq(v2Position, pEnemy->GetPosition().xy()));
        if (pEnemy->IsHero() && !pEnemy->IsIllusion() && fDistanceSq <= SQR(fRadius + 175.0f))
            return false;
        if (pEnemy->IsCreep() && fDistanceSq <= SQR(fRadius - 30.0f) &&
            (fCreepHealthLimit <= 0.0f || pEnemy->GetHealth() <= fCreepHealthLimit) &&
            Game.IsValidTarget(pControl->GetTargetScheme(), pControl->GetCastEffectType(),
                pHero, pEnemy, false))
            ++uiCreeps;
    }
    return uiCreeps >= uiMinimumCreeps;
}

bool CanPyromancerStun(const IEntityAbility *pStun, IUnitEntity *pTarget)
{
    return !pTarget->IsStunned() && !pTarget->IsImmobilized() && !pTarget->IsPerplexed() &&
        !Game.IsImmune(pStun->GetCastEffectType(), pTarget->GetAdjustedImmunityType());
}

bool AimLinearWave(IHeroEntity *pHero, IEntityAbility *pWave, const UnitList &lUnits, CVec2f &v2Aim)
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

bool AimDelayedAreaWave(IHeroEntity *pHero, IEntityAbility *pWave, const UnitList &lUnits,
    const SLocalHeroWaveProfile &profile, CVec2f &v2Aim)
{
    const CVec2f v2Position(pHero->GetPosition().xy());
    const float fRangeSq(SQR(pWave->GetRange()));
    // Torrent and Pitfall land two seconds after the cast. Use settled waves
    // and leave room for minor movement before impact.
    const float fRadiusSq(SQR(pWave->GetTargetRadius() - 65.0f));
    vector<CVec2f> vCreeps;
    for (IUnitEntity *pCreep : lUnits)
    {
        if (!pCreep->IsCreep() || !pHero->IsEnemy(pCreep) || pCreep->GetTeam() == TEAM_NEUTRAL ||
            pCreep->GetStatus() != ENTITY_STATUS_ACTIVE || pCreep->GetHealth() > profile.fCreepHealthLimit ||
            pCreep->GetVelocity().xy().LengthSq() > SQR(25.0f) || !pHero->CanSee(pCreep) ||
            DistanceSq(pCreep->GetPosition().xy(), v2Position) > fRangeSq ||
            !Game.IsValidTarget(pWave->GetTargetScheme(), pWave->GetCastEffectType(), pHero, pCreep, false))
            continue;
        vCreeps.push_back(pCreep->GetPosition().xy());
    }
    if (vCreeps.size() < profile.uiMinimumCreeps)
        return false;

    uint uiBest(profile.uiMinimumCreeps - 1);
    for (const CVec2f &v2Center : vCreeps)
    {
        uint uiHits(0);
        for (const CVec2f &v2Creep : vCreeps)
            if (DistanceSq(v2Center, v2Creep) <= fRadiusSq)
                ++uiHits;
        if (uiHits > uiBest)
        {
            uiBest = uiHits;
            v2Aim = v2Center;
        }
    }
    return uiBest >= profile.uiMinimumCreeps;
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

static const TCHAR *LocalLineupHero(uint uiTeam, uint uiSlot)
{
    // Each side lists mid, the two top slots, then the two bottom slots.
    static const TCHAR *const lineups[][2][5] = {
        {
            { _T("Hero_Hammerstorm"), _T("Hero_Jereziah"), _T("Hero_Arachna"), _T("Hero_Legionnaire"), _T("Hero_Shaman") },
            { _T("Hero_Pyromancer"), _T("Hero_Behemoth"), _T("Hero_Voodoo"), _T("Hero_Pestilence"), _T("Hero_WitchSlayer") }
        },
        {
            { _T("Hero_Deadwood"), _T("Hero_Rampage"), _T("Hero_Andromeda"), _T("Hero_Predator"), _T("Hero_Armadon") },
            { _T("Hero_Magmar"), _T("Hero_Kraken"), _T("Hero_Frosty"), _T("Hero_Electrician"), _T("Hero_Chronos") }
        },
        {
            { _T("Hero_Chipper"), _T("Hero_Behemoth"), _T("Hero_Valkyrie"), _T("Hero_Engineer"), _T("Hero_PollywogPriest") },
            { _T("Hero_Soulstealer"), _T("Hero_Pestilence"), _T("Hero_WitchSlayer"), _T("Hero_ForsakenArcher"), _T("Hero_Voodoo") }
        },
        {
            { _T("Hero_Defiler"), _T("Hero_Jereziah"), _T("Hero_Ophelia"), _T("Hero_Legionnaire"), _T("Hero_Tempest") },
            { _T("Hero_Pyromancer"), _T("Hero_WolfMan"), _T("Hero_Hellbringer"), _T("Hero_Zephyr"), _T("Hero_Yogi") }
        }
    };
    const uint preset(CompareNoCase(sv_localHeroBotLineup, _T("melee")) == 0 ? 1 :
        CompareNoCase(sv_localHeroBotLineup, _T("ranged")) == 0 ? 2 :
        CompareNoCase(sv_localHeroBotLineup, _T("summons")) == 0 ? 3 : 0);
    const uint uiFirstTeam(sv_localHeroBotReverseLineup ? TEAM_2 : TEAM_1);
    return lineups[preset][uiTeam == uiFirstTeam ? 0 : 1][uiSlot];
}

bool CGameServer::IsLocalFiveVsFiveBotGame() const
{
    return sv_localHeroBotFiveVsFive && IsLocalHeroBotGame() && m_pHostServer->GetPractice() &&
        GetTeamSize() == 5 && GetGameMode() == GAME_MODE_NORMAL && GetWorldPointer() != nullptr &&
        GetWorldPointer()->GetName() == _T("caldavar");
}

uint CGameServer::GetLocalHeroBotLane(const CPlayer *pPlayer) const
{
    const uint auiLaneBySlot[] = { 2, 1, 1, 3, 3 };
    const int iSlot(pPlayer != nullptr ? pPlayer->GetTeamIndex() : -1);
    return IsLocalFiveVsFiveBotGame() && iSlot >= 0 && iSlot < 5 ? auiLaneBySlot[iSlot] : 2;
}

void CGameServer::LogLocalHeroBotSupport(const CPlayer *pPlayer, const SLocalHeroBot &bot, const TCHAR *sEvent,
    const TCHAR *sReason) const
{
    Console << _T("LocalBotSupport: client=") << pPlayer->GetClientNumber() << _T(" team=") << pPlayer->GetTeam()
        << _T(" event=") << sEvent << _T(" from=") << GetLocalHeroBotLane(pPlayer)
        << _T(" to=") << bot.uiSupportLane << _T(" time=") << GetGameTime() << _T(" reason=") << sReason
        << _T(" hero_damage=") << pPlayer->GetFloatStat(PLAYER_STAT_HERO_DAMAGE) << newl;
}

bool CGameServer::UpdateLocalHeroBotSupport(IHeroEntity *pHero, CPlayer *pPlayer, SLocalHeroBot &bot,
    const CVec2f &v2Home, CVec2f &v2Goal)
{
    const uint uiNow(GetGameTime());
    const CVec2f v2Position(pHero->GetPosition().xy());
    const bool bCanHelp(!bot.bRetreating && !bot.bThreatRetreating && pHero->GetHealthPercent() >= 0.58f);
    const auto IsActive = [](const IUnitEntity *pUnit) {
        return pUnit != nullptr && pUnit->GetStatus() == ENTITY_STATUS_ACTIVE;
    };
    const auto Attacking = [](IUnitEntity *pAttacker, const IUnitEntity *pTarget) {
        return pAttacker->GetCurrentAttackBehaviorTarget() == pTarget->GetIndex() ||
               pAttacker->GetBrain().GetCurrentAttackStateTarget() == pTarget->GetIndex();
    };
    // Cover the short gap between attack actions without following a stale target.
    const auto InCombat = [&](IUnitEntity *pAttacker, const IUnitEntity *pTarget) {
        return Attacking(pAttacker, pTarget) ||
            (pAttacker->GetLastAttackTargetUID() == pTarget->GetUniqueID() &&
             pAttacker->GetLastAttackTargetTime() != INVALID_TIME &&
             uiNow <= pAttacker->GetLastAttackTargetTime() + 850);
    };
    const auto SupportRally = [&](const IUnitEntity *pAlly, const IUnitEntity *pEnemy) {
        const CVec2f v2Ally(pAlly->GetPosition().xy());
        const CVec2f v2Enemy(pEnemy->GetPosition().xy());
        // Approach the ally's shoulder. A direct line to a pursuer can put
        // the helper in front of both heroes before it can cover the ally.
        // Lead a moving fight by at most half a second without leaving the ally behind.
        const CVec2f v2Drift((pAlly->GetVelocity().xy() + pEnemy->GetVelocity().xy()) * 0.25f);
        const CVec2f v2Center(v2Ally * 0.45f + v2Enemy * 0.55f +
            (v2Drift.LengthSq() > SQR(150.0f) ? Normalize(v2Drift) * 150.0f : v2Drift));
        const CVec2f v2Near(v2Center + Normalize(v2Position - v2Center) * 420.0f);
        if (DistanceSq(v2Near, v2Ally) <= SQR(1100.0f) && DistanceSq(v2Near, v2Enemy) <= SQR(900.0f) &&
            DistanceSq(v2Position, v2Center) > SQR(420.0f))
        {
            bool bUnsafe(false);
            LocalHeroBotSafeAdvance(pHero, v2Near, bUnsafe, true, bot);
            if (!bUnsafe) return v2Near;
        }
        // A tower may cut off the direct approach. Try the ally's two shoulders
        // inside the existing arrival circles before giving up the route.
        const CVec2f v2Axis(Normalize(v2Ally - v2Enemy));
        const CVec2f v2Side(-v2Axis.y, v2Axis.x);
        const float fSign(DotProduct(v2Side, v2Position - v2Ally) >= 0.0f ? 1.0f : -1.0f);
        for (float fOffset : {fSign, -fSign})
        {
            const CVec2f v2Point(v2Ally + v2Side * (350.0f * fOffset));
            if (DistanceSq(v2Point, v2Enemy) > SQR(950.0f) || !IsInBounds(v2Point.x, v2Point.y)) continue;
            bool bUnsafe(false);
            LocalHeroBotSafeAdvance(pHero, v2Point, bUnsafe, true, bot);
            if (!bUnsafe) return v2Point;
        }
        const CVec2f v2Rear(v2Ally + Normalize(v2Home - v2Ally) * 225.0f);
        // The rally has to reach the fight even when the ally's rear is farther away.
        return v2Rear + Normalize(v2Enemy - v2Rear) * MAX(0.0f, Distance(v2Rear, v2Enemy) - 950.0f);
    };

    if (bot.eSupport == ELocalBotSupport::Traveling || bot.eSupport == ELocalBotSupport::Assisting)
    {
        IUnitEntity *pAlly(GetUnitFromUniqueID(bot.uiSupportAllyUID));
        IUnitEntity *pEnemy(GetUnitFromUniqueID(bot.uiSupportEnemyUID));
        bool bLiveContact(IsActive(pAlly) && IsActive(pEnemy) && pHero->CanSee(pEnemy) &&
            DistanceSq(pAlly->GetPosition().xy(), pEnemy->GetPosition().xy()) <= SQR(1250.0f));
        // On approach, prefer a live attacker already within reach over a fleeing target.
        const bool bSwitch(bLiveContact && bot.eSupport == ELocalBotSupport::Traveling &&
            DistanceSq(v2Position, pAlly->GetPosition().xy()) <= SQR(1250.0f) &&
            DistanceSq(v2Position, pEnemy->GetPosition().xy()) > SQR(1050.0f));
        if ((!bLiveContact || bSwitch) && bCanHelp && IsActive(pAlly))
        {
            IHeroEntity *pReplacement(nullptr);
            float fNearest(SQR(900.0f));
            for (const auto &entry : m_mapClients)
            {
                IHeroEntity *pOther(entry.second != nullptr ? entry.second->GetHero() : nullptr);
                if (!IsActive(pOther) || !pHero->IsEnemy(pOther) || !pHero->CanSee(pOther))
                    continue;
                const float fDistance(DistanceSq(pAlly->GetPosition().xy(), pOther->GetPosition().xy()));
                if (bSwitch && (DistanceSq(v2Position, pOther->GetPosition().xy()) > SQR(1050.0f) ||
                    !InCombat(pOther, pAlly))) continue;
                if (fDistance > fNearest || (!InCombat(pOther, pAlly) && !InCombat(pAlly, pOther)))
                    continue;
                fNearest = fDistance;
                pReplacement = pOther;
            }
            if (pReplacement != nullptr)
            {
                pEnemy = pReplacement;
                bLiveContact = true;
                bot.uiSupportEnemyUID = pEnemy->GetUniqueID();
                LogLocalHeroBotSupport(pPlayer, bot, _T("retarget"));
            }
        }
        if (bot.eSupport == ELocalBotSupport::Traveling && uiNow < bot.uiSupportDeadline && bCanHelp && bLiveContact &&
            DistanceSq(v2Position, pEnemy->GetPosition().xy()) <= SQR(1050.0f) &&
            DistanceSq(v2Position, pAlly->GetPosition().xy()) <= SQR(1250.0f))
        {
            bot.eSupport = ELocalBotSupport::Assisting;
            bot.uiSupportDeadline = uiNow + 7500;
            bot.uiLastOrder = INVALID_TIME;
            LogLocalHeroBotSupport(pPlayer, bot, _T("arrive"));
        }
        if (bLiveContact) bot.uiSupportLastContact = uiNow;
        bool bRouteUnsafe(false);
        if (bCanHelp && bot.eSupport == ELocalBotSupport::Traveling)
        {
            if (bLiveContact)
            {
                const CVec2f v2Rally(SupportRally(pAlly, pEnemy));
                if (DistanceSq(v2Rally, bot.v2SupportRally) > SQR(250.0f))
                {
                    LocalHeroBotSafeAdvance(pHero, v2Rally, bRouteUnsafe, true, bot);
                    if (!bRouteUnsafe)
                    {
                        if (DistanceSq(v2Rally, bot.v2SupportRally) > SQR(450.0f) && !pHero->IsAttacking())
                            bot.uiLastOrder = INVALID_TIME;
                        bot.v2SupportRally = v2Rally;
                        LogLocalHeroBotSupport(pPlayer, bot, _T("reroute"));
                    }
                }
            }
            // A new rally may be unsafe while the existing approach remains usable.
            LocalHeroBotSafeAdvance(pHero, bot.v2SupportRally, bRouteUnsafe, true, bot);
        }
        const bool bContactEnded(!IsActive(pAlly) || !IsActive(pEnemy) || uiNow - bot.uiSupportLastContact >= 1750);
        if (!bCanHelp || bContactEnded || bRouteUnsafe || uiNow >= bot.uiSupportDeadline)
        {
            if (sv_localHeroBotSupportTrace)
                Console << _T("LocalBotSupportStop: client=") << pPlayer->GetClientNumber()
                    << _T(" match=") << GetMatchTime() << _T(" threat=") << bot.sThreatReason
                    << _T(" retreat=") << bot.bRetreating << _T(" hp=") << pHero->GetHealthPercent()
                    << _T(" distance=") << Distance(v2Position, bot.v2SupportReturn)
                    << _T(" enemy_distance=") << (IsActive(pEnemy) ? Distance(v2Position, pEnemy->GetPosition().xy()) : -1.0f)
                    << _T(" ally_distance=") << (IsActive(pAlly) ? Distance(v2Position, pAlly->GetPosition().xy()) : -1.0f)
                    << newl;
            LogLocalHeroBotSupport(pPlayer, bot, bot.eSupport == ELocalBotSupport::Traveling ? _T("missed") : _T("return"),
                !bCanHelp ? _T("unsafe") : bContactEnded ? _T("contact_ended") :
                bRouteUnsafe ? _T("route_unsafe") : _T("time_limit"));
            bot.eSupport = ELocalBotSupport::Returning;
            bot.uiSupportDeadline = uiNow + 35000;
            bot.uiLastOrder = INVALID_TIME;
        }
    }

    if (bot.eSupport == ELocalBotSupport::Returning)
    {
        // Rejoin the departure point even after a short interception. If the
        // original spot is now tower-exposed, accept the safe shoulder instead.
        const float fReturnSq(DistanceSq(v2Position, bot.v2SupportReturn));
        bool bBack(fReturnSq <= SQR(200.0f));
        if (!bBack && fReturnSq <= SQR(450.0f))
        {
            bool bUnsafe(false);
            LocalHeroBotSafeAdvance(pHero, bot.v2SupportReturn, bUnsafe, true, bot);
            bBack = bUnsafe;
        }
        if (!bBack && uiNow < bot.uiSupportDeadline && !pHero->GetStashAccess())
        {
            v2Goal = bot.v2SupportReturn;
            return true;
        }
        if (bBack)
            LogLocalHeroBotSupport(pPlayer, bot, _T("back"));
        else
            LogLocalHeroBotSupport(pPlayer, bot, _T("cancel"), pHero->GetStashAccess() ? _T("base") : _T("time_limit"));
        bot.eSupport = ELocalBotSupport::None;
        bot.uiNextSupport = uiNow + 25000;
        bot.v2Waypoint = V2_ZERO;
        bot.uiLastOrder = INVALID_TIME;
    }
    if (bot.eSupport == ELocalBotSupport::Traveling)
    {
        v2Goal = bot.v2SupportRally;
        // A pursuer can cross our path before we reach the ally. Let the
        // ordinary combat selector respond without declaring an early arrival.
        IUnitEntity *pPursuer(GetUnitFromUniqueID(bot.uiSupportEnemyUID));
        if (IsActive(pPursuer) && pHero->CanSee(pPursuer) &&
            DistanceSq(v2Position, pPursuer->GetPosition().xy()) <= SQR(pHero->GetAttackRange() + 65.0f) &&
            CanLocalHeroBotEngage(pHero, pPursuer, bot))
            return false;
        return true;
    }
    if (bot.eSupport != ELocalBotSupport::None || uiNow < bot.uiNextSupport || uiNow < bot.uiTeamWithdrawUntil)
        return false;

    // Keep the active objective and avoid issuing needless path requests every think.
    bot.uiNextSupport = uiNow + 250;
    IUnitEntity *pOwnTarget(GetUnitFromUniqueID(bot.uiTargetUID));
    if (!bCanHelp || bot.uiThreatEnemies > 1 || pHero->GetStashAccess() || GetMatchTime() < 180000 ||
        (IsActive(pOwnTarget) && pOwnTarget->IsBuilding()))
    {
        bot.uiSupportCandidateUID = INVALID_INDEX;
        return false;
    }

    const uint uiLane(GetLocalHeroBotLane(pPlayer));
    IHeroEntity *pHelp(nullptr);
    IUnitEntity *pContact(nullptr);
    uint uiHelpLane(0);
    CVec2f v2Rally(V2_ZERO);
    const float fMoveSpeed(pHero->GetMoveSpeed());
    // During regrouping only help on the way back, outside either base.
    const bool bRegroup(bot.uiPushLane != 0);
    const CVec2f v2Gate(bRegroup ? m_mapLocalBotPush[pHero->GetTeam()].gates[bot.uiPushLane - 1] : V2_ZERO);
    if (bRegroup && (DistanceSq(v2Position, v2Home) < SQR(4500.0f) ||
        DistanceSq(v2Position, v2Gate) < SQR(3800.0f)))
        return false;
    float fBestPath(fMoveSpeed * (bRegroup ? 3.0f : 7.0f));
    bool bImmediateSupport(false);
    bool bLongApproach(false);
    for (const auto &entry : m_mapClients)
    {
        CPlayer *pAllyPlayer(entry.second);
        if (pAllyPlayer == nullptr || pAllyPlayer == pPlayer || pAllyPlayer->GetTeam() != pHero->GetTeam() ||
            GetLocalHeroBotLane(pAllyPlayer) == uiLane)
            continue;
        IHeroEntity *pAlly(pAllyPlayer->GetHero());
        if (!IsActive(pAlly) || pAlly->GetStashAccess()) continue;
        const CVec2f v2Ally(pAlly->GetPosition().xy());
        const float fDistance(DistanceSq(v2Position, v2Ally));
        if (fDistance <= SQR(800.0f) || fDistance >= SQR(3900.0f)) continue;

        IUnitEntity *pNearestEnemy(nullptr);
        float fNearest(SQR(900.0f));
        uint uiEnemies(0);
        bool bEnemyAttackingAlly(false);
        uint uiContactRank(0);
        for (const auto &enemy : m_mapClients)
        {
            CPlayer *pEnemyPlayer(enemy.second);
            IHeroEntity *pEnemy(pEnemyPlayer != nullptr ? pEnemyPlayer->GetHero() : nullptr);
            if (!IsActive(pEnemy) || !pHero->IsEnemy(pEnemy) || !pHero->CanSee(pEnemy)) continue;
            const float fEnemyDistance(DistanceSq(v2Ally, pEnemy->GetPosition().xy()));
            if (fEnemyDistance > SQR(900.0f)) continue;
            ++uiEnemies;
            const bool bAttackingAlly(InCombat(pEnemy, pAlly));
            const bool bAllyEngaged(InCombat(pAlly, pEnemy));
            // Score the actual pair. Do not transfer a mutual exchange to a closer bystander.
            const uint uiRank((bAttackingAlly ? 2u : 0u) + (bAllyEngaged ? 1u : 0u));
            if (uiRank > uiContactRank || (uiRank == uiContactRank && fEnemyDistance <= fNearest))
            {
                uiContactRank = uiRank;
                fNearest = fEnemyDistance;
                pNearestEnemy = pEnemy;
                bEnemyAttackingAlly = bAttackingAlly;
            }
        }
        if (pNearestEnemy == nullptr) continue;
        // The lone enemy at the edge of our threat radius may be the
        // pursuer we would intercept. Never abandon a separate fight.
        if (bot.uiThreatEnemies != 0)
        {
            const float fEnemySq(DistanceSq(v2Position, pNearestEnemy->GetPosition().xy()));
            if (!bEnemyAttackingAlly || fEnemySq <= SQR(1050.0f) || fEnemySq > SQR(1200.0f) ||
                bot.fThreatRatio >= 0.85f || pHero->IsAttacking()) continue;
        }
        // A teammate from another lane can be running toward us. Intercept
        // their pursuer while it is still beyond our ordinary combat range.
        // Exclude fights already in reach and incidental nearby passers-by.
        const bool bInterceptPursuer(fDistance <= SQR(1250.0f));
        if (bInterceptPursuer && (!bEnemyAttackingAlly ||
            DistanceSq(v2Position, pNearestEnemy->GetPosition().xy()) <= SQR(1250.0f) ||
            pAlly->GetHealthPercent() > 0.82f ||
            DotProduct(pAlly->GetVelocity().xy(), v2Position - v2Ally) < 0.0f))
            continue;
        const bool bNeedsHelp(uiEnemies >= 2 || (bEnemyAttackingAlly && pAlly->GetHealthPercent() <= 0.82f));
        const bool bCommittedFight(uiContactRank == 3 && fNearest <= SQR(650.0f));
        if (!bNeedsHelp && uiContactRank == 0) continue;
        const bool bAlreadyHelped(std::any_of(m_mapLocalHeroBots.begin(), m_mapLocalHeroBots.end(), [&](const auto &candidate) {
            const SLocalHeroBot &other(candidate.second);
            return (other.eSupport == ELocalBotSupport::Traveling || other.eSupport == ELocalBotSupport::Assisting) &&
                (other.uiSupportAllyUID == pAlly->GetUniqueID() || other.uiSupportEnemyUID == pNearestEnemy->GetUniqueID());
        }));
        if (bAlreadyHelped) continue;

        auto LogSkip = [&](const TCHAR *reason, float seconds = 0.0f) {
            if (!sv_localHeroBotTests && !sv_localHeroBotSupportTrace) return;
            Console << _T("LocalBotSupportSkip: client=") << pPlayer->GetClientNumber()
                << _T(" ally=") << pAllyPlayer->GetClientNumber() << _T(" match=") << GetMatchTime()
                << _T(" reason=") << reason << _T(" eta=") << seconds << _T(" rank=") << uiContactRank << newl;
        };
        const CVec2f v2Candidate(SupportRally(pAlly, pNearestEnemy));
        bool bAdjusted(false);
        LocalHeroBotSafeAdvance(pHero, v2Candidate, bAdjusted, true, bot);
        if (bAdjusted) { LogSkip(_T("tower")); continue; }
        const PoolHandle hPath(FindPath(v2Position, pHero->GetBounds().GetDim(X) * 0.5f,
            NAVIGATION_TREE | NAVIGATION_CLIFF | NAVIGATION_BUILDING, v2Candidate, 0.0f));
        if (hPath == INVALID_POOL_HANDLE) { LogSkip(_T("path")); continue; }
        CPath *pPath(AccessPath(hPath));
        const float fPathLength(pPath != nullptr && pPath->Exists() &&
            DistanceSq(pPath->GetGoal(), v2Candidate) <= SQR(100.0f) ? pPath->GetLength() : FAR_AWAY);
        FreePath(hPath);
        // At the edge of both arrival circles the bot can already assist.
        const float fReachCredit(MIN(1050.0f - Distance(v2Candidate, pNearestEnemy->GetPosition().xy()),
            1250.0f - Distance(v2Candidate, v2Ally)));
        const float fApproachLength(fPathLength - MAX(0.0f, fReachCredit));
        const bool bLongRoute(fApproachLength > fMoveSpeed * 5.0f);
        // Short approaches can intercept the first attack before the ally loses health.
        // Do not chase a retreating opponent for a distant ally.
        const float fInterceptSeconds(bEnemyAttackingAlly ? 5.0f : 4.0f);
        const bool bIntercept(uiContactRank != 0 && fApproachLength <= fMoveSpeed * fInterceptSeconds &&
            (bEnemyAttackingAlly || (fNearest <= SQR(700.0f) &&
                pAlly->GetHealthPercent() >= 0.45f && pNearestEnemy->GetHealthPercent() >= 0.25f)));
        const bool bQuickResponse(bIntercept || (!bLongRoute &&
            (bCommittedFight || (bEnemyAttackingAlly && bNeedsHelp))));
        // A lone pursuer may disengage before a distant helper arrives.
        // Require a sustained exchange or an attacker backed by another enemy.
        const float fETA(fApproachLength / MAX(1.0f, fMoveSpeed));
        // Confirm sustained pressure before taking a longer route. Reject a receding fight.
        // A nearly dead ally cannot anchor a distant rally. Also reject a
        // separating pair when neither hero is still attacking the other.
        if ((fETA > 2.0f && pAlly->GetHealthPercent() < 0.18f) ||
            (fETA > 3.0f && pNearestEnemy->GetHealthPercent() < 0.12f))
        { LogSkip(_T("low_health"), fETA); continue; }
        const CVec2f v2Gap(pNearestEnemy->GetPosition().xy() - v2Ally);
        const CVec2f v2Separation(pNearestEnemy->GetVelocity().xy() - pAlly->GetVelocity().xy());
        if (fETA > 1.0f && !Attacking(pNearestEnemy, pAlly) && !Attacking(pAlly, pNearestEnemy) &&
            DotProduct(v2Gap, v2Separation) > 0.0f &&
            (v2Gap + v2Separation * MIN(1.5f, fETA)).LengthSq() > SQR(1150.0f))
        { LogSkip(_T("separating"), fETA); continue; }
        if (bInterceptPursuer && fETA > 2.5f)
        { LogSkip(_T("detour"), fETA); continue; }
        const bool bCoverChase(bLongRoute && fETA <= 6.0f && bEnemyAttackingAlly &&
            pAlly->GetHealthPercent() <= 0.82f && pAlly->GetHealthPercent() >= 0.30f &&
            DotProduct(pAlly->GetVelocity().xy(), Normalize(v2Position - v2Ally)) >= 0.0f &&
            fNearest <= SQR(750.0f));
        if (bLongRoute && !bCoverChase && (!bEnemyAttackingAlly || (!bCommittedFight && uiEnemies < 2)))
        { LogSkip(_T("brief"), fETA); continue; }
        if (bRegroup && (!bQuickResponse || DistanceSq(v2Candidate, v2Gate) > DistanceSq(v2Position, v2Gate)))
        { LogSkip(_T("regroup"), fETA); continue; }
        // A visible attacker on a longer approach must persist through the
        // confirmation window even when the ally is still healthy.
        if (fApproachLength >= fBestPath || (!bNeedsHelp && !bQuickResponse && !bCommittedFight))
        { LogSkip(_T("range_or_pressure"), fETA); continue; }
        pHelp = pAlly;
        pContact = pNearestEnemy;
        uiHelpLane = GetLocalHeroBotLane(pAllyPlayer);
        v2Rally = v2Candidate;
        fBestPath = fApproachLength;
        bImmediateSupport = bQuickResponse;
        bLongApproach = bLongRoute;
    }
    if (pHelp == nullptr)
    {
        bot.uiSupportCandidateUID = INVALID_INDEX;
        return false;
    }
    // Directly observed combat on a short route can be answered immediately.
    if (!bImmediateSupport)
    {
        // For less certain opportunities, require pressure on consecutive polls.
        if (bot.uiSupportCandidateUID != pHelp->GetUniqueID() || uiNow - bot.uiSupportCandidateSince > 2500)
        {
            bot.uiSupportCandidateUID = pHelp->GetUniqueID();
            bot.uiSupportCandidateSince = uiNow;
            return false;
        }
        if (uiNow - bot.uiSupportCandidateSince < (bLongApproach ? 1000u : 750u)) return false;
    }

    bot.eSupport = ELocalBotSupport::Traveling;
    bot.uiSupportCandidateUID = INVALID_INDEX;
    bot.uiSupportAllyUID = pHelp->GetUniqueID();
    bot.uiSupportEnemyUID = pContact->GetUniqueID();
    bot.uiSupportLane = uiHelpLane;
    bot.uiSupportDeadline = uiNow + 15000;
    bot.uiSupportLastContact = uiNow;
    bot.v2SupportRally = v2Goal = v2Rally;
    bot.v2SupportReturn = v2Position;
    bot.uiLastOrder = INVALID_TIME;
    if (sv_localHeroBotSupportTrace)
        Console << _T("LocalBotSupportRoute: client=") << pPlayer->GetClientNumber()
            << _T(" match=") << GetMatchTime() << _T(" move=") << fMoveSpeed
            << _T(" eta=") << fBestPath / MAX(1.0f, fMoveSpeed)
            << _T(" hp=") << pHero->GetHealthPercent() << _T(" ally_hp=") << pHelp->GetHealthPercent()
            << _T(" enemy_hp=") << pContact->GetHealthPercent()
            << _T(" enemy_distance=") << Distance(v2Position, pContact->GetPosition().xy())
            << _T(" ally_distance=") << Distance(v2Position, pHelp->GetPosition().xy()) << newl;
    LogLocalHeroBotSupport(pPlayer, bot, _T("start"), bImmediateSupport ? _T("close_combat") :
        bLongApproach ? _T("sustained_pressure") : _T("none"));
    return true;
}

IUnitEntity *CGameServer::FindLocalHeroBotTeamFocus(IHeroEntity *pHero, const SLocalHeroBot &bot, int &iAlly)
{
    if (pHero->GetHealthPercent() < 0.50f || pHero->GetStashAccess() ||
        GetGameTime() < bot.uiLaneReentryUntil)
        return nullptr;

    struct SAttackers { uint uiCount{0}; int iPartner{-1}; };
    map<uint, SAttackers> mapTargets;
    const CVec2f v2Position(pHero->GetPosition().xy());
    for (const auto &entry : m_mapClients)
    {
        CPlayer *pPlayer(entry.second);
        IHeroEntity *pAlly(pPlayer != nullptr ? pPlayer->GetHero() : nullptr);
        if (pAlly == nullptr || pAlly->GetTeam() != pHero->GetTeam() ||
            pAlly->GetStatus() != ENTITY_STATUS_ACTIVE ||
            DistanceSq(v2Position, pAlly->GetPosition().xy()) > SQR(950.0f))
            continue;
        const auto itBot(m_mapLocalHeroBots.find(entry.first));
        if (itBot != m_mapLocalHeroBots.end() && (itBot->second.bRetreating || itBot->second.bThreatRetreating ||
            GetGameTime() < itBot->second.uiTeamWithdrawUntil))
            continue;
        IUnitEntity *pEnemy(GetUnitEntity(pAlly->GetCurrentAttackBehaviorTarget()));
        if (pEnemy == nullptr || !pEnemy->IsHero() || !pHero->IsEnemy(pEnemy) ||
            DistanceSq(pAlly->GetPosition().xy(), pEnemy->GetPosition().xy()) > SQR(1050.0f))
            continue;
        SAttackers &attackers(mapTargets[pEnemy->GetIndex()]);
        ++attackers.uiCount;
        if (pAlly != pHero) attackers.iPartner = entry.first;
    }

    IUnitEntity *pFocus(nullptr);
    uint uiMost(0);
    float fLowestHealth(1.0f);
    for (const auto &entry : mapTargets)
    {
        const SAttackers &attackers(entry.second);
        IUnitEntity *pEnemy(GetUnitEntity(entry.first));
        if (pEnemy == nullptr || attackers.iPartner < 0 || attackers.uiCount < uiMost ||
            DistanceSq(v2Position, pEnemy->GetPosition().xy()) > SQR(1200.0f) ||
            !CanLocalHeroBotEngage(pHero, pEnemy, bot) || !LocalHeroBotTowerSafe(pHero, pEnemy->GetPosition().xy(), true))
            continue;
        const float fHealth(pEnemy->GetHealthPercent());
        if (pFocus != nullptr && attackers.uiCount == uiMost && fHealth >= fLowestHealth) continue;
        pFocus = pEnemy;
        uiMost = attackers.uiCount;
        fLowestHealth = fHealth;
        iAlly = attackers.iPartner;
    }
    return pFocus;
}

int CGameServer::FindLocalHeroBotSiegeAlly(IHeroEntity *pHero, IUnitEntity *pTower)
{
    for (const auto &entry : m_mapClients)
    {
        IHeroEntity *pAlly(entry.second != nullptr ? entry.second->GetHero() : nullptr);
        if (pAlly == nullptr || pAlly == pHero || pAlly->GetTeam() != pHero->GetTeam() ||
            pAlly->GetStatus() != ENTITY_STATUS_ACTIVE || pAlly->GetCurrentAttackBehaviorTarget() != pTower->GetIndex() ||
            DistanceSq(pAlly->GetPosition().xy(), pHero->GetPosition().xy()) > SQR(1000.0f) ||
            !LocalHeroBotTowerCovered(pAlly, pTower, pAlly->GetPosition().xy()))
            continue;
        return entry.first;
    }
    return -1;
}

bool CGameServer::UpdateLocalHeroBotTeamWithdraw(IHeroEntity *pHero, SLocalHeroBot &bot, const CVec2f &v2Home)
{
    const uint uiNow(GetGameTime());
    if (uiNow < bot.uiTeamWithdrawUntil) return true;
    if (uiNow < bot.uiNextTeamWithdraw || bot.uiThreatEnemies == 0 ||
        (bot.fThreatRatio < 0.64f && pHero->GetHealthPercent() > 0.65f))
        return false;

    const CVec2f v2Position(pHero->GetPosition().xy());
    for (const auto &entry : m_mapLocalHeroBots)
    {
        const SLocalHeroBot &ally(entry.second);
        if (!ally.bThreatRetreating || ally.uiThreatEnemies == 0 ||
            (ally.sThreatReason != _T("heroes") && ally.sThreatReason != _T("recent_damage")))
            continue;
        CPlayer *pPlayer(GetPlayer(entry.first));
        IHeroEntity *pAlly(pPlayer != nullptr ? pPlayer->GetHero() : nullptr);
        if (pAlly == nullptr || pAlly == pHero || pAlly->GetTeam() != pHero->GetTeam() ||
            pAlly->GetStatus() != ENTITY_STATUS_ACTIVE ||
            DistanceSq(v2Position, pAlly->GetPosition().xy()) > SQR(900.0f))
            continue;

        const CVec2f v2Homeward(Normalize(v2Home - v2Position));
        const CVec2f v2AllyAway(Normalize(ally.v2ThreatGoal - pAlly->GetPosition().xy()));
        const CVec2f v2Direction(Normalize(v2Homeward + v2AllyAway * 0.55f));
        bool bAdjusted(false);
        const CVec2f v2Goal(LocalHeroBotSafeAdvance(pHero, v2Position + v2Direction * 650.0f, bAdjusted, true, bot));
        if (DistanceSq(v2Position, v2Goal) <= SQR(200.0f)) continue;
        bot.v2TeamWithdrawGoal = v2Goal;
        bot.iTeamWithdrawAlly = entry.first;
        bot.uiTeamWithdrawUntil = uiNow + 2300;
        bot.uiNextTeamWithdraw = uiNow + 5500;
        bot.uiLastOrder = INVALID_TIME;
        return true;
    }
    return false;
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
    if (sv_localHeroBot && !IsLocalFiveVsFiveBotGame() && m_mapLocalHeroBots.empty())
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
            {
                const tstring sHero(UseHammerstormOpponent() ? _T("Hero_Hammerstorm") : tstring(sv_localHeroBotHero));
                const ushort unHero(EntityRegistry.LookupID(sHero));
                AddLocalHeroBot(uiEnemyTeam, EntityRegistry.GetDefinition<CHeroDefinition>(unHero) != nullptr ?
                    sHero : _T("Hero_Pyromancer"));
            }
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

// Link each approach to the tower next to its opposing barracks while both
// are alive. Missing map links alone must never count as a breach.
void CGameServer::UpdateLocalBotPush(uint uiTeam)
{
    SLocalBotPush &push(m_mapLocalBotPush[uiTeam]);
    if (push.lane != 0 || GetGameTime() < push.nextCheck)
        return;
    push.nextCheck = GetGameTime() + 500;
    for (uint i(0); i < 3; ++i)
    {
        if (push.towers[i] != INVALID_INDEX)
        {
            IUnitEntity *pTower(GetUnitFromUniqueID(push.towers[i]));
            if (pTower != nullptr && pTower->GetStatus() == ENTITY_STATUS_ACTIVE)
                continue;
            push.lane = i + 1;
            Console << _T("LocalBotRally: team=") << uiTeam << _T(" lane=") << push.lane
                << _T(" match=") << GetMatchTime() << newl;
            return;
        }
        const tstring sName((uiTeam == TEAM_1 ? _T("good_creep") : _T("bad_creep")) + XtoA(i + 1));
        CEntityCreepSpawner *pLane(GetEntityFromNameAs<CEntityCreepSpawner>(sName));
        CEntityCreepSpawner *pOther(pLane == nullptr ? nullptr :
            GetEntityFromUniqueIDAs<CEntityCreepSpawner>(pLane->GetTargetUID(3)));
        if (pOther == nullptr)
            continue;
        IUnitEntity *pRax(GetUnitFromUniqueID(pOther->GetTargetUID(1)));
        if (pRax == nullptr || !pRax->IsBuilding() || pRax->GetTeam() == uiTeam)
            continue;
        float fBest(SQR(950.0f));
        for (IUnitEntity *pUnit : GetUnitList())
        {
            if (pUnit->GetTeam() != pRax->GetTeam() || !pUnit->IsTower() ||
                pUnit->GetStatus() != ENTITY_STATUS_ACTIVE)
                continue;
            const float fDist(DistanceSq(pUnit->GetPosition().xy(), pRax->GetPosition().xy()));
            if (fDist < fBest)
            {
                fBest = fDist;
                push.towers[i] = pUnit->GetUniqueID();
                push.gates[i] = pUnit->GetPosition().xy();
            }
        }
    }
}

void CGameServer::ThinkLocalHeroBots()
{
    if (!IsLocalHeroBotGame() || GetGamePhase() < GAME_PHASE_PRE_MATCH || GetGamePhase() >= GAME_PHASE_ENDED)
        return;

    if (IsLocalFiveVsFiveBotGame() && GetGamePhase() == GAME_PHASE_ACTIVE)
    {
        UpdateLocalBotPush(TEAM_1);
        UpdateLocalBotPush(TEAM_2);
    }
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
            if (bot.eSupport != ELocalBotSupport::None)
            {
                LogLocalHeroBotSupport(pPlayer, bot, _T("death"));
                bot.eSupport = ELocalBotSupport::None;
                bot.uiNextSupport = GetGameTime() + 25000;
            }
            if (bot.bWasAlive)
                ++bot.uiDeaths;
            bot.bWasAlive = false;
            bot.uiActionLockUntil = 0;
            bot.uiTeamWithdrawUntil = 0;
            bot.uiTeamSiegeTowerUID = INVALID_INDEX;
            bot.uiPendingDefenseUID = INVALID_INDEX;
            bot.uiLastTeamContact = INVALID_TIME;
            bot.uiPendingItemUID = INVALID_INDEX;
            bot.bRetreating = false;
            bot.bThreatRetreating = false;
            bot.uiLaneReentryUntil = 0;
            bot.uiRootDodgeUntil = 0;
            bot.uiLanePressureUID = INVALID_INDEX;
            bot.sThreatReason = _T("none");
            bot.vThreatDamage.clear();
            bot.fThreatLastHealth = bot.fThreatLastMaxHealth = 0.0f;
            bot.uiChaseTargetUID = bot.uiBlockedTargetUID = INVALID_INDEX;
            bot.uiChaseStart = INVALID_TIME;
            bot.uiSiegeReenterTime = 0;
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
        // Short tower-defense attacks can finish between status polls.
        if (bot.uiPendingDefenseUID != INVALID_INDEX)
        {
            IUnitEntity *pCreep(GetUnitFromUniqueID(bot.uiPendingDefenseUID));
            if (pCreep == nullptr || pCreep->GetStatus() != ENTITY_STATUS_ACTIVE ||
                bot.uiTargetUID != bot.uiPendingDefenseUID)
                bot.uiPendingDefenseUID = INVALID_INDEX;
            else if (pHero->GetCurrentAttackBehaviorTarget() == pCreep->GetIndex() ||
                pHero->GetBrain().GetCurrentAttackStateTarget() == pCreep->GetIndex())
            {
                Console << _T("LocalBotDefenseLock: client=") << it->first << _T(" target=")
                    << pCreep->GetIndex() << _T(" time=") << GetGameTime() << newl;
                bot.uiPendingDefenseUID = INVALID_INDEX;
            }
        }
        // Keep normal item/spell orders alive through their cast/action frame.
        if (GetGameTime() < bot.uiActionLockUntil || pHero->GetBrain().IsCurrentBehaviorChanneling())
            continue;

        // Prefer ultimate, stun, wave, passive, then attributes. The engine checks
        // required hero levels and remaining points; no free skill levels.
        const tstring &sHero(pHero->GetTypeName());
        const bool bHammerstorm(sHero == _T("Hero_Hammerstorm"));
        const bool bPestilence(sHero == _T("Hero_Pestilence"));
        const bool bChipper(sHero == _T("Hero_Chipper"));
        const bool bTechies(sHero == _T("Hero_Techies"));
        const SLocalHeroAbilityProfile *pAbilityProfile(FindLocalHeroAbilityProfile(sHero));
        const SLocalHeroWaveProfile *pWaveProfile(FindLocalHeroWaveProfile(sHero));
        const SLocalHeroRecruitProfile *pRecruitProfile(FindLocalHeroRecruitProfile(sHero));
        const SLocalHeroEscapeProfile *pEscapeProfile(FindLocalHeroEscapeProfile(sHero));
        const bool bRosterProfile(pAbilityProfile != nullptr && !bPestilence && sHero != _T("Hero_Legionnaire"));
        const float fTowerPriority(bHammerstorm ? 1850.0f : bPestilence ? 1400.0f : bRosterProfile ? 1200.0f : 300.0f);
        const float fTowerDistanceWeight(bPestilence ? 0.25f : bRosterProfile ? 0.35f : 1.0f);
        const int iPrimarySlot(pAbilityProfile != nullptr ? pAbilityProfile->iPrimarySlot : bHammerstorm ? 0 : 1);
        IEntityAbility *pControl(pAbilityProfile != nullptr ? pHero->GetAbility(iPrimarySlot) : nullptr);
        const int iLearnSlot(pAbilityProfile != nullptr && pAbilityProfile->iLearnSlot >= 0 ?
            pAbilityProfile->iLearnSlot : iPrimarySlot);
        const int iWaveSlot(pWaveProfile != nullptr ? pWaveProfile->iSlot : -1);
        const int iRecruitSlot(pRecruitProfile != nullptr ? pRecruitProfile->iSlot : -1);
        const int iEscapeSlot(pEscapeProfile != nullptr ? pEscapeProfile->iSlot : -1);
        const int aiSkills[] = { 3, iLearnSlot, iWaveSlot, iRecruitSlot, iEscapeSlot, 0, 1, 2, 4 };
        for (uint uiPoint(0); uiPoint < 25 && pHero->GetAvailablePoints() > 0; ++uiPoint)
        {
            bool bLearned(false);
            for (int iSkill : aiSkills)
            {
                IEntityAbility *pAbility(pHero->GetAbility(iSkill));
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
        const bool bTeamFight(IsLocalFiveVsFiveBotGame() && GetGamePhase() == GAME_PHASE_ACTIVE);
        if (bTeamFight && bot.uiPushLane == 0)
        {
            bot.uiPushLane = m_mapLocalBotPush[pHero->GetTeam()].lane;
            if (bot.uiPushLane != 0)
                bot.v2Waypoint = V2_ZERO;
        }
        if (bTeamFight && bot.uiThreatEnemies > 0)
            bot.uiLastTeamContact = GetGameTime();
        if (bot.uiTeamSiegeTowerUID != INVALID_INDEX)
        {
            IUnitEntity *pSiegeTower(GetUnitFromUniqueID(bot.uiTeamSiegeTowerUID));
            if (!bTeamFight || pSiegeTower == nullptr || pSiegeTower->GetStatus() != ENTITY_STATUS_ACTIVE)
                bot.uiTeamSiegeTowerUID = INVALID_INDEX;
            else if (!LocalHeroBotTowerCovered(pHero, pSiegeTower, v2Position))
            {
                Console << _T("LocalBotTeamSiege: event=cover_lost client=") << it->first
                    << _T(" tower=") << pSiegeTower->GetIndex()
                    << _T(" time=") << GetGameTime() << _T(" pos=") << v2Position
                    << _T(" center=") << pSiegeTower->GetPosition().xy()
                    << _T(" range=") << pSiegeTower->GetAttackRange() << newl;
                bot.uiTeamSiegeTowerUID = INVALID_INDEX;
                if (pHero->GetCurrentAttackBehaviorTarget() == pSiegeTower->GetIndex())
                    pHero->PlayerCommand(SUnitCommand(UNITCMD_STOP));
                bot.uiLastOrder = INVALID_TIME;
                bot.uiTargetUID = INVALID_INDEX;
            }
        }
        if (pHero->GetStashAccess()) bot.uiNextBaseReturn = GetGameTime() + 45000;
        if (!bot.bThreatRetreating && bot.eSupport != ELocalBotSupport::Traveling &&
            bot.eSupport != ELocalBotSupport::Assisting && ShopLocalHeroBot(pPlayer, pHero, bot))
        {
            if (bot.uiMode != BOT_SHOP && bot.sShopStatus != _T("travel_store") && bot.sShopStatus != _T("return_base"))
                pHero->PlayerCommand(SUnitCommand(UNITCMD_STOP));
            bot.uiMode = BOT_SHOP;
            bot.uiLastOrder = INVALID_TIME;
            bot.uiTargetUID = INVALID_INDEX;
            bot.v2Waypoint = V2_ZERO;
            continue;
        }

        // Rotten Grasp roots on impact. React to a visible cast, never to the hidden gadget position.
        if (bTeamFight && sHero == _T("Hero_Magmar") && GetLocalHeroBotLane(pPlayer) == 2)
        {
            if (GetGameTime() >= bot.uiRootDodgeUntil)
            {
                for (const auto &entry : m_mapClients)
                {
                    IHeroEntity *pEnemy(entry.second != nullptr ? entry.second->GetHero() : nullptr);
                    if (pEnemy == nullptr || pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE ||
                        !pHero->IsEnemy(pEnemy) || pEnemy->GetTypeName() != _T("Hero_Deadwood") ||
                        !pHero->CanSee(pEnemy) || DistanceSq(v2Position, pEnemy->GetPosition().xy()) > SQR(1350.0f))
                        continue;
                    IEntityAbility *pRoot(pEnemy->GetAbility(0));
                    if (pRoot == nullptr || pRoot->GetCooldownStartTime() == INVALID_TIME ||
                        GetGameTime() - pRoot->GetCooldownStartTime() > 750 || pRoot->GetCooldownDuration() == 0)
                        continue;

                    // Leave the 200 radius during the 1350 ms warning. Delay re-entry until the field fades.
                    bot.uiRootDodgeUntil = pRoot->GetCooldownStartTime() + 1350 + 1000 + 500 * pRoot->GetLevel();
                    SUnitCommand move(UNITCMD_MOVE);
                    move.iClientNumber = it->first;
                    move.v2Dest = v2Position + Normalize(v2Home - v2Position) * 490.0f;
                    pHero->PlayerCommand(move);
                    // Idle auto-acquisition can walk straight back into the active field.
                    SUnitCommand hold(UNITCMD_HOLD);
                    hold.iClientNumber = it->first;
                    hold.yQueue = QUEUE_BACK;
                    pHero->PlayerCommand(hold);
                    bot.uiTargetUID = INVALID_INDEX;
                    bot.uiLastOrder = INVALID_TIME;
                    bot.v2Waypoint = V2_ZERO;
                    Console << _T("LocalBotRoot: cast=") << pRoot->GetCooldownStartTime()
                        << _T(" origin=") << v2Position << newl;
                    break;
                }
            }
            if (GetGameTime() < bot.uiRootDodgeUntil)
            {
                bot.uiMode = BOT_THREAT;
                Console << _T("LocalBotRoot: time=") << GetGameTime() << _T(" pos=") << v2Position
                    << _T(" rooted=") << pHero->IsImmobilized() << newl;
                continue;
            }
        }

        // Do not start a shopping trip on the last tower's gold payout.
        // Keep health, mana and personal danger decisions independent.
        bool bFinishCore(false);
        if (bTeamFight && bot.uiPushLane != 0 && pHero->GetHealthPercent() >= 0.55f)
        {
            CTeamInfo *pOpposing(GetTeam(pHero->GetTeam() == TEAM_1 ? TEAM_2 : TEAM_1));
            IUnitEntity *pCore(pOpposing != nullptr ? GetUnitEntity(pOpposing->GetBaseBuildingIndex()) : nullptr);
            if (pCore != nullptr && pCore->GetStatus() == ENTITY_STATUS_ACTIVE &&
                DistanceSq(v2Position, pCore->GetPosition().xy()) <= SQR(2300.0f))
            {
                const UnitList &units(GetUnitList());
                const auto remaining(std::count_if(units.begin(), units.end(), [&](const IUnitEntity *pUnit)
                {
                    return pUnit->GetTeam() == pCore->GetTeam() && pUnit->IsTower() &&
                        pUnit->GetStatus() == ENTITY_STATUS_ACTIVE &&
                        DistanceSq(pUnit->GetPosition().xy(), pCore->GetPosition().xy()) <= SQR(1050.0f);
                }));
                if (remaining <= 1 && !bot.bRetreating)
                    bot.uiNextBaseReturn = MAX(bot.uiNextBaseReturn, GetGameTime() + 3000u);
                bFinishCore = remaining == 0 && !bot.bThreatRetreating && !bot.bRetreating &&
                    !pHero->IsDisarmed() && bot.uiThreatProjectiles == 0 && bot.fThreatRatio < 0.85f &&
                    CanLocalHeroBotEngage(pHero, pCore, bot);
            }
        }

        if (SustainLocalHeroBot(pPlayer, pHero, v2Home, bot))
        {
            bot.uiMode = BOT_SUPPLY;
            continue;
        }

        IUnitEntity *pTarget(nullptr);
        IUnitEntity *pTeamFocus(nullptr);
        int iFocusAlly(-1);
        int iSiegeAlly(-1);
        const TCHAR *pBaseAction(nullptr);
        IUnitEntity *pDefendedTower(nullptr);
        CVec2f v2Goal(v2Home);
        CVec2f v2RawGoal(V2_ZERO), v2ClipTower(V2_ZERO);
        bool bClipped(false);
        bool bTowerDanger(bot.bThreatRetreating);
        bool bHoldLane(false);
        const UnitList &lUnits(GetUnitList());
        CVec2f v2SupportGoal(V2_ZERO);
        const bool bSupportMove(bTeamFight && UpdateLocalHeroBotSupport(pHero, pPlayer, bot, v2Home, v2SupportGoal));
        if (bot.bThreatRetreating)
        {
            bot.uiMode = bot.sThreatReason.find(_T("tower")) == 0 ? BOT_EVADE : BOT_THREAT;
            v2Goal = bot.v2ThreatGoal;
        }
        else if (bot.bRetreating)
            bot.uiMode = DistanceSq(v2Position, v2Home) < SQR(350.0f) ? BOT_HEAL : BOT_RETREAT;
        else if (bSupportMove)
        {
            v2Goal = v2SupportGoal;
            if (bot.eSupport == ELocalBotSupport::Returning)
            {
                bool bAdjusted(false);
                v2Goal = LocalHeroBotSafeAdvance(pHero, v2SupportGoal, bAdjusted, true, bot);
                // Reach the safe edge of the original return circle before falling back home.
                if (bAdjusted)
                {
                    const CVec2f v2Near(v2SupportGoal + Normalize(v2Position - v2SupportGoal) * 350.0f);
                    v2Goal = LocalHeroBotSafeAdvance(pHero, v2Near, bAdjusted, true, bot);
                    if (bAdjusted)
                        v2Goal = LocalHeroBotSafeAdvance(pHero, v2Home, bAdjusted, true, bot);
                }
            }
            bot.uiMode = bot.eSupport == ELocalBotSupport::Returning ? BOT_REJOIN : BOT_SUPPORT;
        }
        else if (bTeamFight && !bFinishCore && UpdateLocalHeroBotTeamWithdraw(pHero, bot, v2Home))
        {
            bot.uiMode = BOT_TEAM_WITHDRAW;
            v2Goal = bot.v2TeamWithdrawGoal;
        }
        else
        {
            if (bTeamFight)
                pTeamFocus = FindLocalHeroBotTeamFocus(pHero, bot, iFocusAlly);
            IUnitEntity *pLaneThreat(GetGameTime() < bot.uiLaneReentryUntil ?
                GetUnitFromUniqueID(bot.uiLanePressureUID) : nullptr);
            if (pLaneThreat != nullptr &&
                (pLaneThreat->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->CanSee(pLaneThreat)))
                pLaneThreat = nullptr;
            auto CanEngage = [&](IUnitEntity *pEnemy)
            {
                if (bRosterProfile && pEnemy == pLaneThreat)
                    return false;
                // Keep farming from the back of the wave during recovery.
                // Decline approaches that walk back into the ranged threat.
                if (pLaneThreat != nullptr &&
                    DistanceSq(pEnemy->GetPosition().xy(), pLaneThreat->GetPosition().xy()) < SQR(850.0f) &&
                    DistanceSq(pEnemy->GetPosition().xy(), v2Position) > SQR(pHero->GetAttackRange() + 75.0f))
                    return false;
                return CanLocalHeroBotEngage(pHero, pEnemy, bot) &&
                    (pAbilityProfile == nullptr || !pEnemy->IsHero() ||
                        LocalHeroBotTowerSafe(pHero, pEnemy->GetPosition().xy(), true));
            };
            IUnitEntity *pAttackTarget(bHammerstorm || pAbilityProfile != nullptr ?
                GetUnitEntity(pHero->GetCurrentAttackBehaviorTarget()) : nullptr);
            if (pAttackTarget != nullptr && !CanEngage(pAttackTarget))
                bot.uiLastOrder = INVALID_TIME;
            const uint uiEnemyTeam(pHero->GetTeam() == TEAM_1 ? TEAM_2 : TEAM_1);
            const bool bEarlyFarmUnderPressure(pAbilityProfile != nullptr && pAbilityProfile->bSecureEarlyLastHits &&
                pHero->GetLevel() <= 7 && bot.uiThreatEnemies == 1 && pHero->GetHealthPercent() >= 0.80f);
            const tstring sSpawner((pHero->GetTeam() == TEAM_1 ? _T("good_creep") : _T("bad_creep")) +
                XtoA(bot.uiPushLane != 0 ? bot.uiPushLane : GetLocalHeroBotLane(pPlayer)));
            CEntityCreepSpawner *pSpawner(GetEntityFromNameAs<CEntityCreepSpawner>(sSpawner));
            const CEntityCreepSpawner *pEnemySpawner(pSpawner != nullptr ?
                GetEntityFromUniqueIDAs<CEntityCreepSpawner>(pSpawner->GetTargetUID(3)) : nullptr);
            // Coordinate around actual base pressure without abandoning a live siege across the map.
            IUnitEntity *pIntruder(nullptr);
            IUnitEntity *pSiegeGoal(nullptr);
            if (bTeamFight && GetMatchTime() >= 900000 && bot.eSupport == ELocalBotSupport::None)
            {
                CTeamInfo *pOther(GetTeam(uiEnemyTeam));
                IUnitEntity *pOwn(GetUnitEntity(pTeam->GetBaseBuildingIndex()));
                IUnitEntity *pCore(pOther != nullptr ? GetUnitEntity(pOther->GetBaseBuildingIndex()) : nullptr);
                if (pOwn != nullptr && pCore != nullptr)
                {
                    const CVec2f v2Own(pOwn->GetPosition().xy()), v2Core(pCore->GetPosition().xy());
                    const float fHomeSq(DistanceSq(v2Position, v2Own));
                    const float fAwaySq(DistanceSq(v2Position, v2Core));
                    if (fHomeSq < SQR(9500.0f))
                    {
                        // Only the two nearest living teammates rotate. Others already home can fight normally.
                        uint uiCloser(0);
                        for (const auto &entry : m_mapClients)
                        {
                            IHeroEntity *pAlly(entry.second != nullptr ? entry.second->GetHero() : nullptr);
                            if (pAlly != nullptr && pAlly->GetTeam() == pHero->GetTeam() &&
                                pAlly->GetStatus() == ENTITY_STATUS_ACTIVE &&
                                DistanceSq(pAlly->GetPosition().xy(), v2Own) < fHomeSq)
                                ++uiCloser;
                        }
                        if (uiCloser < 2 || fHomeSq < SQR(2200.0f))
                        {
                            const bool bRemote(fHomeSq > SQR(2200.0f));
                            float fClosest(SQR(1550.0f));
                            for (IUnitEntity *pUnit : lUnits)
                            {
                                if (pUnit->GetTeam() != uiEnemyTeam || (!pUnit->IsCreep() && !pUnit->IsHero()) ||
                                    pUnit->GetStatus() != ENTITY_STATUS_ACTIVE)
                                    continue;
                                const float fDist(DistanceSq(pUnit->GetPosition().xy(), v2Own));
                                if (fDist >= fClosest || !pHero->CanSee(pUnit))
                                    continue;
                                // A passing creep is not a reason to abandon another lane.
                                if (bRemote)
                                {
                                    IUnitEntity *pVictim(GetUnitEntity(pUnit->GetCurrentAttackBehaviorTarget()));
                                    if (pVictim == nullptr || pVictim->GetTeam() != pHero->GetTeam() ||
                                        (pVictim != pOwn && !pVictim->IsTower()) ||
                                        DistanceSq(pVictim->GetPosition().xy(), v2Own) > SQR(1050.0f))
                                        continue;
                                }
                                fClosest = fDist;
                                pIntruder = pUnit;
                            }
                        }
                    }
                    if (fAwaySq < SQR(3800.0f) && pHero->GetHealthPercent() >= 0.55f && !pHero->IsDisarmed())
                    {
                        // A wave can tank a base tower while attacking a different structure.
                        const bool bWaveInside(std::any_of(lUnits.begin(), lUnits.end(), [&](IUnitEntity *pUnit)
                        {
                            return pUnit->GetTeam() == pHero->GetTeam() && pUnit->IsCreep() &&
                                pUnit->GetStatus() == ENTITY_STATUS_ACTIVE &&
                                DistanceSq(pUnit->GetPosition().xy(), v2Core) <= SQR(1550.0f);
                        }));
                        if ((bWaveInside || bFinishCore) && CanEngage(pCore))
                            pSiegeGoal = pCore;
                        else if (bWaveInside)
                        {
                            for (IUnitEntity *pTower : lUnits)
                            {
                                if (pTower->GetTeam() != uiEnemyTeam || !pTower->IsTower() ||
                                    DistanceSq(pTower->GetPosition().xy(), v2Core) > SQR(1050.0f) ||
                                    !CanEngage(pTower) || !LocalHeroBotTowerCovered(pHero, pTower, v2Position))
                                    continue;
                                if (pSiegeGoal == nullptr || pTower->GetHealthPercent() < pSiegeGoal->GetHealthPercent())
                                    pSiegeGoal = pTower;
                            }
                        }
                    }
                }
            }
            float fBestScore(-FAR_AWAY);
            for (UnitList_cit unit(lUnits.begin()); unit != lUnits.end(); ++unit)
            {
                IUnitEntity *pEnemy(*unit);
                if (pEnemy->GetTeam() != uiEnemyTeam || pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE)
                    continue;
                const float fDistanceSq(DistanceSq(v2Position, pEnemy->GetPosition().xy()));
                const bool bSupportTarget((bot.eSupport == ELocalBotSupport::Assisting ||
                    bot.eSupport == ELocalBotSupport::Traveling) && pEnemy->IsHero() &&
                    (pEnemy->GetUniqueID() == bot.uiSupportEnemyUID || pEnemy == pTeamFocus));
                if (pEnemy != pTeamFocus && pEnemy != pSiegeGoal && fDistanceSq > SQR(bSupportTarget ? 1050.0f : 1000.0f))
                    continue;

                const IBuildingEntity *pBuilding(pEnemy->GetAsBuilding());
                const bool bBase(pBuilding != nullptr && pBuilding->GetIsBase());
                const bool bTower(pEnemy->IsTower());
                // Some original barracks definitions have no IsRax flag. Lane
                // spawners already link the actual structures used by each wave.
                const bool bBarracks(pBuilding != nullptr && pEnemySpawner != nullptr &&
                    (pEnemy->GetUniqueID() == pEnemySpawner->GetTargetUID(1) ||
                    pEnemy->GetUniqueID() == pEnemySpawner->GetTargetUID(2)));
                if (!pEnemy->IsHero() && !pEnemy->IsCreep() && !bTower && !bBarracks && !bBase)
                    continue;
                if (!CanEngage(pEnemy)) continue;
                if (bTower && !LocalHeroBotTowerCovered(pHero, pEnemy, v2Position))
                    continue;

                const bool bLastHit(bRosterProfile && pEnemy->IsCreep() && !pHero->IsDisarmed() &&
                    (!pHero->IsAttacking() || pEnemy == pAttackTarget) &&
                    LocalBotSpells::CanLastHit(pHero, pEnemy, fDistanceSq));
                // An exposed base can end the match. Attackability and defenses
                // have already been checked by CanLocalHeroBotEngage.
                float fPriority(300.0f);
                int iCoveringAlly(-1);
                IUnitEntity *pTowerUnderAttack(nullptr);
                if (bBase) fPriority = pTeamFocus != nullptr ? 2600.0f : 1900.0f;
                else if (pEnemy->IsHero())
                {
                    fPriority = 1000.0f;
                    if (bHammerstorm && (fDistanceSq <= SQR(pHero->GetAttackRange() + 75.0f) ||
                        (pEnemy->IsStunned() && bot.uiChaseTargetUID == pEnemy->GetUniqueID() && fDistanceSq <= SQR(600.0f)) ||
                        ChooseHammerstormSpell(pHero, pEnemy, false) == 0))
                        fPriority = 1950.0f;
                    const bool bPrimaryReady(pAbilityProfile != nullptr &&
                        (!bChipper || LocalHeroBotCanSpendRocket(pHero, pControl)) &&
                        CanUsePrimaryAbility(*pAbilityProfile, pControl, pEnemy, fDistanceSq));
                    if (bPrimaryReady || (pAbilityProfile != nullptr && fDistanceSq <= SQR(pHero->GetAttackRange() + 75.0f)))
                        fPriority = 1300.0f;
                    if (bEarlyFarmUnderPressure && (bPrimaryReady || pEnemy->GetHealthPercent() < 0.48f))
                        fPriority = 1800.0f;
                    if (bPestilence)
                    {
                        // Stay with the wave instead of following a healthy hero out of reach.
                        if (fPriority == 1300.0f)
                            fPriority = 1600.0f;
                        else if (pEnemy->GetHealthPercent() > 0.40f)
                            fPriority = 650.0f;
                    }
                    if (bSupportTarget)
                        fPriority = MAX(fPriority, fDistanceSq <= SQR(pHero->GetAttackRange() + 75.0f) ? 2350.0f : 1850.0f);
                    if (pEnemy == pTeamFocus) fPriority = MAX(fPriority, 2150.0f);
                }
                else if (pEnemy->IsCreep())
                {
                    fPriority = 800.0f;
                    if (bPestilence) fPriority += 160.0f * (1.0f - pEnemy->GetHealthPercent());
                    if (bLastHit) fPriority += bEarlyFarmUnderPressure ? 680.0f : 195.0f;
                    if (bTeamFight && bot.eSupport == ELocalBotSupport::None && pTeamFocus == nullptr && !pHero->IsDisarmed() &&
                        pHero->GetHealthPercent() >= 0.58f && bot.fThreatRatio < 0.85f)
                    {
                        const bool bSiegeCreep(pEnemy->GetTypeName() == _T("Creep_LegionSiege") ||
                            pEnemy->GetTypeName() == _T("Creep_HellbourneSiege"));
                        IUnitEntity *pTower(GetUnitEntity(pEnemy->GetCurrentAttackBehaviorTarget()));
                        // A siege creep can temporarily lose its attack behavior between shots.
                        if (bSiegeCreep && (pTower == nullptr || !pTower->IsTower()))
                        {
                            pTower = GetUnitEntity(pEnemy->GetBrain().GetCurrentAttackStateTarget());
                            if ((pTower == nullptr || !pTower->IsTower()) &&
                                pEnemy->GetLastAttackTargetTime() != INVALID_TIME &&
                                GetGameTime() <= pEnemy->GetLastAttackTargetTime() + 2000)
                                pTower = GetUnitFromUniqueID(pEnemy->GetLastAttackTargetUID());
                        }
                        if (pTower != nullptr && pTower->IsTower() && pTower->GetTeam() == pHero->GetTeam() &&
                            pTower->GetStatus() == ENTITY_STATUS_ACTIVE &&
                            DistanceSq(pTower->GetPosition().xy(), v2Position) <= SQR(bSiegeCreep ? 1500.0f : 1200.0f))
                        {
                            fPriority = MAX(fPriority, bSiegeCreep ? 2150.0f : 1560.0f);
                            pTowerUnderAttack = pTower;
                        }
                    }
                }
                else if (bBarracks) fPriority = 350.0f;
                else if (bTower)
                {
                    fPriority = fTowerPriority;
                    if (bTeamFight && bot.uiThreatEnemies == 0 && pHero->GetHealthPercent() >= 0.58f &&
                        !pHero->IsDisarmed())
                    {
                        iCoveringAlly = FindLocalHeroBotSiegeAlly(pHero, pEnemy);
                        if (iCoveringAlly >= 0) fPriority = MAX(fPriority, 1750.0f);
                    }
                    // Spend a safe firing window on the tower without walking into it.
                    const float fReach(pHero->GetAttackRange() +
                        (pHero->GetBounds().GetDim(X) + pEnemy->GetBounds().GetDim(X)) * DIAG);
                    if (bChipper && fDistanceSq <= SQR(fReach) && pHero->GetHealthPercent() >= 0.65f &&
                        bot.fThreatRatio < 0.90f && !pHero->IsDisarmed())
                        fPriority = 1650.0f;
                }
                // A covered tower window is brief. Nearby creeps can wait,
                // even if their centers are much closer than the tower's.
                if (pEnemy == pIntruder)
                    fPriority = 3200.0f;
                if (pEnemy == pSiegeGoal)
                    fPriority = bBase ? 4600.0f : 2600.0f;
                const bool bSiegeDefense(pTowerUnderAttack != nullptr && fPriority >= 2150.0f);
                const float fDistanceWeight(bTower ? fTowerDistanceWeight : (bLastHit || bSupportTarget || bSiegeDefense) ? 0.20f : 1.0f);
                float fScore(fPriority - fDistanceWeight * sqrt(fDistanceSq));
                if (pEnemy->GetUniqueID() == bot.uiTargetUID)
                    fScore += 100.0f;
                if (fScore > fBestScore)
                {
                    fBestScore = fScore;
                    pTarget = pEnemy;
                    iSiegeAlly = iCoveringAlly;
                    pDefendedTower = pTowerUnderAttack;
                }
            }
            const bool bReturnHome(pIntruder != nullptr && bot.uiThreatEnemies == 0 &&
                DistanceSq(v2Position, pIntruder->GetPosition().xy()) > SQR(1000.0f));
            if (bReturnHome)
            {
                pTarget = nullptr;
                pDefendedTower = nullptr;
                iSiegeAlly = -1;
                v2Goal = pIntruder->GetPosition().xy();
                bot.v2Waypoint = V2_ZERO;
                bot.uiMode = BOT_ADVANCE;
            }
            else if (pTarget != nullptr)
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
            else if (bot.eSupport == ELocalBotSupport::Assisting)
            {
                bot.uiMode = BOT_SUPPORT;
                v2Goal = bot.v2SupportRally;
                bHoldLane = DistanceSq(v2Position, v2Goal) <= SQR(150.0f);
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
                if (pLaneThreat != nullptr)
                {
                    const CVec2f v2Threat(pLaneThreat->GetPosition().xy() - v2Position);
                    if (v2Threat.LengthSq() < SQR(1150.0f) && DotProduct(v2Threat, v2Goal - v2Position) > 0.0f)
                    {
                        v2Goal = v2Position;
                        bHoldLane = true;
                    }
                }
            }
            if (bReturnHome || (pTarget != nullptr && (pTarget == pSiegeGoal || pTarget == pIntruder)))
                pBaseAction = bReturnHome ? _T("return") : pTarget != pSiegeGoal ? _T("defend") :
                    bFinishCore ? _T("finish") : _T("push");
            if (pTarget == nullptr)
            {
                bool bAdjusted(false);
                v2RawGoal = v2Goal;
                v2Goal = LocalHeroBotSafeAdvance(pHero, v2Goal, bAdjusted, false, bot, &v2ClipTower);
                bClipped = bAdjusted;
                // A lateral lane change can cut across a surviving high-ground tower.
                // Approach the breached gate from outside, keeping the same safety checks.
                if (bAdjusted && bot.uiPushLane != 0 && !bReturnHome && !bHoldLane &&
                    bot.uiMode == BOT_ADVANCE && bot.uiThreatEnemies == 0)
                {
                    const CVec2f v2Gate(m_mapLocalBotPush[pHero->GetTeam()].gates[bot.uiPushLane - 1]);
                    const CVec2f v2Delta(v2Gate - v2Position);
                    if (v2Delta.LengthSq() > SQR(500.0f) && v2Delta.LengthSq() < SQR(5300.0f))
                    {
                        const CVec2f v2Dir(Normalize(v2Delta));
                        const CVec2f v2Side(-v2Dir.y, v2Dir.x);
                        const float fSign(DotProduct(v2Side, v2Home - v2Position) > 0.0f ? 1.0f : -1.0f);
                        for (float fOffset : {0.0f, 0.8f, 1.8f, 4.0f})
                        {
                            const CVec2f v2Step(v2Position + Normalize(v2Dir + v2Side * (fSign * fOffset)) *
                                MIN(850.0f, Distance(v2Gate, v2Position)));
                            bool bBlocked(false);
                            LocalHeroBotSafeAdvance(pHero, v2Step, bBlocked, false, bot);
                            if (bBlocked || DistanceSq(v2Step, v2Gate) >= v2Delta.LengthSq())
                                continue;
                            v2Goal = v2Step;
                            bot.v2Waypoint = V2_ZERO;
                            bAdjusted = false;
                            pBaseAction = _T("flank");
                            break;
                        }
                    }
                }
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
        bool bHasPrimaryPet(false);
        const TCHAR *sPetType(pRecruitProfile != nullptr ? pRecruitProfile->sPetType :
            pAbilityProfile != nullptr ? pAbilityProfile->sPrimaryPet : nullptr);
        if (sPetType != nullptr || pRecruitProfile != nullptr)
        {
            for (uint uiUID : pPlayer->GetPets())
            {
                IUnitEntity *pPet(GetLocalBotPet(uiUID, sPetType));
                if (pPet == nullptr) continue;
                bHasPrimaryPet = true;
                const auto itRetreat(bot.mapPetRetreatTowerUIDs.find(uiUID));
                IUnitEntity *pTower(itRetreat != bot.mapPetRetreatTowerUIDs.end() ? GetUnitFromUniqueID(itRetreat->second) : nullptr);
                // A tower can switch targets before the pet reaches safety.
                const bool bContinueRetreat(pTower != nullptr && pTower->GetStatus() == ENTITY_STATUS_ACTIVE &&
                    DistanceSq(pPet->GetPosition().xy(), pTower->GetPosition().xy()) < SQR(pTower->GetAttackRange() + 180.0f));
                if (!bContinueRetreat)
                    pTower = FindLocalHeroBotPetTowerThreat(pPet);
                if (pTower != nullptr)
                {
                    if (!bContinueRetreat || pPet->IsIdle())
                    {
                        const CVec2f v2Tower(pTower->GetPosition().xy());
                        SUnitCommand cmd(UNITCMD_MOVE);
                        cmd.iClientNumber = pPlayer->GetClientNumber();
                        cmd.v2Dest = v2Tower + Normalize(v2Home - v2Tower) * (pTower->GetAttackRange() + 210.0f);
                        pPet->PlayerCommand(cmd);
                        bot.mapPetRetreatTowerUIDs[uiUID] = pTower->GetUniqueID();
                    }
                    continue;
                }
                if (itRetreat != bot.mapPetRetreatTowerUIDs.end())
                    bot.mapPetRetreatTowerUIDs.erase(itRetreat);

                const uint uiPetTarget(pPet->GetCurrentAttackBehaviorTarget());
                if (pTarget != nullptr && pPet->ShouldTarget(pTarget))
                {
                    if (uiPetTarget == pTarget->GetIndex()) continue;
                    SUnitCommand cmd(UNITCMD_ATTACK);
                    cmd.iClientNumber = pPlayer->GetClientNumber();
                    cmd.uiIndex = pTarget->GetIndex();
                    pPet->PlayerCommand(cmd);
                }
                else if (uiPetTarget != INVALID_INDEX ||
                    (pPet->IsIdle() && DistanceSq(pPet->GetPosition().xy(), v2Position) > SQR(450.0f)))
                {
                    SUnitCommand cmd(UNITCMD_MOVE);
                    cmd.iClientNumber = pPlayer->GetClientNumber();
                    cmd.v2Dest = v2Position;
                    pPet->PlayerCommand(cmd);
                }
            }
            if (!bHasPrimaryPet)
                bot.mapPetRetreatTowerUIDs.clear();
        }
        const bool bPyromancer(sHero == _T("Hero_Pyromancer"));
        const bool bMovementEscape(pEscapeProfile != nullptr && pEscapeProfile->sState == nullptr);
        bool bEscapeAbility(false);
        CVec2f v2EscapeAim(v2Position);
        if (!bCasting && pEscapeProfile != nullptr && bot.bThreatRetreating && bot.uiThreatEnemies > 0 &&
            (bot.sThreatReason == _T("heroes") || bot.sThreatReason == _T("recent_damage")) &&
            (bMovementEscape ? pHero->GetHealthPercent() <= 0.55f :
                !pHero->IsStealth() && !pHero->HasState(EntityRegistry.LookupID(pEscapeProfile->sState))) &&
            LocalHeroBotTowerSafe(pHero, v2Position, true))
        {
            IEntityAbility *pEscape(pHero->GetAbility(iEscapeSlot));
            const bool bEmergency(pHero->GetHealthPercent() <= 0.45f);
            const float fPrimaryCost(pControl != nullptr && pControl != pEscape && pControl->GetLevel() > 0 ?
                pControl->GetCurrentManaCost() : 0.0f);
            const float fEscapeReserve(MAX(fPrimaryCost, pHero->GetMaxMana() * 0.25f));
            if (pEscape != nullptr && pEscape->GetLevel() > 0 && pEscape->CanActivate() &&
                (bEmergency || pHero->GetMana() >= pEscape->GetCurrentManaCost() + fEscapeReserve))
            {
                for (IUnitEntity *pEnemy : lUnits)
                {
                    if (!pEnemy->IsHero() || pEnemy->IsIllusion() || !pHero->IsEnemy(pEnemy) ||
                        pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->CanSee(pEnemy))
                        continue;
                    const CVec2f v2ToHero(v2Position - pEnemy->GetPosition().xy());
                    if (v2ToHero.LengthSq() <= SQR(650.0f) &&
                        (pEnemy->GetCurrentAttackBehaviorTarget() == pHero->GetIndex() ||
                            pEnemy->GetBrain().GetCurrentAttackStateTarget() == pHero->GetIndex() ||
                            DotProduct(pEnemy->GetVelocity().xy(), v2ToHero) > 0.0f ||
                            pHero->GetHealthPercent() <= 0.62f) &&
                        (!bMovementEscape ||
                            FindLocalHeroBotEscapeLanding(pHero, pEscape, pEnemy, v2Goal, v2Home, bot, v2EscapeAim)))
                    {
                        bEscapeAbility = true;
                        break;
                    }
                }
            }
        }
        const bool bPeel(bPyromancer && pTarget == nullptr && bot.uiThreatEnemies > 0 &&
            (bot.sThreatReason == _T("heroes") || bot.sThreatReason == _T("recent_damage") ||
            (bot.bRetreating && !bot.bThreatRetreating)));
        const bool bSelfSupport(pAbilityProfile != nullptr && pAbilityProfile->ePrimaryMode == ELocalHeroCoreMode::Sustain &&
            pControl != nullptr && pControl->GetLevel() > 0 && pControl->CanActivate() &&
            !pHero->GetStashAccess() && pHero->GetHealthPercent() <= 0.65f && pControl->IsValidTarget(pHero) &&
            (pAbilityProfile->sPrimaryState == nullptr ||
                ((bot.uiThreatEnemies > 0 || bot.uiThreatCreeps > 0 || bot.uiThreatProjectiles > 0) &&
                    !pHero->HasState(EntityRegistry.LookupID(pAbilityProfile->sPrimaryState)))));
        const bool bSummon(pAbilityProfile != nullptr && pAbilityProfile->ePrimaryMode == ELocalHeroCoreMode::Summon &&
            !bHasPrimaryPet && pControl != nullptr && pControl->GetLevel() > 0 && pControl->CanActivate() &&
            !bot.bThreatRetreating && !bot.bRetreating && !pHero->GetStashAccess());
        // Recheck spell range while approaching the support target. The action
        // lock above still protects casts and we never cancel an attack windup.
        const bool bSupportApproach(bot.eSupport == ELocalBotSupport::Assisting &&
            pTarget != nullptr && pTarget->IsHero() && !pHero->IsAttacking() &&
            (pTarget->GetUniqueID() == bot.uiSupportEnemyUID || pTarget == pTeamFocus));
        LocalBotSpells::SRescue rescue{};
        const bool bOrderReady(bot.uiLastOrder == INVALID_TIME || GetGameTime() - bot.uiLastOrder >= 1250);
        if (bTeamFight && bOrderReady && !bCasting && !bSelfSupport && !bEscapeAbility &&
            !bot.bRetreating && !bot.bThreatRetreating && !bTowerDanger && pAbilityProfile != nullptr &&
            (pAbilityProfile->ePrimaryMode == ELocalHeroCoreMode::Sustain || sHero == _T("Hero_Ophelia")))
        {
            rescue = LocalBotSpells::FindRescue(pHero,
                pAbilityProfile->ePrimaryMode == ELocalHeroCoreMode::Sustain ? pControl : nullptr,
                pAbilityProfile->sPrimaryState, lUnits);
        }
        CVec2f v2CoverAim(V2_ZERO);
        IUnitEntity *pCoverShot(bTeamFight && bOrderReady && !bCasting && !bTowerDanger &&
            sHero == _T("Hero_Valkyrie") && !bot.bRetreating && !bot.bThreatRetreating &&
            !bEscapeAbility && !pHero->IsAttacking() && !pHero->GetStashAccess() &&
            bot.uiThreatEnemies == 0 && (pTarget == nullptr || pTarget->IsCreep()) ?
            LocalBotSpells::FindCoverShot(pHero, pControl, lUnits, v2CoverAim) : nullptr);
        if (!bCasting && ((pTarget != nullptr && (bPyromancer || bHammerstorm || pAbilityProfile != nullptr)) ||
            bPeel || bSelfSupport || bSummon || bEscapeAbility || rescue.pAlly != nullptr || pCoverShot != nullptr) &&
            !pHero->GetBrain().IsCurrentBehaviorChanneling() &&
            (bSelfSupport || bEscapeAbility || bSupportApproach || bOrderReady))
        {
            int iSlot(-1);
            CVec2f v2Aim(pTarget != nullptr ? pTarget->GetPosition().xy() : v2Position);
            uint uiTarget(INVALID_INDEX);
            IEntityAbility *pStun(bPyromancer ? pHero->GetAbility(1) : nullptr);
            const float fStunCost(pStun != nullptr && pStun->GetLevel() > 0 ? pStun->GetCurrentManaCost() : 0.0f);
            // Leave room above the 18% mana-return threshold after the escape stun.
            const float fManaFloor(pHero->GetMaxMana() * 0.22f);
            bool bPreplantMine(false);
            if (bTechies && pTarget != nullptr && (pTarget->IsHero() || pTarget->IsCreep()) &&
                !bot.bRetreating && !bTowerDanger && pHero->GetHealthPercent() >= 0.55f &&
                pControl != nullptr && pControl->GetLevel() > 0 && pControl->CanActivate() &&
                pHero->GetMana() >= pControl->GetCurrentManaCost() + pHero->GetMaxMana() * 0.24f)
            {
                const CVec2f v2TowardEnemy(pTarget->GetPosition().xy() - v2Position);
                if (v2TowardEnemy.LengthSq() > SQR(pControl->GetRange()) &&
                    v2TowardEnemy.LengthSq() <= SQR(750.0f))
                {
                    // The mine needs two seconds to arm. Put it on the lane
                    // ahead of Techies without issuing an out-of-range cast.
                    const CVec2f v2Mine(v2Position + Normalize(v2TowardEnemy) * (pControl->GetRange() * 0.85f));
                    bPreplantMine = LocalHeroBotTowerSafe(pHero, v2Position, true) &&
                        LocalHeroBotTowerSafe(pHero, v2Mine, true) &&
                        std::none_of(lUnits.begin(), lUnits.end(), [&](const IUnitEntity *pUnit)
                        {
                            return pUnit->GetTeam() == pHero->GetTeam() && pUnit->GetStatus() == ENTITY_STATUS_ACTIVE &&
                                pUnit->GetTypeName() == _T("Gadget_Techies_Ability1") &&
                                DistanceSq(pUnit->GetPosition().xy(), v2Mine) < SQR(170.0f);
                        });
                    if (bPreplantMine) v2Aim = v2Mine;
                }
            }
            auto CanUseAttackBuff = [&]()
            {
                if (pTarget == nullptr || pAbilityProfile == nullptr ||
                    pAbilityProfile->sAttackBuffState == nullptr || pHero->IsDisarmed()) return false;

                IEntityAbility *pBuff(pHero->GetAbility(3));
                const float fReach(pHero->GetAttackRange() +
                    (pHero->GetBounds().GetDim(X) + pTarget->GetBounds().GetDim(X)) * DIAG);
                const float fReserve(pControl != nullptr && pControl->GetLevel() > 0 ?
                    pControl->GetCurrentManaCost() : 0.0f);
                if (DistanceSq(v2Position, pTarget->GetPosition().xy()) > SQR(fReach) ||
                    pBuff == nullptr || pBuff->GetLevel() == 0 || !pBuff->CanActivate() ||
                    pHero->HasState(EntityRegistry.LookupID(pAbilityProfile->sAttackBuffState)) ||
                    pHero->GetMana() < pBuff->GetCurrentManaCost() + fReserve) return false;

                return (pTarget->IsHero() && !pTarget->IsIllusion() && LocalHeroBotTowerSafe(pHero, v2Position, true)) ||
                    (pTarget->IsTower() && bot.uiThreatEnemies == 0 && pTarget->GetHealthPercent() > 0.25f &&
                        LocalHeroBotTowerCovered(pHero, pTarget, v2Position));
            };
            const bool bPreferBuff(pAbilityProfile != nullptr && pAbilityProfile->bPreferCloseAttackBuff &&
                pTarget != nullptr && pTarget->IsHero() && CanUseAttackBuff());
            const TCHAR *sUltimate(rescue.pAlly == nullptr && !bSummon && !bEscapeAbility && !bSelfSupport && !bPeel &&
                !bot.bRetreating && !bot.bThreatRetreating && !bTowerDanger ?
                LocalBotSpells::ChooseUltimate(pHero, pTarget, bPyromancer ? pStun : pControl, lUnits, v2Aim) : nullptr);
            if (bSummon)
            {
                iSlot = iPrimarySlot;
                v2Aim = v2Position;
            }
            else if (bEscapeAbility)
            {
                iSlot = iEscapeSlot;
                if (!bMovementEscape) uiTarget = pHero->GetIndex();
                v2Aim = v2EscapeAim;
            }
            else if (bSelfSupport)
            {
                iSlot = iPrimarySlot;
                uiTarget = pHero->GetIndex();
                v2Aim = v2Position;
            }
            else if (pCoverShot != nullptr)
            {
                iSlot = iPrimarySlot;
                v2Aim = v2CoverAim;
            }
            else if (rescue.pAlly != nullptr)
            {
                iSlot = rescue.bUltimate ? 3 : iPrimarySlot;
                if (!rescue.bUltimate) uiTarget = rescue.pAlly->GetIndex();
                v2Aim = rescue.bUltimate ? v2Position : rescue.pAlly->GetPosition().xy();
            }
            else if (sUltimate != nullptr)
            {
                iSlot = 3;
                const auto eAction(pHero->GetAbility(3)->GetActionType());
                if (eAction == TOOL_ACTION_TARGET_ENTITY)
                    uiTarget = pTarget->GetIndex();
                else if (eAction != TOOL_ACTION_TARGET_POSITION)
                {
                    if (eAction == TOOL_ACTION_TARGET_SELF) uiTarget = pHero->GetIndex();
                    v2Aim = v2Position;
                }
            }
            else if (bHammerstorm)
            {
                iSlot = ChooseHammerstormSpell(pHero, pTarget, bot.uiThreatEnemies == 0);
                if (iSlot == 0) uiTarget = pTarget->GetIndex();
                if (iSlot == 3) v2Aim = v2Position;
            }
            else if (bPreplantMine)
                iSlot = iPrimarySlot;
            else if (pAbilityProfile != nullptr)
            {
                if (pTarget->IsTower() && pAbilityProfile->bProtectSiegeCreep &&
                    !bTowerDanger && bot.uiThreatEnemies == 0 && pHero->GetHealthPercent() >= 0.75f)
                {
                    IUnitEntity *pCover(FindLocalHeroBotTowerSupport(pHero, pTarget, pControl, pAbilityProfile->sPrimaryState));
                    if (pCover != nullptr)
                    {
                        iSlot = iPrimarySlot;
                        uiTarget = pCover->GetIndex();
                        v2Aim = pCover->GetPosition().xy();
                    }
                }
                else if (pTarget->IsHero() && !bPreferBuff)
                {
                    const float fDistanceSq(DistanceSq(v2Position, v2Aim));
                    if ((!bChipper || LocalHeroBotCanSpendRocket(pHero, pControl)) &&
                        CanUsePrimaryAbility(*pAbilityProfile, pControl, pTarget, fDistanceSq))
                    {
                        iSlot = iPrimarySlot;
                        if (pControl->GetActionType() == TOOL_ACTION_TARGET_ENTITY ||
                            pControl->GetActionType() == TOOL_ACTION_TARGET_DUAL ||
                            pControl->GetActionType() == TOOL_ACTION_ATTACK)
                            uiTarget = pTarget->GetIndex();
                        else if (pControl->GetActionType() == TOOL_ACTION_TARGET_SELF)
                        {
                            uiTarget = pHero->GetIndex();
                            v2Aim = v2Position;
                        }
                        else if (pControl->GetActionType() == TOOL_ACTION_TARGET_POSITION)
                        {
                            const float fLead(MsToSec(MIN(1200u, pControl->GetAdjustedActionTime() +
                                pAbilityProfile->uiPrimaryImpactDelay)));
                            v2Aim += pTarget->GetVelocity().xy() * fLead;
                            const CVec2f v2Offset(v2Aim - v2Position);
                            if (v2Offset.LengthSq() > SQR(pControl->GetRange()))
                                v2Aim = v2Position + Normalize(v2Offset) * pControl->GetRange();
                            if (pAbilityProfile->ePrimaryMode == ELocalHeroCoreMode::Approach)
                                v2Aim -= Normalize(v2Aim - v2Position) * 145.0f;
                        }
                        else if (pControl->GetActionType() != TOOL_ACTION_FACING)
                            v2Aim = v2Position;
                    }
                    else if (pAbilityProfile->iFollowUpSlot >= 0)
                    {
                        IEntityAbility *pFollowUp(pHero->GetAbility(pAbilityProfile->iFollowUpSlot));
                        if (pFollowUp != nullptr && pFollowUp->GetLevel() > 0 && pFollowUp->CanActivate() &&
                            (!pAbilityProfile->bFollowUpDisables ||
                                (!pTarget->IsStunned() && !pTarget->IsImmobilized() && !pTarget->IsPerplexed())) &&
                            pFollowUp->IsValidTarget(pTarget) && fDistanceSq <= SQR(pFollowUp->GetRange()))
                        {
                            // Cull's health thresholds come from Ability_Legionnaire4.
                            const int aiExecuteHealth[] = { 300, 450, 625 };
                            const float fControlMana(pControl != nullptr && pControl->GetLevel() > 0 ?
                                pControl->GetCurrentManaCost() : 0.0f);
                            const bool bUseFollowUp(pAbilityProfile->sFollowUpDebuff == nullptr ?
                                pTarget->GetHealth() < aiExecuteHealth[pFollowUp->GetLevel() - 1] :
                                !pTarget->HasState(EntityRegistry.LookupID(pAbilityProfile->sFollowUpDebuff)) &&
                                pHero->GetMana() >= pFollowUp->GetCurrentManaCost() + fControlMana);
                            if (bUseFollowUp)
                            {
                                iSlot = pAbilityProfile->iFollowUpSlot;
                                uiTarget = pTarget->GetIndex();
                            }
                        }
                    }
                }
                else if (bPestilence && pTarget->IsCreep() &&
                    LocalHeroBotTowerSafe(pHero, v2Position, true) &&
                    CanClearCenteredWave(pHero, pControl, lUnits, 2,
                        pControl != nullptr ? pControl->GetCurrentManaCost() : 0.0f))
                {
                    iSlot = iPrimarySlot;
                    v2Aim = v2Position;
                }
                else if (pRecruitProfile != nullptr && pTarget->IsCreep() && !bHasPrimaryPet &&
                    bot.uiThreatEnemies == 0 && pTarget->GetHealthPercent() >= 0.65f &&
                    LocalHeroBotTowerSafe(pHero, v2Position, true))
                {
                    IEntityAbility *pRecruit(pHero->GetAbility(iRecruitSlot));
                    const float fControlMana(pControl != nullptr && pControl->GetLevel() > 0 ?
                        pControl->GetCurrentManaCost() : 0.0f);
                    const float fReserve(MAX(fControlMana, pHero->GetMaxMana() * 0.25f));
                    if (pRecruit != nullptr && pRecruit->GetLevel() > 0 && pRecruit->CanActivate() &&
                        pHero->GetMana() >= pRecruit->GetCurrentManaCost() + fReserve &&
                        DistanceSq(v2Position, v2Aim) <= SQR(pRecruit->GetRange()) && pRecruit->IsValidTarget(pTarget) &&
                        LocalHeroBotTowerSafe(pHero, v2Aim, false))
                    {
                        iSlot = iRecruitSlot;
                        uiTarget = pTarget->GetIndex();
                    }
                }
                else if (pWaveProfile != nullptr && pTarget->IsCreep() && bot.uiThreatEnemies == 0 &&
                    LocalHeroBotTowerSafe(pHero, v2Position, true))
                {
                    IEntityAbility *pWave(pHero->GetAbility(iWaveSlot));
                    const float fControlMana(pControl != nullptr && pControl->GetLevel() > 0 ?
                        pControl->GetCurrentManaCost() : 0.0f);
                    const float fManaReserve(MAX(MAX(20.0f, fControlMana),
                        pHero->GetMaxMana() * pWaveProfile->fManaReservePercent));
                    if (pWave != nullptr && pWave->GetLevel() > 0 && pWave->CanActivate() &&
                        pHero->GetMana() >= pWave->GetCurrentManaCost() + fManaReserve)
                    {
                        switch (pWaveProfile->eAim)
                        {
                        case ELocalHeroWaveAim::Centered:
                            if (CanClearCenteredWave(pHero, pWave, lUnits, pWaveProfile->uiMinimumCreeps,
                                fManaReserve, pWaveProfile->fCreepHealthLimit))
                            {
                                iSlot = iWaveSlot;
                                v2Aim = v2Position;
                            }
                            break;
                        case ELocalHeroWaveAim::Linear:
                            if (AimLinearWave(pHero, pWave, lUnits, v2Aim))
                                iSlot = iWaveSlot;
                            break;
                        case ELocalHeroWaveAim::Area:
                            if (AimDelayedAreaWave(pHero, pWave, lUnits, *pWaveProfile, v2Aim))
                                iSlot = iWaveSlot;
                            break;
                        }
                    }
                }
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
                // Pyromancer's targeted burst is handled above.
                const int aiCastSlots[] = { 1, 0 };
                for (int iCastSlot : aiCastSlots)
                {
                    IEntityAbility *pAbility(pHero->GetAbility(iCastSlot));
                    if (pAbility == nullptr || pAbility->GetLevel() == 0 || !pAbility->CanActivate() ||
                        (iCastSlot == 1 && !CanPyromancerStun(pAbility, pTarget)) ||
                        pHero->GetMana() < pAbility->GetCurrentManaCost() + fManaFloor +
                            (iCastSlot == 1 ? 0.0f : fStunCost) ||
                        DistanceSq(v2Position, v2Aim) > SQR(pAbility->GetRange()))
                        continue;
                    iSlot = iCastSlot;
                    break;
                }
            }
            else if (pTarget->IsCreep() && bot.uiThreatEnemies == 0 &&
                LocalHeroBotTowerSafe(pHero, v2Position, true))
            {
                IEntityAbility *pWave(pHero->GetAbility(0));
                if (pWave != nullptr && pWave->GetLevel() > 0 && pWave->CanActivate() &&
                    pHero->GetMana() >= pWave->GetCurrentManaCost() + fStunCost + fManaFloor &&
                    AimLinearWave(pHero, pWave, lUnits, v2Aim))
                    iSlot = 0;
            }
            if (iSlot == iPrimarySlot && pAbilityProfile != nullptr && pAbilityProfile->bPrimaryMovesCaster)
            {
                // Movement casts must pass the tower check for the complete
                // route and landing point, even if the endpoint has creep cover.
                CVec2f v2Landing(v2Aim);
                if (pTarget != nullptr && pControl->GetActionType() == TOOL_ACTION_TARGET_ENTITY)
                {
                    const float fLead(MsToSec(MIN(1500u, pControl->GetAdjustedActionTime() +
                        pAbilityProfile->uiPrimaryImpactDelay)));
                    v2Landing += pTarget->GetVelocity().xy() * fLead;
                }
                bool bUnsafeApproach(false);
                LocalHeroBotSafeAdvance(pHero, v2Landing, bUnsafeApproach, true, bot);
                if (bUnsafeApproach || !LocalHeroBotTowerSafe(pHero, v2Landing, true, pAbilityProfile->fPrimaryLandingClearance))
                    iSlot = -1;
            }
            if (iSlot == -1 && (bPreferBuff || CanUseAttackBuff()))
            {
                iSlot = 3;
                v2Aim = v2Position;
                uiTarget = pHero->GetIndex();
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
                bot.bWalkOrder = false;
                // Leave a moving escape time to land before issuing the follow-up walk.
                uint uiLock(MAX(1250u, pAbility->GetAdjustedCastTime() + 150));
                if (bEscapeAbility && bMovementEscape) uiLock = MAX(650u, pAbility->GetAdjustedCastTime() + 100);
                else if (bPeel || bEscapeAbility) uiLock = pAbility->GetAdjustedActionTime() + 200;
                bot.uiActionLockUntil = GetGameTime() + uiLock;
                bot.uiTargetUID = INVALID_INDEX;
                if (bEscapeAbility)
                {
                    bot.v2LastGoal = v2Position;
                    if (bMovementEscape)
                        Console << _T("LocalBotDanger: client=") << it->first << _T(" mobility_escape time=") << GetGameTime()
                            << _T(" origin=") << v2Position << _T(" landing=") << v2Aim << newl;
                }
                ++bot.uiCasts;
                if (sv_localHeroBotSpellTrace && pCoverShot != nullptr)
                    Console << _T("LocalBotCoverShot: client=") << it->first << _T(" ability=")
                        << pAbility->GetTypeName() << _T(" reason=cover match=") << GetMatchTime()
                        << _T(" target=") << pCoverShot->GetTypeName() << newl;
                if (sv_localHeroBotSpellTrace && (sUltimate != nullptr || rescue.pAlly != nullptr))
                {
                    IUnitEntity *pSubject(rescue.pAlly != nullptr ? rescue.pAlly : pTarget);
                    Console << (iSlot == 3 ? _T("LocalBotUltimate: client=") : _T("LocalBotRescue: client="))
                        << it->first << _T(" ability=") << pAbility->GetTypeName()
                        << _T(" reason=") << (sUltimate != nullptr ? sUltimate : _T("rescue"))
                        << _T(" match=") << GetMatchTime() << _T(" target=") << pSubject->GetTypeName()
                        << _T(" hp=") << pSubject->GetHealth() << _T(" mana=") << pHero->GetMana() << newl;
                }
                if (bPreplantMine)
                    Console << _T("LocalBotTactics: client=") << it->first << _T(" mine_preplant time=")
                        << GetGameTime() << _T(" position=") << v2Aim << newl;
                if (bPeel)
                    Console << _T("LocalBotDanger: client=") << it->first << _T(" defensive_stun") << newl;
                bCasting = true;
            }
        }

        if (!bCasting && !pHero->GetBrain().IsCurrentBehaviorChanneling())
        {
            const uint uiNow(GetGameTime());
            IBehavior *pBehavior(pHero->GetBrain().GetCurrentBehavior());
            const bool bMoving(pBehavior != nullptr && pBehavior->GetType() == EBT_MOVE);
            // A clipped approach can end under the hero. Wait for cover or a new
            // combat target instead of continually ordering a zero-length walk.
            if (bClipped && bot.uiMode == BOT_EVADE && !pHero->IsAttacking() &&
                DistanceSq(v2Position, v2Goal) <= SQR(55.0f))
                bHoldLane = true;
            const bool bWalk(pHero->GetIsMobile() && pTarget == nullptr && !bHoldLane && !pHero->IsAttacking() &&
                !pHero->IsStunned() && !pHero->IsImmobilized());
            const bool bFar(bWalk && DistanceSq(v2Position, v2Goal) > SQR(180.0f));
            const bool bTrack(bFar && bot.bWalkOrder && bMoving && uiOldMode == bot.uiMode &&
                DistanceSq(bot.v2LastGoal, v2Goal) < SQR(128.0f) &&
                DistanceSq(v2Position, pBehavior->GetGoal()) > SQR(150.0f));
            if (!bTrack || bot.uiMoveSample == INVALID_TIME || uiNow - bot.uiMoveSample > 500 ||
                DistanceSq(bot.v2MoveAnchor, v2Position) > SQR(48.0f))
            {
                bot.v2MoveAnchor = v2Position;
                bot.uiMoveSince = uiNow;
            }
            bot.uiMoveSample = bTrack ? uiNow : INVALID_TIME;
            const bool bStalled(bTrack && uiNow - bot.uiMoveSince >= 3000 && uiNow >= bot.uiNextSidestep);
            if (bStalled || (bClipped && bot.uiMode == BOT_EVADE && uiNow >= bot.uiNextMoveLog))
            {
                CASMoving *pMove(static_cast<CASMoving *>(pHero->GetBrain().GetActionState(ASID_MOVING)));
                Console << _T("LocalBotWalk: client=") << it->first << _T(" match=") << GetMatchTime()
                    << _T(" pos=") << v2Position << _T(" raw=") << v2RawGoal << _T(" goal=") << v2Goal
                    << _T(" tower=") << v2ClipTower << _T(" move=") << bMoving
                    << _T(" path=") << (bMoving && pBehavior->GetPath() != INVALID_POOL_HANDLE)
                    << _T(" blocked=") << (pMove != nullptr && pMove->IsBlocked())
                    << _T(" stalled=") << bStalled << newl;
                bot.uiNextMoveLog = uiNow + 2500;
            }
            // Never count a clipped stop, attack windup or disabled unit as a failed walk.
            if (bStalled)
            {
                bot.uiNextSidestep = uiNow + 6000;
                bot.uiMoveSample = INVALID_TIME;
                bot.uiLastOrder = INVALID_TIME; // Replan even if all offsets fail.
                const CVec2f v2Forward(Normalize(v2Goal - v2Position));
                const CVec2f v2Side(-v2Forward.y, v2Forward.x);
                bot.bStepLeft = !bot.bStepLeft;
                const CVec2f v2Lateral(v2Side * (bot.bStepLeft ? 1.0f : -1.0f));
                // Try both flanks, then back out of a concave obstacle. Check the
                // swept hull as a valid path alone can still hit a cliff.
                const CVec2f offsets[] = {
                    v2Lateral * 260.0f, v2Lateral * -260.0f,
                    (v2Lateral - v2Forward) * 180.0f, (v2Lateral + v2Forward) * -180.0f,
                    v2Forward * -220.0f, v2Lateral * 128.0f, v2Lateral * -128.0f, v2Forward * -128.0f
                };
                for (const CVec2f &v2Offset : offsets)
                {
                    const CVec2f v2Step(v2Position + v2Offset);
                    if (!IsInBounds(v2Step.x, v2Step.y)) continue;
                    STraceInfo trace;
                    TraceBox(trace, pHero->GetPosition(), GetTerrainPosition(v2Step),
                        pHero->GetBounds(), TRACE_UNIT_MOVEMENT, pHero->GetWorldIndex());
                    if (trace.bStartedInSurface || trace.fFraction < 0.99f) continue;
                    bool bUnsafe(false);
                    LocalHeroBotSafeAdvance(pHero, v2Step, bUnsafe, true, bot);
                    if (bUnsafe) continue;
                    const PoolHandle hPath(FindPath(v2Position, pHero->GetBounds().GetDim(X) * 0.5f,
                        NAVIGATION_TREE | NAVIGATION_CLIFF | NAVIGATION_BUILDING, v2Step, 0.0f));
                    if (hPath == INVALID_POOL_HANDLE) continue;
                    CPath *pPath(AccessPath(hPath));
                    const bool bReachable(pPath != nullptr && pPath->Exists() && pPath->GetLength() < 380.0f &&
                        DistanceSq(pPath->GetGoal(), v2Step) < SQR(48.0f));
                    FreePath(hPath);
                    if (!bReachable) continue;
                    v2Goal = v2Step;
                    bot.uiSidestepUntil = uiNow + 1250;
                    Console << _T("LocalBotStep: client=") << it->first << _T(" goal=") << v2Goal << newl;
                    break;
                }
            }
            else if (bFar && uiNow < bot.uiSidestepUntil && uiOldMode == bot.uiMode && bot.bWalkOrder &&
                !bot.bThreatRetreating && DistanceSq(v2Position, bot.v2LastGoal) > SQR(60.0f))
                v2Goal = bot.v2LastGoal;
            else
                bot.uiSidestepUntil = 0;

            bool bChanged(bot.uiMode != uiOldMode || bot.uiLastOrder == INVALID_TIME ||
                (bot.uiMode == BOT_EVADE && pTarget == nullptr && bot.bWalkOrder == bHoldLane));
            if (pTarget != nullptr)
                bChanged = bChanged || pTarget->GetUniqueID() != bot.uiTargetUID ||
                    (pHero->IsIdle() && GetGameTime() - bot.uiLastOrder > 1500);
            else
                bChanged = bChanged || DistanceSq(v2Goal, bot.v2LastGoal) > SQR(128.0f) ||
                    (pHero->IsIdle() && GetGameTime() - bot.uiLastOrder > 1500 && DistanceSq(v2Position, v2Goal) > SQR(180.0f));
            // Use the short creep-cover window without interrupting an attack in progress.
            const bool bJoinSiege(iSiegeAlly >= 0 && pTarget != nullptr && !pHero->IsAttacking() &&
                pTarget->GetUniqueID() != bot.uiTargetUID && uiOldMode == BOT_EVADE);
            const bool bClearSiege(pDefendedTower != nullptr && pTarget != nullptr && !pHero->IsAttacking() &&
                (pTarget->GetTypeName() == _T("Creep_LegionSiege") || pTarget->GetTypeName() == _T("Creep_HellbourneSiege")));
            if (bChanged && (bClearSiege || bJoinSiege || bSupportApproach ||
                bot.uiLastOrder == INVALID_TIME || GetGameTime() - bot.uiLastOrder >= 1250 ||
                bot.uiMode == BOT_RETREAT || bot.uiMode == BOT_HEAL || bot.uiMode == BOT_EVADE || bot.uiMode == BOT_THREAT))
            {
                SUnitCommand cmd(pTarget != nullptr ? UNITCMD_ATTACK : bHoldLane ? UNITCMD_HOLD : UNITCMD_MOVE);
                cmd.iClientNumber = it->first;
                cmd.uiIndex = pTarget != nullptr ? pTarget->GetIndex() : INVALID_INDEX;
                bot.bWalkOrder = pTarget == nullptr && !bHoldLane;
                cmd.v2Dest = v2Goal;
                pHero->PlayerCommand(cmd);
                if (bot.uiPushLane != 0 && bot.uiMode == BOT_ADVANCE && pBaseAction == nullptr && !bHoldLane)
                    Console << _T("LocalBotRegroup: client=") << it->first << _T(" lane=") << bot.uiPushLane
                        << _T(" match=") << GetMatchTime() << _T(" pos=") << v2Position << _T(" goal=") << v2Goal << newl;
                if (pBaseAction != nullptr)
                    Console << _T("LocalBotBase: client=") << it->first << _T(" match=") << GetMatchTime()
                        << _T(" action=") << pBaseAction << _T(" pos=") << v2Position << newl;
                if (pDefendedTower != nullptr && pTarget->GetUniqueID() != bot.uiTargetUID)
                {
                    bot.uiPendingDefenseUID = pTarget->GetUniqueID();
                    Console << _T("LocalBotTeamDefense: client=") << it->first
                        << _T(" tower=") << pDefendedTower->GetIndex() << _T(" creep=") << pTarget->GetTypeName()
                        << _T(" target=") << pTarget->GetIndex() << _T(" pos=") << pTarget->GetPosition().xy()
                        << _T(" time=") << GetGameTime() << _T(" match=") << GetMatchTime() << newl;
                }
                if (iSiegeAlly >= 0 && pTarget != nullptr)
                {
                    if (bot.uiTeamSiegeTowerUID != pTarget->GetUniqueID())
                        Console << _T("LocalBotTeamSiege: event=join client=") << it->first
                            << _T(" ally=") << iSiegeAlly << _T(" tower=") << pTarget->GetIndex()
                            << _T(" time=") << GetGameTime() << _T(" post_fight=")
                            << (bot.uiLastTeamContact != INVALID_TIME && GetGameTime() - bot.uiLastTeamContact <= 20000)
                            << newl;
                    bot.uiTeamSiegeTowerUID = pTarget->GetUniqueID();
                }
                else if (pTarget == nullptr || bot.uiTeamSiegeTowerUID != pTarget->GetUniqueID())
                    bot.uiTeamSiegeTowerUID = INVALID_INDEX;
                if (pTarget != nullptr && pTarget == pTeamFocus)
                {
                    const bool bFollowUp(pTarget->IsStunned() || pTarget->IsImmobilized() ||
                        DistanceSq(v2Position, pTarget->GetPosition().xy()) > SQR(pHero->GetAttackRange() + 75.0f));
                    Console << _T("LocalBotTeamFight: event=focus client=") << it->first
                        << _T(" ally=") << iFocusAlly << _T(" target=") << pTarget->GetOwnerClientNumber()
                        << _T(" follow=") << bFollowUp << _T(" time=") << GetGameTime() << newl;
                }
                if (bot.uiMode == BOT_TEAM_WITHDRAW)
                    Console << _T("LocalBotTeamFight: event=withdraw client=") << it->first
                        << _T(" ally=") << bot.iTeamWithdrawAlly << _T(" time=") << GetGameTime()
                        << _T(" origin=") << v2Position << _T(" goal=") << v2Goal << newl;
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
        const IUnitEntity *pCombatTarget(pHero != nullptr ? GetUnitEntity(pHero->GetCurrentAttackBehaviorTarget()) : nullptr);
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
            << _T(" stash_access=") << (pHero != nullptr && pHero->GetStashAccess())
            << _T(" lane=") << GetLocalHeroBotLane(pPlayer)
            << _T(" combat_target=") << (pCombatTarget != nullptr && pCombatTarget->IsHero() ? pCombatTarget->GetOwnerClientNumber() : -1)
            << _T(" tower_target=") << (pCombatTarget != nullptr && pCombatTarget->IsTower() ? pCombatTarget->GetIndex() : INVALID_INDEX)
            << _T(" creep_target=") << (pCombatTarget != nullptr && pCombatTarget->IsCreep() ? pCombatTarget->GetIndex() : INVALID_INDEX)
            << newl;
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
            const SLocalHeroAbilityProfile *pTestProfile(FindLocalHeroAbilityProfile(pHero->GetTypeName()));
            const SLocalHeroRecruitProfile *pTestRecruit(FindLocalHeroRecruitProfile(pHero->GetTypeName()));
            const SLocalHeroEscapeProfile *pTestEscapeProfile(FindLocalHeroEscapeProfile(pHero->GetTypeName()));
            const ushort unPrimaryState(pTestProfile != nullptr && pTestProfile->sPrimaryState != nullptr ?
                EntityRegistry.LookupID(pTestProfile->sPrimaryState) : INVALID_ENT_TYPE);
            const ushort unAttackBuffState(pTestProfile != nullptr && pTestProfile->sAttackBuffState != nullptr ?
                EntityRegistry.LookupID(pTestProfile->sAttackBuffState) : INVALID_ENT_TYPE);
            const ushort unEscapeState(pTestEscapeProfile != nullptr && pTestEscapeProfile->sState != nullptr ?
                EntityRegistry.LookupID(pTestEscapeProfile->sState) : INVALID_ENT_TYPE);
            const ushort unFollowUpState(pTestProfile != nullptr && pTestProfile->sFollowUpDebuff != nullptr ?
                EntityRegistry.LookupID(pTestProfile->sFollowUpDebuff) : INVALID_ENT_TYPE);
            uint uiPrimaryPets(0), uiPetsAttacking(0);
            const TCHAR *sPetType(pTestRecruit != nullptr ? pTestRecruit->sPetType :
                pTestProfile != nullptr ? pTestProfile->sPrimaryPet : nullptr);
            if (pTestTarget != nullptr && (sPetType != nullptr || pTestRecruit != nullptr))
            {
                for (uint uiUID : pPlayer->GetPets())
                {
                    IUnitEntity *pPet(GetLocalBotPet(uiUID, sPetType));
                    if (pPet == nullptr) continue;
                    ++uiPrimaryPets;
                    if (pPet->GetCurrentAttackBehaviorTarget() == pTestTarget->GetIndex()) ++uiPetsAttacking;
                }
            }
            if (pTestTarget != nullptr)
                Console << _T("LocalBotItemProbe: client=") << it->first << _T(" time=") << GetGameTime()
                    << _T(" pos=") << pHero->GetPosition() << _T(" mana=") << pHero->GetMana()
                    << _T(" max_mana=") << pHero->GetMaxMana() << _T(" health=") << pHero->GetHealth()
                    << _T(" max_health=") << pHero->GetMaxHealth() << _T(" target=") << pTestTarget->GetIndex()
                    << _T(" disarmed=") << pHero->IsDisarmed()
                    << _T(" self_primary_state=") << (unPrimaryState != INVALID_ENT_TYPE && pHero->HasState(unPrimaryState))
                    << _T(" self_attack_buff=") << (unAttackBuffState != INVALID_ENT_TYPE && pHero->HasState(unAttackBuffState))
                    << _T(" self_escape_state=") << (unEscapeState != INVALID_ENT_TYPE && pHero->HasState(unEscapeState))
                    << _T(" self_stealth=") << pHero->IsStealth()
                    << _T(" target_sees_hero=") << pTestTarget->CanSee(pHero)
                    << _T(" target_primary_state=") << (unPrimaryState != INVALID_ENT_TYPE && pTestTarget->HasState(unPrimaryState))
                    << _T(" target_attack_order=") << pTestTarget->GetCurrentAttackBehaviorTarget()
                    << _T(" target_follow_up_state=") << (unFollowUpState != INVALID_ENT_TYPE && pTestTarget->HasState(unFollowUpState))
                    << _T(" primary_pets=") << uiPrimaryPets << _T(" pets_attacking=") << uiPetsAttacking
                    << _T(" target_pos=") << pTestTarget->GetPosition() << _T(" visible=") << pHero->CanSee(pTestTarget)
                    << _T(" distance=") << Distance(pHero->GetPosition().xy(), pTestTarget->GetPosition().xy())
                    << _T(" target_hex=") << pTestTarget->HasState(EntityRegistry.LookupID(_T("State_Item4K")))
                    << _T(" target_silenced=") << pTestTarget->IsSilenced()
                    << _T(" target_stunned=") << (pTestTarget->IsStunned() ||
                        pTestTarget->HasState(EntityRegistry.LookupID(_T("State_Stunned"))))
                    << _T(" target_immobilized=") << pTestTarget->IsImmobilized()
                    << _T(" target_taunted=") << pTestTarget->HasState(EntityRegistry.LookupID(_T("State_Legionnaire_Ability1_Enemy")))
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
            const IUnitEntity *pOrderedTarget(GetUnitFromUniqueID(bot.uiTargetUID));
            const uint uiTowerAttackTarget(pTestTower != nullptr ?
                pTestTower->GetBrain().GetCurrentAttackStateTarget() : INVALID_INDEX);
            Console << _T("LocalBotDangerProbe: client=") << it->first << _T(" time=") << GetGameTime()
                << _T(" attack_target=") << pHero->GetCurrentAttackBehaviorTarget()
                << _T(" order_target=") << (pOrderedTarget != nullptr ? pOrderedTarget->GetIndex() : INVALID_INDEX)
                << _T(" chase_target=") << bot.uiChaseTargetUID
                << _T(" chase_age=") << (bot.uiChaseStart != INVALID_TIME ? GetGameTime() - bot.uiChaseStart : 0)
                << _T(" hold_remaining=") << (bot.uiThreatHoldUntil > GetGameTime() ? bot.uiThreatHoldUntil - GetGameTime() : 0)
                << _T(" ranged_guard_remaining=") << (bot.uiLaneReentryUntil > GetGameTime() ?
                    bot.uiLaneReentryUntil - GetGameTime() : 0)
                << _T(" tower=") << (pTestTower != nullptr ? pTestTower->GetIndex() : INVALID_INDEX)
                << _T(" tower_target=") << (uiTowerAttackTarget != INVALID_INDEX ? uiTowerAttackTarget :
                    pTestTower != nullptr ? pTestTower->GetCurrentAttackBehaviorTarget() : INVALID_INDEX)
                << _T(" tower_distance=") << (pTestTower != nullptr ? Distance(pHero->GetPosition().xy(), pTestTower->GetPosition().xy()) : 0.0f)
                << _T(" tower_range=") << (pTestTower != nullptr ? pTestTower->GetAttackRange() : 0.0f)
                << _T(" tower_visible=") << (pTestTower != nullptr && pHero->CanSee(pTestTower))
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
            if (sv_localHeroBot && IsLocalFiveVsFiveBotGame())
            {
                if (pPlayer->GetTeam() != TEAM_1 && pPlayer->GetTeam() != TEAM_2)
                    return;
                for (uint uiTeam(TEAM_1); uiTeam <= TEAM_2; ++uiTeam)
                {
                    CTeamInfo *pTeam(GetTeam(uiTeam));
                    if (pTeam == nullptr)
                        return;
                    for (uint uiSlot(0); uiSlot < 5; ++uiSlot)
                    {
                        const ivector &vClients(pTeam->GetClientList());
                        if (uiSlot < vClients.size() && vClients[uiSlot] >= 0)
                            continue;
                        if (!AddLocalHeroBot(uiTeam, LocalLineupHero(uiTeam, uiSlot)))
                            return;
                    }
                    if (!pTeam->IsFull())
                        return;
                }
            }
            if (GetPhaseEndTime() == INVALID_TIME)
                RequestStartGame(-1);
            return;
        }
        if (GetGamePhase() == GAME_PHASE_HERO_SELECT)
        {
            if (!pPlayer->HasSelectedHero())
            {
                const tstring sPlayerHero(!sHero.empty() ? sHero : IsLocalFiveVsFiveBotGame() ?
                    LocalLineupHero(pPlayer->GetTeam(), 0) :
                    (UseHammerstormOpponent() ? _T("Hero_Pyromancer") : _T("Hero_Hammerstorm")));
                const ushort unHero(EntityRegistry.LookupID(sPlayerHero));
                if (sv_localHeroBotTests && !sHero.empty() && m_pHostServer->GetPractice() &&
                    GetGameMode() == GAME_MODE_NORMAL && pPlayer->HasFlags(PLAYER_FLAG_CAN_PICK) &&
                    GetHeroStatus(unHero) == HERO_LIST_UNKNOWN)
                {
                    // Test a bundled hero disabled in the regular draft without changing the public pool.
                    const CHeroDefinition *pDefinition(EntityRegistry.GetDefinition<CHeroDefinition>(unHero));
                    if (pDefinition != nullptr && pDefinition->GetTeam().compare(0, 4, _T("dis_")) == 0)
                        m_vHeroLists[0].push_back(HeroListEntry(unHero, HERO_LIST_AVAILABLE_ALL));
                }
                SelectHero(it->first, unHero, false, false);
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
