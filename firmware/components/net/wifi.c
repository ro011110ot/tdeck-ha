#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"

#define RETRY_MIN_MS 1000
#define RETRY_MAX_MS 30000
#define MAX_RECORDS 32
#define SCAN_ATTEMPTS 4

static const char *TAG = "wifi";

static esp_netif_t *s_station;
static void (*s_on_change)(void);
static _Atomic ui_net_state_t s_state = UI_NET_OFF;
static atomic_bool s_wanted; /* A network was configured. */
static atomic_bool s_failed; /* The next attempt has to be scheduled. */
static int64_t s_retry_at_ms;
static uint32_t s_retry_delay_ms = RETRY_MIN_MS;

static ui_net_state_t state_for_reason(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return UI_NET_NOT_FOUND;
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
        return UI_NET_WRONG_PASSWORD;
    default:
        return UI_NET_CONNECTING;
    }
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id != WIFI_EVENT_STA_DISCONNECTED) {
        return;
    }
    const wifi_event_sta_disconnected_t *event = data;
    if (event->reason == WIFI_REASON_ASSOC_LEAVE) {
        return; /* Our own disconnect(), perhaps before the next network. */
    }
    ESP_LOGW(TAG, "disconnected, reason %d", event->reason);
    if (atomic_load(&s_wanted)) {
        atomic_store(&s_state, state_for_reason(event->reason));
        atomic_store(&s_failed, true);
        s_on_change();
    }
}

static void on_ip_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (atomic_load(&s_wanted)) {
        ESP_LOGI(TAG, "connected");
        atomic_store(&s_state, UI_NET_CONNECTED);
        s_on_change();
    }
}

void wifi_init(void (*on_change)(void))
{
    s_on_change = on_change;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_station = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(s_station, "tdeck-ha");
    /* The driver must not write to the NVS that is shared with other firmware. */
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0;
    ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_ip_event,
                                               NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* The client sets the clock as soon as there is a network. */
    const esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    ESP_ERROR_CHECK(esp_netif_sntp_init(&sntp));
}

static void disconnect(void)
{
    atomic_store(&s_wanted, false);
    atomic_store(&s_failed, false);
    s_retry_at_ms = 0;
    esp_wifi_disconnect();
}

static void start_connecting(void)
{
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
        atomic_store(&s_failed, true); /* Try again later. */
    }
}

void wifi_join(const char *ssid, const char *password)
{
    disconnect();
    s_retry_delay_ms = RETRY_MIN_MS;
    if (!ssid[0]) {
        atomic_store(&s_state, UI_NET_OFF);
        return;
    }
    wifi_config_t config = {0};
    /* Both fields may be filled completely, without a terminating zero. */
    memcpy(config.sta.ssid, ssid, strnlen(ssid, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, password, strnlen(password, sizeof(config.sta.password)));
    config.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_config(WIFI_IF_STA, &config));
    atomic_store(&s_state, UI_NET_CONNECTING);
    atomic_store(&s_wanted, true);
    start_connecting();
}

void wifi_poll(void)
{
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (atomic_exchange(&s_failed, false)) {
        s_retry_at_ms = now_ms + s_retry_delay_ms;
        s_retry_delay_ms = s_retry_delay_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS
                                                               : s_retry_delay_ms * 2;
    }
    if (atomic_load(&s_state) == UI_NET_CONNECTED) {
        s_retry_delay_ms = RETRY_MIN_MS;
        s_retry_at_ms = 0;
    }
    if (s_retry_at_ms && now_ms >= s_retry_at_ms && atomic_load(&s_wanted)) {
        s_retry_at_ms = 0;
        start_connecting();
    }
}

ui_net_state_t wifi_state(void)
{
    return atomic_load(&s_state);
}

size_t wifi_scan(ui_network_t *networks, size_t capacity)
{
    static wifi_ap_record_t records[MAX_RECORDS];
    uint16_t found = MAX_RECORDS;
    /* A connection attempt that is still running would block the scan. */
    if (wifi_state() != UI_NET_CONNECTED) {
        disconnect();
        atomic_store(&s_state, UI_NET_OFF);
    }
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < SCAN_ATTEMPTS && err != ESP_OK; i++) {
        /* The driver refuses while it is still leaving a network. */
        vTaskDelay(pdMS_TO_TICKS(i * 300));
        err = esp_wifi_scan_start(NULL, true);
    }
    if (err != ESP_OK || esp_wifi_scan_get_ap_records(&found, records) != ESP_OK) {
        ESP_LOGE(TAG, "scan failed: %s", esp_err_to_name(err));
        return 0;
    }
    size_t count = 0;
    for (uint16_t i = 0; i < found && count < capacity; i++) {
        const char *ssid = (const char *)records[i].ssid;
        bool known = ssid[0] == '\0'; /* Hidden networks have no name. */
        for (size_t k = 0; k < count && !known; k++) {
            known = strcmp(networks[k].ssid, ssid) == 0;
        }
        if (!known) {
            snprintf(networks[count].ssid, sizeof(networks[count].ssid), "%s", ssid);
            networks[count].rssi = records[i].rssi;
            networks[count].open = records[i].authmode == WIFI_AUTH_OPEN;
            count++;
        }
    }
    return count;
}

void wifi_start_access_point(const char *ssid, const char *password)
{
    disconnect();
    atomic_store(&s_state, UI_NET_OFF);
    wifi_config_t config = {.ap = {.channel = 6,
                                   .max_connection = 2,
                                   .authmode = WIFI_AUTH_WPA2_PSK,
                                   .pmf_cfg = {.capable = true}}};
    config.ap.ssid_len = (uint8_t)snprintf((char *)config.ap.ssid, sizeof(config.ap.ssid),
                                           "%s", ssid);
    snprintf((char *)config.ap.password, sizeof(config.ap.password), "%s", password);
    /* No station mode: the page must not be reachable from another network. */
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_config(WIFI_IF_AP, &config));
}

void wifi_stop_access_point(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_mode(WIFI_MODE_STA));
}
