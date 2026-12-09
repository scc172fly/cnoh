// Native shopping policy based on honteam/bots Community revision 566be1a8:
// heroes/pyromancer_main.lua item stages and behaviorLib.lua shopping behavior.
// The Lua VM is not required. Purchases, sales and combinations use normal rules.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "c_localherobotprofile.h"
#include "../hon_shared/c_player.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_entityitem.h"
#include "../hon_shared/c_itemdefinition.h"
#include "../hon_shared/i_shopentity.h"
#include "../hon_shared/c_shopdefinition.h"
#include "../hon_shared/c_shopinfo.h"

namespace
{
struct SShopGoal
{
    const TCHAR *sStage;
    const TCHAR *sItem;
    uint uiCount;
};
const SShopGoal s_aPyromancerBuild[] = {
    { _T("starting"), _T("Item_RunesOfTheBlight"), 1 },
    { _T("starting"), _T("Item_ManaBattery"), 1 },
    { _T("starting"), _T("Item_MarkOfTheNovice"), 1 },
    { _T("starting"), _T("Item_MinorTotem"), 2 },
    { _T("lane"), _T("Item_Marchers"), 1 },
    { _T("lane"), _T("Item_PowerSupply"), 1 },
    { _T("lane"), _T("Item_ApprenticesRobe"), 1 },
    { _T("lane"), _T("Item_Steamboots"), 1 },
    { _T("lane"), _T("Item_Scarab"), 1 },
    { _T("mid"), _T("Item_Weapon1"), 1 },
    { _T("mid"), _T("Item_PortalKey"), 1 },
    { _T("mid"), _T("Item_Weapon1"), 1 },
    { _T("late"), _T("Item_Silence"), 1 },
    { _T("late"), _T("Item_Beastheart"), 1 },
    { _T("late"), _T("Item_AxeOfTheMalphai"), 1 },
    { _T("late"), _T("Item_BehemothsHeart"), 1 },
    { _T("late"), _T("Item_Confluence"), 1 },
    { _T("late"), _T("Item_Morph"), 1 }
};
const SShopGoal s_aHammerstormBuild[] = {
    { _T("starting"), _T("Item_RunesOfTheBlight"), 1 },
    { _T("starting"), _T("Item_IronBuckler"), 1 },
    { _T("starting"), _T("Item_ManaBattery"), 1 },
    { _T("lane"), _T("Item_Marchers"), 1 },
    { _T("lane"), _T("Item_PowerSupply"), 1 },
    { _T("lane"), _T("Item_Steamboots"), 1 },
    { _T("mid"), _T("Item_Shield2"), 1 },
    { _T("mid"), _T("Item_LifeSteal5"), 1 },
    { _T("late"), _T("Item_Pierce"), 1 }
};
const SShopGoal s_aMeleeControlBuild[] = {
    { _T("starting"), _T("Item_RunesOfTheBlight"), 1 },
    { _T("starting"), _T("Item_IronBuckler"), 1 },
    { _T("starting"), _T("Item_ManaBattery"), 1 },
    { _T("lane"), _T("Item_Marchers"), 1 },
    { _T("lane"), _T("Item_PowerSupply"), 1 },
    { _T("lane"), _T("Item_Steamboots"), 1 }
};
const SShopGoal s_aStrengthGoals[] = {
    { _T("mid"), _T("Item_Shield2"), 1 },
    { _T("mid"), _T("Item_LifeSteal5"), 1 },
    { _T("late"), _T("Item_Pierce"), 1 }
};
const SShopGoal s_aAgilityGoals[] = {
    { _T("mid"), _T("Item_Critical1"), 1 },
    { _T("mid"), _T("Item_StrengthAgility"), 1 },
    { _T("late"), _T("Item_Pierce"), 1 }
};
const SShopGoal s_aIntelligenceGoals[] = {
    { _T("mid"), _T("Item_Weapon1"), 1 },
    { _T("mid"), _T("Item_Silence"), 1 },
    { _T("late"), _T("Item_Morph"), 1 }
};

struct SShopBuild
{
    const SShopGoal *pOpening;
    uint uiOpeningCount;
    const SShopGoal *pLate{nullptr};
    uint uiLateCount{0};

    uint Count() const { return uiOpeningCount + uiLateCount; }
    const SShopGoal &Goal(uint uiIndex) const
    {
        return uiIndex < uiOpeningCount ? pOpening[uiIndex] : pLate[uiIndex - uiOpeningCount];
    }
};

SShopBuild ShopBuildFor(IHeroEntity *pHero)
{
    const tstring &sHero(pHero->GetTypeName());
    if (sHero == _T("Hero_Pyromancer"))
        return { s_aPyromancerBuild, sizeof(s_aPyromancerBuild) / sizeof(s_aPyromancerBuild[0]) };
    if (sHero == _T("Hero_Hammerstorm"))
        return { s_aHammerstormBuild, sizeof(s_aHammerstormBuild) / sizeof(s_aHammerstormBuild[0]) };
    if (FindLocalHeroAbilityProfile(sHero) == nullptr)
        return { nullptr, 0 };
    const uint uiOpeningCount(sizeof(s_aMeleeControlBuild) / sizeof(s_aMeleeControlBuild[0]));
    if (sHero == _T("Hero_Legionnaire") || sHero == _T("Hero_Pestilence"))
        return { s_aMeleeControlBuild, uiOpeningCount };
    if (pHero->IsAttribute(ATTRIBUTE_STRENGTH))
        return { s_aMeleeControlBuild, uiOpeningCount, s_aStrengthGoals, sizeof(s_aStrengthGoals) / sizeof(s_aStrengthGoals[0]) };
    if (pHero->IsAttribute(ATTRIBUTE_AGILITY))
        return { s_aMeleeControlBuild, uiOpeningCount, s_aAgilityGoals, sizeof(s_aAgilityGoals) / sizeof(s_aAgilityGoals[0]) };
    return { s_aMeleeControlBuild, uiOpeningCount, s_aIntelligenceGoals, sizeof(s_aIntelligenceGoals) / sizeof(s_aIntelligenceGoals[0]) };
}

struct SItemPlan
{
    ushort unType;
    uint uiOwned;
    uint uiRecipe;
    uint uiCost;
    bool bValid;
    bool bAuto;
    vector<SItemPlan> vChildren;
    SItemPlan(ushort unID = INVALID_ENT_TYPE) : unType(unID), uiOwned(INVALID_INDEX),
        uiRecipe(INVALID_INDEX), uiCost(0), bValid(false), bAuto(false) {}
};

IEntityItem *FindOwned(IHeroEntity *pHero, ushort unType, bool bRecipe, const set<uint> &setUsed, bool bFullCharges)
{
    for (int iSlot(INVENTORY_START_BACKPACK); iSlot <= INVENTORY_END_STASH; ++iSlot)
    {
        IEntityItem *pItem(pHero->GetItem(iSlot));
        if (IS_PROVISIONAL_SLOT(iSlot) || pItem == nullptr || pItem->GetType() != unType ||
            pItem->IsRecipe() != bRecipe || !pItem->BelongsToClient(pHero->GetOwnerClientNumber()) ||
            setUsed.count(pItem->GetUniqueID()) != 0)
            continue;
        if (bFullCharges && pItem->GetRechargeable() && pItem->GetInitialCharges() > 0 &&
            pItem->GetCharges() < pItem->GetInitialCharges())
            continue;
        return pItem;
    }
    return nullptr;
}

bool OwnsGoal(IHeroEntity *pHero, const SShopGoal &goal)
{
    set<uint> setUsed;
    for (uint ui(0); ui < goal.uiCount; ++ui)
    {
        IEntityItem *pItem(FindOwned(pHero, EntityRegistry.LookupID(goal.sItem), false, setUsed, true));
        if (pItem == nullptr)
            return false;
        setUsed.insert(pItem->GetUniqueID());
    }
    return true;
}

// Reserve each owned item once, including duplicate components. Compare recipe
// variants by remaining cost, so existing boots/robes are consumed before buying.
SItemPlan PlanItem(IHeroEntity *pHero, ushort unType, set<uint> &setUsed, uint uiDepth, bool bGoal = false)
{
    SItemPlan plan(unType);
    if (uiDepth > 16)
        return plan;
    CItemDefinition *pDef(EntityRegistry.GetDefinition<CItemDefinition>(unType));
    if (pDef == nullptr)
        return plan;
    IEntityItem *pOwned(FindOwned(pHero, unType, false, setUsed, bGoal));
    if (pOwned != nullptr)
    {
        plan.uiOwned = pOwned->GetUniqueID();
        plan.bValid = true;
        setUsed.insert(plan.uiOwned);
        return plan;
    }
    plan.bAuto = pDef->GetAutoAssemble();
    if (pDef->GetComponentsSize() == 0)
    {
        plan.uiCost = pDef->GetCost();
        plan.bValid = !plan.bAuto;
        return plan;
    }
    set<uint> setBest;
    for (uint uiVariant(0); uiVariant < pDef->GetComponentsSize(); ++uiVariant)
    {
        SItemPlan candidate(unType);
        candidate.bValid = true;
        candidate.bAuto = plan.bAuto;
        set<uint> setCandidate(setUsed);
        if (!plan.bAuto)
        {
            IEntityItem *pRecipe(FindOwned(pHero, unType, true, setCandidate, false));
            if (pRecipe != nullptr)
            {
                candidate.uiRecipe = pRecipe->GetUniqueID();
                setCandidate.insert(candidate.uiRecipe);
            }
            else
                candidate.uiCost = pDef->GetCost();
        }
        const tsvector &vComponents(pDef->GetComponents(uiVariant));
        for (tsvector_cit it(vComponents.begin()); it != vComponents.end(); ++it)
        {
            SItemPlan child(PlanItem(pHero, EntityRegistry.LookupID(*it), setCandidate, uiDepth + 1));
            candidate.bValid = candidate.bValid && child.bValid;
            candidate.uiCost += child.uiCost;
            candidate.vChildren.push_back(child);
        }
        if (candidate.bValid && (!plan.bValid || candidate.uiCost < plan.uiCost))
        {
            plan = candidate;
            setBest = setCandidate;
        }
    }
    if (plan.bValid)
        setUsed = setBest;
    return plan;
}

// Work on the deepest unfinished recipe; a basic missing child is its next SKU.
const SItemPlan *NextCraft(const SItemPlan &plan)
{
    for (vector<SItemPlan>::const_iterator it(plan.vChildren.begin()); it != plan.vChildren.end(); ++it)
        if (it->uiOwned == INVALID_INDEX && !it->vChildren.empty())
            return NextCraft(*it);
    return &plan;
}

ushort NextPurchase(const SItemPlan &craft)
{
    for (const SItemPlan &part : craft.vChildren)
        if (part.uiOwned == INVALID_INDEX)
            return part.unType;
    // Manual recipes still need to be bought when their listed price is zero.
    return !craft.bAuto && craft.uiRecipe == INVALID_INDEX ? craft.unType : INVALID_ENT_TYPE;
}

ushort NextStorePurchase(IHeroEntity *pHero, const SShopGoal &goal, ushort unStore, uint uiGold)
{
    if (goal.uiCount != 1)
        return INVALID_ENT_TYPE;

    set<uint> setUsed;
    const SItemPlan plan(PlanItem(pHero, EntityRegistry.LookupID(goal.sItem), setUsed, 0, true));
    if (!plan.bValid || plan.uiOwned != INVALID_INDEX || plan.uiCost > uiGold)
        return INVALID_ENT_TYPE;

    const ushort unItem(NextPurchase(*NextCraft(plan)));
    if (unItem == INVALID_ENT_TYPE)
        return INVALID_ENT_TYPE;
    const tstring &sItem(EntityRegistry.LookupName(unItem));
    ushort unShop(INVALID_ENT_TYPE);
    int iShopSlot(-1);
    if (!pHero->GetAccessableShop(sItem, unShop, iShopSlot) || unShop != unStore || !pHero->CanAccessItem(sItem))
        return INVALID_ENT_TYPE;

    for (int iSlot(INVENTORY_START_BACKPACK); iSlot <= INVENTORY_END_BACKPACK; ++iSlot)
        if (pHero->GetItem(iSlot) == nullptr)
            return unItem;
    return INVALID_ENT_TYPE;
}

int FindSlot(IHeroEntity *pHero, uint uiUID)
{
    if (uiUID == INVALID_INDEX)
        return -1;
    for (int iSlot(INVENTORY_START_BACKPACK); iSlot <= INVENTORY_END_STASH; ++iSlot)
    {
        IEntityItem *pItem(pHero->GetItem(iSlot));
        if (!IS_PROVISIONAL_SLOT(iSlot) && pItem != nullptr && pItem->GetUniqueID() == uiUID)
            return iSlot;
    }
    return -1;
}

int ItemPriority(IEntityItem *pItem, bool bEarlySupplies = false)
{
    if (pItem == nullptr || pItem->IsRecipe())
        return -1;
    const tstring &sName(pItem->GetTypeName());
    if (sName == _T("Item_Steamboots") || sName == _T("Item_Marchers"))
        return 1000000 + pItem->GetTotalCost();
    if (sName == _T("Item_PortalKey"))
        return 900000;
    if (bEarlySupplies)
    {
        if (sName == _T("Item_PowerSupply") || sName == _T("Item_ManaBattery")) return 70000;
        if (sName == _T("Item_HealthPotion")) return 65000;
        if (sName == _T("Item_ManaPotion")) return 60000;
        if (sName == _T("Item_RunesOfTheBlight")) return 55000;
    }
    return pItem->GetTotalCost();
}

void ShopMove(IHeroEntity *pHero, const CVec2f &v2Destination)
{
    SUnitCommand cmd(UNITCMD_MOVE);
    cmd.iClientNumber = pHero->GetOwnerClientNumber();
    cmd.v2Dest = v2Destination;
    pHero->PlayerCommand(cmd);
}
}

uint CGameServer::GetLocalHeroBotNextItemCost(IHeroEntity *pHero, const SLocalHeroBot &bot)
{
    if (!bot.bShopInitialized)
        return INVALID_INDEX;
    const SShopBuild build(ShopBuildFor(pHero));
    uint uiGoal(bot.uiShopGoal);
    while (uiGoal < build.Count() && OwnsGoal(pHero, build.Goal(uiGoal))) ++uiGoal;
    if (uiGoal >= build.Count()) return INVALID_INDEX;
    const SShopGoal &goal(build.Goal(uiGoal));
    set<uint> setUsed;
    uint uiCost(0);
    for (uint ui(0); ui < goal.uiCount; ++ui)
    {
        SItemPlan plan(PlanItem(pHero, EntityRegistry.LookupID(goal.sItem), setUsed, 0, true));
        if (!plan.bValid) return INVALID_INDEX;
        uiCost += plan.uiCost;
    }
    return uiCost;
}

bool CGameServer::ShopLocalHeroBot(CPlayer *pPlayer, IHeroEntity *pHero, SLocalHeroBot &bot)
{
    const SShopBuild build(ShopBuildFor(pHero));
    if (build.Count() == 0)
    {
        bot.sShopStatus = _T("unsupported_hero");
        return false;
    }
    auto Buy = [&](ushort unType, ushort unShop, int iSlot) -> bool
    {
        const uint uiGold(pPlayer->GetGold());
        if (!PurchaseItem(pPlayer->GetClientNumber(), pHero->GetIndex(), unShop, iSlot))
            return false;
        ++bot.uiPurchases;
        bot.uiGoldSpent += uiGold - pPlayer->GetGold();
        Console << _T("LocalBotShop: client=") << pPlayer->GetClientNumber() << _T(" stage=")
            << build.Goal(bot.uiShopGoal).sStage << _T(" bought=") << EntityRegistry.LookupName(unType)
            << _T(" cost=") << uiGold - pPlayer->GetGold() << _T(" gold=") << pPlayer->GetGold() << newl;
        return true;
    };

    // This older game sells several late-game components only at a physical
    // secret shop. Buy every reachable part of the current recipe that fits
    // before returning home to organize and assemble it.
    if (bot.uiShopStoreUID != INVALID_INDEX)
    {
        CTeamInfo *pTeam(GetTeam(pPlayer->GetTeam()));
        if (pTeam == nullptr)
            return false;
        if (GetGameTime() < bot.uiNextShop)
            return true;
        bot.uiNextShop = GetGameTime() + 500;
        IUnitEntity *pStore(GetUnitFromUniqueID(bot.uiShopStoreUID));
        if (pHero->GetHealthPercent() < 0.60f && !bot.bRetreating)
        {
            bot.bRetreating = true;
            ++bot.uiRetreats;
        }
        if (pStore == nullptr || GetGameTime() >= bot.uiShopTripEnd || bot.bRetreating)
            bot.bShopReturning = true;
        if (bot.bShopReturning)
        {
            if (pHero->GetStashAccess())
            {
                bot.uiShopStoreUID = INVALID_INDEX;
                bot.uiShopTripItem = INVALID_ENT_TYPE;
                bot.bShopReturning = false;
                bot.uiNextShop = GetGameTime();
                bot.sShopStatus = _T("organizing");
                Console << _T("LocalBotShop: client=") << pPlayer->GetClientNumber() << _T(" returned_from_store") << newl;
            }
            else
            {
                ShopMove(pHero, pTeam->GetHeroSpawnPosition().xy());
                bot.sShopStatus = _T("return_base");
            }
            return true;
        }
        ushort unShop(INVALID_ENT_TYPE);
        int iSlot(-1);
        const tstring &sItem(EntityRegistry.LookupName(ushort(bot.uiShopTripItem)));
        if (pHero->GetAccessableShop(sItem, unShop, iSlot) && pHero->CanAccessItem(sItem))
        {
            if (Buy(ushort(bot.uiShopTripItem), unShop, iSlot))
            {
                const SShopGoal &goal(build.Goal(bot.uiShopGoal));
                const ushort unNext(NextStorePurchase(pHero, goal, unShop, pPlayer->GetGold()));
                if (unNext != INVALID_ENT_TYPE)
                {
                    bot.uiShopTripItem = unNext;
                    bot.sShopStatus = _T("buying");
                    pHero->PlayerCommand(SUnitCommand(UNITCMD_STOP));
                    Console << _T("LocalBotShop: client=") << pPlayer->GetClientNumber()
                        << _T(" continue_store item=") << EntityRegistry.LookupName(unNext) << newl;
                    return true;
                }
            }
            bot.bShopReturning = true;
            ShopMove(pHero, pTeam->GetHeroSpawnPosition().xy());
            bot.sShopStatus = _T("return_base");
        }
        else
        {
            ShopMove(pHero, pStore->GetPosition().xy());
            bot.sShopStatus = _T("travel_store");
        }
        return true;
    }
    if (!pHero->GetStashAccess())
    {
        bot.sShopStatus = _T("away_from_base");
        return false;
    }
    if (!pHero->GetCanCarryItems() || pHero->HasUnitFlags(UNIT_FLAG_LOCKED_BACKPACK) || pHero->IsIllusion())
    {
        bot.sShopStatus = _T("inventory_locked");
        return false;
    }
    if (GetGameTime() < bot.uiNextShop)
        return bot.sShopStatus == _T("buying") || bot.sShopStatus == _T("organizing");
    bot.uiNextShop = GetGameTime() + 500;

    if (!bot.bShopInitialized)
    {
        // Lua DetermineBuyState resumes after the latest already-owned goal.
        for (uint ui(0); ui < build.Count(); ++ui)
            if (OwnsGoal(pHero, build.Goal(ui)))
                bot.uiShopGoal = ui + 1;
        bot.bShopInitialized = true;
    }
    while (bot.uiShopGoal < build.Count() && OwnsGoal(pHero, build.Goal(bot.uiShopGoal)))
    {
        Console << _T("LocalBotShop: client=") << pPlayer->GetClientNumber() << _T(" completed=")
            << build.Goal(bot.uiShopGoal).sItem << newl;
        ++bot.uiShopGoal;
    }
    bot.sShopNext = bot.uiShopGoal < build.Count() ? build.Goal(bot.uiShopGoal).sItem : _T("complete");
    bot.sShopStatus = bot.uiShopGoal < build.Count() ? _T("no_gold") : _T("complete");

    if (bot.uiShopGoal < build.Count())
    {
        const SShopGoal &goal(build.Goal(bot.uiShopGoal));
        set<uint> setUsed;
        vector<SItemPlan> vPlans;
        uint uiCost(0);
        bool bValid(true);
        for (uint ui(0); ui < goal.uiCount; ++ui)
        {
            SItemPlan plan(PlanItem(pHero, EntityRegistry.LookupID(goal.sItem), setUsed, 0, true));
            uiCost += plan.uiCost;
            bValid = bValid && plan.bValid;
            vPlans.push_back(plan);
        }
        if (!bValid)
            bot.sShopStatus = _T("invalid_definition");
        else if (uiCost <= pPlayer->GetGold())
        {
            const SItemPlan *pCraft(nullptr);
            for (vector<SItemPlan>::const_iterator it(vPlans.begin()); it != vPlans.end(); ++it)
                if (it->uiOwned == INVALID_INDEX) { pCraft = NextCraft(*it); break; }
            if (pCraft == nullptr)
                return false;

            // Recipes only combine within one domain. Bring required existing
            // components and recipe paper into the backpack, one move per tick.
            set<uint> setGather;
            for (vector<SItemPlan>::const_iterator it(pCraft->vChildren.begin()); it != pCraft->vChildren.end(); ++it)
                if (it->uiOwned != INVALID_INDEX) setGather.insert(it->uiOwned);
            if (pCraft->uiRecipe != INVALID_INDEX) setGather.insert(pCraft->uiRecipe);
            for (set<uint>::const_iterator it(setGather.begin()); it != setGather.end(); ++it)
            {
                int iSource(FindSlot(pHero, *it));
                if (iSource < INVENTORY_START_STASH)
                    continue;
                for (int iDest(INVENTORY_START_BACKPACK); iDest <= INVENTORY_END_BACKPACK; ++iDest)
                {
                    IEntityItem *pOld(pHero->GetItem(iDest));
                    if (pOld != nullptr && (setGather.count(pOld->GetUniqueID()) != 0 || pOld->GetNoStash()))
                        continue;
                    MoveItem(pPlayer->GetClientNumber(), pHero->GetIndex(), iSource, iDest);
                    bot.sShopStatus = _T("organizing");
                    return true;
                }
                bot.sShopStatus = _T("no_space");
                return false;
            }

            const ushort unBuy(NextPurchase(*pCraft));
            if (unBuy == INVALID_ENT_TYPE)
            {
                // All parts exist, including a previously purchased recipe.
                // CheckRecipes owns consumption and construction of the result.
                for (set<uint>::const_iterator it(setGather.begin()); it != setGather.end(); ++it)
                {
                    int iSlot(FindSlot(pHero, *it));
                    if (iSlot >= 0) pHero->CheckRecipes(iSlot);
                }
                bot.sShopStatus = _T("organizing");
                return true;
            }

            const tstring &sBuy(EntityRegistry.LookupName(unBuy));
            ushort unShop(INVALID_ENT_TYPE);
            int iShopSlot(-1);
            CTeamInfo *pTeam(GetTeam(pPlayer->GetTeam()));
            CShopInfo *pStock(pTeam != nullptr ? pTeam->GetShopInfo() : nullptr);
            if (pStock != nullptr && pStock->GetStockRemaining(unBuy) == 0)
            {
                bot.sShopStatus = _T("out_of_stock");
                return false;
            }
            if (!pHero->GetAccessableShop(sBuy, unShop, iShopSlot) || !pHero->CanAccessItem(sBuy))
            {
                CShopDefinition *pSecret(EntityRegistry.GetDefinition<CShopDefinition>(_T("Shop_Secret")));
                if (pSecret != nullptr &&
                    std::find(pSecret->GetItems().begin(), pSecret->GetItems().end(), sBuy) != pSecret->GetItems().end() &&
                    pHero->GetHealthPercent() >= 0.85f)
                {
                    // Sustain must finish the committed fountain return before
                    // a new journey can start. Otherwise the active retreat
                    // cancels the store trip and shopping immediately retries.
                    if (bot.bRetreating)
                    {
                        bot.sShopStatus = _T("recover_before_store");
                        return false;
                    }

                    // Make room for components sold on this visit. If stash
                    // space runs out, a trip with at least one slot can proceed.
                    uint uiStoreParts(0);
                    for (const SItemPlan &part : pCraft->vChildren)
                        if (part.uiOwned == INVALID_INDEX &&
                            std::find(pSecret->GetItems().begin(), pSecret->GetItems().end(),
                                EntityRegistry.LookupName(part.unType)) != pSecret->GetItems().end())
                            ++uiStoreParts;
                    uint uiEmpty(0);
                    int iStash(-1), iStore(-1), iWorst(INT_MAX);
                    for (int iSlot(INVENTORY_START_BACKPACK); iSlot <= INVENTORY_END_BACKPACK; ++iSlot)
                    {
                        IEntityItem *pItem(pHero->GetItem(iSlot));
                        if (pItem == nullptr) ++uiEmpty;
                        else if (!pItem->GetNoStash() && setUsed.count(pItem->GetUniqueID()) == 0 && ItemPriority(pItem) < iWorst)
                        { iStore = iSlot; iWorst = ItemPriority(pItem); }
                    }
                    for (int iSlot(INVENTORY_START_STASH); iSlot <= INVENTORY_END_STASH; ++iSlot)
                        if (pHero->GetItem(iSlot) == nullptr) { iStash = iSlot; break; }
                    if (uiEmpty < MAX(1u, uiStoreParts) && iStore >= 0 && iStash >= 0)
                    {
                        MoveItem(pPlayer->GetClientNumber(), pHero->GetIndex(), iStore, iStash);
                        bot.sShopStatus = _T("organizing");
                        return true;
                    }
                    if (uiEmpty == 0)
                    {
                        bot.sShopStatus = _T("no_space");
                        return false;
                    }
                    IUnitEntity *pStore(nullptr);
                    const tstring sStore(pPlayer->GetTeam() == TEAM_1 ? _T("Building_LegionStore") : _T("Building_HellbourneStore"));
                    const UnitList &lUnits(GetUnitList());
                    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
                        if ((*it)->GetTypeName() == sStore && (*it)->GetStatus() == ENTITY_STATUS_ACTIVE)
                        {
                            if (pStore == nullptr || DistanceSq((*it)->GetPosition().xy(), pHero->GetPosition().xy()) <
                                DistanceSq(pStore->GetPosition().xy(), pHero->GetPosition().xy())) pStore = *it;
                        }
                    if (pStore != nullptr)
                    {
                        bot.uiShopStoreUID = pStore->GetUniqueID();
                        bot.uiShopTripItem = unBuy;
                        bot.uiShopTripEnd = GetGameTime() + 60000;
                        bot.bShopReturning = false;
                        bot.sShopStatus = _T("travel_store");
                        ShopMove(pHero, pStore->GetPosition().xy());
                        Console << _T("LocalBotShop: client=") << pPlayer->GetClientNumber()
                            << _T(" travel_store item=") << sBuy << _T(" position=") << pStore->GetPosition() << newl;
                        return true;
                    }
                }
                bot.sShopStatus = _T("shop_unavailable");
                return false;
            }
            bool bSpace(false);
            for (int iSlot(INVENTORY_START_BACKPACK); iSlot <= INVENTORY_END_STASH; ++iSlot)
            {
                if (IS_PROVISIONAL_SLOT(iSlot)) continue;
                IEntityItem *pItem(pHero->GetItem(iSlot));
                if (pItem == nullptr || pItem->CanStack(unBuy, pPlayer->GetClientNumber())) bSpace = true;
            }
            if (!bSpace)
            {
                // Like Lua SellLowestItems, replace an obsolete cheap item only
                // when necessary. Never sell reserved components, boots/portal,
                // recipes, other players' items, or gear dearer than this goal.
                int iSell(-1), iLowest(INT_MAX);
                CItemDefinition *pGoalDef(EntityRegistry.GetDefinition<CItemDefinition>(goal.sItem));
                for (int iSlot(INVENTORY_START_BACKPACK); iSlot <= INVENTORY_END_STASH; ++iSlot)
                {
                    IEntityItem *pItem(pHero->GetItem(iSlot));
                    if (IS_PROVISIONAL_SLOT(iSlot) || pItem == nullptr || pItem->IsRecipe() ||
                        pItem->GetPurchaserClientNumber() != pPlayer->GetClientNumber() || pItem->GetNoSell() ||
                        setUsed.count(pItem->GetUniqueID()) != 0 || ItemPriority(pItem) >= 900000 ||
                        !pHero->CanSellItem(pItem, pPlayer->GetClientNumber()) ||
                        pItem->GetTotalCost() >= int(pGoalDef->GetTotalCost()))
                        continue;
                    if (pItem->GetTotalCost() < iLowest) { iLowest = pItem->GetTotalCost(); iSell = iSlot; }
                }
                if (iSell >= 0)
                {
                    const tstring sSold(pHero->GetItem(iSell)->GetTypeName());
                    SellItem(pPlayer->GetClientNumber(), pHero->GetIndex(), iSell);
                    if (pHero->GetItem(iSell) == nullptr)
                    {
                        ++bot.uiSales;
                        Console << _T("LocalBotShop: client=") << pPlayer->GetClientNumber() << _T(" sold=") << sSold << newl;
                        bot.sShopStatus = _T("organizing");
                        return true;
                    }
                }
                bot.sShopStatus = _T("no_space");
                return false;
            }
            if (Buy(unBuy, unShop, iShopSlot))
            {
                bot.sShopStatus = _T("buying");
                return true;
            }
            bot.sShopStatus = _T("purchase_rejected");
            return false;
        }
    }

    if (RefillLocalHeroBotSupplies(pPlayer, pHero, bot)) return true;

    // Lua sorts usable inventory before leaving base: boots, portal, then the
    // most valuable assembled gear. Never move stash items during lane combat.
    const bool bEarlySupplies(pHero->GetLevel() <= 8 && (build.uiLateCount > 0 ?
        bot.uiShopGoal <= build.uiOpeningCount : bot.uiShopGoal < 12));
    for (int iDest(INVENTORY_START_BACKPACK); iDest <= INVENTORY_END_BACKPACK; ++iDest)
    {
        int iBest(iDest);
        for (int iSlot(iDest + 1); iSlot <= INVENTORY_END_STASH; ++iSlot)
        {
            IEntityItem *pItem(pHero->GetItem(iSlot));
            if (IS_PROVISIONAL_SLOT(iSlot) || pItem == nullptr || !pItem->BelongsToClient(pPlayer->GetClientNumber())) continue;
            if (ItemPriority(pItem, bEarlySupplies) > ItemPriority(pHero->GetItem(iBest), bEarlySupplies)) iBest = iSlot;
        }
        IEntityItem *pOld(pHero->GetItem(iDest));
        if (iBest != iDest && !(iBest >= INVENTORY_START_STASH && pOld != nullptr && pOld->GetNoStash()))
        {
            MoveItem(pPlayer->GetClientNumber(), pHero->GetIndex(), iBest, iDest);
            bot.sShopStatus = _T("organizing");
            return true;
        }
    }
    return false;
}
