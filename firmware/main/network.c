#include "network.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"

#define TASK_STACK_BYTES 8192
#define TASK_PRIORITY 5
#define POLL_MS 250
#define MAX_NETWORKS 20
#define ANSWER_MS 700 /* The browser still needs the access point for the answer. */

#define REQUEST_CONFIG (1u << 0)
#define REQUEST_SCAN (1u << 1)
#define REQUEST_SERVERS (1u << 2)

static ha_client_t *s_client;
static TaskHandle_t s_task;
static atomic_uint s_requests;
static atomic_bool s_portal_wanted;
/* Protected by the UI lock. */
static config_t s_requested;
static config_t s_portal_config;

/* Only used by the network task. */
static config_t s_used;
static char s_websocket_url[sizeof(s_used.url) + 32];
static bool s_has_server;
static bool s_portal_running;
static bool s_report; /* The user interface has to be told the state. */
static ui_network_t s_networks[MAX_NETWORKS];

static void wake(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

static void request(unsigned what)
{
    atomic_fetch_or(&s_requests, what);
    wake();
}

void network_scan_wifi(void)
{
    request(REQUEST_SCAN);
}

void network_find_servers(void)
{
    request(REQUEST_SERVERS);
}

void network_start_portal(const config_t *current)
{
    s_portal_config = *current;
    atomic_store(&s_portal_wanted, true);
    wake();
}

void network_stop_portal(void)
{
    atomic_store(&s_portal_wanted, false);
    wake();
}

void network_try_config(const config_t *config)
{
    ha_client_set_enabled(s_client, false);
    ha_client_set_token(s_client, config->token);
    s_requested = *config;
    ui_set_connection(UI_NET_CONNECTING, "");
    request(REQUEST_CONFIG);
}

static void join(void)
{
    if (!s_portal_running) {
        wifi_join(s_used.wifi_ssid, s_used.wifi_password);
    }
    s_report = true;
}

static void apply_config(void)
{
    link_stop();
    board_ui_lock();
    s_used = s_requested;
    board_ui_unlock();
    s_has_server = s_used.token[0] && config_websocket_url(s_used.url, s_websocket_url,
                                                           sizeof(s_websocket_url));
    link_configure(s_websocket_url, s_used.ca_cert);
    join();
}

static size_t scan(void)
{
    size_t count = wifi_scan(s_networks, MAX_NETWORKS);
    if (wifi_state() != UI_NET_CONNECTED) {
        join(); /* The scan stopped the attempt to connect. */
    }
    return count;
}

static void scan_for_ui(void)
{
    size_t count = scan();
    board_ui_lock();
    ui_networks_found(s_networks, count);
    board_ui_unlock();
}

static void on_server(const char *url)
{
    board_ui_lock();
    ui_server_found(url);
    board_ui_unlock();
}

static void on_portal_settings(const config_t *config)
{
    board_ui_lock();
    ui_settings_received(config, false);
    board_ui_unlock();
}

static void random_password(char *buffer, size_t length)
{
    /* Without characters that look alike. The length is a power of two, so every
     * character is equally likely. */
    static const char alphabet[] = "abcdefghijkmnpqrstuvwxyz23456789";
    _Static_assert(sizeof(alphabet) - 1 == 32, "alphabet");
    for (size_t i = 0; i < length; i++) {
        buffer[i] = alphabet[esp_random() % 32];
    }
    buffer[length] = '\0';
}

static void open_portal(void)
{
    size_t count = scan();
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ssid[24], password[13];
    snprintf(ssid, sizeof(ssid), "TDeck-HA-%02X%02X", mac[4], mac[5]);
    random_password(password, sizeof(password) - 1);
    s_portal_running = true;
    wifi_start_access_point(ssid, password);
    s_report = true;
    board_ui_lock();
    /* No web server is running yet, so nothing in here waits for the lock. */
    portal_start(&s_portal_config, s_networks, count, on_portal_settings);
    ui_portal_started(ssid, password, "http://192.168.4.1");
    board_ui_unlock();
}

static void close_portal(void)
{
    vTaskDelay(pdMS_TO_TICKS(ANSWER_MS));
    portal_stop();
    wifi_stop_access_point();
    s_portal_running = false;
    join();
}

/* Tells the user interface and the client about a changed connection. */
static void report(void)
{
    static ui_net_state_t shown_state;
    static const char *shown_error = "";
    ui_net_state_t state = wifi_state();
    const char *error = link_error();
    if (!s_report && state == shown_state && error == shown_error) {
        return;
    }
    board_ui_lock();
    /* With newer settings waiting, the state belongs to the old ones. */
    if (!(atomic_load(&s_requests) & REQUEST_CONFIG)) {
        s_report = false;
        shown_state = state;
        shown_error = error;
        ui_set_connection(state, error);
        /* A rejected token must not be tried again just because Wi-Fi came back. */
        if (s_client->state != HA_BAD_TOKEN) {
            ha_client_set_enabled(s_client, s_has_server && state == UI_NET_CONNECTED);
        }
    }
    board_ui_unlock();
}

static void run(void *arg)
{
    while (true) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS));
        bool portal_wanted = atomic_load(&s_portal_wanted);
        if (!portal_wanted && s_portal_running) {
            close_portal();
        }
        unsigned requests = atomic_exchange(&s_requests, 0);
        if (requests & REQUEST_CONFIG) {
            apply_config();
        }
        if (requests & REQUEST_SCAN) {
            scan_for_ui();
        }
        if (requests & REQUEST_SERVERS) {
            discovery_run(on_server);
        }
        if (portal_wanted && !s_portal_running) {
            open_portal();
        }
        wifi_poll();
        report();
        ha_client_tick(s_client, (uint32_t)(esp_timer_get_time() / 1000));
        link_poll(s_client);
    }
}

void network_init(ha_client_config_t *config)
{
    link_init(config, wake);
    wifi_init(wake);
}

void network_start(ha_client_t *client)
{
    s_client = client;
    xTaskCreatePinnedToCore(run, "network", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &s_task,
                            0);
}
