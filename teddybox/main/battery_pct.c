#include "battery_pct.h"

#define KEPT_MAGIC 0x42504331u /* "BPC1" */

static uint32_t kept_check(const battery_pct_kept_t *k)
{
    uint32_t h = 2166136261u; /* FNV-1a over the words */
    const uint32_t w[] = {k->magic, (uint32_t)k->pct, (uint32_t)k->t_s, (uint32_t)((uint64_t)k->t_s >> 32)};
    for (unsigned i = 0; i < sizeof(w) / sizeof(w[0]); i++)
    {
        h = (h ^ w[i]) * 16777619u;
        h ^= h >> 15;
    }
    return h;
}

void battery_pct_keep(battery_pct_kept_t *k, int pct, int64_t t_s)
{
    k->magic = KEPT_MAGIC;
    k->pct = pct;
    k->t_s = t_s;
    k->check = kept_check(k);
}

void battery_pct_forget(battery_pct_kept_t *k)
{
    k->magic = 0;
}

int battery_pct_kept(const battery_pct_kept_t *k, int64_t now_s, int64_t *t_s)
{
    if (k->magic != KEPT_MAGIC || k->check != kept_check(k) || k->pct < 0 || k->pct > 100 || k->t_s > now_s)
    {
        return -1;
    }
    *t_s = k->t_s;
    return k->pct;
}

void battery_pct_set_prior(battery_pct_t *s, int pct)
{
    s->has_prior = pct >= 0 && pct <= 100;
    s->prior = pct;
}

int battery_pct_update(battery_pct_t *s, int raw, float dt_s)
{
    if (raw < 0)
    {
        /* unknown (charging): the value from before is stale now */
        s->valid = false;
        s->has_prior = false;
        return -1;
    }
    if (!s->valid)
    {
        s->valid = true;
        s->avg = (float)raw;
        s->shown = s->has_prior ? s->prior : raw;
        s->up_for_s = 0;
        s->age_s = 0;
        return s->shown;
    }
    if (dt_s < 0)
    {
        dt_s = 0;
    }
    bool only_start = s->age_s <= BATTERY_PCT_WARMUP_RAW_S;
    s->age_s += dt_s;
    if (only_start && s->age_s > BATTERY_PCT_WARMUP_RAW_S && dt_s >= BATTERY_PCT_WARMUP_GAP_S)
    {
        /* asked rarely (Home Assistant not reached): so far there are only
           readings from the first seconds, with the start load */
        s->avg = (float)raw;
        s->shown = raw;
        return s->shown;
    }
    if (s->age_s <= BATTERY_PCT_WARMUP_S)
    {
        /* start load: follow both ways, average only the settled part */
        if (s->age_s <= BATTERY_PCT_WARMUP_RAW_S)
        {
            s->avg = (float)raw;
            if (s->has_prior)
            {
                s->shown = s->prior;
                return s->shown;
            }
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
