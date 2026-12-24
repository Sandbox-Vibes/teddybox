/* tls_slot.c on pthreads: one holder at a time, a waiting task gets the
   slot from a long holder that watches tls_slot_wanted(), timeouts */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "tls_slot.h"

static int fails;
#define CHECK(c, name)                                                                                                 \
    do                                                                                                                 \
    {                                                                                                                  \
        if (c)                                                                                                         \
            printf("ok   %s\n", name);                                                                                 \
        else                                                                                                           \
        {                                                                                                              \
            printf("FAIL %s\n", name);                                                                                 \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* ---- a long holder like the RTNL connection ---- */
static volatile int rtnl_stop, rtnl_has_slot, rtnl_gave_up;

static void *rtnl_like(void *arg)
{
    (void)arg;
    bool slot = tls_slot_take("RTNL", 0);
    rtnl_has_slot = slot;
    while (!rtnl_stop && slot)
    {
        if (tls_slot_wanted())
        {
            rtnl_gave_up = 1; /* before the give: the waiter checks it */
            rtnl_has_slot = 0;
            tls_slot_give(true);
            slot = false;
        }
        usleep(100 * 1000); /* rtnl.c checks every 100 ms */
    }
    tls_slot_give(slot);
    return NULL;
}

/* ---- many users at once: never two holders ---- */
static volatile int in_use, overlap, rounds;

static void *hammer(void *arg)
{
    const char *who = arg;
    for (int i = 0; i < 200; i++)
    {
        bool slot = tls_slot_take(who, 5000);
        if (!slot)
        {
            continue;
        }
        if (__atomic_add_fetch(&in_use, 1, __ATOMIC_SEQ_CST) != 1)
        {
            overlap = 1;
        }
        usleep(200);
        __atomic_sub_fetch(&in_use, 1, __ATOMIC_SEQ_CST);
        __atomic_add_fetch(&rounds, 1, __ATOMIC_SEQ_CST);
        tls_slot_give(true);
    }
    return NULL;
}

int main(void)
{
    /* free slot */
    bool a = tls_slot_take("A", 0);
    CHECK(a, "free slot is taken at once");
    CHECK(tls_slot_holder() && !strcmp(tls_slot_holder(), "A"), "holder is named");
    CHECK(!tls_slot_take("B", 0), "second user without waiting: not taken");
    CHECK(!tls_slot_wanted(), "nobody waits after a try without waiting");
    long long t0 = now_ms();
    CHECK(!tls_slot_take("B", 150), "second user times out while held");
    long long waited = now_ms() - t0;
    CHECK(waited >= 140 && waited < 1000, "timeout is about the wait asked for");
    CHECK(!tls_slot_wanted(), "no waiter left after the timeout");
    tls_slot_give(a);
    CHECK(tls_slot_holder() == NULL, "given back: free");
    tls_slot_give(false); /* not taken: no effect */
    CHECK(tls_slot_take("C", 0), "give(false) changes nothing: the slot is taken once");
    CHECK(!tls_slot_take("D", 0), "and not a second time");
    tls_slot_give(true);

    /* a request while a long holder (RTNL) is connected */
    pthread_t r;
    pthread_create(&r, NULL, rtnl_like, NULL);
    while (!rtnl_has_slot)
    {
        usleep(1000);
    }
    t0 = now_ms();
    bool c = tls_slot_take("cloud request", 20000);
    long long got_after = now_ms() - t0;
    CHECK(c, "cloud request gets the slot from RTNL");
    CHECK(rtnl_gave_up, "RTNL closed because someone waited");
    CHECK(got_after < 300, "within the RTNL poll interval");
    CHECK(!strcmp(tls_slot_holder(), "cloud request"), "holder is the request now");
    tls_slot_give(c);
    rtnl_stop = 1;
    pthread_join(r, NULL);

    /* many users */
    pthread_t h[4];
    const char *names[4] = {"cloud", "RTNL", "check", "firmware"};
    for (int i = 0; i < 4; i++)
    {
        pthread_create(&h[i], NULL, hammer, (void *)names[i]);
    }
    for (int i = 0; i < 4; i++)
    {
        pthread_join(h[i], NULL);
    }
    CHECK(!overlap, "four users, 800 rounds: never two holders");
    CHECK(rounds == 800, "every round got the slot");
    CHECK(tls_slot_holder() == NULL && !tls_slot_wanted(), "free and nobody waiting at the end");

    printf(fails ? "tls_slot: %d FAILED\n" : "tls_slot: all ok\n", fails);
    return fails != 0;
}
