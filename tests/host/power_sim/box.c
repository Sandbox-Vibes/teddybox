/* box_sim on a real file system, and the power goes away: after any sector
   the firmware writes while figures are downloaded, played and swapped. Then
   the box starts again with the card as it is: the file system must be
   sound and a figure must play completely with the right data. The damage
   of all cuts adds up on the same card.
     ./box [seed] [cuts] [-v] */
#define SIM_STORY
#include "../box_sim/sim.c"
#include <sys/mman.h>
#include <sys/wait.h>
#include "fat.h"

#define CUT 77
static char card_file[64];
void sd_new(void) { card_new(card_file, sim_rnd(2) ? 4096 : 1024); }
void sd_remove(void) { unlink(card_file); }

/* what teddyCloud has outlives the box */
static struct { uint32_t id; int blocks; } *cloud;
static void cloud_keep(void)
{
    for (int i = 0; i < FIGURES; i++)
    {
        cloud[i].id = figure[i].id;
        cloud[i].blocks = figure[i].blocks;
    }
}
static void power_off(void)
{
    cloud_keep();
    _exit(CUT);
}
static void sound(const char *when)
{
    const char *text = card_check(NULL);
    if (*text)
    {
        BUG("%s: %s", when, text);
    }
}
/* a new version at teddyCloud, as freshness.c's park_outdated() */
static void outdated(int i)
{
    char old[72], tmp[72];
    char *file = pb_build_filename(UID(i));
    snprintf(old, sizeof(old), "%s.old", file);
    snprintf(tmp, sizeof(tmp), "%s.tmp", file);
    new_content(i, figure[i].id + 16);
    cloud_keep();
    WAIT(idle() && !taf_verify_running(), 60000, "idle");
    struct stat st;
    if (sim_stat(file, &st) == 0 && pb_check_file(file) == PB_ERR_GOOD_FILE)
    {
        sim_unlink(old);
        sim_rename(file, old);
        sim_unlink(tmp);
    }
    else
    {
        sim_unlink(file);
    }
    sim_free(file);
}
static void one_start(bool last)
{
    for (int i = 0; i < FIGURES; i++)
    {
        figure[i] = make_content(cloud[i].id, cloud[i].blocks);
    }
    card_open(card_file);
    sound("card after the power failure");
    card_mount();
    card_power_off = power_off;
    faults = "w";
    tmp_may_stay = true;
    if (!last && sim_rnd(4) == 0)
    {
        card_cut_at = 1 + sim_rnd(150); /* already while it recovers */
    }
    switch_on();
    after_the_storm();
    if (!last && !card_cut_at)
    {
        NOTE("power goes away soon");
        card_cut_at = card_writes + 1 + sim_rnd(200);
    }
    for (int i = 0; i < (last ? 6 : 20); i++)
    {
        for (int n = sim_rnd(4); n > 0; n--)
        {
            outdated(sim_rnd(FIGURES));
        }
        storm();
        after_the_storm();
    }
    sound("card at the end");
    if (!last)
    {
        power_off();
    }
}
int main(int argc, char **argv)
{
    unsigned first = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
    int cuts = argc > 2 ? atoi(argv[2]) : 20;
    verbose = argc > 3;
    setvbuf(stdout, NULL, _IOLBF, 0);
    seed = first * 1000;
    snprintf(card_file, sizeof(card_file), "/dev/shm/tb_card_%d", (int)getpid());
    cloud = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    for (int i = 0; i < FIGURES; i++)
    {
        new_content(i, 0x1000 + i);
    }
    cloud_keep();
    if (fork() == 0)
    {
        new_card();
        _exit(0);
    }
    wait(NULL);
    for (round_no = 1; round_no <= (unsigned)cuts + 1; round_no++)
    {
        seed = first * 1000 + round_no;
        pid_t pid = fork();
        if (pid == 0)
        {
            sim_rnd_reset();
            one_start(round_no > (unsigned)cuts);
            _exit(0);
        }
        int status;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != (round_no <= (unsigned)cuts ? CUT : 0))
        {
            printf("power_sim: seed %u failed at power failure %u (card: %s)\n", first, round_no, card_file);
            return 1;
        }
    }
    long lost;
    card_open(card_file);
    card_check(&lost);
    sd_remove();
    printf("power_sim: seed %u ok: %d power failures, %ld clusters lost (space only)\n", first, cuts, lost);
    return 0;
}
