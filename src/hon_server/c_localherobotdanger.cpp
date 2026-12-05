// Shared native threat policy, adapted from honteam Community 566be1a8:
// behaviorLib.lua RetreatFromThreat/PositionSelfBackUp and core.lua tower logic.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_projectile.h"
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

float Strength(IUnitEntity *pUnit, uint uiMyLevel)
{
    const float fLevel(6.0f + CLAMP(float(pUnit->GetLevel()) - float(uiMyLevel), -4.0f, 4.0f));
    return fLevel * (0.35f + 0.65f * pUnit->GetHealthPercent()) *
        (0.85f + 0.15f * pUnit->GetManaPercent());
}
}

bool CGameServer::LocalHeroBotTowerCovered(IHeroEntity *pHero, IUnitEntity *pTower, const CVec2f &v2Position)
{
    if (!pTower->IsTower() || Attacking(pTower, pHero->GetIndex())) return false;
    uint uiCover(0);
    const float fMyDistance(Distance(v2Position, pTower->GetPosition().xy()));
    const CAttackType *pAttackType(GetAttackType(pHero->GetAttackType()));
    const uint uiActiveTarget(pTower->GetBrain().GetCurrentAttackStateTarget());
    const IUnitEntity *pFocusedCreep(GetUnitEntity(
        uiActiveTarget != INVALID_INDEX ? uiActiveTarget : pTower->GetCurrentAttackBehaviorTarget()));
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

bool CGameServer::LocalHeroBotTowerSafe(IHeroEntity *pHero, const CVec2f &v2Position, bool bHeroAttack)
{
    const UnitList &lUnits(GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
    {
        IUnitEntity *pTower(*it);
        if (!Defense(pTower) || pTower->GetStatus() != ENTITY_STATUS_ACTIVE ||
            !pHero->IsEnemy(pTower) || !pHero->CanSee(pTower)) continue;
        if (DistanceSq(v2Position, pTower->GetPosition().xy()) < SQR(pTower->GetAttackRange() + 180.0f) &&
            (bHeroAttack || !LocalHeroBotTowerCovered(pHero, pTower, v2Position))) return false;
    }
    return true;
}

CVec2f CGameServer::LocalHeroBotSafeAdvance(IHeroEntity *pHero, const CVec2f &v2Goal, bool &bAdjusted, bool bHeroAttack)
{
    bAdjusted = false;
    const CVec2f v2Position(pHero->GetPosition().xy());
    const CVec2f v2Direction(Normalize(v2Goal - v2Position));
    float fLength(Distance(v2Goal, v2Position));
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
        if (DistanceSq(v2Closest, pTower->GetPosition().xy()) >= SQR(fRadius) ||
            (!bHeroAttack && LocalHeroBotTowerCovered(pHero, pTower, v2Closest))) continue;
        // Clip at the first intersection, even when both segment ends are safe.
        const float fPerpendicularSq(MAX(0.0f, DotProduct(v2Offset, v2Offset) - SQR(fProjection)));
        const float fEntry(fProjection - sqrt(MAX(0.0f, SQR(fRadius) - fPerpendicularSq)));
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
        (pTarget->IsHero() && !LocalHeroBotTowerSafe(pHero, v2Position, true))) return false;
    bool bAdjusted(false);
    LocalHeroBotSafeAdvance(pHero, v2Stand, bAdjusted, pTarget->IsHero());
    return !bAdjusted;
}

void CGameServer::UpdateLocalHeroBotDanger(IHeroEntity *pHero, const CVec2f &v2Home, SLocalHeroBot &bot)
{
    const uint uiNow(GetGameTime());
    const CVec2f v2Position(pHero->GetPosition().xy());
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
    bool bTower(false), bTowerAggro(false);
    const bool bPyromancer(pHero->GetTypeName() == _T("Hero_Pyromancer"));
    bool bCloseMeleePressure(false);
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
    tstring sReason;
    if (bot.uiThreatProjectiles > 0) sReason = _T("tower_projectile");
    else if (bTower) sReason = bTowerAggro ? _T("tower_aggro") : _T("tower");
    else if (bot.uiThreatEnemies > 0 &&
        (bot.fThreatRatio >= 1.55f || (pHero->GetHealthPercent() <= 0.65f && bot.fThreatRatio >= 1.20f) ||
        (bCloseMeleePressure && bot.fThreatRatio >= 1.10f) ||
        (bot.bThreatRetreating && bot.fThreatRatio >= 1.15f))) sReason = _T("heroes");
    else if (bot.uiThreatCreeps >= 3 && pHero->GetHealthPercent() < 0.75f) sReason = _T("creeps");
    else if ((bot.uiThreatEnemies > 0 || bot.uiThreatCreeps > 0) &&
        bot.fThreatDamage > pHero->GetMaxHealth() * 0.16f) sReason = _T("recent_damage");
    if (pHero->GetStashAccess() && DistanceSq(v2Position, v2Home) < SQR(900.0f)) sReason.clear();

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
                << _T(" health=") << pHero->GetHealthPercent() << newl;
        }
        bot.bThreatRetreating = true;
        bot.sThreatReason = sReason;
        bot.uiThreatHoldUntil = uiNow + 2000;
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
        Console << _T("LocalBotDanger: client=") << pHero->GetOwnerClientNumber() << _T(" resumed_lane") << newl;
    }

    IUnitEntity *pChased(GetUnitFromUniqueID(bot.uiChaseTargetUID));
    if (pChased != nullptr && !bot.bThreatRetreating)
    {
        const float fDistance(Distance(v2Position, pChased->GetPosition().xy()));
        const bool bLost(!pHero->CanSee(pChased) || pChased->GetStatus() != ENTITY_STATUS_ACTIVE);
        if (bLost || (fDistance > pHero->GetAttackRange() + 75.0f &&
            (uiNow - bot.uiChaseStart >= 8000 || DistanceSq(v2Position, bot.v2ChaseOrigin) > SQR(1000.0f))))
        {
            bot.uiBlockedTargetUID = bot.uiChaseTargetUID;
            bot.uiBlockedTargetUntil = uiNow + 6000;
            bot.uiChaseTargetUID = INVALID_INDEX;
            bot.uiChaseStart = INVALID_TIME;
            bot.uiLastOrder = INVALID_TIME;
            bot.uiTargetUID = INVALID_INDEX;
            ++bot.uiChaseBreaks;
            Console << _T("LocalBotDanger: client=") << pHero->GetOwnerClientNumber()
                << _T(" chase_break=") << (bLost ? _T("lost_target") : _T("leash")) << newl;
        }
        else if (fDistance <= pHero->GetAttackRange() + 75.0f)
        {
            bot.uiChaseTargetUID = INVALID_INDEX;
            bot.uiChaseStart = INVALID_TIME;
        }
    }
}
