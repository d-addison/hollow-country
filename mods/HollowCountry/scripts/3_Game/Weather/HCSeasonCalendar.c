// Pure MMDD policy. February 29 is a valid recurring boundary (leap years).
class HCSeasonCalendar
{
    static bool HCValidMMDD(int mmdd)
    {
        int month = mmdd / 100;
        int day = mmdd % 100;
        if (month < 1 || month > 12 || day < 1) { return false; }
        int maximum = 31;
        if (month == 4 || month == 6 || month == 9 || month == 11) { maximum = 30; }
        if (month == 2) { maximum = 29; }
        return day <= maximum;
    }

    static bool HCInWindow(int mmdd, int startMMDD, int endMMDD)
    {
        if (!HCValidMMDD(mmdd) || !HCValidMMDD(startMMDD) || !HCValidMMDD(endMMDD)) { return false; }
        if (startMMDD > endMMDD) { return mmdd >= startMMDD || mmdd <= endMMDD; }
        return mmdd >= startMMDD && mmdd <= endMMDD;
    }

    static int HCPhaseForMMDD(int mmdd, int springMMDD, int summerMMDD, int autumnMMDD, int winterMMDD)
    {
        if (!HCValidMMDD(mmdd)) { return -1; }
        if (mmdd >= winterMMDD || mmdd < springMMDD) { return 3; }
        if (mmdd >= autumnMMDD) { return 2; }
        if (mmdd >= summerMMDD) { return 1; }
        return 0;
    }
}
