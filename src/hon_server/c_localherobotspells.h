#pragma once

namespace LocalBotSpells
{
bool CanLastHit(IHeroEntity *pHero, IUnitEntity *pVictim, float fDistanceSq);
const TCHAR *ChooseUltimate(IHeroEntity *pHero, IUnitEntity *pTarget, IEntityAbility *pReserve,
    const UnitList &lUnits, CVec2f &v2Aim);

// Fire down an open lane only at a visible attacker committed to an ally.
// This order does not alter the lane assignment or count as an arrival.
IUnitEntity *FindCoverShot(IHeroEntity *pHero, IEntityAbility *pArrow, const UnitList &lUnits,
    CVec2f &v2Aim);

struct SRescue
{
    IUnitEntity *pAlly;
    bool bUltimate;
};
SRescue FindRescue(IHeroEntity *pHero, IEntityAbility *pHeal, const TCHAR *sState, const UnitList &lUnits);
}
