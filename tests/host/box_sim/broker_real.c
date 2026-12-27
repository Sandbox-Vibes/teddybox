/* broker.c with a real mosquitto instead of our own server (included there,
   make mosquitto MOSQUITTO=/usr/sbin/mosquitto): it stores, forwards and
   comes back after a restart as the real one does. Home Assistant is a second
   client that sees everything. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

const char *const broker_name[] = {"ok", "refuses", "gone", "silent", "drops", "rubbish", "stuck", "denies"};
atomic_int broker_mode, broker_volume = -1, broker_discoveries, broker_states, broker_connects;
atomic_bool broker_online, broker_retained;
#define BASE "teddybox/020000000001"
static struct { pid_t pid; int port; char dir[64]; } *srv; /* outlives the starts of the box */
static bool stopped;

static int dial(void)
{
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(srv->port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (connect(s, (struct sockaddr *)&a, sizeof(a)))
    {
        close(s);
        return -1;
    }
    return s;
}
static void server_start(void)
{
    char conf[100];
    snprintf(conf, sizeof(conf), "%s/conf", srv->dir);
    pid_t p = fork();
    if (!p)
    {
        char *log = getenv("MOSQUITTO_LOG");
        int fd = open(log ? log : "/dev/null", O_WRONLY | O_CREAT | O_APPEND, 0644);
        dup2(fd, 1), dup2(fd, 2);
        for (int i = 3; i < 200; i++)
        {
            close(i);
        }
        execl(getenv("MOSQUITTO"), "mosquitto", "-v", "-c", conf, NULL);
        _exit(127);
    }
    srv->pid = p;
    for (int i = 0; i < 400; i++)
    {
        int s = dial();
        if (s >= 0)
        {
            close(s);
            return;
        }
        usleep(5000);
    }
    BUG("mosquitto does not start");
}
static void server_stop(void)
{
    if (srv->pid)
    {
        kill(srv->pid, SIGCONT);
        kill(srv->pid, SIGTERM); /* saves what is stored */
        for (int s; (s = dial()) >= 0; usleep(2000))
        {
            close(s);
        }
        /* it writes its file after it closed the port */
        for (int i = 0; i < 500 && waitpid(srv->pid, NULL, WNOHANG) <= 0 && kill(srv->pid, 0) == 0; i++)
        {
            usleep(1000);
        }
        srv->pid = 0;
    }
}
void broker_setup(void)
{
    srv = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    prctl(PR_SET_CHILD_SUBREAPER, 1); /* a server started by a box that is off */
    snprintf(srv->dir, sizeof(srv->dir), "/tmp/tb_mosquitto_XXXXXX");
    if (!mkdtemp(srv->dir))
    {
        BUG("%s", srv->dir);
    }
    srv->port = 20000 + getpid() % 30000;
    char name[100];
    snprintf(name, sizeof(name), "%s/conf", srv->dir);
    FILE *f = fopen(name, "w");
    fprintf(f, "listener %d 127.0.0.1\nallow_anonymous true\npersistence true\npersistence_location %s/\n%s", srv->port, srv->dir,
            getuid() ? "" : "user root\n");
    fclose(f);
    server_start();
}
void broker_end(void)
{
    server_stop();
    char cmd[100];
    snprintf(cmd, sizeof(cmd), "rm -r '%s'", srv->dir);
    if (system(cmd)) {}
}

/* --- Home Assistant */
static int ha = -1;
static pthread_mutex_t ha_mux = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool ha_ready;
static char retained[40];
static bool all(int s, void *p, size_t n, bool out)
{
    for (size_t k = 0; k < n;)
    {
        ssize_t r = out ? send(s, (char *)p + k, n - k, MSG_NOSIGNAL) : recv(s, (char *)p + k, n - k, 0);
        if (r <= 0)
        {
            return false;
        }
        k += r;
    }
    return true;
}
static bool packet(int s, int head, const void *a, size_t an, const void *b, size_t bn)
{
    uint8_t p[1500];
    size_t n = 1, left = an + bn;
    p[0] = head;
    do
    {
        p[n++] = left % 128 | (left > 127 ? 128 : 0);
        left /= 128;
    } while (left);
    memcpy(p + n, a, an);
    memcpy(p + n + an, b, bn);
    return all(s, p, n + an + bn, true);
}
static void ha_got(int head, uint8_t *p, size_t n)
{
    if (head >> 4 == 9)
    {
        ha_ready = true;
    }
    if (head >> 4 != 3)
    {
        return;
    }
    size_t tl = p[0] << 8 | p[1];
    char topic[200], body[1500];
    snprintf(topic, sizeof(topic), "%.*s", (int)tl, p + 2);
    snprintf(body, sizeof(body), "%.*s", (int)(n - tl - 2), p + 2 + tl);
    if (!strcmp(topic, BASE "/availability"))
    {
        broker_online = !strcmp(body, "online");
        if (!broker_online)
        {
            broker_volume = -1;
        }
    }
    else if (!strcmp(topic, BASE "/state"))
    {
        char *v = strstr(body, "\"volume\":");
        if (!v)
        {
            BUG("MQTT: state '%s'", body);
        }
        broker_volume = atoi(v + 9);
        broker_states++;
    }
    else if (strstr(topic, "/config"))
    {
        broker_discoveries++;
    }
    else if (!strncmp(topic, BASE "/cmd/", sizeof(BASE "/cmd/") - 1) && !body[0] && !strcmp(topic + sizeof(BASE "/cmd/") - 1, retained))
    {
        broker_retained = false;
    }
}
static void *ha_run(void *arg)
{
    (void)arg;
    while (true)
    {
        int s = dial();
        if (s < 0)
        {
            usleep(5000);
            continue;
        }
        static const uint8_t hello[] = {0, 4, 'M', 'Q', 'T', 'T', 4, 2, 0, 0, 0, 2, 'h', 'a'}, sub[] = {0, 1, 0, 1, '#', 0};
        ha_ready = false;
        packet(s, 0x10, hello, sizeof(hello), "", 0);
        packet(s, 0x82, sub, sizeof(sub), "", 0);
        pthread_mutex_lock(&ha_mux);
        ha = s;
        pthread_mutex_unlock(&ha_mux);
        uint8_t head, b, body[1500];
        while (all(s, &head, 1, false))
        {
            size_t len = 0;
            int shift = 0;
            do
            {
                if (!all(s, &b, 1, false))
                {
                    b = 0;
                }
                len |= (size_t)(b & 127) << shift;
                shift += 7;
            } while (b & 128);
            if (len > sizeof(body) || !all(s, body, len, false))
            {
                break;
            }
            ha_got(head, body, len);
        }
        ha_ready = false;
        pthread_mutex_lock(&ha_mux);
        ha = -1;
        close(s);
        pthread_mutex_unlock(&ha_mux);
    }
    return NULL;
}
void broker_send(const char *cmd, const char *payload, bool retain)
{
    char t[100];
    int n = snprintf(t + 2, sizeof(t) - 2, BASE "/cmd/%s", cmd);
    t[0] = 0, t[1] = n;
    pthread_mutex_lock(&ha_mux);
    if (ha >= 0)
    {
        packet(ha, 0x30 | retain, t, n + 2, payload, strlen(payload));
    }
    pthread_mutex_unlock(&ha_mux);
}
void broker_command(const char *cmd, const char *payload) { broker_send(cmd, payload, false); }
void broker_watch(const char *cmd) { snprintf(retained, sizeof(retained), "%s", cmd); }
void broker_retain(const char *cmd)
{
    for (int i = 0; i < 2000 && !ha_ready; i++)
    {
        usleep(1000);
    }
    snprintf(retained, sizeof(retained), "%s", cmd);
    broker_send(cmd, "PRESS", true);
    usleep(20000);
    broker_retained = true;
}
static void *server_run(void *arg)
{
    (void)arg;
    int was = B_OK;
    while (true)
    {
        int m = broker_mode;
        if (m != was)
        {
            if (stopped)
            {
                kill(srv->pid, SIGCONT);
                stopped = false;
            }
            if (m == B_SILENT || m == B_STUCK)
            {
                if (!srv->pid)
                {
                    server_start();
                }
                kill(srv->pid, SIGSTOP);
                stopped = true;
            }
            else if (m == B_REFUSE || m == B_GONE)
            {
                server_stop();
            }
            else if (m != B_OK)
            {
                server_stop();
                server_start();
            }
            else if (!srv->pid)
            {
                server_start();
            }
            was = m;
        }
        usleep(2000);
    }
    return NULL;
}
/* a server restart now, with everything it stored */
void broker_restart(void)
{
    broker_mode = B_GARBAGE;
    usleep(100000);
    broker_mode = B_OK;
    for (int i = 0; i < 3000 && !ha_ready; i++)
    {
        usleep(1000);
    }
}
void broker_start(void)
{
    pthread_t t;
    /* the last box could leave it stopped, or in the middle of a restart */
    server_stop();
    server_start();
    pthread_create(&t, NULL, ha_run, NULL);
    pthread_create(&t, NULL, server_run, NULL);
}

/* --- the transport */
static int sock = -1;
int esp_transport_connect(esp_transport_handle_t t, const char *host, int port, int timeout_ms)
{
    (void)t, (void)host, (void)port;
    if (!wifi_is_connected() || broker_mode == B_GONE)
    {
        sim_sleep(timeout_ms);
        return -1;
    }
    sim_sleep(20);
    if (sock >= 0)
    {
        close(sock);
    }
    sock = dial();
    return sock < 0 ? -1 : 0;
}
int esp_transport_close(esp_transport_handle_t t)
{
    (void)t;
    if (sock >= 0)
    {
        close(sock);
    }
    sock = -1;
    return 0;
}
int esp_transport_write(esp_transport_handle_t t, const char *buf, int len, int timeout_ms)
{
    (void)t;
    if (!wifi_is_connected())
    {
        sim_sleep(timeout_ms);
        return 0;
    }
    return send(sock, buf, len, MSG_NOSIGNAL);
}
int esp_transport_poll_read(esp_transport_handle_t t, int timeout_ms)
{
    (void)t;
    if (!wifi_is_connected())
    {
        sim_sleep(timeout_ms);
        return 0;
    }
    struct pollfd p = {.fd = sock, .events = POLLIN};
    int ms = timeout_ms / SIM_SPEED;
    return poll(&p, 1, timeout_ms && !ms ? 1 : ms);
}
int esp_transport_read(esp_transport_handle_t t, char *buf, int len, int timeout_ms)
{
    int r = esp_transport_poll_read(t, timeout_ms);
    if (r <= 0)
    {
        return r;
    }
    r = recv(sock, buf, len, 0);
    return r == 0 ? -1 : r;
}
