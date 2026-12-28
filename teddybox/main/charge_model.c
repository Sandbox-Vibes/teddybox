#include "charge_model.h"

static int clamp(int v)
{
    return v < CHARGE_FULL_MIN_MIN ? CHARGE_FULL_MIN_MIN : v > CHARGE_FULL_MIN_MAX ? CHARGE_FULL_MIN_MAX : v;
}

int charge_full_min_stored(int v)
{
    return v < CHARGE_FULL_MIN_MIN || v > CHARGE_FULL_MIN_MAX ? CHARGE_FULL_MIN_DEFAULT : v;
}

int charge_needed_min(int start_pct, int full_min)
{
    if (start_pct < 0)
    {
        start_pct = 0;
    }
    if (start_pct > 100)
    {
        start_pct = 100;
    }
    return clamp(full_min) * (100 - start_pct) / 100;
}

int charge_ended_full(int start_pct, int dur_min, int full_min)
{
    return dur_min >= charge_needed_min(start_pct, full_min) && dur_min >= CHARGE_FULL_SESSION_MIN;
}

int charge_light_full_min(int start_pct, int full_min)
{
    int need = charge_needed_min(start_pct, full_min);
    return need > CHARGE_FULL_SESSION_MIN ? need : CHARGE_FULL_SESSION_MIN;
}

int charge_learn(int full_min, int start_pct, int end_pct, int dur_min)
{
    full_min = clamp(full_min);
    if (start_pct < 0 || end_pct < 0 || dur_min < 10)
    {
        return full_min;
    }
    int gained = end_pct - start_pct;
    if (gained < 15)
    {
        return full_min; /* too little to say anything */
    }
    /* minutes 100 % would have taken at this rate */
    int est = dur_min * 100 / gained;
    if (end_pct < 95 && dur_min < full_min)
    {
        /* not full: the whole time was charging, a fair estimate; move half way */
        return clamp((full_min + est) / 2);
    }
    /* full at the end: it may have stood full for a while, so the rate was at
       least this; only ever shortens the estimate */
    return est < full_min ? clamp((full_min + est) / 2) : full_min;
}

int charge_cap_pct(int start_pct, int dur_min, int full_min, int full)
{
    if (full || start_pct < 0 || dur_min < 0)
    {
        return -1;
    }
    int cap = start_pct + dur_min * 100 / clamp(full_min);
    return cap > 100 ? 100 : cap;
}

int charge_unlocks(long long start_s, long long lock_s, long long now_s)
{
    /* after a power loss the clock starts again and lock_s is anything */
    long long from = lock_s > start_s && lock_s <= now_s ? lock_s : start_s;
    return now_s - from >= CHARGE_UNLOCK_S;
}

void charge_dv_reset(charge_dv_t *s)
{
    *s = (charge_dv_t){0};
}

bool charge_dv_step(charge_dv_t *s, int mv, int chg_mv, int dur_min, bool running)
{
    if (running || mv <= 0)
    {
        return false;
    }
    if (s->peak_mv && (chg_mv < s->peak_chg_mv - CHARGE_DV_SUPPLY_MV || mv < s->peak_mv - CHARGE_DV_MAX_MV))
    {
        charge_dv_reset(s);
    }
    const int prev = s->prev_mv, prev2 = s->prev2_mv;
    s->prev2_mv = prev;
    s->prev_mv = mv;
    s->readings++;
    /* only what three readings in a row reached is a peak */
    int low = mv < prev ? mv : prev;
    low = low < prev2 ? low : prev2;
    if (low > s->peak_mv)
    {
        s->peak_mv = low;
        s->peak_chg_mv = chg_mv;
        s->below = 0;
    }
    else if (s->peak_mv - mv >= CHARGE_DV_MV && mv - prev < CHARGE_DV_RISE_MV)
    {
        s->below++;
    }
    else
    {
        s->below = 0;
    }
    return s->below >= CHARGE_DV_READINGS && s->readings >= CHARGE_DV_MIN_READINGS &&
           dur_min >= CHARGE_FULL_SESSION_MIN;
}

int charge_full_min_from_dv(int start_pct, int full_at_min)
{
    if (start_pct < 0 || start_pct > 50 || full_at_min <= 0)
    {
        return -1;
    }
    return clamp(full_at_min * 100 / (100 - start_pct));
}
