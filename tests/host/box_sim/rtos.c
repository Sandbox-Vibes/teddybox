/* tasks, queues, time and timers of box_sim */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "playback.h"

_Atomic int64_t sim_skipped_us; /* time that nobody had to wait for (days.c) */
/* without the skipped time */
static int64_t lived_us(void)
{
    static int64_t t0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t us = ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
    int64_t zero = 0;
    __atomic_compare_exchange_n(&t0, &zero, us, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return (us - __atomic_load_n(&t0, __ATOMIC_SEQ_CST)) * SIM_SPEED + 1000000;
}
int64_t esp_timer_get_time(void) { return lived_us() + sim_skipped_us; }
TickType_t xTaskGetTickCount(void) { return (TickType_t)(esp_timer_get_time() / 5000); }
void vTaskDelay(TickType_t t) { sim_sleep(t * 5LL); }
void sim_sleep(long long ms) { usleep(ms ? ms * 1000 / SIM_SPEED : 1); }

/* --- queues */
QueueHandle_t playback_requests;
SemaphoreHandle_t sim_queue_init(SemaphoreHandle_t q, int len, int size, int count)
{
    memset(q, 0, sizeof(*q));
    pthread_mutex_init(&q->m, NULL);
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&q->c, &a);
    q->len = len;
    q->size = size;
    q->count = count;
    return q;
}
SemaphoreHandle_t sim_queue_new(int len, int size, int count)
{
    /* like the box: a queue comes from the heap */
    SemaphoreHandle_t q = sim_alloc(sizeof(*q), "queue", size);
    if (!q)
    {
        return NULL;
    }
    sim_queue_init(q, len, size, count);
    q->dynamic = true;
    q->items = calloc(len, size ? size : 1);
    if (len == PB_QUEUE_SIZE && size)
    {
        playback_requests = q;
    }
    return q;
}
void sim_queue_delete(SemaphoreHandle_t q)
{
    free(q->items);
    sim_free(q);
}
static bool wait_(SemaphoreHandle_t q, struct timespec *until)
{
    return until ? pthread_cond_timedwait(&q->c, &q->m, until) != ETIMEDOUT : pthread_cond_wait(&q->c, &q->m) == 0;
}
static struct timespec *deadline(TickType_t ticks, struct timespec *ts)
{
    if (ticks == portMAX_DELAY)
    {
        return NULL;
    }
    clock_gettime(CLOCK_MONOTONIC, ts);
    long long ns = ts->tv_nsec + ticks * 5000000LL / SIM_SPEED;
    ts->tv_sec += ns / 1000000000LL;
    ts->tv_nsec = ns % 1000000000LL;
    return ts;
}
BaseType_t sim_queue_put(SemaphoreHandle_t q, const void *item, TickType_t ticks)
{
    struct timespec ts, *until = deadline(ticks, &ts);
    pthread_mutex_lock(&q->m);
    while (q->count == q->len && ticks && wait_(q, until))
    {
    }
    bool ok = q->count < q->len;
    if (ok)
    {
        if (q->size)
        {
            memcpy(q->items + (q->first + q->count) % q->len * q->size, item, q->size);
        }
        q->count++;
        pthread_cond_broadcast(&q->c);
    }
    pthread_mutex_unlock(&q->m);
    return ok;
}
BaseType_t sim_queue_get(SemaphoreHandle_t q, void *item, TickType_t ticks, bool remove)
{
    struct timespec ts, *until = deadline(ticks, &ts);
    pthread_mutex_lock(&q->m);
    while (!q->count && ticks && wait_(q, until))
    {
    }
    bool ok = q->count > 0;
    if (ok)
    {
        if (q->size)
        {
            memcpy(item, q->items + q->first * q->size, q->size);
        }
        if (remove)
        {
            q->first = (q->first + 1) % q->len;
            q->count--;
            pthread_cond_broadcast(&q->c);
        }
    }
    pthread_mutex_unlock(&q->m);
    return ok;
}
int sim_queue_count(SemaphoreHandle_t q)
{
    pthread_mutex_lock(&q->m);
    int n = q->count;
    pthread_mutex_unlock(&q->m);
    return n;
}
void sim_queue_reset(SemaphoreHandle_t q)
{
    pthread_mutex_lock(&q->m);
    q->count = 0;
    pthread_cond_broadcast(&q->c);
    pthread_mutex_unlock(&q->m);
}

/* --- tasks */
struct sim_task { StaticSemaphore_t note; void (*fn)(void *); void *arg; void *stack; };
static __thread struct sim_task *self;
static void *run(void *p)
{
    self = p;
    self->fn(self->arg);
    BUG("a task function returned");
}
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg, unsigned prio, TaskHandle_t *out, int core)
{
    (void)prio, (void)core;
    void *s = sim_alloc(stack, name, 0);
    if (!s)
    {
        return -1;
    }
    struct sim_task *t = calloc(1, sizeof(*t));
    sim_queue_init(&t->note, 1, 0, 0);
    t->fn = fn;
    t->arg = arg;
    t->stack = s;
    if (out)
    {
        *out = t;
    }
    pthread_t th;
    if (pthread_create(&th, NULL, run, t))
    {
        BUG("pthread_create");
    }
    pthread_detach(th);
    return pdPASS;
}
void vTaskDelete(TaskHandle_t t)
{
    if (t)
    {
        BUG("vTaskDelete of another task");
    }
    /* a notification after this is a use after free */
    sim_free(self->stack);
    free(self);
    pthread_exit(NULL);
}
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    (void)clear;
    return sim_queue_get(&self->note, NULL, ticks, true);
}
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return self; }
void xTaskNotifyGive(TaskHandle_t t) { sim_queue_put(&t->note, NULL, 0); }

/* --- timers */
struct sim_timer { esp_timer_create_args_t a; uint64_t us; };
static void *timer_run(void *p)
{
    struct sim_timer *t = p;
    int64_t next = lived_us();
    while (true)
    {
        next += t->us;
        int64_t now = lived_us();
        if (next > now)
        {
            usleep((next - now) / SIM_SPEED + 1);
        }
        else if (t->a.skip_unhandled_events)
        {
            next = now;
        }
        t->a.callback(t->a.arg);
    }
    return NULL;
}
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *t)
{
    *t = calloc(1, sizeof(**t));
    (*t)->a = *a;
    return ESP_OK;
}
esp_err_t esp_timer_start_periodic(esp_timer_handle_t t, uint64_t us)
{
    t->us = us;
    pthread_t th;
    pthread_create(&th, NULL, timer_run, t);
    return pthread_detach(th) ? ESP_FAIL : ESP_OK;
}
