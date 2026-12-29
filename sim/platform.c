#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "transport.h"

#define DELAY_MS 150

static ha_client_t *s_client;
static config_t s_saved, s_used, s_portal_config;
static ui_net_state_t s_wifi;

/* Answers arrive later, as on the device. */
typedef struct {
    bool scan, servers, portal, wifi;
} wanted_t;
static wanted_t s_wanted;
static uint32_t s_wanted_at;

static void later(bool *what)
{
    *what = true;
    s_wanted_at = lv_tick_get();
}

static void scan_wifi(void)
{
    later(&s_wanted.scan);
}

static void find_servers(void)
{
    later(&s_wanted.servers);
}

static void start_portal(const config_t *current)
{
    s_portal_config = *current;
    later(&s_wanted.portal);
}

static void stop_portal(void)
{
    puts("portal stopped");
}

static void try_config(const config_t *config)
{
    ha_client_set_enabled(s_client, false);
    s_used = *config;
    s_wifi = UI_NET_CONNECTING;
    ha_client_set_token(s_client, config->token);
    ui_set_connection(s_wifi, "");
    later(&s_wanted.wifi);
}

static void save_config(const config_t *config)
{
    s_saved = *config;
    printf("saved ssid=%s url=%s dashboard=%s brightness=%d timeout=%d maintenance=%d pin=%s\n",
           s_saved.wifi_ssid, s_saved.url, s_saved.dashboard, s_saved.brightness,
           s_saved.display_timeout_s, s_saved.maintenance, s_saved.pin);
}

static char *read_file(const char *path, size_t *length)
{
    FILE *file = path ? fopen(path, "rb") : NULL;
    if (!file) {
        return NULL;
    }
    char *text = malloc(CONFIG_MAX_JSON_BYTES + 2);
    *length = fread(text, 1, CONFIG_MAX_JSON_BYTES + 1, file);
    fclose(file);
    return text;
}

static void import(const char *path, bool from_file)
{
    size_t length = 0;
    char error[CONFIG_ERROR_SIZE] = "No SD card or no file";
    char *text = read_file(path, &length);
    config_t config = from_file ? s_saved : s_portal_config;
    if (text && config_parse(&config, text, length, error)) {
        ui_settings_received(&config, from_file);
    } else {
        ui_import_failed(error);
    }
    free(text);
}

static void import_file(void)
{
    import(getenv("SIM_FILE"), true);
}

static void clean_file(void)
{
    size_t length = 0;
    const char *path = getenv("SIM_FILE");
    char *text = read_file(path, &length);
    char *clean = text ? config_remove_secrets(text, length) : NULL;
    FILE *file = clean ? fopen(path, "wb") : NULL;
    if (file) {
        fputs(clean, file);
        fclose(file);
    }
    free(clean);
    free(text);
}

static void reset(void)
{
    puts("reset");
}

static void set_brightness(int level)
{
    printf("brightness %d\n", level);
}

/* The folder tdeck-ha of the SD card. */
static char *read_card(const char *format, const char *name)
{
    const char *folder = getenv("SIM_CARD");
    char path[512], file[64];
    size_t length = 0;
    snprintf(file, sizeof(file), format, name);
    snprintf(path, sizeof(path), "%s/%s", folder ? folder : "/nowhere", file);
    char *text = read_file(path, &length);
    if (text) {
        text[length] = '\0';
    }
    return text;
}

static void load_language(const char *code)
{
    printf("language %s\n", code);
    char *json = read_card("languages/%s.json", code);
    if (json) {
        ui_set_language(code, json);
        free(json);
    }
}

static void load_look(void)
{
    const char *on_card = getenv("SIM_LANGUAGE");
    if (on_card) {
        ui_add_language(on_card);
    }
    char *layout = read_card("%s", "layout.json");
    char error[CONFIG_ERROR_SIZE];
    if (layout && !ui_load_layout(layout, error)) {
        printf("layout: %s\n", error);
    }
    free(layout);
}

static void save_pin_failures(int count)
{
    printf("pin failures %d\n", count);
}

static const ui_platform_t s_platform = {
    .scan_wifi = scan_wifi,       .find_servers = find_servers,
    .start_portal = start_portal, .stop_portal = stop_portal,
    .try_config = try_config,     .save_config = save_config,
    .import_file = import_file,   .clean_file = clean_file,
    .reset = reset,               .set_brightness = set_brightness,
    .load_language = load_language,
    .save_pin_failures = save_pin_failures,
};

void platform_submit(const char *path)
{
    import(path, false);
}

static void join_wifi(void)
{
    bool known = strcmp(s_used.wifi_ssid, "Missing") != 0;
    bool right = strcmp(s_used.wifi_password, "wrongpass") != 0;
    s_wifi = !known ? UI_NET_NOT_FOUND : !right ? UI_NET_WRONG_PASSWORD : UI_NET_CONNECTED;
    ui_set_connection(s_wifi, "");
    char url[256];
    if (s_wifi == UI_NET_CONNECTED && s_used.token[0] &&
        config_websocket_url(s_used.url, url, sizeof(url))) {
        transport_set_url(url);
        ha_client_set_enabled(s_client, true);
    }
}

void platform_poll(void)
{
    static const char *shown_error = "";
    if (shown_error != transport_error()) {
        shown_error = transport_error();
        ui_set_connection(s_wifi, shown_error);
    }
    if (lv_tick_elaps(s_wanted_at) < DELAY_MS) {
        return;
    }
    /* An answer may lead to the next request. */
    wanted_t wanted = s_wanted;
    s_wanted = (wanted_t){0};
    if (wanted.scan) {
        const ui_network_t networks[] = {
            {"Zuhause", -48, false}, {"Gäste-WLAN", -61, true}, {"Missing", -80, false}};
        ui_networks_found(networks, 3);
    }
    if (wanted.servers) {
        const char *server = getenv("SIM_SERVER");
        if (server) {
            ui_server_found(server);
        }
    }
    if (wanted.portal) {
        ui_portal_started("TDeck-HA-1A2B", "k7mwq3xrtp", "http://192.168.4.1");
    }
    if (wanted.wifi) {
        join_wifi();
    }
}

void platform_start(ha_client_t *client, const config_t *config)
{
    s_client = client;
    s_saved = *config;
    ha_client_set_enabled(client, false);
    load_look();
    const char *failures = getenv("SIM_PIN_FAILURES");
    ui_set_pin_failures(failures ? atoi(failures) : 0);
    ui_create(client, &s_platform, config);
    if (config_is_complete(config)) {
        try_config(config);
        join_wifi(); /* Without a delay, most tests are not about Wi-Fi. */
        memset(&s_wanted, 0, sizeof(s_wanted));
    }
}
