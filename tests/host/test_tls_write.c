/* tls_write.c: partial writes, short stalls, a dead peer (WANT_WRITE for
   good) and errors */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "esp_timer.h"
#include "tls_write.h"

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}

static enum { PARTIAL, SHORT_STALL, DEAD, DEAD_ZERO, STALL_MIDWAY, RESET } mode;
static int calls;
static char sent[256];
static size_t sent_len;

ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *data, size_t len)
{
    (void)tls;
    calls++;
    if (mode == DEAD || (mode == STALL_MIDWAY && sent_len >= 14))
    {
        usleep(1000 * 1000); /* the socket's send timeout, shorter here */
        return ESP_TLS_ERR_SSL_WANT_WRITE;
    }
    if (mode == DEAD_ZERO)
    {
        return 0;
    }
    if (mode == RESET)
    {
        return -0x50;
    }
    if (mode == SHORT_STALL && calls % 3)
    {
        return calls % 3 == 1 ? ESP_TLS_ERR_SSL_WANT_WRITE : ESP_TLS_ERR_SSL_WANT_READ;
    }
    size_t n = len < 7 ? len : 7;
    memcpy(sent + sent_len, data, n);
    sent_len += n;
    return n;
}

static int sock[2];
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *tls, int *sockfd)
{
    (void)tls;
    *sockfd = sock[0];
    return ESP_OK;
}

static int run(int m, const char *text, int *ms)
{
    mode = m;
    calls = 0;
    sent_len = 0;
    int64_t t0 = esp_timer_get_time();
    int ok = tls_write_all(NULL, text, strlen(text));
    *ms = (int)((esp_timer_get_time() - t0) / 1000);
    return ok;
}

int main(void)
{
    static const char text[] = "GET /v1/time HTTP/1.1\r\nHost: teddycloud\r\n\r\n";
    int ms;
    check(run(PARTIAL, text, &ms) && sent_len == strlen(text) && !memcmp(sent, text, sent_len), "partial writes: all sent, in order");
    check(run(SHORT_STALL, text, &ms) && sent_len == strlen(text) && !memcmp(sent, text, sent_len), "short stalls: all sent, in order");
    check(!run(DEAD, text, &ms) && ms >= TLS_WRITE_STALL_MS && ms < TLS_WRITE_STALL_MS + 2000, "dead peer (WANT_WRITE for good): given up");
    check(!run(DEAD_ZERO, text, &ms) && ms >= TLS_WRITE_STALL_MS && ms < TLS_WRITE_STALL_MS + 2000 && calls < 1000,
          "0 bytes for good: given up, without spinning");
    check(!run(STALL_MIDWAY, text, &ms) && sent_len == 14 && ms < TLS_WRITE_STALL_MS + 2000, "stall in the middle: given up");
    check(!run(RESET, text, &ms) && calls == 1 && ms < 100, "error: fails at once");
    check(run(PARTIAL, "", &ms) && calls == 0, "nothing to send: ok");
    struct timeval snd = {0}, rcv = {.tv_sec = 10};
    socklen_t l = sizeof(snd);
    socketpair(AF_UNIX, SOCK_STREAM, 0, sock);
    setsockopt(sock[0], SOL_SOCKET, SO_RCVTIMEO, &rcv, sizeof(rcv));
    tls_send_timeout(NULL);
    getsockopt(sock[0], SOL_SOCKET, SO_SNDTIMEO, &snd, &l);
    getsockopt(sock[0], SOL_SOCKET, SO_RCVTIMEO, &rcv, &l);
    check(snd.tv_sec * 1000 + snd.tv_usec / 1000 == TLS_SEND_TIMEOUT_MS && rcv.tv_sec == 10, "send timeout short, receive timeout kept");
    printf(fails ? "tls_write: %d FAILED\n" : "tls_write: all ok\n", fails);
    return fails != 0;
}
