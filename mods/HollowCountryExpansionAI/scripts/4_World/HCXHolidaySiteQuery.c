// Expose the survey's anchor policy without duplicating its holdout/route rules.
modded class HCXAISiteSurvey
{
    vector HCHolidaySiteAnchor(HCXAISite site)
    {
        // A route site without waypoints has no anchor; the origin is far from every holiday site.
        if (site.Kind != "holdout" && (!site.Waypoints || site.Waypoints.Count() < 1)) { return vector.Zero; }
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
        if (states.Count() > 1024) { return true; }
        for (int i = 0; i < states.Count() && i < 1024; i++)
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
