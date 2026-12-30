/* The reader task (nfc.c) and the driver of the reader chip (trf7962a.c)
   against a simulated chip behind the SPI bus: the input says what lies on
   the reader and how the answers are disturbed (noise of any length,
   collisions, cut answers, no memory for a transfer).
   Besides memory errors it checks that
   - no exchange takes for ever (the task watchdog waits 30 s)
   - only a UID that starts with E0 is ever played
   - a figure that stays on the box is not taken for gone by failed transfers */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nfc_copy.c"
#include "trf7962a_regs.h"
#include "esp_timer.h"

#define BUG(...) do { fprintf(stderr, "BUG " __VA_ARGS__); fputc('\n', stderr); abort(); } while (0)
#define PASS 0x7FFD6E5B

int sim_verbose;
static const uint8_t *in;
static size_t in_n;
static jmp_buf end;
static int64_t now_us, fed_us;

struct spi_dev { int mode; };
static struct spi_dev dev[2];
static int n_dev;

static uint8_t regs[32], irq, fifo[1024], rnd[2];
static int fifo_n, fifo_at;    /* the answer still to come */
static bool endless;           /* the noise never stops */
static bool selected, unlocked;
static int read_reg = -1;
static int spi_fails;          /* so many transfers find no memory */
static bool only_data;         /* ... only those that read, not the command before */
static int fifo_most;          /* the FIFO shows at most so many bytes */
static bool disturbed;         /* something else than that went wrong */
static uint64_t tag;           /* on the reader, 0: nothing */
static bool plain;             /* ... without privacy mode */
static bool playing;

double sim_now(void) { return now_us / 1e6; }
int64_t esp_timer_get_time(void) { return now_us; }

static uint8_t next(void)
{
    if (!in_n)
    {
        longjmp(end, 1);
    }
    in_n--;
    return *in++;
}

static void spend(int64_t us)
{
    now_us += us;
    if (now_us - fed_us > 30000000)
    {
        BUG("the watchdog would restart the box");
    }
}

int taskwatch_add(const char *name, uint32_t timeout_ms) { fed_us = now_us; return 0; }
void taskwatch_feed(int id) { fed_us = now_us; }

void vTaskDelay(TickType_t ms)
{
    spend(ms * 1000LL);
    if (ms < 50)
    {
        return;
    }
    uint8_t b = next();
    if (b < 16)
    {
        static const uint64_t tags[] = {0, 0xE004035000112233ULL, 0xE004035044556677ULL, 0xE0040350AABBCCDDULL};
        tag = tags[b & 3];
        plain = (b & 3) == 3;
        unlocked = false;
        disturbed = true; /* until it plays */
    }
}

/* ---- playback ---- */

void pb_play_content(uint64_t uid)
{
    if (uid >> 56 != 0xE0)
    {
        BUG("plays %016llX", (unsigned long long)uid);
    }
    playing = true;
    disturbed = uid != tag;
}
void pb_play_content_token(uint64_t uid, const uint8_t *token) {}
void pb_figure_gone(void)
{
    if (playing && tag && !disturbed)
    {
        BUG("stopped, but the figure is still there");
    }
    playing = false;
}

/* ---- the chip ---- */

static int answer(const uint8_t *tx, int n, uint8_t *rx)
{
    if (!tag || !(regs[REG_CHIP_STATUS_CONTROL] & 0x20) || n < 3)
    {
        return 0;
    }
    if (plain)
    {
        unlocked = true;
        if (tx[1] == 0xB2 || tx[1] == 0xB3)
        {
            memcpy(rx, (uint8_t[]){1, 1, 0, 0}, 4);
            return 4;
        }
    }
    switch (tx[1])
    {
    case 0xB2:
        rnd[0] = now_us >> 3;
        rnd[1] = now_us >> 11;
        memcpy(rx, (uint8_t[]){0, rnd[0], rnd[1], 0, 0}, 5);
        return 5;
    case 0xB3:
        if (n < 8 || ((tx[4] ^ rnd[0]) | (tx[5] ^ rnd[1]) << 8 | (tx[6] ^ rnd[0]) << 16 | (uint32_t)(tx[7] ^ rnd[1]) << 24) != PASS)
        {
            return 0;
        }
        unlocked = true;
        memset(rx, 0, 3);
        return 3;
    case 0x01:
        if (!unlocked)
        {
            return 0;
        }
        memset(rx, 0, 12);
        for (int i = 0; i < 8; i++)
        {
            rx[2 + i] = tag >> (8 * i);
        }
        return 12;
    case 0x20:
        memset(rx, tx[2], 7);
        rx[0] = 0;
        return unlocked ? 7 : 0;
    }
    return 0;
}

static void packet(const uint8_t *tx, int n)
{
    fifo_at = 0;
    endless = false;
    fifo_most = 11;
    fifo_n = answer(tx, n, fifo);
    irq = IRQ_TX_COMPLETE;
    uint8_t b = next();
    if (b < 200)
    {
        return; /* as it should be */
    }
    if (b < 220)
    {
        spi_fails = 1 + next() % 40;
        only_data = b & 1;
        return;
    }
    disturbed = true;
    if (b < 226)
    {
        fifo_n = 0; /* not heard */
    }
    else if (b < 232)
    {
        irq = next(); /* anything, also errors while sending */
    }
    else if (b < 238)
    {
        endless = true;
        fifo_most = b & 1 ? 15 : 11;
        fifo_n = 1 + next();
    }
    else if (b < 246)
    {
        fifo_n = next() * 4;
        for (int i = 0; i < fifo_n; i++)
        {
            fifo[i] = i < 16 ? next() : i;
        }
    }
    else if (fifo_n)
    {
        fifo[next() % fifo_n] ^= next();
        fifo_n -= next() % 3 == 0 ? 1 : 0;
    }
}

static uint8_t get(int reg)
{
    uint8_t v = regs[reg & 31];
    int left = endless ? fifo_most - 3 : fifo_n - fifo_at;
    switch (reg)
    {
    case REG_IRQ_STATUS:
        v = irq;
        irq = 0;
        if (v & IRQ_TX_COMPLETE)
        {
            irq = left > 0 ? IRQ_RX_COMPLETE | IRQ_FIFO_HIGH_OR_LOW : IRQ_NO_RESPONSE;
        }
        break;
    case REG_FIFO_STATUS:
        /* one byte less than there is (see trf7962a_read_packet) */
        v = left - 1 > 11 ? 11 : left > 1 ? left - 1 : 0;
        v = endless && fifo_most > 11 && now_us % 7 == 0 ? fifo_most : v;
        break;
    case REG_FIFO:
        v = left > 0 ? fifo[fifo_at++ % sizeof(fifo)] : 0;
        break;
    }
    return v;
}

void gpio_set_level(int pin, int level)
{
    selected = !level;
    read_reg = -1;
}

esp_err_t spi_bus_add_device(spi_host_device_t host, const spi_device_interface_config_t *cfg, spi_device_handle_t *out)
{
    *out = &dev[n_dev++ & 1];
    (*out)->mode = cfg->mode;
    return ESP_OK;
}

esp_err_t spi_device_polling_transmit(spi_device_handle_t d, spi_transaction_t *t)
{
    spend(20);
    if (!selected)
    {
        BUG("transfer without the chip selected");
    }
    const uint8_t *tx = t->flags & SPI_TRANS_USE_TXDATA ? t->tx_data : t->tx_buffer;
    if (!(t->flags & SPI_TRANS_USE_RXDATA) && spi_fails > 0 && (d->mode == 1 || !only_data))
    {
        /* the driver copies buffers that are not aligned, and finds no memory */
        spi_fails--;
        return 0x101;
    }
    size_t n = t->length / 8;
    if (d->mode == 1)
    {
        for (size_t i = 0; i < n; i++)
        {
            ((uint8_t *)t->rx_buffer)[i] = read_reg < 0 ? 0xFF : get(read_reg);
            read_reg += read_reg >= 0 && read_reg < REG_FIFO;
        }
        return ESP_OK;
    }
    if (tx[0] & COMMAND_B7)
    {
        int cmd = tx[0] & 31;
        if (cmd == CMD_SOFT_INIT)
        {
            memset(regs, 0, sizeof(regs));
            regs[REG_CHIP_STATUS_CONTROL] = 1;
            unlocked = false;
        }
        else if (n > 5)
        {
            if ((tx[3] << 4 | tx[4] >> 4) != (int)n - 5)
            {
                BUG("length %d for %zu bytes", tx[3] << 4 | tx[4] >> 4, n - 5);
            }
            packet(tx + 5, n - 5);
        }
    }
    else if (tx[0] & READ_B6)
    {
        read_reg = tx[0] & 31;
    }
    else if (n == 2)
    {
        regs[tx[0] & 31] = tx[1];
        if ((tx[0] & 31) == REG_CHIP_STATUS_CONTROL && !(tx[1] & 0x20))
        {
            unlocked = false; /* no power, privacy mode again */
        }
    }
    return ESP_OK;
}

static trf7962a_t trf;
trf7962a_t audio_board_get_trf(void) { return trf; }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static struct trf7962a_s keep;
    in = data;
    in_n = size;
    now_us = fed_us = 1000000;
    fifo_n = fifo_at = spi_fails = 0;
    irq = 0;
    endless = unlocked = plain = playing = disturbed = false;
    tag = 0;
    nfc_valid = nfc_together = nfc_other_pending = nfc_gap = nfc_blocked = false;
    nfc_retry = nfc_odd = nfc_search_failures = 0;
    nfc_unlock_pass = -1;
    if (!trf)
    {
        sim_verbose = getenv("VERBOSE") != NULL;
        trf = trf7962a_init(0, 1);
        if (!trf->valid)
        {
            BUG("chip not found");
        }
        keep = *trf;
    }
    *trf = keep;
    if (!setjmp(end))
    {
        nfc_mainthread(trf);
    }
    return 0;
}
