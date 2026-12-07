#include "battery_pct.h"

int battery_pct_update(battery_pct_t *s, int raw, float dt_s)
{
    if (raw < 0)
    {
        s->valid = false;
        return -1;
    }
    if (!s->valid)
    {
        s->valid = true;
        s->avg = (float)raw;
        s->shown = raw;
        s->up_for_s = 0;
        s->age_s = 0;
        return raw;
    }
    if (dt_s < 0)
    {
        dt_s = 0;
    }
    s->age_s += dt_s;
    if (s->age_s <= BATTERY_PCT_WARMUP_S)
    {
        /* start load: follow both ways, average only the settled part */
        if (s->age_s <= BATTERY_PCT_WARMUP_RAW_S)
        {
            s->avg = (float)raw;
        }
        else
        {
            s->avg += (raw - s->avg) * (dt_s / (BATTERY_PCT_WARMUP_TAU_S + dt_s));
        }
        s->shown = (int)(s->avg + 0.5f);
        return s->shown;
    }
    s->avg += (raw - s->avg) * (dt_s / (BATTERY_PCT_TAU_S + dt_s));
    int avg = (int)(s->avg + 0.5f);
    if (avg < s->shown)
    {
        s->shown = avg;
        s->up_for_s = 0;
    }
    else if (avg >= s->shown + BATTERY_PCT_UP_MIN)
    {
        s->up_for_s += dt_s;
        if (s->up_for_s >= BATTERY_PCT_UP_HOLD_S)
        {
            s->shown = avg;
            s->up_for_s = 0;
        }
    }
    else
    {
        s->up_for_s = 0;
    }
    return s->shown;
}
