#include "cellular.h"
#include "app_config.h"

#include <errno.h>
#include <fcntl.h>
#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <modem/lte_lc.h>
#include <modem/nrf_modem_lib.h>
#include <nrf_modem_at.h>
#include <string.h>

K_MUTEX_DEFINE(reading_lock);
static struct sensor_reading latest_reading;
static bool have_reading;
static atomic_t registered;
static atomic_t pdn_active;

void cellular_publish(const struct sensor_reading *reading)
{
    k_mutex_lock(&reading_lock, K_FOREVER);
    latest_reading = *reading;
    have_reading = true;
    k_mutex_unlock(&reading_lock);
}

static bool network_ready(void)
{
    return atomic_get(&registered) && atomic_get(&pdn_active);
}

static void lte_handler(const struct lte_lc_evt *const evt)
{
    if (evt->type == LTE_LC_EVT_NW_REG_STATUS) {
        bool ready = evt->nw_reg_status == LTE_LC_NW_REG_REGISTERED_HOME ||
                     evt->nw_reg_status == LTE_LC_NW_REG_REGISTERED_ROAMING;
        atomic_set(&registered, ready);
        printk("[LTE] Registration=%d (registered=%d)\n", evt->nw_reg_status, ready);
    } else if (evt->type == LTE_LC_EVT_PDN && evt->pdn.cid == 0) {
        switch (evt->pdn.type) {
        case LTE_LC_EVT_PDN_ACTIVATED:
            atomic_set(&pdn_active, 1);
            printk("[PDN] Data connection active\n");
            break;
        case LTE_LC_EVT_PDN_DEACTIVATED:
        case LTE_LC_EVT_PDN_NETWORK_DETACH:
        case LTE_LC_EVT_PDN_CTX_DESTROYED:
            atomic_clear(&pdn_active);
            printk("[PDN] Data connection unavailable\n");
            break;
        case LTE_LC_EVT_PDN_ESM_ERROR:
            printk("[PDN] ESM error=%d\n", evt->pdn.esm_err);
            break;
        default:
            break;
        }
    }
}

static int wait_writable(int sock, int64_t deadline)
{
    while (network_ready()) {
        int64_t remaining = deadline - k_uptime_get();
        if (remaining <= 0) return -ETIMEDOUT;
        struct zsock_pollfd fd = { .fd = sock, .events = ZSOCK_POLLOUT };
        /* Recheck link state at least once a second. */
        int timeout = remaining > 1000 ? 1000 : (int)remaining;
        int rc = zsock_poll(&fd, 1, timeout);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return -errno;
        }
        if (rc == 0) continue;
        int socket_error = 0;
        socklen_t len = sizeof(socket_error);
        if (zsock_getsockopt(sock, SOL_SOCKET, SO_ERROR, &socket_error, &len) < 0)
            return -errno;
        if (socket_error) return -socket_error;
        if (fd.revents & (ZSOCK_POLLERR | ZSOCK_POLLHUP | ZSOCK_POLLNVAL))
            return -ECONNRESET;
        if (fd.revents & ZSOCK_POLLOUT) return 0;
    }
    return -ENETDOWN;
}

/* One newline-delimited record per TCP connection, matching server.cpp.
 * Nonblocking sockets bound both connection and transmission time. */
static int send_record(const char *message, size_t length)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(SERVER_PORT) };
    if (zsock_inet_pton(AF_INET, SERVER_IP, &address.sin_addr) != 1) return -EINVAL;
    int sock = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) return -errno;
    int result = 0;
    if (zsock_fcntl(sock, F_SETFL, O_NONBLOCK) < 0) {
        result = -errno;
        goto out;
    }
    if (zsock_connect(sock, (struct sockaddr *)&address, sizeof(address)) < 0) {
        if (errno != EINPROGRESS) {
            result = -errno;
            goto out;
        }
        result = wait_writable(sock, k_uptime_get() + CONNECT_TIMEOUT_MS);
        if (result) goto out;
    }
    size_t sent = 0;
    int64_t deadline = k_uptime_get() + SEND_TIMEOUT_MS;
    while (sent < length) {
        result = wait_writable(sock, deadline);
        if (result) goto out;
        ssize_t count = zsock_send(sock, message + sent, length - sent, 0);
        if (count < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            result = -errno;
            goto out;
        }
        if (count == 0) {
            result = -EPIPE;
            goto out;
        }
        sent += (size_t)count;
    }
out:
    zsock_close(sock);
    return result;
}

/* Print modem firmware version and state so connect failures can be diagnosed. */
static void print_modem_diagnostics(void)
{
    static const char *const cmds[] = { "AT+CGMR", "AT+CFUN?", "AT+CEREG?", "AT+CPIN?" };
    char resp[96];
    for (size_t i = 0; i < ARRAY_SIZE(cmds); i++) {
        int rc = nrf_modem_at_cmd(resp, sizeof(resp), "%s", cmds[i]);
        if (rc == 0) {
            resp[strcspn(resp, "\r\n")] = '\0';
            printk("[MODEM] %s -> %s\n", cmds[i], resp);
        } else {
            /* rc > 0 is an AT ERROR/CME/CMS code; rc < 0 is a modem library errno. */
            printk("[MODEM] %s failed rc=%d\n", cmds[i], rc);
        }
    }
}

static void cellular_thread(void *a, void *b, void *c)
{
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    int err;
    while ((err = nrf_modem_lib_init()) != 0) {
        printk("[MODEM] Init failed=%d; retrying in 10 s\n", err);
        k_sleep(K_SECONDS(10));
    }
    print_modem_diagnostics();
    int failures = 0;
    while ((err = lte_lc_connect_async(lte_handler)) != 0) {
        printk("[LTE] Connection start failed=%d; retrying in 10 s\n", err);
        print_modem_diagnostics();
        /* With NRF_MODEM_LIB_ON_FAULT_DO_NOTHING a faulted modem rejects every
         * AT command until it is reinitialized, so plain retries never recover. */
        if (++failures % 3 == 0) {
            printk("[MODEM] Reinitializing after %d failures\n", failures);
            nrf_modem_lib_shutdown();
            while ((err = nrf_modem_lib_init()) < 0) {
                printk("[MODEM] Init failed=%d; retrying in 10 s\n", err);
                k_sleep(K_SECONDS(10));
            }
        }
        k_sleep(K_SECONDS(10));
    }
    printk("[LTE] Waiting for registration and PDN; local sampling continues\n");
    int64_t next_send = 0;
    int64_t next_status = k_uptime_get() + 30000;
    while (true) {
        int64_t now = k_uptime_get();
        if (!network_ready()) {
            if (now >= next_status) {
                printk("[LTE] Still waiting: registered=%ld, pdn=%ld\n",
                       (long)atomic_get(&registered), (long)atomic_get(&pdn_active));
                next_status = now + 30000;
            }
            k_sleep(K_SECONDS(1));
            continue;
        }
        if (now < next_send) {
            k_sleep(K_MSEC(250));
            continue;
        }
        struct sensor_reading reading;
        k_mutex_lock(&reading_lock, K_FOREVER);
        bool available = have_reading;
        reading = latest_reading;
        k_mutex_unlock(&reading_lock);
        if (!available) {
            k_sleep(K_MSEC(250));
            continue;
        }
        char message[TELEMETRY_MAX_SIZE];
        int len = telemetry_format(&reading, message, sizeof(message));
        err = len < 0 ? len : send_record(message, (size_t)len);
        if (err) {
            printk("[TCP] Send failed=%d; next attempt uses newest reading\n", err);
        } else {
            printk("[TCP] Sent sample %u (%d bytes) to %s:%d\n",
                   reading.sequence, len, SERVER_IP, SERVER_PORT);
        }
        /* No unbounded queue: offline samples are replaced by newer samples. */
        next_send = k_uptime_get() + SEND_INTERVAL_MS;
    }
}

K_THREAD_DEFINE(cellular_worker, 4096, cellular_thread, NULL, NULL, NULL, 7, 0, 0);
