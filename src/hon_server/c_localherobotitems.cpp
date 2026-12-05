// Active-item policies adapted from honteam's Community Lua (566be1a8):
// pyromancer_main.lua HarassHeroExecute/CustomRetreatExecute, itemBehaviors.lua.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_entityitem.h"
#include "../hon_shared/i_entityability.h"
#include "../k2/s_traceinfo.h"

namespace
{
IEntityItem *ReadyItem(IHeroEntity *pHero, const tstring &sName)
{
    // Stash items and unassembled recipe paper must never issue cast orders.
    for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_BACKPACK; ++i)
    {
        IEntityItem *pItem(pHero->GetItem(i));
        if (pItem != nullptr && pItem->GetTypeName() == sName && !pItem->IsRecipe() &&
            pItem->BelongsToClient(pHero->GetOwnerClientNumber()) && pItem->CanActivate())
            return pItem;
    }
    return nullptr;
}

bool ValidHero(IHeroEntity *pHero, IUnitEntity *pTarget)
{
    return pTarget != nullptr && pTarget->IsHero() && !pTarget->IsIllusion() &&
        pTarget->GetStatus() == ENTITY_STATUS_ACTIVE && pHero->IsEnemy(pTarget) &&
        pHero->CanSee(pTarget) && pHero->ShouldTarget(pTarget);
}

bool Controlled(IUnitEntity *pTarget)
{
    return pTarget->IsStunned() || pTarget->IsImmobilized() ||
        pTarget->IsPerplexed() || pTarget->IsSilenced();
}
}

void CGameServer::UpdateLocalHeroBotItemResult(IHeroEntity *pHero, SLocalHeroBot &bot)
{
    if (bot.uiPendingItemUID == INVALID_INDEX)
        return;
    IGameEntity *pEntity(GetEntityFromUniqueID(bot.uiPendingItemUID));
    IEntityItem *pItem(pEntity != nullptr ? pEntity->GetAsItem() : nullptr);
    IUnitEntity *pTarget(GetUnitFromUniqueID(bot.uiPendingItemTargetUID));
    if (pTarget == nullptr) pTarget = GetUnitEntity(bot.uiPendingItemTargetIndex);
    const bool bCooldown(pItem != nullptr && pItem->GetCooldownStartTime() != bot.uiPendingItemCooldown &&
        pItem->GetActualRemainingCooldownTime() > 0);
    const bool bBlink(bot.sPendingItemReason == _T("blink_engage") || bot.sPendingItemReason == _T("blink_escape"));
    const bool bRestore(bot.sPendingItemReason == _T("restore"));
    const bool bRune(bot.sPendingItemReason == _T("rune"));
    const bool bHealthPot(bot.sPendingItemReason == _T("health_potion"));
    const bool bManaPot(bot.sPendingItemReason == _T("mana_potion"));
    const bool bConsumable(bRune || bHealthPot || bManaPot);
    const tstring sState(bRune ? _T("State_RunesOfTheBlight") : bHealthPot ? _T("State_HealthPotion") : _T("State_ManaPotion"));
    const float fMoved(Distance(bot.v2PendingItemOrigin, pHero->GetPosition().xy()));
    const float fStepMoved(Distance(bot.v2PendingItemLastPosition, pHero->GetPosition().xy()));
    bot.v2PendingItemLastPosition = pHero->GetPosition().xy();
    const bool bSuccess(bConsumable ? pHero->HasState(EntityRegistry.LookupID(sState)) &&
        (pItem == nullptr || pItem->GetCharges() < bot.uiPendingItemCharges) &&
        (!bRune || (pTarget != nullptr && pTarget->GetStatus() == ENTITY_STATUS_DORMANT)) :
        pItem != nullptr && (bRestore ? pItem->GetCharges() < bot.uiPendingItemCharges :
        bCooldown && (!bBlink || fStepMoved >= 200.0f)));
    if (!bSuccess && (pItem != nullptr || bConsumable) && pHero->GetStatus() == ENTITY_STATUS_ACTIVE &&
        GetGameTime() - bot.uiPendingItemTime < (bRune ? 4500u : 2000u))
        return;

    // Count observed execution, rather than counting a queued command as a cast.
    if (bSuccess)
    {
        ++bot.uiItemUses;
        if (bot.sPendingItemReason == _T("blink_engage")) ++bot.uiBlinkEngages;
        else if (bot.sPendingItemReason == _T("blink_escape")) ++bot.uiBlinkEscapes;
        else if (bot.sPendingItemReason == _T("hex") || bot.sPendingItemReason == _T("retreat_hex")) ++bot.uiHexes;
        else if (bot.sPendingItemReason == _T("silence") || bot.sPendingItemReason == _T("retreat_silence")) ++bot.uiSilences;
        else if (bRestore) ++bot.uiRestores;
        else if (bRune) ++bot.uiRuneUses;
        else if (bHealthPot) ++bot.uiHealthPotions;
        else if (bManaPot) ++bot.uiManaPotions;
        if (bRune) bot.uiActionLockUntil = MIN(bot.uiActionLockUntil, GetGameTime() + 250);
    }
    Console << _T("LocalBotItem: client=") << pHero->GetOwnerClientNumber() << _T(" success=") << bSuccess
        << _T(" item=") << bot.sPendingItemName
        << _T(" reason=") << bot.sPendingItemReason << _T(" time=") << GetGameTime()
        << _T(" target=") << (pTarget != nullptr ? pTarget->GetIndex() : INVALID_INDEX)
        << _T(" moved=") << fMoved << _T(" origin=") << bot.v2PendingItemOrigin
        << _T(" pos=") << pHero->GetPosition() << _T(" mana_before=") << bot.fPendingItemMana
        << _T(" mana=") << pHero->GetMana() << _T(" health_before=") << bot.fPendingItemHealth
        << _T(" health=") << pHero->GetHealth() << _T(" charges_before=") << bot.uiPendingItemCharges
        << _T(" charges=") << (pItem != nullptr ? uint(pItem->GetCharges()) : 0)
        << _T(" cooldown=") << (pItem != nullptr ? pItem->GetActualRemainingCooldownTime() : 0)
        << _T(" target_hex=") << (pTarget != nullptr && pTarget->HasState(EntityRegistry.LookupID(_T("State_Item4K"))))
        << _T(" target_silenced=") << (pTarget != nullptr && pTarget->IsSilenced())
        << _T(" supply_state=") << (bConsumable && pHero->HasState(EntityRegistry.LookupID(sState)))
        << _T(" target_status=") << (pTarget != nullptr ? pTarget->GetStatus() : -1) << newl;
    bot.uiPendingItemUID = INVALID_INDEX;
}

bool CGameServer::OrderLocalHeroBotItem(IHeroEntity *pHero, IEntityItem *pItem, IUnitEntity *pVictim,
    const CVec2f &v2Dest, const tstring &sReason, SLocalHeroBot &bot)
{
    const CVec2f v2Position(pHero->GetPosition().xy());
    bot.uiPendingItemUID = pItem->GetUniqueID();
    bot.uiPendingItemTargetIndex = pVictim != nullptr ? pVictim->GetIndex() : INVALID_INDEX;
    bot.sPendingItemName = pItem->GetTypeName();
    bot.uiPendingItemTargetUID = pVictim != nullptr ? pVictim->GetUniqueID() : INVALID_INDEX;
    bot.uiPendingItemTime = GetGameTime();
    bot.uiPendingItemCooldown = pItem->GetCooldownStartTime();
    bot.uiPendingItemCharges = pItem->GetCharges();
    bot.fPendingItemHealth = pHero->GetHealth();
    bot.fPendingItemMana = pHero->GetMana();
    bot.v2PendingItemOrigin = v2Position;
    bot.v2PendingItemLastPosition = v2Position;
    bot.sPendingItemReason = sReason;
    SUnitCommand cmd(UNITCMD_ABILITY);
    cmd.iClientNumber = pHero->GetOwnerClientNumber();
    cmd.uiParam = pItem->GetSlot();
    cmd.uiIndex = pVictim != nullptr ? pVictim->GetIndex() : INVALID_INDEX;
    cmd.v2Dest = v2Dest;
    pHero->PlayerCommand(cmd);
    bot.uiLastOrder = GetGameTime();
    bot.uiActionLockUntil = GetGameTime() + MAX(500u, pItem->GetAdjustedCastTime() + 150);
    bot.uiTargetUID = INVALID_INDEX;
    Console << _T("LocalBotItemOrder: client=") << pHero->GetOwnerClientNumber()
        << _T(" item=") << pItem->GetTypeName() << _T(" reason=") << sReason
        << _T(" target=") << cmd.uiIndex << _T(" destination=") << v2Dest << newl;
    return true;
}

bool CGameServer::UseLocalHeroBotItems(IHeroEntity *pHero, IUnitEntity *pTarget, bool bTowerDanger,
    const CVec2f &v2Home, SLocalHeroBot &bot)
{
    const tstring &sHero(pHero->GetTypeName());
    if ((sHero != _T("Hero_Pyromancer") && sHero != _T("Hero_Hammerstorm")) || pHero->IsStunned() ||
        pHero->GetBrain().IsCurrentBehaviorChanneling() || GetGameTime() < bot.uiActionLockUntil ||
        bot.uiPendingItemUID != INVALID_INDEX)
        return false;

    const CVec2f v2Position(pHero->GetPosition().xy());
    auto Order = [&](IEntityItem *pItem, IUnitEntity *pVictim, const CVec2f &v2Dest, const tstring &sReason) -> bool
    { return OrderLocalHeroBotItem(pHero, pItem, pVictim, v2Dest, sReason, bot); };

    // Lua's battery policy prefers critical resources or full charges with room
    // for recovery. This asset version heals/restores 15 per charge, rather than
    // the 10-health assumption in the newer Lua script. Save charges at the well.
    IEntityItem *pRestore(ReadyItem(pHero, _T("Item_PowerSupply")));
    if (pRestore == nullptr) pRestore = ReadyItem(pHero, _T("Item_ManaBattery"));
    if (pRestore != nullptr && pRestore->GetCharges() > 0 && !pHero->GetStashAccess())
    {
        const float fAmount(pRestore->GetCharges() * 15.0f);
        const float fMissingHealth(pHero->GetMaxHealth() - pHero->GetHealth());
        const float fMissingMana(pHero->GetMaxMana() - pHero->GetMana());
        const float fUtility((1.0f - pHero->GetHealthPercent()) * 60.0f + (1.0f - pHero->GetManaPercent()) * 40.0f);
        if (pHero->GetHealthPercent() <= 0.35f || pHero->GetManaPercent() <= 0.20f ||
            (fUtility >= 35.0f && fMissingHealth + fMissingMana >= fAmount) ||
            (int(pRestore->GetCharges()) == pRestore->GetMaxCharges() && fMissingHealth >= fAmount && fMissingMana >= fAmount))
            return Order(pRestore, pHero, v2Position, _T("restore"));
    }

    if (sHero != _T("Hero_Pyromancer"))
        return false;

    const UnitList &lUnits(GetUnitList());
    IUnitEntity *pEnemy(ValidHero(pHero, pTarget) ? pTarget : nullptr);
    if (pEnemy == nullptr)
    {
        float fBest(SQR(1450.0f));
        for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
        {
            if (!ValidHero(pHero, *it)) continue;
            float fDistance(DistanceSq(v2Position, (*it)->GetPosition().xy()));
            if (fDistance < fBest) { fBest = fDistance; pEnemy = *it; }
        }
    }

    auto SafeLanding = [&](const CVec2f &v2Land, bool bEngage) -> bool
    {
        if (!IsInBounds(v2Land.x, v2Land.y)) return false;
        CVec3f v3Land(GetTerrainPosition(v2Land));
        v3Land.z += 1.0f;
        STraceInfo trace;
        TraceBox(trace, v3Land, v3Land + CVec3f(0.0f, 0.0f, CONTACT_EPSILON * 1.25f),
            pHero->GetBounds(), TRACE_UNIT_MOVEMENT, pHero->GetWorldIndex());
        if (trace.bStartedInSurface) return false;
        uint uiEnemies(0), uiAllies(1); // Include the blinking hero.
        for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
        {
            IUnitEntity *pUnit(*it);
            if (pUnit->GetStatus() != ENTITY_STATUS_ACTIVE || pUnit == pHero) continue;
            if (pHero->IsEnemy(pUnit))
            {
                if (pUnit->IsTower() && DistanceSq(v2Land, pUnit->GetPosition().xy()) < SQR(pUnit->GetAttackRange() + 180.0f))
                    return false;
                if (pUnit->IsHero() && pHero->CanSee(pUnit) && DistanceSq(v2Land, pUnit->GetPosition().xy()) < SQR(900.0f)) ++uiEnemies;
            }
            else if (pUnit->GetTeam() == pHero->GetTeam() && pUnit->IsHero() &&
                DistanceSq(v2Land, pUnit->GetPosition().xy()) < SQR(1200.0f)) ++uiAllies;
        }
        return !bEngage || uiEnemies <= uiAllies;
    };

    IEntityItem *pBlink(ReadyItem(pHero, _T("Item_PortalKey")));
    const bool bRetreat(bot.bRetreating || bTowerDanger);
    if (bRetreat && pBlink != nullptr && DistanceSq(v2Position, v2Home) > SQR(600.0f))
    {
        const CVec2f v2Direction(Normalize(v2Home - v2Position));
        const float fRange(MIN(pBlink->GetRange() - 16.0f, Distance(v2Position, v2Home)));
        // Shorten a blocked landing rather than blinking into terrain or towers.
        for (float fFraction(1.0f); fFraction >= 0.4f; fFraction -= 0.2f)
        {
            const CVec2f v2Land(v2Position + v2Direction * fRange * fFraction);
            if (DistanceSq(v2Position, v2Land) >= SQR(MAX(200.0f, pBlink->GetMinRange())) && SafeLanding(v2Land, false))
                return Order(pBlink, nullptr, v2Land, _T("blink_escape"));
        }
    }
    if (pEnemy == nullptr) return false;
    // Defensive control may stop a pursuer; offensive items must obey the same
    // tower/route/leash checks as the ordinary attack order.
    if (!bRetreat && !CanLocalHeroBotEngage(pHero, pEnemy, bot)) return false;

    IEntityItem *pHex(ReadyItem(pHero, _T("Item_Morph")));
    IEntityItem *pSilence(ReadyItem(pHero, _T("Item_Silence")));
    const float fDistanceSq(DistanceSq(v2Position, pEnemy->GetPosition().xy()));
    if (!Controlled(pEnemy))
    {
        // Chain control instead of simultaneously spending hex, silence and stun.
        if (pHex != nullptr && fDistanceSq <= SQR(pHex->GetRange()) && pHex->IsValidTarget(pEnemy))
            return Order(pHex, pEnemy, pEnemy->GetPosition().xy(), bRetreat ? _T("retreat_hex") : _T("hex"));
        if (pSilence != nullptr && fDistanceSq <= SQR(pSilence->GetRange()) && pSilence->IsValidTarget(pEnemy))
            return Order(pSilence, pEnemy, pEnemy->GetPosition().xy(), bRetreat ? _T("retreat_silence") : _T("silence"));
    }

    // Keep the escape against a healthy melee hero. A safe finish still
    // leaves enough space to land the follow-up without entering melee reach.
    IEntityAbility *pStun(pHero->GetAbility(1));
    const bool bStun(pStun != nullptr && pStun->GetLevel() > 0 && pStun->CanActivate());
    const float fFollowCost(pHex != nullptr ? pHex->GetCurrentManaCost() : bStun ? pStun->GetCurrentManaCost() : 0.0f);
    const float fFollowRange(bStun ? pStun->GetRange() : pHex != nullptr ? pHex->GetRange() : 0.0f);
    const CAttackType *pAttackType(GetAttackType(pEnemy->GetAttackType()));
    const bool bMelee(pAttackType != nullptr && pAttackType->GetName() == _T("melee"));
    const float fOffset(bMelee ? 500.0f : 250.0f);
    const bool bSafeCommit(!bMelee || (pEnemy->GetHealthPercent() <= 0.50f && pHero->GetHealthPercent() >= 0.70f));
    if (!bRetreat && pBlink != nullptr && (bStun || pHex != nullptr) && pHero->GetHealthPercent() >= 0.55f &&
        bSafeCommit &&
        pHero->GetMana() >= pBlink->GetCurrentManaCost() + fFollowCost &&
        fDistanceSq > MAX(SQR(650.0f), SQR(fFollowRange) * 0.8f) && fDistanceSq <= SQR(pBlink->GetRange() + fOffset))
    {
        const CVec2f v2Desired(pEnemy->GetPosition().xy() - Normalize(pEnemy->GetPosition().xy() - v2Position) * fOffset);
        const float fLength(MIN(pBlink->GetRange() - 16.0f, Distance(v2Position, v2Desired)));
        const CVec2f v2Land(v2Position + Normalize(v2Desired - v2Position) * fLength);
        if (fLength >= MAX(200.0f, pBlink->GetMinRange()) &&
            DistanceSq(v2Land, pEnemy->GetPosition().xy()) <= SQR(fFollowRange) && SafeLanding(v2Land, true))
            return Order(pBlink, nullptr, v2Land, _T("blink_engage"));
    }
    return false;
}
