// Expose the survey's anchor policy without duplicating its holdout/route rules.
modded class HCXAISiteSurvey
{
    vector HCHolidaySiteAnchor(HCXAISite site)
    {
        return this.HCSiteAnchor(site);
    }
}

modded class HCHolidaySiteQuery
{
    override bool HCActiveSiteNear(vector point, float radius)
    {
        HCXAISiteDirector director = HCXAISiteDirector.Active();
        if (!director || director.Phase() != "run") { return false; }
        array<ref HCXAISiteState> states = director.States();
        if (!states) { return false; }
        // Refuse overflow rather than treating an incomplete scan as clear.
        if (states.Count() > 256) { return true; }
        for (int i = 0; i < states.Count() && i < 256; i++)
        {
            HCXAISiteState state = states[i];
            if (!state || !state.Site || !state.Qualified || state.Failed || state.Completed || !state.Patrol || !state.Patrol.m_HCLive) { continue; }
            vector anchor = director.HCHolidaySiteAnchor(state.Site);
            float distanceSq = HCHolidayPolicy.HCDistanceSq(point, anchor);
            if (distanceSq < radius * radius) { return true; }
        }
        return false;
    }
}
