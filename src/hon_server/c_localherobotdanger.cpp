// Shared native threat policy, adapted from honteam Community 566be1a8:
// behaviorLib.lua RetreatFromThreat/PositionSelfBackUp and core.lua tower logic.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "c_localherobotprofile.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_entityability.h"
#include "../hon_shared/i_projectile.h"
#include "../k2/c_path.h"
#include "../k2/s_traceinfo.h"

namespace
{
bool Defense(IUnitEntity *pUnit)
{
    // Includes the fountain attacker, whose definition isn't marked as a tower.
    return pUnit->IsBuilding() && pUnit->GetCanAttack() && pUnit->GetAttackRange() > 0.0f;
}

bool Attacking(IUnitEntity *pUnit, uint uiTarget)
{
    return pUnit->GetCurrentAttackBehaviorTarget() == uiTarget ||
        pUnit->GetBrain().GetCurrentAttackStateTarget() == uiTarget;
}

IUnitEntity *TowerFocus(IUnitEntity *pTower)
{
    const uint uiActiveTarget(pTower->GetBrain().GetCurrentAttackStateTarget());
    return Game.GetUnitEntity(uiActiveTarget != INVALID_INDEX ? uiActiveTarget : pTower->GetCurrentAttackBehaviorTarget());
}

float Strength(IUnitEntity *pUnit, uint uiMyLevel)
{
    const float fLevel(6.0f + CLAMP(float(pUnit->GetLevel()) - float(uiMyLevel), -4.0f, 4.0f));
    return fLevel * (0.35f + 0.65f * pUnit->GetHealthPercent()) *
        (0.85f + 0.15f * pUnit->GetManaPercent());
}

float RetreatCampPenalty(IUnitEntity *pCamp, const CVec2f &v2Position, const CVec2f &v2Goal)
{
    const CVec2f v2Camp(pCamp->GetPosition().xy());
    const float fAvoidRange(MAX(480.0f, pCamp->GetAggroRange() +
        pCamp->GetBounds().GetDim(X) * DIAG + 150.0f));
    const CVec2f v2Step(v2Goal - v2Position);
    const float fProjection(CLAMP(DotProduct(v2Camp - v2Position, v2Step) / MAX(1.0f, v2Step.LengthSq()), 0.0f, 1.0f));
    const float fRouteDistance(Distance(v2Position + v2Step * fProjection, v2Camp));
    return MAX(0.0f, fAvoidRange - fRouteDistance) * 3.0f +
        MAX(0.0f, fAvoidRange - Distance(v2Goal, v2Camp)) * 6.0f;
}
}

bool CGameServer::LocalHeroBotTowerCovered(IHeroEntity *pHero, IUnitEntity *pTower, const CVec2f &v2Position)
{
    if (!pTower->IsTower() || Attacking(pTower, pHero->GetIndex())) return false;
    uint uiCover(0);
    const float fMyDistance(Distance(v2Position, pTower->GetPosition().xy()));
    const CAttackType *pAttackType(GetAttackType(pHero->GetAttackType()));
    const IUnitEntity *pFocusedCreep(TowerFocus(pTower));
    const bool bCanStandAlongside(pAttackType != nullptr && pAttackType->GetName() == _T("melee") &&
        pFocusedCreep != nullptr && pFocusedCreep->IsCreep() && pFocusedCreep->GetTeam() == pHero->GetTeam() &&
        pFocusedCreep->GetStatus() == ENTITY_STATUS_ACTIVE && pFocusedCreep->GetHealthPercent() >= 0.35f &&
        DistanceSq(pFocusedCreep->GetPosition().xy(), pTower->GetPosition().xy()) < SQR(pTower->GetAttackRange()));
    const UnitList &lUnits(GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
    {
        IUnitEntity *pAlly(*it);
        if (!pAlly->IsCreep() || pAlly->GetTeam() != pHero->GetTeam() ||
            pAlly->GetStatus() != ENTITY_STATUS_ACTIVE || pAlly->GetHealthPercent() < 0.35f) continue;
        const float fDistance(Distance(pAlly->GetPosition().xy(), pTower->GetPosition().xy()));
        // Melee heroes can stand alongside a healthy wave when a creep already
        // has tower focus. The usual spacing still applies at other times.
        if (fDistance < pTower->GetAttackRange() && (fDistance + 100.0f < fMyDistance ||
            (bCanStandAlongside && fDistance <= fMyDistance + 100.0f)))
        {
            ++uiCover;
            if (uiCover >= 2) return true;
        }
    }
    return false;
}

IUnitEntity *CGameServer::FindLocalHeroBotTowerSupport(IHeroEntity *pHero, IUnitEntity *pTower,
    IEntityAbility *pAbility, const TCHAR *sShieldState)
{
    if (pAbility == nullptr || pAbility->GetLevel() == 0 || !pAbility->CanActivate()) return nullptr;
    const float fCost(pAbility->GetCurrentManaCost());
    if (pHero->GetMana() < fCost + MAX(fCost, pHero->GetMaxMana() * 0.25f)) return nullptr;

    IUnitEntity *pCreep(TowerFocus(pTower));
    if (pCreep == nullptr || !pCreep->IsCreep() || pCreep->GetTeam() != pHero->GetTeam() ||
        pCreep->GetStatus() != ENTITY_STATUS_ACTIVE || !pAbility->IsValidTarget(pCreep) ||
        DistanceSq(pHero->GetPosition().xy(), pCreep->GetPosition().xy()) > SQR(pAbility->GetRange())) return nullptr;

    // Cast early enough to preserve the creep before its health stops counting as cover.
    const float fHealth(pCreep->GetHealthPercent());
    if (fHealth < 0.35f || fHealth > (sShieldState == nullptr ? 0.65f : 0.80f) ||
        (sShieldState != nullptr && pCreep->HasState(EntityRegistry.LookupID(sShieldState)))) return nullptr;
    return pCreep;
}

IUnitEntity *CGameServer::FindLocalHeroBotPetTowerThreat(IUnitEntity *pPet)
{
    for (IUnitEntity *pTower : GetUnitList())
    {
        if (pTower->IsTower() && pTower->GetStatus() == ENTITY_STATUS_ACTIVE && pPet->IsEnemy(pTower) &&
            DistanceSq(pPet->GetPosition().xy(), pTower->GetPosition().xy()) < SQR(pTower->GetAttackRange() + 180.0f) &&
            Attacking(pTower, pPet->GetIndex()))
            return pTower;
    }
    return nullptr;
}

bool CGameServer::LocalHeroBotCanLand(IHeroEntity *pHero, const CVec2f &v2Land)
{
    if (!IsInBounds(v2Land.x, v2Land.y)) return false;
    CVec3f v3Land(GetTerrainPosition(v2Land));
    v3Land.z += 1.0f;
    STraceInfo trace;
    TraceBox(trace, v3Land, v3Land + CVec3f(0.0f, 0.0f, CONTACT_EPSILON * 1.25f),
        pHero->GetBounds(), TRACE_UNIT_MOVEMENT, pHero->GetWorldIndex());
    return !trace.bStartedInSurface;
}

bool CGameServer::FindLocalHeroBotEscapeLanding(IHeroEntity *pHero, IEntityAbility *pAbility, IUnitEntity *pEnemy,
    const CVec2f &v2Goal, const CVec2f &v2Home, const SLocalHeroBot &bot, CVec2f &v2Land)
{
    const CVec2f v2Position(pHero->GetPosition().xy());
    const CVec2f v2Enemy(pEnemy->GetPosition().xy());
    const float fRange(MIN(750.0f, MIN(pAbility->GetRange() - 16.0f, Distance(v2Position, v2Goal))));
    const float fMinimum(MAX(300.0f, pAbility->GetMinRange()));
    if (fRange < fMinimum) return false;

    const CVec2f v2Direction(Normalize(v2Goal - v2Position));
    const CVec2f v2TowardHome(Normalize(v2Home - v2Position));
    const CVec2f aDirections[] = { v2Direction, Normalize(v2Direction + v2TowardHome) };
    const float fHomeClearance(MAX(0.0f, Distance(v2Position, v2Home) - 180.0f));
    const float fEnemyClearance(Distance(v2Position, v2Enemy) + 180.0f);
    for (const CVec2f &v2Route : aDirections)
    {
        for (float fFraction : { 1.0f, 0.8f, 0.6f })
        {
            if (fRange * fFraction < fMinimum) break;
            const CVec2f v2Candidate(v2Position + v2Route * fRange * fFraction);
            if (DistanceSq(v2Candidate, v2Enemy) < SQR(fEnemyClearance) ||
                DistanceSq(v2Candidate, v2Home) > SQR(fHomeClearance) ||
                !LocalHeroBotCanLand(pHero, v2Candidate) || !LocalHeroBotTowerSafe(pHero, v2Candidate, true))
                continue;
            bool bAdjusted(false);
            LocalHeroBotSafeAdvance(pHero, v2Candidate, bAdjusted, true, bot);
            if (bAdjusted) continue;

            // A clear landing footprint can still be cut off from the route home.
            const float fExitDistance(MIN(325.0f, Distance(v2Candidate, v2Home)));
            const CVec2f v2Exit(v2Candidate + Normalize(v2Home - v2Candidate) * fExitDistance);
            const PoolHandle hPath(FindPath(v2Candidate, pHero->GetBounds().GetDim(X) * 0.5f,
                NAVIGATION_TREE | NAVIGATION_CLIFF | NAVIGATION_BUILDING, v2Exit, 0.0f));
            if (hPath == INVALID_POOL_HANDLE) continue;
            CPath *pPath(AccessPath(hPath));
            const bool bCanExit(pPath != nullptr && pPath->Exists() &&
                DistanceSq(pPath->GetGoal(), v2Exit) <= SQR(50.0f) && pPath->GetLength() <= fExitDistance * 1.6f);
            FreePath(hPath);
            if (!bCanExit) continue;
            v2Land = v2Candidate;
            return true;
        }
    }
    return false;
}

bool CGameServer::LocalHeroBotTowerSafe(IHeroEntity *pHero, const CVec2f &v2Position, bool bHeroAttack, float fExtraRange)
{
    const UnitList &lUnits(GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
    {
        IUnitEntity *pTower(*it);
        if (!Defense(pTower) || pTower->GetStatus() != ENTITY_STATUS_ACTIVE ||
            !pHero->IsEnemy(pTower) || !pHero->CanSee(pTower)) continue;
        if (DistanceSq(v2Position, pTower->GetPosition().xy()) < SQR(pTower->GetAttackRange() + 180.0f + fExtraRange) &&
            (bHeroAttack || !LocalHeroBotTowerCovered(pHero, pTower, v2Position))) return false;
    }
    return true;
}

CVec2f CGameServer::LocalHeroBotSafeAdvance(IHeroEntity *pHero, const CVec2f &v2Goal, bool &bAdjusted,
    bool bHeroAttack, const SLocalHeroBot &bot, CVec2f *pClipTower)
{
    bAdjusted = false;
    const CVec2f v2Position(pHero->GetPosition().xy());
    const CVec2f v2Direction(Normalize(v2Goal - v2Position));
    float fLength(Distance(v2Goal, v2Position));
    const bool bHammerstorm(pHero->GetTypeName() == _T("Hero_Hammerstorm"));
    const UnitList &lUnits(GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
    {
        IUnitEntity *pTower(*it);
        if (!Defense(pTower) || pTower->GetStatus() != ENTITY_STATUS_ACTIVE ||
            !pHero->IsEnemy(pTower) || !pHero->CanSee(pTower)) continue;
        const CVec2f v2Offset(pTower->GetPosition().xy() - v2Position);
        const float fProjection(DotProduct(v2Offset, v2Direction));
        const CVec2f v2Closest(v2Position + v2Direction * CLAMP(fProjection, 0.0f, fLength));
        const float fRadius(pTower->GetAttackRange() + 180.0f);
        if (DistanceSq(v2Closest, pTower->GetPosition().xy()) >= SQR(fRadius)) continue;
        if (!bHeroAttack && LocalHeroBotTowerCovered(pHero, pTower, v2Closest))
        {
            // Enter with a durable creep tanking. Once inside, the ordinary
            // cover rule and immediate aggro checks decide when to leave.
            if (!bHammerstorm || v2Offset.LengthSq() < SQR(fRadius)) continue;
            IUnitEntity *pTank(TowerFocus(pTower));
            if (GetGameTime() >= bot.uiSiegeReenterTime && pTank != nullptr && pTank->IsCreep() &&
                pTank->GetTeam() == pHero->GetTeam() && pTank->GetStatus() == ENTITY_STATUS_ACTIVE &&
                pTank->GetHealthPercent() >= 0.55f &&
                DistanceSq(pTank->GetPosition().xy(), pTower->GetPosition().xy()) < SQR(pTower->GetAttackRange()))
                continue;
        }
        // Clip at the first intersection, even when both segment ends are safe.
        const float fPerpendicularSq(MAX(0.0f, DotProduct(v2Offset, v2Offset) - SQR(fProjection)));
        const float fEntry(fProjection - sqrt(MAX(0.0f, SQR(fRadius) - fPerpendicularSq)));
        if (pClipTower != nullptr && fEntry - 40.0f < fLength)
            *pClipTower = pTower->GetPosition().xy();
        fLength = MIN(fLength, MAX(0.0f, fEntry - 40.0f));
        bAdjusted = true;
    }
    return v2Position + v2Direction * fLength;
}

bool CGameServer::CanLocalHeroBotEngage(IHeroEntity *pHero, IUnitEntity *pTarget, const SLocalHeroBot &bot)
{
    if (pTarget == nullptr || pTarget->GetStatus() != ENTITY_STATUS_ACTIVE ||
        !pHero->CanSee(pTarget) || !pHero->ShouldTarget(pTarget)) return false;
    if (pTarget->IsHero() && (pTarget->IsIllusion() ||
        (pTarget->GetUniqueID() == bot.uiBlockedTargetUID && GetGameTime() < bot.uiBlockedTargetUntil))) return false;
    const CVec2f v2Position(pHero->GetPosition().xy());
    const CVec2f v2Target(pTarget->GetPosition().xy());
    // CBAttack includes both unit footprints when calculating its reach.
    // Keep a small approach margin without requiring a ranged hero to walk
    // deeper into a tower's range than an actual attack would.
    const float fReach(pHero->GetAttackRange() +
        (pHero->GetBounds().GetDim(X) + pTarget->GetBounds().GetDim(X)) * DIAG);
    const float fApproach(MAX(0.0f, Distance(v2Position, v2Target) - MAX(0.0f, fReach - 50.0f)));
    const CVec2f v2Stand(v2Position + Normalize(v2Target - v2Position) * fApproach);
    if (!LocalHeroBotTowerSafe(pHero, v2Stand, pTarget->IsHero()) ||
        (pTarget->IsHero() && (!LocalHeroBotTowerSafe(pHero, v2Position, true) ||
            (pHero->GetTypeName() == _T("Hero_Hammerstorm") && !LocalHeroBotTowerSafe(pHero, v2Target, true))))) return false;
    bool bAdjusted(false);
    LocalHeroBotSafeAdvance(pHero, v2Stand, bAdjusted, pTarget->IsHero(), bot);
    return !bAdjusted;
}

void CGameServer::UpdateLocalHeroBotDanger(IHeroEntity *pHero, const CVec2f &v2Home, SLocalHeroBot &bot)
{
    const uint uiNow(GetGameTime());
    const CVec2f v2Position(pHero->GetPosition().xy());
    const tstring &sHero(pHero->GetTypeName());
    const bool bHammerstorm(sHero == _T("Hero_Hammerstorm"));
    const bool bPestilence(sHero == _T("Hero_Pestilence"));
    const bool bRosterProfile(!bPestilence && sHero != _T("Hero_Legionnaire") &&
        FindLocalHeroAbilityProfile(sHero) != nullptr);
    if (bot.fThreatLastMaxHealth == pHero->GetMaxHealth() &&
        bot.fThreatLastHealth > pHero->GetHealth() + 0.5f)
        bot.vThreatDamage.push_back(pair<uint, float>(uiNow, bot.fThreatLastHealth - pHero->GetHealth()));
    bot.fThreatLastHealth = pHero->GetHealth();
    bot.fThreatLastMaxHealth = pHero->GetMaxHealth();
    bot.fThreatDamage = 0.0f;
    for (vector<pair<uint, float> >::iterator it(bot.vThreatDamage.begin()); it != bot.vThreatDamage.end(); )
    {
        if (uiNow - it->first > 2000) it = bot.vThreatDamage.erase(it);
        else { bot.fThreatDamage += it->second; ++it; }
    }

    bot.uiThreatEnemies = bot.uiThreatCreeps = bot.uiThreatProjectiles = 0;
    float fEnemy(0.0f), fSupport(Strength(pHero, pHero->GetLevel()));
    bool bTower(false), bTowerAggro(false), bKongorPressure(false);
    const bool bPyromancer(sHero == _T("Hero_Pyromancer"));
    bool bCloseMeleePressure(false);
    IUnitEntity *pEnemyHero(nullptr);
    float fEnemyHeroDistanceSq(0.0f);
    IUnitEntity *pPyromancerPressure(nullptr);
    float fPyromancerDistanceSq(0.0f);
    CVec2f v2Away(V2_ZERO);
    const UnitList &lUnits(GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
    {
        IUnitEntity *pUnit(*it);
        if (pUnit == pHero || pUnit->GetStatus() != ENTITY_STATUS_ACTIVE) continue;
        const float fDistanceSq(DistanceSq(v2Position, pUnit->GetPosition().xy()));
        if (pHero->IsEnemy(pUnit) && pHero->CanSee(pUnit))
        {
            if (Defense(pUnit) && fDistanceSq < SQR(pUnit->GetAttackRange() + 180.0f))
            {
                const bool bAggro(Attacking(pUnit, pHero->GetIndex()));
                if (bAggro || !LocalHeroBotTowerCovered(pHero, pUnit, v2Position))
                {
                    bTower = true;
                    bTowerAggro = bTowerAggro || bAggro;
                    v2Away += Normalize(v2Position - pUnit->GetPosition().xy()) * 3.0f;
                }
            }
            if (pUnit->IsHero() && !pUnit->IsIllusion() && fDistanceSq <= SQR(1200.0f))
            {
                ++bot.uiThreatEnemies;
                pEnemyHero = pUnit;
                fEnemyHeroDistanceSq = fDistanceSq;
                if (bPestilence && pUnit->GetTypeName() == _T("Hero_Pyromancer"))
                {
                    pPyromancerPressure = pUnit;
                    fPyromancerDistanceSq = fDistanceSq;
                }
                if (bPyromancer && fDistanceSq <= SQR(550.0f) && !pUnit->IsStunned() && !pUnit->IsImmobilized())
                {
                    const CAttackType *pAttackType(GetAttackType(pUnit->GetAttackType()));
                    bCloseMeleePressure = bCloseMeleePressure ||
                        (pAttackType != nullptr && pAttackType->GetName() == _T("melee") &&
                        (fDistanceSq <= SQR(350.0f) || Attacking(pUnit, pHero->GetIndex()) ||
                            DotProduct(pUnit->GetVelocity().xy(), v2Position - pUnit->GetPosition().xy()) > 0.0f));
                }
                // Lua's distance curve and capped level difference, normalized
                // so an equal-health, equal-level duel is not itself a retreat.
                const float fProximity(CLAMP(3.0f * (112810000.0f - fDistanceSq) /
                    (4.0f * (19.0f * fDistanceSq + 32810000.0f)), 0.75f, 2.0f) * 0.5f);
                const float fStrength(Strength(pUnit, pHero->GetLevel()) * fProximity);
                fEnemy += fStrength;
                v2Away += Normalize(v2Position - pUnit->GetPosition().xy()) * (fStrength / 6.0f);
            }
            if ((pUnit->IsCreep() || pUnit->GetTeam() == TEAM_NEUTRAL) &&
                fDistanceSq < SQR(pUnit->GetAttackRange() + 200.0f) && Attacking(pUnit, pHero->GetIndex()))
                ++bot.uiThreatCreeps;
            if (bRosterProfile && pUnit->GetTeam() == TEAM_NEUTRAL && fDistanceSq < SQR(525.0f) &&
                Attacking(pUnit, pHero->GetIndex()))
            {
                const bool bKongor(pUnit->GetTypeName() == _T("Neutral_Kongor"));
                bKongorPressure = bKongorPressure || bKongor;
                v2Away += Normalize(v2Position - pUnit->GetPosition().xy()) * (bKongor ? 3.0f : 0.75f);
            }
        }
        else if (pUnit->GetTeam() == pHero->GetTeam() && pUnit->IsHero() &&
            !pUnit->IsIllusion() && fDistanceSq < SQR(1200.0f))
        {
            // Far-away support is discounted; never count dead heroes or images.
            fSupport += Strength(pUnit, pHero->GetLevel()) *
                CLAMP((1200.0f - sqrt(fDistanceSq)) / 600.0f, 0.0f, 1.0f);
        }
    }
    for (IGameEntity *pEntity(GetFirstEntity()); pEntity != nullptr; pEntity = GetNextEntity(pEntity))
    {
        IProjectile *pProjectile(pEntity->GetAsProjectile());
        if (pProjectile == nullptr || pProjectile->GetTarget() != pHero || !pHero->CanSee(pProjectile)) continue;
        IUnitEntity *pOwner(pProjectile->GetOwner());
        if (pOwner != nullptr && pHero->IsEnemy(pOwner) && Defense(pOwner))
        {
            ++bot.uiThreatProjectiles;
            v2Away += Normalize(v2Position - pOwner->GetPosition().xy()) * 3.0f;
        }
    }
    bot.fThreatRatio = fEnemy / MAX(0.1f, fSupport);
    const bool bSinglePyromancer(pPyromancerPressure != nullptr && bot.uiThreatEnemies == 1);
    // Pyromancer's wave and stun reach past his attack range. A distant
    // sighting alone should not send a wounded Pestilence back off the lane.
    const bool bInPyromancerPressure(bSinglePyromancer &&
        (fPyromancerDistanceSq <= SQR(800.0f) ||
            (fPyromancerDistanceSq <= SQR(1000.0f) &&
                (Attacking(pPyromancerPressure, pHero->GetIndex()) ||
                    bot.fThreatDamage >= pHero->GetMaxHealth() * 0.08f))));
    const bool bSingleEnemyHero(pEnemyHero != nullptr && bot.uiThreatEnemies == 1);
    // A recent retreat gives the bot room to farm while a single threat is distant.
    const bool bGuardedDistantHero(bRosterProfile && bSingleEnemyHero &&
        uiNow < bot.uiLaneReentryUntil && pEnemyHero->GetUniqueID() == bot.uiLanePressureUID &&
        fEnemyHeroDistanceSq > SQR(MAX(600.0f, pEnemyHero->GetAttackRange() + 200.0f)) &&
        !Attacking(pEnemyHero, pHero->GetIndex()) && bot.fThreatDamage < pHero->GetMaxHealth() * 0.08f);
    tstring sReason;
    if (bot.uiThreatProjectiles > 0) sReason = _T("tower_projectile");
    else if (bTower) sReason = bTowerAggro ? _T("tower_aggro") : _T("tower");
    else if (bKongorPressure) sReason = _T("neutral_camp");
    else if (bot.uiThreatEnemies > 0 && !bGuardedDistantHero && (!bSinglePyromancer || bInPyromancerPressure) &&
        (bot.fThreatRatio >= 1.55f || (pHero->GetHealthPercent() <= 0.65f && bot.fThreatRatio >= 1.20f) ||
        (bCloseMeleePressure && bot.fThreatRatio >= 1.10f) ||
        (bot.bThreatRetreating && bot.fThreatRatio >= 1.15f))) sReason = _T("heroes");
    else if (bot.uiThreatCreeps >= 3 && pHero->GetHealthPercent() < 0.75f) sReason = _T("creeps");
    else if ((bot.uiThreatEnemies > 0 || bot.uiThreatCreeps > 0) &&
        bot.fThreatDamage > pHero->GetMaxHealth() * 0.16f) sReason = _T("recent_damage");
    if (pHero->GetStashAccess() && DistanceSq(v2Position, v2Home) < SQR(900.0f)) sReason.clear();
    if (bHammerstorm && sReason.find(_T("tower")) == 0)
        bot.uiSiegeReenterTime = uiNow + 3500;

    if (!sReason.empty())
    {
        if (!bot.bThreatRetreating)
        {
            ++bot.uiThreatRetreats;
            bot.uiLastOrder = INVALID_TIME;
            bot.uiTargetUID = INVALID_INDEX;
            bot.uiChaseTargetUID = INVALID_INDEX;
            bot.uiChaseStart = INVALID_TIME;
            bot.v2Waypoint = V2_ZERO;
            Console << _T("LocalBotDanger: client=") << pHero->GetOwnerClientNumber()
                << _T(" retreat=") << sReason << _T(" ratio=") << bot.fThreatRatio
                << _T(" health=") << pHero->GetHealthPercent() << _T(" time=") << uiNow << newl;
        }
        bot.bThreatRetreating = true;
        bot.sThreatReason = sReason;
        const bool bHeroRetreat(sReason == _T("heroes") || sReason == _T("recent_damage"));
        const bool bRangedRetreat(bSinglePyromancer && bHeroRetreat);
        bot.uiThreatHoldUntil = uiNow + (bRangedRetreat ? 2500 : 2000);
        if (bRangedRetreat || (bRosterProfile && bSingleEnemyHero && bHeroRetreat))
        {
            bot.uiLanePressureUID = (bRangedRetreat ? pPyromancerPressure : pEnemyHero)->GetUniqueID();
            bot.uiLaneReentryUntil = uiNow + (bRangedRetreat ? 7000 : 6500);
        }
        // Favor home and distance from threats; test endpoints for terrain and
        // enemy defenses. Normal MOVE retains the engine's actual pathfinding.
        const CVec2f v2HomeDirection(Normalize(v2Home - v2Position));
        const CVec2f v2AwayDirection(Normalize(v2Away));
        const CVec2f v2Side(-v2HomeDirection.y, v2HomeDirection.x);
        const CVec2f avDirections[] = { v2HomeDirection, v2AwayDirection,
            Normalize(v2HomeDirection + v2AwayDirection), Normalize(v2HomeDirection + v2Side),
            Normalize(v2HomeDirection - v2Side), Normalize(v2AwayDirection + v2Side),
            Normalize(v2AwayDirection - v2Side) };
        float fBest(FAR_AWAY);
        bot.v2ThreatGoal = v2Home;
        for (uint ui(0); ui < 7; ++ui)
        {
            const CVec2f v2Goal(v2Position + avDirections[ui] * 650.0f);
            if (avDirections[ui] == V2_ZERO || !IsInBounds(v2Goal.x, v2Goal.y)) continue;
            CVec3f v3Goal(GetTerrainPosition(v2Goal)); v3Goal.z += 1.0f;
            STraceInfo trace;
            TraceBox(trace, v3Goal, v3Goal + CVec3f(0.0f, 0.0f, 1.0f),
                pHero->GetBounds(), TRACE_UNIT_MOVEMENT, pHero->GetWorldIndex());
            if (trace.bStartedInSurface) continue;
            float fScore(Distance(v2Goal, v2Home) * 0.15f);
            for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
            {
                IUnitEntity *pEnemy(*it);
                if (!pHero->IsEnemy(pEnemy) || !pHero->CanSee(pEnemy) || pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE) continue;
                const float fDistance(Distance(v2Goal, pEnemy->GetPosition().xy()));
                if (Defense(pEnemy)) fScore += MAX(0.0f, pEnemy->GetAttackRange() + 250.0f - fDistance) * 10.0f;
                else if (pEnemy->IsHero() && !pEnemy->IsIllusion()) fScore += MAX(0.0f, 1000.0f - fDistance) * 2.0f;
                else if (bRosterProfile && pEnemy->GetTeam() == TEAM_NEUTRAL && pEnemy->GetCanAttack())
                    fScore += RetreatCampPenalty(pEnemy, v2Position, v2Goal);
            }
            if (fScore < fBest) { fBest = fScore; bot.v2ThreatGoal = v2Goal; }
        }
    }
    else if (bot.bThreatRetreating && uiNow >= bot.uiThreatHoldUntil)
    {
        bot.bThreatRetreating = false;
        bot.sThreatReason = _T("none");
        bot.uiLastOrder = INVALID_TIME;
        bot.v2Waypoint = V2_ZERO;
        ++bot.uiThreatRecoveries;
        Console << _T("LocalBotDanger: client=") << pHero->GetOwnerClientNumber()
            << _T(" resumed_lane time=") << uiNow << newl;
    }

    IUnitEntity *pChased(GetUnitFromUniqueID(bot.uiChaseTargetUID));
    if (pChased != nullptr && !bot.bThreatRetreating)
    {
        const float fDistance(Distance(v2Position, pChased->GetPosition().xy()));
        const bool bLost(!pHero->CanSee(pChased) || pChased->GetStatus() != ENTITY_STATUS_ACTIVE);
        const bool bProtected(bHammerstorm && !bLost && !CanLocalHeroBotEngage(pHero, pChased, bot));
        const uint uiLeashTime(bHammerstorm ? 4000 : 8000);
        const float fLeashDistance(bHammerstorm ? 650.0f : 1000.0f);
        if (bLost || bProtected || (fDistance > pHero->GetAttackRange() + 75.0f &&
            (uiNow - bot.uiChaseStart >= uiLeashTime || DistanceSq(v2Position, bot.v2ChaseOrigin) > SQR(fLeashDistance))))
        {
            bot.uiBlockedTargetUID = bot.uiChaseTargetUID;
            bot.uiBlockedTargetUntil = uiNow + 6000;
            bot.uiChaseTargetUID = INVALID_INDEX;
            bot.uiChaseStart = INVALID_TIME;
            bot.uiLastOrder = INVALID_TIME;
            bot.uiTargetUID = INVALID_INDEX;
            ++bot.uiChaseBreaks;
            Console << _T("LocalBotDanger: client=") << pHero->GetOwnerClientNumber()
                << _T(" chase_break=") << (bLost ? _T("lost_target") : bProtected ? _T("protected_target") : _T("leash")) << newl;
        }
        else if (fDistance <= pHero->GetAttackRange() + 75.0f)
        {
            bot.uiChaseTargetUID = INVALID_INDEX;
            bot.uiChaseStart = INVALID_TIME;
        }
    }
}
