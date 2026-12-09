// Private-practice fixtures for real consumable, recovery and shopping checks.
#include "game_server_common.h"
#include "c_gameserver.h"
#include "../hon_shared/c_player.h"
#include "../hon_shared/i_heroentity.h"
#include "../hon_shared/i_entityitem.h"
#include "../hon_shared/i_entitystate.h"
#include "../hon_shared/c_proptree.h"
#include "../k2/c_hostserver.h"
#include "../k2/s_traceinfo.h"

EXTERN_CVAR_BOOL(sv_localHeroBotTests);

bool CGameServer::SetupLocalHeroBotSustainTest(int iClientNumber, const tstring &sScenario)
{
    if (sScenario == _T("hit"))
    {
        CPlayer *pPlayer(GetPlayer(iClientNumber));
        CPlayer *pEnemy(GetPlayer(0));
        if (!sv_localHeroBotTests || !IsLocalHeroBotGame() || !m_pHostServer->GetPractice() || pPlayer == nullptr ||
            pPlayer->GetHero() == nullptr || pEnemy == nullptr || pEnemy->GetHero() == nullptr) return false;
        CDamageEvent damage;
        damage.SetAmount(1.0f); damage.SetTargetIndex(pPlayer->GetHero()->GetIndex()); damage.SetAttackerIndex(pEnemy->GetHero()->GetIndex());
        damage.ApplyDamage();
        Console << _T("LocalBotSupplyDamage: applied=") << damage.GetAppliedDamage() << newl;
        return true;
    }
    const tstring sCases(_T(" health health_last mana mana_last rune rune_last healthy health_active mana_active threatened recent_damage no_tree stash zero well channel health_return mana_return gold_return low_gold expensive_goal gold_threat return_cooldown refill refill_existing refill_no_gold refill_full "));
    CPlayer *pPlayer(GetPlayer(iClientNumber));
    if (pPlayer == nullptr || pPlayer->GetHero() == nullptr || sCases.find(SPACE + sScenario + SPACE) == tstring::npos)
        return false;
    const bool bPyromancer(pPlayer->GetHero()->GetTypeName() == _T("Hero_Pyromancer"));
    if (!SetupLocalHeroBotItemTest(iClientNumber, bPyromancer ? _T("hex") : _T("reset"))) return false;
    IHeroEntity *pHero(pPlayer->GetHero());
    IHeroEntity *pTarget(GetPlayer(0)->GetHero());
    SLocalHeroBot &bot(m_mapLocalHeroBots[iClientNumber]);
    pHero->SetExperience(pHero->GetExperienceForLevel(1));
    for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_STASH; ++i)
        if (!IS_PROVISIONAL_SLOT(i)) pHero->RemoveItem(i);
    pHero->ResetCooldowns();
    pPlayer->SetGold(0);
    bot.uiNextBaseReturn = 0;
    bot.uiNextSustainDecision = 0;
    bot.sShopNext = _T("complete");
    const CVec2f v2Home(GetTeam(pHero->GetTeam())->GetHeroSpawnPosition().xy());
    CVec2f v2Origin(8200.0f, 8200.0f);
    if (sScenario.find(_T("return")) != tstring::npos || sScenario == _T("low_gold") ||
        sScenario == _T("expensive_goal") || sScenario == _T("gold_threat")) v2Origin = CVec2f(12000.0f, 12000.0f);
    if (sScenario == _T("well") || sScenario.find(_T("refill")) == 0) v2Origin = v2Home;
    int iSlot(INVENTORY_START_BACKPACK);
    auto Give = [&](const TCHAR *sName, uint uiCharges, bool bStash = false)
    {
        IEntityTool *pTool(pHero->GiveItem(bStash ? INVENTORY_START_STASH + iSlot++ - INVENTORY_START_BACKPACK : iSlot++, EntityRegistry.LookupID(sName), true));
        IEntityItem *pItem(pTool != nullptr ? pTool->GetAsItem() : nullptr);
        if (pItem != nullptr) { pItem->SetPurchaserClientNumber(iClientNumber); pItem->SetCharges(uiCharges); }
    };

    if (sScenario == _T("rune") || sScenario == _T("rune_last"))
    {
        uivector vTrees;
        GetEntitiesInRadius(vTrees, v2Home - CVec2f(2000.0f, 2000.0f), 2000.0f, REGION_TREES);
        for (uivector_cit it(vTrees.begin()); it != vTrees.end(); ++it)
        {
            IVisualEntity *pVisual(GetEntityFromWorldIndex(*it));
            IUnitEntity *pTree(pVisual != nullptr ? pVisual->GetAsUnit() : nullptr);
            if (pTree == nullptr || !pTree->IsType<CPropTree>() || pTree->GetStatus() != ENTITY_STATUS_ACTIVE) continue;
            // Tree lies behind the hero, within cast distance including bounds.
            const CVec2f v2Stand(pTree->GetPosition().xy() - Normalize(v2Home - pTree->GetPosition().xy()) * 125.0f);
            if (DistanceSq(v2Stand, v2Home) < SQR(1200.0f)) continue;
            CVec3f v3Stand(GetTerrainPosition(v2Stand)); v3Stand.z += 1.0f;
            STraceInfo trace;
            TraceBox(trace, v3Stand, v3Stand + CVec3f(0.0f, 0.0f, 1.0f), pHero->GetBounds(), TRACE_UNIT_MOVEMENT, pHero->GetWorldIndex());
            if (trace.bStartedInSurface) continue;
            v2Origin = v2Stand;
            bot.uiSupplyTestTreeIndex = pTree->GetIndex();
            break;
        }
        Give(_T("Item_RunesOfTheBlight"), sScenario == _T("rune_last") ? 1 : 3);
    }
    else if (sScenario == _T("health") || sScenario == _T("health_last") || sScenario == _T("health_active") || sScenario == _T("recent_damage")) Give(_T("Item_HealthPotion"), sScenario == _T("health_last") ? 1 : 2);
    else if (sScenario == _T("mana") || sScenario == _T("mana_last") || sScenario == _T("mana_active")) Give(_T("Item_ManaPotion"), sScenario == _T("mana_last") ? 1 : 2);
    else if (sScenario == _T("no_tree")) Give(_T("Item_RunesOfTheBlight"), 3);
    else if (sScenario == _T("refill_full"))
    {
        for (int i(INVENTORY_START_BACKPACK); i <= INVENTORY_END_STASH; ++i)
        {
            if (IS_PROVISIONAL_SLOT(i)) continue;
            IEntityTool *pTool(pHero->GiveItem(i, EntityRegistry.LookupID(_T("Item_MarkOfTheNovice")), true));
            if (pTool != nullptr) pTool->GetAsItem()->SetPurchaserClientNumber(iClientNumber);
        }
    }
    else if (sScenario.find(_T("return")) == tstring::npos && sScenario != _T("low_gold") && sScenario != _T("expensive_goal") &&
        sScenario != _T("gold_threat") && sScenario != _T("refill") && sScenario != _T("refill_no_gold"))
    {
        const bool bStash(sScenario == _T("stash"));
        const uint uiCharges(sScenario == _T("zero") ? 0 : 1);
        Give(_T("Item_HealthPotion"), uiCharges, bStash);
        Give(_T("Item_ManaPotion"), uiCharges, bStash);
        Give(_T("Item_RunesOfTheBlight"), uiCharges == 0 ? 0 : 3, bStash);
    }

    auto Place = [&](IUnitEntity *pUnit, const CVec2f &v2Pos)
    { pUnit->Unlink(); pUnit->SetPosition(GetTerrainPosition(v2Pos)); pUnit->Link(); };
    Place(pHero, v2Origin);
    Place(pTarget, sScenario == _T("threatened") || sScenario == _T("gold_threat") ? v2Origin + CVec2f(500.0f, 0.0f) : CVec2f(2000.0f, 2000.0f));
    // Remove lane-wave interference from this deliberately isolated fixture.
    const UnitList &lUnits(GetUnitList());
    for (UnitList_cit it(lUnits.begin()); it != lUnits.end(); ++it)
        if ((*it)->IsCreep() && (*it)->GetStatus() == ENTITY_STATUS_ACTIVE && DistanceSq((*it)->GetPosition().xy(), v2Origin) < SQR(1800.0f)) (*it)->Kill();
    pHero->SetHealth(pHero->GetMaxHealth());
    pHero->SetMana(pHero->GetMaxMana());
    const bool bMana(sScenario == _T("mana") || sScenario == _T("mana_last") || sScenario == _T("mana_active") || sScenario == _T("mana_return"));
    if (bMana) pHero->SetMana(0.0f);
    else if (sScenario != _T("healthy") && sScenario != _T("gold_return") && sScenario != _T("low_gold") &&
        sScenario != _T("expensive_goal") && sScenario != _T("gold_threat") && sScenario != _T("return_cooldown") &&
        sScenario.find(_T("refill")) != 0) pHero->SetHealth(pHero->GetMaxHealth() * 0.20f);
    if (sScenario == _T("rune") || sScenario == _T("rune_last") || sScenario == _T("no_tree")) pHero->SetHealth(pHero->GetMaxHealth() * 0.55f);
    if (sScenario == _T("well")) pHero->SetMana(0.0f);
    if (sScenario == _T("health_active")) pHero->ApplyState(EntityRegistry.LookupID(_T("State_HealthPotion")), 1, GetGameTime(), 10000);
    if (sScenario == _T("mana_active")) pHero->ApplyState(EntityRegistry.LookupID(_T("State_ManaPotion")), 1, GetGameTime(), 30000);
    if (sScenario == _T("recent_damage"))
    {
        CDamageEvent damage; damage.SetAmount(1.0f); damage.SetAttackerIndex(pTarget->GetIndex()); damage.SetTargetIndex(pHero->GetIndex()); damage.ApplyDamage();
        bot.fLastSupplyHealth = pHero->GetHealth() + 1.0f;
        bot.fLastSupplyMaxHealth = pHero->GetMaxHealth();
    }
    if (sScenario == _T("no_tree"))
    {
        uivector vTrees; GetEntitiesInRadius(vTrees, v2Origin, 2000.0f, REGION_TREES);
        for (uivector_cit it(vTrees.begin()); it != vTrees.end(); ++it)
        { IVisualEntity *pTree(GetEntityFromWorldIndex(*it)); if (pTree != nullptr && pTree->IsBit()) DeactivateBitEntity(pTree->GetIndex()); }
    }
    if (sScenario == _T("channel"))
    {
        Give(_T("Item_HomecomingStone"), 1);
        SUnitCommand cmd(UNITCMD_ABILITY); cmd.iClientNumber = iClientNumber; cmd.uiParam = iSlot - 1; cmd.v2Dest = v2Home;
        pHero->PlayerCommand(cmd);
    }
    if (sScenario == _T("gold_return") || sScenario == _T("low_gold") || sScenario == _T("expensive_goal") ||
        sScenario == _T("gold_threat") || sScenario == _T("return_cooldown"))
    {
        bot.uiShopGoal = sScenario == _T("expensive_goal") ? 10 : 4;
        pPlayer->SetGold(sScenario == _T("low_gold") ? 1000 : sScenario == _T("expensive_goal") ? 2000 : 3200);
        if (sScenario == _T("return_cooldown")) bot.uiNextBaseReturn = GetGameTime() + 45000;
    }
    if (sScenario.find(_T("refill")) == 0)
    { bot.uiShopGoal = 9; pPlayer->SetGold(sScenario == _T("refill_no_gold") ? 0 : 200); }
    bot.uiNextThink = GetGameTime() + 250;
    Console << _T("LocalBotSustainTest: case=") << sScenario << _T(" client=") << iClientNumber << _T(" time=") << GetGameTime()
        << _T(" origin=") << pHero->GetPosition() << _T(" home=") << v2Home << _T(" health=") << pHero->GetHealth()
        << _T(" mana=") << pHero->GetMana() << _T(" tree=") << bot.uiSupplyTestTreeIndex << newl;
    return true;
}
