// Ability decisions for local practice. The controller remains responsible
// for retreat, movement, action locks and sending orders.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_entityability.h"
#include "c_localherobotspells.h"

namespace LocalBotSpells
{
bool CanLastHit(IHeroEntity *pHero, IUnitEntity *pVictim, float fDistanceSq)
{
    const float fReach(pHero->GetAttackRange() +
        (pHero->GetBounds().GetDim(X) + pVictim->GetBounds().GetDim(X)) * DIAG);
    const uint uiEffect(pHero->GetAttackEffectType());
    if (fDistanceSq > SQR(fReach) || pHero->GetAttackNonLethal() ||
        Game.IsImmune(uiEffect, pVictim->GetAdjustedImmunityType()))
        return false;

    float fDamage((pHero->GetAdjustedAttackDamageMin() + pHero->GetBonusDamage()) *
        pHero->GetTotalDamageMultiplier() * pVictim->GetIncomingDamageMultiplier() *
        Game.GetAttackMultiplier(pHero->GetCombatTypeIndex(), pVictim->GetCombatTypeIndex()));
    if (Game.GetIsArmorEffective(pVictim->GetArmorType(), uiEffect))
        fDamage *= 1.0f - Game.GetArmorDamageAdjustment(pVictim->GetArmorType(), pVictim->GetArmor());
    if (Game.GetIsArmorEffective(pVictim->GetMagicArmorType(), uiEffect))
        fDamage *= 1.0f - Game.GetArmorDamageAdjustment(pVictim->GetMagicArmorType(), pVictim->GetMagicArmor());

    // Use the low end of the attack roll and leave a margin for regeneration.
    return pVictim->GetHealth() <= fDamage * 0.90f;
}

namespace
{
// Values are the unboosted first impact from ability_04. Never count a
// possible bounce, an item upgrade or a teammate's attack as guaranteed damage.
enum class EBotBurst { Finish, Disable, Bounce, Snipe };
struct SBotBurst
{
    const TCHAR *sAbility;
    float afDamage[3];
    EBotBurst eUse;
    bool bPhysical;
};

const SBotBurst *FindBotBurst(const tstring &sAbility)
{
    static const SBotBurst profiles[] = {
        { _T("Ability_Pyromancer4"), {450, 675, 950}, EBotBurst::Finish, false },
        { _T("Ability_WitchSlayer4"), {500, 650, 850}, EBotBurst::Finish, false },
        { _T("Ability_Valmont4"), {400, 550, 700}, EBotBurst::Finish, false },
        { _T("Ability_Deadwood4"), {350, 650, 950}, EBotBurst::Disable, true },
        { _T("Ability_Tundra4"), {200, 250, 300}, EBotBurst::Disable, false },
        { _T("Ability_DiseasedRider4"), {280, 370, 460}, EBotBurst::Bounce, false },
        { _T("Ability_Sniper4"), {355, 505, 655}, EBotBurst::Snipe, true },
    };
    for (const SBotBurst &profile : profiles)
        if (sAbility == profile.sAbility) return &profile;
    return nullptr;
}

const TCHAR *ChooseBotBurst(IHeroEntity *pHero, IUnitEntity *pTarget, IEntityAbility *pSpell,
    IEntityAbility *pReserve, const UnitList &lUnits)
{
    const SBotBurst *pProfile(FindBotBurst(pSpell->GetTypeName()));
    if (pProfile == nullptr || pSpell->GetLevel() > 3 || !pSpell->IsValidTarget(pTarget))
        return nullptr;

    const float fDistanceSq(DistanceSq(pHero->GetPosition().xy(), pTarget->GetPosition().xy()));
    if (fDistanceSq > SQR(pSpell->GetRange())) return nullptr;
    const bool bPhysical(pProfile->bPhysical);
    const float fArmor(bPhysical ?
        Game.GetArmorDamageAdjustment(pTarget->GetArmorType(), pTarget->GetArmor()) :
        Game.GetArmorDamageAdjustment(pTarget->GetMagicArmorType(), pTarget->GetMagicArmor()));
    const float fDamage(pProfile->afDamage[pSpell->GetLevel() - 1] *
        (1.0f - fArmor) * pTarget->GetIncomingDamageMultiplier());
    const bool bControlled(pTarget->IsStunned() || pTarget->IsImmobilized() || pTarget->IsPerplexed());
    if (pProfile->eUse == EBotBurst::Snipe)
    {
        // The channel takes up to three seconds. Don't stop to aim in melee.
        if (fDistanceSq < SQR(750.0f) || pTarget->GetHealth() > fDamage * 0.85f) return nullptr;
        for (IUnitEntity *pOther : lUnits)
            if (pOther->IsHero() && pOther->GetStatus() == ENTITY_STATUS_ACTIVE &&
                pHero->IsEnemy(pOther) && pHero->CanSee(pOther) &&
                DistanceSq(pHero->GetPosition().xy(), pOther->GetPosition().xy()) < SQR(700.0f))
                return nullptr;
        return _T("snipe");
    }

    if (bControlled && !pHero->IsDisarmed() && CanLastHit(pHero, pTarget, fDistanceSq))
        return nullptr;
    if (pTarget->GetHealth() <= fDamage * 0.95f) return _T("finish");

    const float fReserve(pReserve != nullptr && pReserve->GetLevel() > 0 ?
        pReserve->GetCurrentManaCost() : 0.0f);
    // Prefer the ranged hit before spending mana on a closing leap.
    if (pSpell->GetTypeName() == _T("Ability_Valmont4") && pHero->GetHealthPercent() >= 0.55f &&
        fDistanceSq <= SQR(450.0f) && !pHero->IsDisarmed() &&
        pTarget->GetHealth() <= fDamage + 0.6f * pHero->GetAdjustedAttackDamageMin())
        return _T("strike");
    if (pHero->GetMana() < pSpell->GetCurrentManaCost() + fReserve) return nullptr;
    switch (pProfile->eUse)
    {
    case EBotBurst::Disable:
        if (!bControlled && pHero->GetHealthPercent() >= 0.40f) return _T("disable");
        break;
    case EBotBurst::Bounce:
        for (IUnitEntity *pOther : lUnits)
            if (pOther != pTarget && pOther->GetTeam() == pTarget->GetTeam() &&
                (pOther->IsHero() || pOther->IsCreep()) && !pOther->IsIllusion() &&
                pOther->GetStatus() == ENTITY_STATUS_ACTIVE && pHero->IsEnemy(pOther) &&
                pHero->CanSee(pOther) && pSpell->IsValidTarget(pOther) &&
                DistanceSq(pTarget->GetPosition().xy(), pOther->GetPosition().xy()) <= SQR(550.0f))
                return _T("bounce");
        break;
    case EBotBurst::Finish:
        if (pSpell->GetTypeName() == _T("Ability_Valmont4") &&
            pReserve != nullptr && pReserve->CanActivate() &&
            fDistanceSq <= SQR(pReserve->GetRange()) && pHero->GetHealthPercent() >= 0.60f &&
            pTarget->GetHealthPercent() <= 0.60f && pReserve->IsValidTarget(pTarget))
            return _T("before_leap");
        // A stun already in flight or on cooldown needs no second cast
        // this frame. Keep its full mana cost for disengaging afterwards.
        if (pSpell->GetTypeName() == _T("Ability_Pyromancer4") &&
            pReserve != nullptr && pReserve->GetRemainingCooldownTime() > 0 &&
            pHero->GetHealthPercent() >= 0.50f && pTarget->GetHealth() <= fDamage * 1.40f &&
            (bControlled || fDistanceSq <= SQR(pHero->GetAttackRange())))
            return _T("follow");
        if (bControlled && pTarget->GetHealth() <= fDamage * 1.3f &&
            pHero->GetMana() >= pSpell->GetCurrentManaCost() + fReserve + pHero->GetMaxMana() * 0.22f)
            return _T("combo");
        break;
    default: break;
    }
    return nullptr;
}

// Only opt in spells whose impact is centered on the caster. Check both
// current and projected range before committing a long cooldown.
const TCHAR *ChooseBotArea(IHeroEntity *pHero, IUnitEntity *pTarget, IEntityAbility *pSpell,
    const UnitList &lUnits)
{
    const tstring &sName(pSpell->GetTypeName());
    const bool bEcho(sName == _T("Ability_Behemoth4"));
    const bool bDisable(sName == _T("Ability_Magnataur4") || sName == _T("Ability_Treant4"));
    const bool bChannel(sName == _T("Ability_Magmar4"));
    const bool bCharges(sName == _T("Ability_Bephelgor4"));
    if (!bEcho && !bDisable && !bChannel && !bCharges && sName != _T("Ability_Engineer4"))
        return nullptr;

    const CVec2f v2Center(pHero->GetPosition().xy());
    const float fRadiusSq(SQR((bEcho ? 500.0f : pSpell->GetTargetRadius()) - 35.0f));
    const float fLead(MsToSec(MIN(750u, pSpell->GetAdjustedActionTime())));
    auto InArea = [&](IUnitEntity *pUnit)
    {
        const CVec2f v2Point(pUnit->GetPosition().xy());
        return DistanceSq(v2Center, v2Point) <= fRadiusSq &&
            DistanceSq(v2Center, v2Point + pUnit->GetVelocity().xy() * fLead) <= fRadiusSq &&
            Game.IsValidTarget(pSpell->GetTargetScheme(), pSpell->GetCastEffectType(), pHero, pUnit, false);
    };
    if (!InArea(pTarget)) return nullptr;
    const bool bControlled(pTarget->IsStunned() || pTarget->IsImmobilized());
    if (bChannel)
        return bControlled && pHero->GetHealthPercent() >= 0.65f ? _T("channel") : nullptr;

    uint uiHeroes(0), uiFree(0), uiCreeps(0);
    for (IUnitEntity *pUnit : lUnits)
    {
        if ((!pUnit->IsHero() && !(bEcho && pUnit->IsCreep())) ||
            pUnit->GetStatus() != ENTITY_STATUS_ACTIVE || pUnit->GetTeam() != pTarget->GetTeam() ||
            pUnit->IsIllusion() || !pHero->CanSee(pUnit) || !InArea(pUnit)) continue;
        if (pUnit->IsHero())
        {
            ++uiHeroes;
            if (!pUnit->IsStunned() && !pUnit->IsImmobilized()) ++uiFree;
        }
        else ++uiCreeps;
    }
    if (bDisable && uiFree == 0) return nullptr;
    if (uiHeroes >= 2) return _T("group");
    if (bEcho) return uiCreeps >= 3 ? _T("echo") : nullptr;
    // The base version still deals damage without a charged modifier.
    if (bCharges && pSpell->GetCharges() < 40 && pTarget->GetHealthPercent() > 0.35f)
        return nullptr;
    if (pTarget->GetHealthPercent() <= 0.60f && pHero->GetHealthPercent() >= 0.45f &&
        pHero->GetMana() >= pSpell->GetCurrentManaCost() + pHero->GetMaxMana() * 0.22f)
        return _T("duel");
    return nullptr;
}

const TCHAR *ChooseBotPosition(IHeroEntity *pHero, IUnitEntity *pTarget, IEntityAbility *pSpell,
    const UnitList &lUnits, CVec2f &v2Aim)
{
    const tstring &sName(pSpell->GetTypeName());
    const bool bWard(sName == _T("Ability_PollywogPriest4"));
    const bool bChannel(sName == _T("Ability_Tempest4"));
    const bool bArmor(sName == _T("Ability_Shaman4"));
    if (!bWard && !bChannel && !bArmor && sName != _T("Ability_Hellbringer4") &&
        sName != _T("Ability_Zephyr4")) return nullptr;

    const CVec2f v2Center(pHero->GetPosition().xy());
    const CVec2f v2Target(pTarget->GetPosition().xy());
    const float fRange(pSpell->GetRange());
    const float fRadius(bWard ? 450.0f : pSpell->GetTargetRadius() - 60.0f);
    const bool bHeld(pTarget->IsStunned() || pTarget->IsImmobilized());
    if (pHero->GetHealthPercent() < (bChannel ? 0.70f : 0.45f) ||
        DistanceSq(v2Target, v2Center) > SQR(fRange + (bChannel ? 200.0f : 0.0f)))
        return nullptr;
    CVec2f v2Point(v2Target + pTarget->GetVelocity().xy() *
        MsToSec(MIN(pSpell->GetAdjustedActionTime(), 600u)));
    if (DistanceSq(v2Point, v2Center) > SQR(fRange))
        v2Point = v2Center + Normalize(v2Point - v2Center) * (fRange - 5.0f);
    if (DistanceSq(v2Target, v2Point) > SQR(fRadius)) return nullptr;

    uint uiEnemies(0), uiAllies(0);
    for (IUnitEntity *pUnit : lUnits)
    {
        if (!pUnit->IsHero() || pUnit->IsIllusion() || pUnit->GetStatus() != ENTITY_STATUS_ACTIVE ||
            !pHero->CanSee(pUnit) || DistanceSq(pUnit->GetPosition().xy(), v2Point) > SQR(fRadius))
            continue;
        if (pUnit->GetTeam() == pTarget->GetTeam()) ++uiEnemies;
        else if (pUnit->GetTeam() == pHero->GetTeam()) ++uiAllies;
    }
    if (bArmor && uiAllies == 0) return nullptr;
    if (uiEnemies < 2 && (bChannel || (!bHeld && pTarget->GetHealthPercent() > 0.60f) ||
        pHero->GetMana() < pSpell->GetCurrentManaCost() + pHero->GetMaxMana() * 0.22f))
        return nullptr;
    v2Aim = v2Point;
    return uiEnemies >= 2 ? _T("area") : _T("trap");
}

} // namespace

const TCHAR *ChooseUltimate(IHeroEntity *pHero, IUnitEntity *pTarget, IEntityAbility *pReserve,
    const UnitList &lUnits, CVec2f &v2Aim)
{
    if (pTarget == nullptr || !pTarget->IsHero() || pTarget->IsIllusion() ||
        pTarget->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->IsEnemy(pTarget) || !pHero->CanSee(pTarget))
        return nullptr;
    IEntityAbility *pSpell(pHero->GetAbility(3));
    if (pSpell == nullptr || pSpell->GetLevel() == 0 || !pSpell->CanActivate() ||
        pHero->GetMana() < pSpell->GetCurrentManaCost()) return nullptr;
    if (pSpell->GetActionType() == TOOL_ACTION_TARGET_POSITION)
        return ChooseBotPosition(pHero, pTarget, pSpell, lUnits, v2Aim);
    if (pSpell->GetActionType() == TOOL_ACTION_TARGET_ENTITY &&
        pSpell->GetTypeName() == _T("Ability_BountyHunter4") &&
        !pTarget->HasState(EntityRegistry.LookupID(_T("State_BountyHunter_Ability4"))) &&
        DistanceSq(pHero->GetPosition().xy(), pTarget->GetPosition().xy()) <= SQR(pSpell->GetRange()) &&
        pSpell->IsValidTarget(pTarget) &&
        pHero->GetMana() >= pSpell->GetCurrentManaCost() + pHero->GetMaxMana() * 0.25f)
        return _T("track");
    if (pSpell->GetActionType() == TOOL_ACTION_TARGET_SELF &&
        pSpell->GetTypeName() == _T("Ability_Defiler4") && pHero->GetHealthPercent() > 0.55f &&
        DistanceSq(pHero->GetPosition().xy(), pTarget->GetPosition().xy()) <= SQR(550.0f) &&
        pHero->GetMana() >= pSpell->GetCurrentManaCost() + pHero->GetMaxMana() * 0.25f)
        return _T("spirits");
    if (pSpell->GetActionType() == TOOL_ACTION_TARGET_ENTITY)
        return ChooseBotBurst(pHero, pTarget, pSpell, pReserve, lUnits);
    if (pSpell->GetActionType() == TOOL_ACTION_SELF_POSITION)
        return ChooseBotArea(pHero, pTarget, pSpell, lUnits);
    return nullptr;
}

// Fire down an open lane only at a visible attacker committed to an ally.
// This order does not alter the lane assignment or count as an arrival.
IUnitEntity *FindCoverShot(IHeroEntity *pHero, IEntityAbility *pArrow, const UnitList &lUnits,
    CVec2f &v2Aim)
{
    if (pArrow == nullptr || pArrow->GetLevel() == 0 || !pArrow->CanActivate() ||
        pArrow->GetTypeName() != _T("Ability_Valkyrie2") ||
        pHero->GetMana() < pArrow->GetCurrentManaCost() + pHero->GetMaxMana() * 0.30f)
        return nullptr;
    const CVec2f v2Origin(pHero->GetPosition().xy());
    for (IUnitEntity *pEnemy : lUnits)
    {
        if (!pEnemy->IsHero() || !pHero->IsEnemy(pEnemy) || pEnemy->IsIllusion() ||
            pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->CanSee(pEnemy) ||
            pEnemy->GetVelocity().xy().LengthSq() > SQR(35.0f) ||
            Game.IsImmune(pArrow->GetCastEffectType(), pEnemy->GetAdjustedImmunityType())) continue;
        IUnitEntity *pAlly(Game.GetUnitEntity(pEnemy->GetCurrentAttackBehaviorTarget()));
        if (pAlly == nullptr || pAlly == pHero || !pAlly->IsHero() || pAlly->IsIllusion() ||
            pAlly->GetTeam() != pHero->GetTeam() || pAlly->GetStatus() != ENTITY_STATUS_ACTIVE ||
            DistanceSq(pAlly->GetPosition().xy(), pEnemy->GetPosition().xy()) > SQR(800.0f)) continue;
        const float fRange(Distance(v2Origin, pEnemy->GetPosition().xy()));
        if (fRange <= 1050.0f || fRange > pArrow->GetRange()) continue;
        const float fWindup(MsToSec(pArrow->GetAdjustedActionTime()));
        const float fSpeed(837.0f); // Valkyrie ability_02/projectile.entity
        const CVec2f v2Point(pEnemy->GetPosition().xy() +
            pEnemy->GetVelocity().xy() * (fWindup + fRange / fSpeed));
        if (DistanceSq(v2Point, v2Origin) > SQR(pArrow->GetRange())) continue;
        const CVec2f v2Dir(Normalize(v2Point - v2Origin));
        const bool bBlocked(std::any_of(lUnits.begin(), lUnits.end(), [&](IUnitEntity *pUnit)
        {
            if (pUnit == pEnemy || pUnit->GetStatus() != ENTITY_STATUS_ACTIVE ||
                !pHero->IsEnemy(pUnit) || !pHero->CanSee(pUnit) || pUnit->IsBuilding()) return false;
            const CVec2f v2Delta(pUnit->GetPosition().xy() - v2Origin);
            const float fAlong(DotProduct(v2Delta, v2Dir));
            if (fAlong <= 0.0f || fAlong >= fRange) return false;
            const CVec2f v2Future(v2Delta + pUnit->GetVelocity().xy() * (fWindup + fAlong / fSpeed));
            return (v2Future - v2Dir * DotProduct(v2Future, v2Dir)).LengthSq() <=
                SQR(pArrow->GetTargetRadius() + pUnit->GetBounds().GetDim(X) * 0.5f);
        }));
        if (bBlocked) continue;
        v2Aim = v2Point;
        return pEnemy;
    }
    return nullptr;
}

SRescue FindRescue(IHeroEntity *pHero, IEntityAbility *pHeal, const TCHAR *sState, const UnitList &lUnits)
{
    IEntityAbility *pUlt(pHero->GetAbility(3));
    const bool bGlobal(pUlt != nullptr && pUlt->GetTypeName() == _T("Ability_Ophelia4"));
    const bool bProtect(pUlt != nullptr && pUlt->GetTypeName() == _T("Ability_Jereziah4"));
    const bool bReady((bGlobal || bProtect) && pUlt->GetLevel() > 0 && pUlt->CanActivate());
    const bool bHeal(pHeal != nullptr && pHeal->GetLevel() > 0 && pHeal->CanActivate() &&
        pHeal->GetActionType() == TOOL_ACTION_TARGET_ENTITY);
    if ((!bReady && !bHeal) || pHero->GetStashAccess() || pHero->GetHealthPercent() < 0.45f)
        return {};

    // Do not leave the lane to cast. Only protect allies in a live engagement.
    IUnitEntity *pWeakest(nullptr), *pPatient(nullptr);
    uint uiWounded(0);
    for (IUnitEntity *pAlly : lUnits)
    {
        if (!pAlly->IsHero() || pAlly == pHero || pAlly->GetTeam() != pHero->GetTeam() ||
            pAlly->GetStatus() != ENTITY_STATUS_ACTIVE || pAlly->IsIllusion() || pAlly->GetStashAccess() ||
            pAlly->GetHealthPercent() > 0.65f) continue;
        const float fDistSq(DistanceSq(pAlly->GetPosition().xy(), pHero->GetPosition().xy()));
        const bool bInUlt(bReady && (bGlobal || (fDistSq <= SQR(pUlt->GetTargetRadius() - 30.0f) &&
            !pAlly->HasState(EntityRegistry.LookupID(_T("State_Jereziah_Ability4"))))));
        const bool bInHeal(bHeal && fDistSq <= SQR(pHeal->GetRange() - 25.0f) &&
            pHeal->IsValidTarget(pAlly) && (sState == nullptr || !pAlly->HasState(EntityRegistry.LookupID(sState))));
        if (!bInUlt && !bInHeal) continue;
        bool bAttacked(false), bContact(false);
        for (IUnitEntity *pEnemy : lUnits)
        {
            if (!pEnemy->IsHero() || pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE ||
                !pHero->IsEnemy(pEnemy) || !pHero->CanSee(pEnemy) ||
                DistanceSq(pAlly->GetPosition().xy(), pEnemy->GetPosition().xy()) > SQR(850.0f)) continue;
            bContact = true;
            if (pEnemy->GetCurrentAttackBehaviorTarget() == pAlly->GetIndex() ||
                pEnemy->GetBrain().GetCurrentAttackStateTarget() == pAlly->GetIndex())
            {
                bAttacked = true;
                break;
            }
        }
        if (!bContact) continue;
        if (bInUlt && (bGlobal || bAttacked))
        {
            ++uiWounded;
            if (pWeakest == nullptr || pAlly->GetHealthPercent() < pWeakest->GetHealthPercent())
                pWeakest = pAlly;
        }
        if (bInHeal && (bAttacked || pAlly->GetHealthPercent() <= 0.50f) &&
            (pPatient == nullptr || pAlly->GetHealthPercent() < pPatient->GetHealthPercent()))
            pPatient = pAlly;
    }
    if (pWeakest != nullptr && (uiWounded >= 2 ||
        (pWeakest->GetHealthPercent() < 0.32f && pPatient != pWeakest)))
        return {pWeakest, true};
    if (pPatient != nullptr && (pPatient->GetHealthPercent() < 0.35f ||
        pHero->GetMana() >= pHeal->GetCurrentManaCost() + pHero->GetMaxMana() * 0.22f))
        return {pPatient, false};
    return {};
}
} // namespace LocalBotSpells
