/* Setup assistant and settings. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_format.h"
#include "ui_private.h"

#define MAX_NETWORKS 20
#define MAX_SERVERS 4
#define QR_SIZE 116
#define CONFIG_PATH "/tdeck-ha/config.json"

static ha_client_t *s_client;
static const ui_platform_t *s_platform;
static config_t s_active; /* Saved settings. */
static config_t s_draft;  /* Settings that are being entered or tested. */
static bool s_draft_from_file;
static bool s_setup_open;
static bool s_draft_in_use; /* The device tries the draft and not the saved settings. */

static ui_net_state_t s_wifi;
static char s_link_error[64];

static lv_obj_t *s_start_error;
static lv_obj_t *s_portal_page;

static struct {
    lv_obj_t *page;
    ui_network_t networks[MAX_NETWORKS];
    size_t count;
} s_scan;

static struct {
    lv_obj_t *page, *status, *first_row;
    char urls[MAX_SERVERS][sizeof(((config_t *)0)->url)];
    size_t count;
    bool searching;
} s_servers;

static struct {
    lv_obj_t *page, *wifi, *link;
} s_test;

static struct {
    lv_obj_t *page, *label, *error;
    char text[sizeof(((config_t *)0)->token)];
    size_t limit;
    const char *(*accept)(const char *text); /* Returns NULL or an error message. */
    void (*next)(void); /* Opens the next page after this one was closed. */
} s_text;


/* --- Text input --- */

static void show_text(void)
{
    lv_label_set_text_fmt(s_text.label, "%s|", s_text.text);
    lv_label_set_text(s_text.error, "");
    lv_obj_scroll_to_view_recursive(s_text.label, LV_ANIM_OFF);
}

static void on_text_closed(void)
{
    s_text.page = NULL;
    memset(s_text.text, 0, sizeof(s_text.text));
}

static void submit_text(void)
{
    const char *error = s_text.accept(s_text.text);
    if (error) {
        lv_label_set_text(s_text.error, error);
        lv_obj_scroll_to_view_recursive(s_text.error, LV_ANIM_OFF);
        return;
    }
    /* Only one text page exists at a time. */
    void (*next)(void) = s_text.next;
    ui_pop_page();
    next();
}

static void on_text_submit(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        submit_text();
    }
}

void ui_open_text(const char *title, const char *hint, const char *initial, size_t limit,
                  const char *(*accept)(const char *text), void (*next)(void))
{
    lv_obj_t *page = ui_push_page(on_text_closed);
    if (!page) {
        return;
    }
    s_text.page = page;
    s_text.limit = limit < sizeof(s_text.text) ? limit : sizeof(s_text.text) - 1;
    s_text.accept = accept;
    s_text.next = next;
    snprintf(s_text.text, sizeof(s_text.text), "%s", initial);
    ui_add_heading(page, title);
    lv_obj_t *box = ui_box(page);
    lv_obj_set_size(box, FULL_WIDTH, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, COLOR_SURFACE, 0);
    lv_obj_set_style_radius(box, 8, 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_color(box, COLOR_DIM, 0);
    lv_obj_set_style_pad_all(box, 8, 0);
    s_text.label = ui_label(box, &font_text_14, COLOR_TEXT);
    lv_obj_set_width(s_text.label, FULL_WIDTH - 18);
    s_text.error = ui_add_text(page, "", COLOR_ERROR);
    ui_set_focus(ui_add_row(page, "check", tr("Continue"), on_text_submit, NULL));
    ui_add_text(page, hint, COLOR_DIM);
    show_text();
}

bool ui_setup_character(char character)
{
    if (!s_text.page || ui_top_page() != s_text.page) {
        return false;
    }
    size_t length = strlen(s_text.text);
    if (character == '\r' || character == '\n') {
        submit_text();
    } else if (character == '\b') {
        if (length == 0) {
            ui_pop_page();
            return true;
        }
        /* Remove a whole UTF-8 character, for example of a network name. */
        do {
            length--;
        } while (length > 0 && (s_text.text[length] & 0xC0) == 0x80);
        s_text.text[length] = '\0';
        show_text();
    } else if (character >= ' ' && character < 0x7F && length < s_text.limit) {
        s_text.text[length] = character;
        s_text.text[length + 1] = '\0';
        show_text();
    }
    return true;
}

/* --- Connection test and end of the setup --- */

static void on_retry(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        s_platform->try_config(&s_draft);
    }
}

static void clean_file(void)
{
    s_platform->clean_file();
}

static void on_dashboard(lv_event_t *event)
{
    size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    if (ui_is_hold(event) || index >= s_client->dashboard_count) {
        return;
    }
    const char *path = s_client->dashboards[index].url_path;
    snprintf(s_draft.dashboard, sizeof(s_draft.dashboard), "%s", path ? path : "");
    s_active = s_draft;
    s_draft_in_use = false; /* Leaving the setup must not restore the old settings. */
    s_platform->save_config(&s_active);
    ui_pop_all_pages();
    ha_client_select_dashboard(s_client, path);
    if (s_draft_from_file) {
        ui_ask(tr("Setup is complete.\n\nRemove password, token and PIN from the file on the "
               "SD card?"),
               clean_file);
    }
}

static void open_dashboards(void)
{
    lv_obj_t *page = ui_push_page(NULL);
    if (!page) {
        return;
    }
    ui_add_text(page, tr("Connected. Choose the dashboard for the start:"), COLOR_GOOD);
    lv_obj_t *focus = NULL;
    for (size_t i = 0; i < s_client->dashboard_count; i++) {
        const ha_dashboard_info_t *info = &s_client->dashboards[i];
        const char *path = info->url_path ? info->url_path : "";
        const char *title = info->url_path ? info->title : tr("Overview");
        lv_obj_t *row = ui_add_row(page, "chevron-right", title, on_dashboard,
                                   (void *)(uintptr_t)i);
        if (!focus || strcmp(path, s_draft.dashboard) == 0) {
            focus = row;
        }
    }
    ui_set_focus(focus);
}

static const char *wifi_text(void)
{
    switch (s_wifi) {
    case UI_NET_CONNECTED:
        return tr("Wi-Fi: connected");
    case UI_NET_NOT_FOUND:
        return tr("Wi-Fi: network not found, still trying");
    case UI_NET_WRONG_PASSWORD:
        return tr("Wi-Fi: login failed, check the password");
    case UI_NET_OFF:
    case UI_NET_CONNECTING:
        break;
    }
    return tr("Wi-Fi: connecting...");
}

static void update_test(void)
{
    bool failed = s_wifi == UI_NET_NOT_FOUND || s_wifi == UI_NET_WRONG_PASSWORD;
    lv_label_set_text(s_test.wifi, wifi_text());
    lv_obj_set_style_text_color(s_test.wifi,
                                failed                        ? COLOR_ERROR
                                : s_wifi == UI_NET_CONNECTED ? COLOR_GOOD
                                                             : COLOR_TEXT,
                                0);
    const char *text = "";
    bool bad = false;
    if (s_client->state == HA_BAD_TOKEN) {
        text = tr("Home Assistant: token rejected. Go back and enter a valid one.");
        bad = true;
    } else if (s_client->state == HA_ONLINE) {
        text = tr("Home Assistant: loading dashboards...");
    } else if (s_wifi == UI_NET_CONNECTED && s_link_error[0]) {
        lv_label_set_text_fmt(s_test.link, "Home Assistant: %s", tr(s_link_error));
        lv_obj_set_style_text_color(s_test.link, COLOR_ERROR, 0);
        return;
    } else if (s_wifi == UI_NET_CONNECTED) {
        text = tr("Home Assistant: connecting...");
    }
    lv_label_set_text(s_test.link, text);
    lv_obj_set_style_text_color(s_test.link, bad ? COLOR_ERROR : COLOR_TEXT, 0);
}

static void on_test_closed(void)
{
    s_test.page = NULL;
}

static void open_test(void)
{
    lv_obj_t *page = ui_push_page(on_test_closed);
    if (!page) {
        return;
    }
    s_test.page = page;
    s_link_error[0] = '\0';
    ui_add_heading(page, tr("Connection test"));
    ui_add_text(page, s_draft.url, COLOR_TEXT);
    s_test.wifi = ui_add_text(page, "", COLOR_TEXT);
    s_test.link = ui_add_text(page, "", COLOR_TEXT);
    if (!config_url_is_encrypted(s_draft.url)) {
        ui_add_text(page, tr("Warning: http:// is not encrypted. Others in the network can read "
                          "the token."),
                    COLOR_WARNING);
    }
    ui_set_focus(ui_add_row(page, "refresh", tr("Try again"), on_retry, NULL));
    s_draft_in_use = true;
    s_platform->try_config(&s_draft);
    update_test();
}

/* --- Token and server --- */

static const char *accept_token(const char *text)
{
    if (!text[0]) {
        return tr("Please enter the token");
    }
    snprintf(s_draft.token, sizeof(s_draft.token), "%s", text);
    return NULL;
}

static void open_token(void)
{
    ui_open_text(tr("Access token"), tr("Home Assistant: Profile, Security, Long-lived access tokens. "
                              "Best use a normal user without admin rights."),
              s_draft.token, sizeof(s_draft.token) - 1, accept_token, open_test);
}

static const char *accept_url(const char *text)
{
    if (!config_check_url(text)) {
        return tr("Must look like https://host:8123");
    }
    snprintf(s_draft.url, sizeof(s_draft.url), "%s", text);
    return NULL;
}

static void on_manual_url(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_open_text(tr("Address of Home Assistant"), tr("The same address as in the browser"),
                  s_draft.url[0] ? s_draft.url : "https://", sizeof(s_draft.url) - 1,
                  accept_url, open_token);
    }
}

static void on_server(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        accept_url(lv_event_get_user_data(event));
        open_token();
    }
}

static void on_server_closed(void)
{
    s_servers.page = NULL;
}

static void update_server_page(void)
{
    if (s_wifi == UI_NET_CONNECTED && !s_servers.searching) {
        s_servers.searching = true;
        s_platform->find_servers();
    }
    bool failed = s_wifi == UI_NET_NOT_FOUND || s_wifi == UI_NET_WRONG_PASSWORD;
    lv_label_set_text(s_servers.status, s_wifi != UI_NET_CONNECTED
                                            ? wifi_text()
                                        : s_servers.count > 0
                                            ? tr("Found in your network:")
                                            : tr("Searching in your network..."));
    lv_obj_set_style_text_color(s_servers.status, failed ? COLOR_ERROR : COLOR_DIM, 0);
}

static void open_server(void)
{
    lv_obj_t *page = ui_push_page(on_server_closed);
    if (!page) {
        return;
    }
    s_servers.page = page;
    s_servers.count = 0;
    s_servers.searching = false;
    ui_add_heading(page, "Home Assistant");
    ui_set_focus(ui_add_row(page, "home-assistant", tr("Enter the address"), on_manual_url,
                            NULL));
    s_servers.status = ui_add_text(page, "", COLOR_DIM);
    /* Join the network already, the search needs it. */
    config_t *wifi_only = malloc(sizeof(*wifi_only));
    if (wifi_only) {
        *wifi_only = s_draft;
        wifi_only->token[0] = '\0';
        s_draft_in_use = true;
        s_platform->try_config(wifi_only);
        free(wifi_only);
    }
    update_server_page();
}

void ui_server_found(const char *url)
{
    if (!s_servers.page || s_servers.count == MAX_SERVERS || !config_check_url(url)) {
        return;
    }
    for (size_t i = 0; i < s_servers.count; i++) {
        if (strcmp(s_servers.urls[i], url) == 0) {
            return;
        }
    }
    char *copy = s_servers.urls[s_servers.count++];
    snprintf(copy, sizeof(s_servers.urls[0]), "%s", url);
    update_server_page();
    ui_add_row(s_servers.page, "server", copy, on_server, copy);
}

/* --- Wi-Fi --- */

static const char *accept_password(const char *text)
{
    if (text[0] && strlen(text) < 8) {
        return tr("The password has at least 8 characters");
    }
    snprintf(s_draft.wifi_password, sizeof(s_draft.wifi_password), "%s", text);
    return NULL;
}

static void open_password(void)
{
    char title[64];
    snprintf(title, sizeof(title), tr("Password for %s"), s_draft.wifi_ssid);
    ui_open_text(title, tr("Leave it empty for an open network"), "",
              sizeof(s_draft.wifi_password) - 1, accept_password, open_server);
}

static const char *accept_ssid(const char *text)
{
    if (!text[0]) {
        return tr("Please enter the name");
    }
    snprintf(s_draft.wifi_ssid, sizeof(s_draft.wifi_ssid), "%s", text);
    return NULL;
}

static void on_other_network(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_open_text(tr("Name of the network"), tr("Upper and lower case matter"), "",
                  sizeof(s_draft.wifi_ssid) - 1, accept_ssid, open_password);
    }
}

static void on_network(lv_event_t *event)
{
    size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    if (ui_is_hold(event) || index >= s_scan.count) {
        return;
    }
    const ui_network_t *network = &s_scan.networks[index];
    snprintf(s_draft.wifi_ssid, sizeof(s_draft.wifi_ssid), "%s", network->ssid);
    if (network->open) {
        s_draft.wifi_password[0] = '\0';
        open_server();
    } else {
        open_password();
    }
}

static void start_scan(void)
{
    lv_obj_clean(s_scan.page);
    s_scan.count = 0;
    ui_add_heading(s_scan.page, tr("Searching for networks..."));
    s_platform->scan_wifi();
}

static void rescan(void *unused)
{
    LV_UNUSED(unused);
    if (s_scan.page) {
        start_scan();
    }
}

static void on_rescan(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        lv_async_call(rescan, NULL); /* Deletes the row that sent this event. */
    }
}

static void on_wifi_closed(void)
{
    s_scan.page = NULL;
}

static void open_wifi(void)
{
    s_scan.page = ui_push_page(on_wifi_closed);
    if (s_scan.page) {
        start_scan();
    }
}

void ui_networks_found(const ui_network_t *networks, size_t count)
{
    if (!s_scan.page) {
        return;
    }
    s_scan.count = count < MAX_NETWORKS ? count : MAX_NETWORKS;
    memcpy(s_scan.networks, networks, s_scan.count * sizeof(*networks));
    lv_obj_clean(s_scan.page);
    ui_add_heading(s_scan.page, s_scan.count ? tr("Choose your network") : tr("No network found"));
    lv_obj_t *first = NULL;
    for (size_t i = 0; i < s_scan.count; i++) {
        char text[64];
        snprintf(text, sizeof(text), "%s  (%d dBm%s)", s_scan.networks[i].ssid,
                 s_scan.networks[i].rssi, s_scan.networks[i].open ? tr(", open") : "");
        lv_obj_t *row = ui_add_row(s_scan.page, "wifi", text, on_network,
                                   (void *)(uintptr_t)i);
        first = first ? first : row;
    }
    lv_obj_t *other =
        ui_add_row(s_scan.page, "menu", tr("Other network"), on_other_network, NULL);
    ui_add_row(s_scan.page, "refresh", tr("Search again"), on_rescan, NULL);
    if (ui_top_page() == s_scan.page) {
        ui_set_focus(first ? first : other);
    }
}

/* --- Setup web page --- */

static void on_portal_closed(void)
{
    s_portal_page = NULL;
    s_platform->stop_portal();
}

static void open_portal(lv_event_t *event)
{
    if (ui_is_hold(event)) {
        return;
    }
    s_portal_page = ui_push_page(on_portal_closed);
    if (s_portal_page) {
        ui_add_heading(s_portal_page, tr("Starting..."));
        s_platform->start_portal(&s_active);
    }
}

void ui_portal_started(const char *ssid, const char *password, const char *address)
{
    if (!s_portal_page) {
        return;
    }
    lv_obj_clean(s_portal_page);
    char text[160];
    /* The name and the password contain no characters that need to be escaped. */
    snprintf(text, sizeof(text), "WIFI:T:WPA;S:%s;P:%s;;", ssid, password);
    lv_obj_t *code = lv_qrcode_create(s_portal_page);
    lv_qrcode_set_size(code, QR_SIZE);
    lv_qrcode_set_dark_color(code, lv_color_black());
    lv_qrcode_set_light_color(code, lv_color_white());
    lv_qrcode_update(code, text, (uint32_t)strlen(text));
    lv_obj_set_style_border_color(code, lv_color_white(), 0);
    lv_obj_set_style_border_width(code, 6, 0);
    lv_obj_t *steps = ui_label(s_portal_page, &font_text_12, COLOR_TEXT);
    lv_obj_set_width(steps, FULL_WIDTH - QR_SIZE - 12 - GAP);
    lv_label_set_text_fmt(steps,
                          tr("1. Join this Wi-Fi with a phone or PC, by QR code or by hand:\n"
                          "%s\n%s\n\n2. Open in the browser:\n%s"),
                          ssid, password, address);
    ui_add_heading(s_portal_page, tr("This network exists only while this page is open."));
}

/* --- Language --- */

static void apply_language(void)
{
    const char *code = s_active.language[0]    ? s_active.language
                       : s_client->language[0] ? s_client->language
                                               : ui_language();
    if (strcmp(code, ui_language()) != 0) {
        char copy[CONFIG_LANGUAGE_SIZE];
        snprintf(copy, sizeof(copy), "%s", code);
        if (ui_set_language(copy, NULL)) {
            s_platform->load_language(copy); /* The file may change or add texts. */
        }
    }
    ha_client_load_translations(s_client, ui_language());
}

void ui_setup_apply_language(void)
{
    apply_language();
}

static void on_language(lv_event_t *event)
{
    if (ui_is_hold(event)) {
        return;
    }
    const char *code = lv_event_get_user_data(event);
    snprintf(s_active.language, sizeof(s_active.language), "%s", code ? code : "");
    snprintf(s_draft.language, sizeof(s_draft.language), "%s", s_active.language);
    if (ui_setup_is_done()) {
        s_platform->save_config(&s_active);
    }
    ui_pop_page();
    ui_setup_language_changed();
    apply_language();
}

static void open_languages(lv_event_t *event)
{
    lv_obj_t *page = ui_is_hold(event) ? NULL : ui_push_page(NULL);
    if (!page) {
        return;
    }
    static const char *const names[] = {"English", "Deutsch"};
    ui_add_heading(page, tr("Language"));
    bool automatic = !s_active.language[0];
    lv_obj_t *focus = ui_add_row(page, automatic ? "check" : "chevron-right",
                                 tr("Automatic"), on_language, NULL);
    const char *code;
    for (size_t i = 0; (code = ui_language_option(i)) != NULL; i++) {
        bool chosen = strcmp(s_active.language, code) == 0;
        lv_obj_t *row = ui_add_row(page, chosen ? "check" : "chevron-right",
                                   i < 2 ? names[i] : code, on_language, (void *)code);
        focus = chosen ? row : focus;
    }
    ui_set_focus(focus);
}

/* --- Start --- */

static lv_obj_t *s_start_page;

static void on_setup_closed(void)
{
    s_setup_open = false;
    s_start_error = NULL;
    s_start_page = NULL;
    memset(&s_draft, 0, sizeof(s_draft));
    if (s_draft_in_use) {
        s_draft_in_use = false;
        s_platform->try_config(&s_active);
    }
}

static void on_start_wifi(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        open_wifi();
    }
}

static void on_start_file(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        s_platform->import_file();
    }
}

static void open_start(void)
{
    lv_obj_t *page = ui_push_page(on_setup_closed);
    if (!page) {
        return;
    }
    s_setup_open = true;
    s_start_page = page;
    s_draft = s_active;
    s_draft_from_file = false;
    ui_add_heading(page, tr("Connect to Wi-Fi and Home Assistant"));
    ui_set_focus(
        ui_add_row(page, "cast", tr("With a phone or PC (easiest)"), open_portal, NULL));
    ui_add_row(page, "remote", tr("On this device"), on_start_wifi, NULL);
    ui_add_row(page, "download", tr("File on the SD card"), on_start_file, NULL);
    ui_add_row(page, "translate", "Language / Sprache", open_languages, NULL);
    s_start_error = ui_add_text(page, "", COLOR_ERROR);
    char file[64];
    snprintf(file, sizeof(file), tr("File: %s"), CONFIG_PATH);
    ui_add_text(page, file, COLOR_DIM);
}

void ui_import_failed(const char *error)
{
    if (s_start_error) {
        char buffer[CONFIG_ERROR_SIZE + 64];
        lv_label_set_text(s_start_error, ui_translate_error(error, buffer, sizeof(buffer)));
        lv_obj_scroll_to_view_recursive(s_start_error, LV_ANIM_OFF);
    } else {
        ui_show_message(error);
    }
}

void ui_settings_received(const config_t *config, bool from_file)
{
    /* Start from a clean setup page, whatever is open now. */
    config_t *copy = malloc(sizeof(*copy));
    if (!copy) {
        return;
    }
    *copy = *config;
    while (s_portal_page || s_test.page || s_text.page || s_scan.page || s_servers.page) {
        ui_pop_page();
    }
    if (!s_setup_open) {
        open_start();
    }
    /* A file on the card must not replace the PIN of this Home Assistant user. Who forgot
     * it can reset the device, but needs a new token then. */
    if (s_active.pin[0] && strcmp(copy->pin, s_active.pin) != 0 &&
        strcmp(copy->token, s_active.token) == 0) {
        strcpy(copy->pin, s_active.pin);
        ui_show_message(tr("The PIN can only be changed in the maintenance area"));
    }
    s_draft = *copy;
    free(copy);
    s_draft_from_file = from_file;
    if (!config_is_complete(&s_draft)) {
        ui_import_failed(tr("Wi-Fi name, address or token is missing"));
        return;
    }
    open_test();
}

static void import_offered_file(void)
{
    open_start();
    s_platform->import_file();
}

void ui_offer_import(void)
{
    ui_ask(tr("The settings file on the SD card was changed.\n\nImport it?"),
           import_offered_file);
}

/* --- Settings --- */

static lv_obj_t *s_settings_page, *s_brightness_label, *s_timeout_label;

static void show_settings(void)
{
    if (!s_brightness_label) {
        return;
    }
    lv_label_set_text_fmt(s_brightness_label, tr("Brightness: %d of 16"), s_active.brightness);
    if (s_active.display_timeout_s) {
        lv_label_set_text_fmt(s_timeout_label, tr("Display off after %d s"),
                              s_active.display_timeout_s);
    } else {
        lv_label_set_text(s_timeout_label, tr("Display always on"));
    }
}

static void on_connection(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        open_start();
    }
}

static void on_brightness(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        static const int levels[] = {2, 4, 8, 12, 16};
        int next = levels[0];
        for (size_t i = sizeof(levels) / sizeof(levels[0]); i-- > 0;) {
            next = levels[i] > s_active.brightness ? levels[i] : next;
        }
        s_active.brightness = next;
        s_platform->set_brightness(next);
        s_platform->save_config(&s_active);
        show_settings();
    }
}

static void on_timeout(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        static const int seconds[] = {30, 60, 120, 300, 0};
        size_t count = sizeof(seconds) / sizeof(seconds[0]);
        size_t next = 0;
        for (size_t i = 0; i < count; i++) {
            if (seconds[i] == s_active.display_timeout_s) {
                next = (i + 1) % count;
            }
        }
        s_active.display_timeout_s = seconds[next];
        s_platform->save_config(&s_active);
        show_settings();
    }
}

static void on_start_dashboard(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        const char *path = s_client->url_path;
        snprintf(s_active.dashboard, sizeof(s_active.dashboard), "%s", path ? path : "");
        s_platform->save_config(&s_active);
        ui_show_message(tr("The current dashboard is shown at the start"));
    }
}

static void show_settings_again(void)
{
    ui_setup_language_changed();
}

static void on_maintenance(lv_event_t *event)
{
    if (ui_is_hold(event)) {
        return;
    }
    if (!s_active.maintenance && !s_active.pin[0]) {
        ui_maintenance_new_pin(show_settings_again);
    } else {
        ui_setup_save_maintenance(!s_active.maintenance, NULL);
        show_settings_again();
    }
}

static void reset_now(void)
{
    s_platform->reset();
}

static void on_reset(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_ask(tr("Delete all settings of this app, including Wi-Fi and token? The device "
               "restarts. Other firmware is not affected."),
               reset_now);
    }
}

static void on_settings_closed(void)
{
    s_settings_page = s_brightness_label = s_timeout_label = NULL;
}

void ui_setup_open_settings(void)
{
    lv_obj_t *page = ui_push_page(on_settings_closed);
    if (!page) {
        return;
    }
    s_settings_page = page;
    ui_add_heading(page, tr("Settings"));
    lv_obj_t *row = ui_add_row(page, "wifi", tr("Wi-Fi and Home Assistant"), on_connection, NULL);
    ui_set_focus(row);
    row = ui_add_row(page, "brightness-6", "", on_brightness, NULL);
    s_brightness_label = lv_obj_get_child(row, 1);
    row = ui_add_row(page, "timer-outline", "", on_timeout, NULL);
    s_timeout_label = lv_obj_get_child(row, 1);
    char text[48];
    snprintf(text, sizeof(text), tr("Language: %s"),
             s_active.language[0] ? s_active.language : tr("Automatic"));
    ui_add_row(page, "translate", text, open_languages, NULL);
    ui_add_row(page, "home", tr("Use this dashboard at the start"), on_start_dashboard, NULL);
    ui_add_row(page, "shield-home",
               s_active.maintenance ? tr("Maintenance area: on") : tr("Maintenance area: off"),
               on_maintenance, NULL);
    ui_add_row(page, "trash-can", tr("Reset all settings"), on_reset, NULL);
    show_settings();
}

/* --- Interface to the frame --- */

void ui_setup_language_changed(void)
{
    if (s_settings_page && ui_top_page() == s_settings_page) {
        ui_pop_page();
        ui_setup_open_settings();
    } else if (s_start_page && ui_top_page() == s_start_page && !s_draft_in_use) {
        ui_pop_page();
        open_start();
    }
}

void ui_set_connection(ui_net_state_t wifi, const char *link_error)
{
    s_wifi = wifi;
    snprintf(s_link_error, sizeof(s_link_error), "%s", link_error);
    ui_setup_update();
}

void ui_setup_update(void)
{
    if (s_servers.page) {
        update_server_page();
    }
    if (!s_test.page) {
        return;
    }
    if (ui_top_page() == s_test.page && s_client->state == HA_ONLINE &&
        s_client->dashboard_count > 0) {
        ui_pop_page();
        open_dashboards();
    } else {
        update_test();
    }
}

bool ui_setup_is_done(void)
{
    return config_is_complete(&s_active);
}

const config_t *ui_setup_config(void)
{
    return &s_active;
}

void ui_setup_save_maintenance(bool enabled, const char *pin)
{
    s_active.maintenance = enabled;
    if (pin) {
        snprintf(s_active.pin, sizeof(s_active.pin), "%s", pin);
    }
    s_platform->save_config(&s_active);
}

bool ui_setup_is_encrypted(void)
{
    return config_url_is_encrypted(s_draft_in_use ? s_draft.url : s_active.url);
}

void ui_setup_create(ha_client_t *client, const ui_platform_t *platform,
                     const config_t *config)
{
    s_client = client;
    s_platform = platform;
    s_active = *config;
    if (!config_is_complete(config)) {
        open_start();
    }
}
