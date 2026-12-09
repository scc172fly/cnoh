// Native versions of honteam Lua itemBehaviors.lua consumables and
// behaviorLib.lua HealAtWell and accumulated shopping gold.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "c_localherobotprofile.h"
#include "../hon_shared/c_player.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_entityitem.h"
#include "../hon_shared/c_itemdefinition.h"
#include "../hon_shared/c_proptree.h"

namespace
{
IEntityItem *Supply(IHeroEntity *pHero, const tstring &sName, bool bCarried = true)
{
    for (int i(INVENTORY_START_BACKPACK); i <= (bCarried ? INVENTORY_END_BACKPACK : INVENTORY_END_STASH); ++i)
    {
        IEntityItem *pItem(pHero->GetItem(i));
        if (IS_PROVISIONAL_SLOT(i) || pItem == nullptr || pItem->IsRecipe() || pItem->GetTypeName() != sName ||
            !pItem->BelongsToClient(pHero->GetOwnerClientNumber()) || pItem->GetCharges() == 0) continue;
        if (!bCarried || pItem->CanActivate()) return pItem;
    }
    return nullptr;
}

bool HasRegen(IHeroEntity *pHero, const TCHAR *sState)
{
    return pHero->HasState(EntityRegistry.LookupID(sState));
}

bool Threatened(IHeroEntity *pHero)
{
    const UnitList &lUnits(Game.GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
    {
        IUnitEntity *pEnemy(*it);
        if (pEnemy->GetStatus() != ENTITY_STATUS_ACTIVE || !pHero->IsEnemy(pEnemy) || !pHero->CanSee(pEnemy)) continue;
        const float fRange(pEnemy->GetAttackRange() + 325.0f);
        const float fDistanceSq(DistanceSq(pEnemy->GetPosition().xy(), pHero->GetPosition().xy()));
        if (pEnemy->IsHero() && fDistanceSq < SQR(MAX(900.0f, fRange))) return true;
        if (pEnemy->IsTower() && fDistanceSq < SQR(fRange)) return true;
        if (pEnemy->IsCreep() || pEnemy->GetTeam() == TEAM_NEUTRAL)
        {
            const uint uiTarget(pEnemy->GetCurrentAttackBehaviorTarget());
            // Lua ignores lane creeps already occupied attacking another unit.
            if ((uiTarget == pHero->GetIndex() || uiTarget == INVALID_INDEX) && fDistanceSq < SQR(fRange)) return true;
        }
    }
    return false;
}

void RecoverOrder(IHeroEntity *pHero, const CVec2f &v2Home, bool bDanger, uint uiNow, uint &uiLastOrder)
{
    if (uiLastOrder != INVALID_TIME && uiNow - uiLastOrder < 1000) return;
    SUnitCommand cmd(bDanger ? UNITCMD_MOVE : UNITCMD_STOP);
    cmd.iClientNumber = pHero->GetOwnerClientNumber();
    cmd.v2Dest = pHero->GetPosition().xy() + Normalize(v2Home - pHero->GetPosition().xy()) * 600.0f;
    pHero->PlayerCommand(cmd);
    uiLastOrder = uiNow;
}
}

bool CGameServer::SustainLocalHeroBot(CPlayer *pPlayer, IHeroEntity *pHero, const CVec2f &v2Home, SLocalHeroBot &bot)
{
    const uint uiNow(GetGameTime());
    const tstring &sHero(pHero->GetTypeName());
    const bool bNewProfile(sHero != _T("Hero_Legionnaire") && sHero != _T("Hero_Pestilence") &&
        FindLocalHeroAbilityProfile(sHero) != nullptr);
    const bool bUsesSupplies(bNewProfile || sHero == _T("Hero_Pyromancer") || sHero == _T("Hero_Hammerstorm"));
    const bool bAtHome(pHero->GetStashAccess() && DistanceSq(pHero->GetPosition().xy(), v2Home) < SQR(900.0f));
    const bool bHealthRegen(HasRegen(pHero, _T("State_HealthPotion")) || HasRegen(pHero, _T("State_RunesOfTheBlight")));
    const bool bManaRegen(HasRegen(pHero, _T("State_ManaPotion")));
    const bool bDanger(Threatened(pHero));
    if ((bot.fLastSupplyMaxHealth == pHero->GetMaxHealth() && bot.fLastSupplyHealth > pHero->GetHealth() + 0.5f) ||
        (bot.bHadHealthRegen && !bHealthRegen && pHero->GetHealthPercent() < 0.95f) ||
        (bot.bHadManaRegen && !bManaRegen && pHero->GetManaPercent() < 0.90f))
        bot.uiLastSupplyDamage = uiNow;
    bot.bHadHealthRegen = bHealthRegen;
    bot.bHadManaRegen = bManaRegen;
    bot.fLastSupplyHealth = pHero->GetHealth();
    bot.fLastSupplyMaxHealth = pHero->GetMaxHealth();
    const bool bRecentDamage(bot.uiLastSupplyDamage != INVALID_TIME && uiNow - bot.uiLastSupplyDamage < 2500);

    if (bUsesSupplies && !bAtHome && !bot.bThreatRetreating && !pHero->IsStunned() && !pHero->IsPerplexed() &&
        !pHero->GetBrain().IsCurrentBehaviorChanneling() && bot.uiPendingItemUID == INVALID_INDEX)
    {
        const float fMissingHealth(pHero->GetMaxHealth() - pHero->GetHealth());
        const float fMissingMana(pHero->GetMaxMana() - pHero->GetMana());
        if (!bDanger && !bRecentDamage)
        {
            IEntityItem *pHealth(Supply(pHero, _T("Item_HealthPotion")));
            if (!bHealthRegen && pHealth != nullptr &&
                fMissingHealth >= MIN(400.0f, pHero->GetMaxHealth() * 0.55f))
                return OrderLocalHeroBotItem(pHero, pHealth, pHero, pHero->GetPosition().xy(), _T("health_potion"), bot);

            IEntityItem *pRunes(Supply(pHero, _T("Item_RunesOfTheBlight")));
            if (!bHealthRegen && pRunes != nullptr && fMissingHealth >= 115.0f + pHero->GetHealthRegen() * 4.0f)
            {
                uivector vTrees;
                GetEntitiesInRadius(vTrees, pHero->GetPosition().xy(), 450.0f, REGION_TREES);
                IUnitEntity *pBest(nullptr);
                float fBest(FAR_AWAY);
                const CVec2f v2Back(Normalize(v2Home - pHero->GetPosition().xy()));
                for (uivector_cit it(vTrees.begin()); it != vTrees.end(); ++it)
                {
                    IVisualEntity *pVisual(GetEntityFromWorldIndex(*it));
                    IUnitEntity *pTree(pVisual != nullptr ? pVisual->GetAsUnit() : nullptr);
                    if (pTree == nullptr || !pTree->IsType<CPropTree>() || pTree->GetStatus() != ENTITY_STATUS_ACTIVE ||
                        !pHero->CanSee(pTree) || !pRunes->IsValidTarget(pTree)) continue;
                    const CVec2f v2Offset(pTree->GetPosition().xy() - pHero->GetPosition().xy());
                    const float fDistanceSq(DistanceSq(pTree->GetPosition().xy(), pHero->GetPosition().xy()));
                    // Lua's safe-tree cone faces backward, away from the lane.
                    if (DotProduct(Normalize(v2Offset), v2Back) < 0.5f ||
                        (pHero->GetHealthPercent() <= 0.30f && fDistanceSq > SQR(160.0f))) continue;
                    if (fDistanceSq < fBest) { fBest = fDistanceSq; pBest = pTree; }
                }
                if (pBest != nullptr)
                {
                    OrderLocalHeroBotItem(pHero, pRunes, pBest, pBest->GetPosition().xy(), _T("rune"), bot);
                    const uint uiApproach(uint(sqrt(fBest) / MAX(100.0f, pHero->GetMoveSpeed()) * 1000.0f));
                    bot.uiActionLockUntil = uiNow + MIN(4000u, uiApproach + 1250);
                    return true;
                }
            }

            IEntityItem *pMana(Supply(pHero, _T("Item_ManaPotion")));
            if (!bManaRegen && pMana != nullptr && fMissingMana >= 100.0f + pHero->GetManaRegen() * 5.0f)
                return OrderLocalHeroBotItem(pHero, pMana, pHero, pHero->GetPosition().xy(), _T("mana_potion"), bot);
        }
    }

    if (bot.bRetreating)
    {
        // Shopping ran first. Reaching 85% health halfway home must not cancel
        // a shopping trip, and an empty mana pool must not immediately leave.
        if (bAtHome && pHero->GetHealthPercent() >= 0.95f && pHero->GetManaPercent() >= 0.90f)
        {
            bot.bRetreating = false;
            bot.v2Waypoint = V2_ZERO;
            bot.uiLastOrder = INVALID_TIME;
            ++bot.uiRecoveries;
            Console << _T("LocalBotSustain: client=") << pPlayer->GetClientNumber() << _T(" completed_return reason=")
                << bot.sReturnReason << _T(" health=") << pHero->GetHealthPercent() << _T(" mana=") << pHero->GetManaPercent() << newl;
            bot.sReturnReason = _T("none");
            if (bot.sShopStatus == _T("recover_before_store"))
            {
                // Give shopping the next decision before issuing a lane order
                // that could take the hero out of stash range.
                bot.uiNextShop = uiNow;
                return true;
            }
        }
        return false;
    }

    if (uiNow >= bot.uiNextSustainDecision)
    {
        bot.uiNextSustainDecision = uiNow + 1000;
        bot.uiNextItemCost = GetLocalHeroBotNextItemCost(pHero, bot);
        const bool bHealthSupply(bHealthRegen || Supply(pHero, _T("Item_HealthPotion")) != nullptr ||
            Supply(pHero, _T("Item_RunesOfTheBlight")) != nullptr);
        const bool bManaSupply(bManaRegen || Supply(pHero, _T("Item_ManaPotion")) != nullptr);
        tstring sReason;
        if (pHero->GetHealthPercent() <= 0.30f || (pHero->GetHealthPercent() <= 0.45f && !bHealthSupply)) sReason = _T("health");
        else if (pHero->GetManaPercent() <= 0.18f && pHero->GetMaxMana() - pHero->GetMana() >= 120.0f && !bManaSupply) sReason = _T("mana");
        else if (!bAtHome && !bDanger && uiNow >= bot.uiNextBaseReturn && bot.uiNextItemCost != INVALID_INDEX &&
            bot.uiNextItemCost > 0 && pPlayer->GetGold() >= MAX(1200u, bot.uiNextItemCost)) sReason = _T("equipment");
        if (!sReason.empty() && !bAtHome)
        {
            bot.bRetreating = true;
            bot.sReturnReason = sReason;
            bot.uiLastOrder = INVALID_TIME;
            ++bot.uiRetreats;
            ++bot.uiBaseReturns;
            if (sReason == _T("equipment")) ++bot.uiGoldReturns;
            if (sReason == _T("mana")) ++bot.uiManaReturns;
            Console << _T("LocalBotSustain: client=") << pPlayer->GetClientNumber() << _T(" return_reason=") << sReason
                << _T(" gold=") << pPlayer->GetGold() << _T(" next_item_cost=") << bot.uiNextItemCost << newl;
            return false;
        }
    }

    // Protect drinkable regeneration and finish recovering at the well. Runes
    // continue healing through damage, but still shouldn't initiate a fight.
    if (bot.bThreatRetreating && !bAtHome) return false;
    if ((bAtHome && (pHero->GetHealthPercent() < 0.95f || pHero->GetManaPercent() < 0.90f)) ||
        (bHealthRegen && pHero->GetHealthPercent() < 0.85f) ||
        (bManaRegen && pHero->GetManaPercent() < 0.50f))
    {
        RecoverOrder(pHero, v2Home, !bAtHome && bDanger, uiNow, bot.uiLastOrder);
        return true;
    }
    return false;
}

bool CGameServer::RefillLocalHeroBotSupplies(CPlayer *pPlayer, IHeroEntity *pHero, SLocalHeroBot &bot)
{
    if (!pHero->GetStashAccess() ||
        pHero->GetLevel() > 8 || bot.uiShopGoal >= 12 || GetGameTime() < bot.uiNextSupplyBuy) return false;
    const TCHAR *asSupplies[] = { _T("Item_HealthPotion"), _T("Item_ManaPotion") };
    for (uint ui(0); ui < 2; ++ui)
    {
        if (Supply(pHero, asSupplies[ui], false) != nullptr) continue;
        CItemDefinition *pDef(EntityRegistry.GetDefinition<CItemDefinition>(asSupplies[ui]));
        if (pDef == nullptr || pPlayer->GetGold() < uint(pDef->GetCost())) continue;
        bool bSpace(false);
        for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_STASH; ++i)
            if (!IS_PROVISIONAL_SLOT(i) && pHero->GetItem(i) == nullptr) bSpace = true;
        if (!bSpace) return false; // Never sell equipment just to stock a potion.
        ushort unShop(INVALID_ENT_TYPE);
        int iSlot(-1);
        if (!pHero->GetAccessableShop(asSupplies[ui], unShop, iSlot) || !pHero->CanAccessItem(asSupplies[ui])) continue;
        const uint uiGold(pPlayer->GetGold());
        if (!PurchaseItem(pPlayer->GetClientNumber(), pHero->GetIndex(), unShop, iSlot)) continue;
        ++bot.uiSupplyPurchases;
        ++bot.uiPurchases;
        bot.uiGoldSpent += uiGold - pPlayer->GetGold();
        bot.uiNextSupplyBuy = GetGameTime() + 500;
        bot.sShopStatus = _T("buying");
        Console << _T("LocalBotSupplyBuy: client=") << pPlayer->GetClientNumber() << _T(" item=") << asSupplies[ui]
            << _T(" cost=") << uiGold - pPlayer->GetGold() << _T(" gold=") << pPlayer->GetGold() << newl;
        return true;
    }
    return false;
}
