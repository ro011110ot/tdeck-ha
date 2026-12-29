#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "net.h"

static const char *TAG = "portal";

extern const char setup_html_start[] asm("_binary_setup_html_start");

static httpd_handle_t s_server;
static config_t *s_config; /* Current settings, then the ones that were sent. */
static char *s_state_json;
static void (*s_on_settings)(const config_t *config);

static esp_err_t send_text(httpd_req_t *request, const char *status, const char *text)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "text/plain");
    return httpd_resp_sendstr(request, text);
}

static esp_err_t get_page(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, setup_html_start);
}

static esp_err_t get_state(httpd_req_t *request)
{
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, s_state_json);
}

static bool is_json(httpd_req_t *request)
{
    /* Other web pages cannot send this type without asking the server first. */
    char type[40] = "";
    httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type));
    return strncmp(type, "application/json", 16) == 0;
}

static esp_err_t post_settings(httpd_req_t *request)
{
    if (!is_json(request) || request->content_len > CONFIG_MAX_JSON_BYTES) {
        return send_text(request, "400 Bad Request", "Unexpected request");
    }
    char *body = malloc(request->content_len + 1);
    if (!body) {
        return send_text(request, "500 Internal Server Error", "Not enough memory");
    }
    size_t received = 0;
    while (received < request->content_len) {
        int size = httpd_req_recv(request, body + received,
                                  request->content_len - received);
        if (size <= 0) {
            free(body);
            return ESP_FAIL;
        }
        received += (size_t)size;
    }
    char error[CONFIG_ERROR_SIZE];
    bool ok = config_parse(s_config, body, received, error);
    memset(body, 0, received);
    free(body);
    if (!ok) {
        return send_text(request, "400 Bad Request", error);
    }
    if (!config_is_complete(s_config)) {
        return send_text(request, "400 Bad Request",
                         "Wi-Fi name, address or token is missing");
    }
    esp_err_t err = send_text(request, "200 OK", "Saved. Continue on the T-Deck.");
    s_on_settings(s_config);
    return err;
}

/* What the page needs to know. Never contains passwords or the token. */
static char *build_state(const config_t *config, const ui_network_t *networks,
                         size_t count)
{
    cJSON *root = cJSON_CreateObject();
    char *json = config_to_json(config);
    char *clean = json ? config_remove_secrets(json, strlen(json)) : NULL;
    cJSON_AddItemToObject(root, "settings", cJSON_Parse(clean ? clean : "{}"));
    free(json);
    free(clean);
    cJSON_AddBoolToObject(root, "has_token", config->token[0] != '\0');
    cJSON *list = cJSON_AddArrayToObject(root, "networks");
    for (size_t i = 0; i < count; i++) {
        cJSON_AddItemToArray(list, cJSON_CreateString(networks[i].ssid));
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return text;
}

void portal_start(const config_t *current, const ui_network_t *networks, size_t count,
                  void (*on_settings)(const config_t *config))
{
    portal_stop();
    s_on_settings = on_settings;
    s_config = malloc(sizeof(*s_config));
    s_state_json = build_state(current, networks, count);
    if (!s_config || !s_state_json) {
        portal_stop();
        return;
    }
    *s_config = *current;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.lru_purge_enable = true;
    if (httpd_start(&s_server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "web server did not start");
        s_server = NULL;
        return;
    }
    const httpd_uri_t handlers[] = {
        {.uri = "/", .method = HTTP_GET, .handler = get_page},
        {.uri = "/state", .method = HTTP_GET, .handler = get_state},
        {.uri = "/settings", .method = HTTP_POST, .handler = post_settings},
    };
    for (size_t i = 0; i < sizeof(handlers) / sizeof(handlers[0]); i++) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(httpd_register_uri_handler(s_server, &handlers[i]));
    }
}

void portal_stop(void)
{
    if (s_server) {
        httpd_stop(s_server); /* Waits for a running handler. */
        s_server = NULL;
    }
    if (s_config) {
        memset(s_config, 0, sizeof(*s_config));
        free(s_config);
        s_config = NULL;
    }
    free(s_state_json);
    s_state_json = NULL;
}
