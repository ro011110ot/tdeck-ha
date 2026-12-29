#include "ha_client_private.h"

#include <math.h>
#include <stdio.h>
#include <time.h>

#include "ha_util.h"

#define BACKOFF_MIN_MS 1000
#define BACKOFF_MAX_MS 60000
#define BACKOFF_RESTART_MS 5000
#define HANDSHAKE_TIMEOUT_MS 20000
#define PING_AFTER_MS 25000
#define PONG_TIMEOUT_MS 10000
#define RELOAD_DELAY_MS 5000
#define HISTORY_FINE_HOURS 72
#define HISTORY_MAX_HOURS 168

enum {
    REQUEST_DASHBOARDS = 1,
    REQUEST_CONFIG,
    REQUEST_SUBSCRIBE,
    REQUEST_CALL,
    REQUEST_AREAS,
    REQUEST_REGISTRY,
    REQUEST_DEVICES,
    REQUEST_PING,
    REQUEST_HISTORY,
    REQUEST_USER_LANGUAGE,
    REQUEST_SYSTEM_LANGUAGE,
    REQUEST_TRANSLATIONS,
};

static const char *text(const cJSON *object, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
}

static bool reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static void lock(ha_client_t *client)
{
    client->config.lock(client->config.context);
}

static void unlock(ha_client_t *client)
{
    client->config.unlock(client->config.context);
}

static void changed(ha_client_t *client, unsigned what)
{
    client->config.changed(client->config.context, what);
}

static void show_message(ha_client_t *client, const char *message)
{
    snprintf(client->message, sizeof(client->message), "%s", message);
    changed(client, HA_CHANGED_MESSAGE);
}

static void send_json(ha_client_t *client, const cJSON *message)
{
    char *encoded = cJSON_PrintUnformatted(message);
    if (encoded) {
        client->config.send(client->config.context, encoded, strlen(encoded));
        cJSON_free(encoded);
    }
}

/* Takes ownership of message. Returns the request ID, or 0 if it was not sent. */
static uint32_t request(ha_client_t *client, int kind, const char *type, cJSON *message)
{
    message = message ? message : cJSON_CreateObject();
    uint32_t id = 0;
    for (size_t i = 0; client->state == HA_ONLINE && i < HA_MAX_PENDING; i++) {
        if (client->pending[i].id == 0) {
            id = ++client->next_id;
            client->pending[i] = (ha_pending_t){.id = id, .kind = kind};
            cJSON_AddNumberToObject(message, "id", id);
            cJSON_AddStringToObject(message, "type", type);
            send_json(client, message);
            break;
        }
    }
    cJSON_Delete(message);
    return id;
}

/* Forgets requests whose answers are no longer wanted. */
static void cancel(ha_client_t *client, int kind)
{
    for (size_t i = 0; i < HA_MAX_PENDING; i++) {
        if (client->pending[i].kind == kind) {
            client->pending[i] = (ha_pending_t){0};
        }
    }
}

uint32_t ha_client_request(ha_client_t *client, int kind, const char *type,
                           cJSON *message)
{
    return request(client, kind, type, message);
}

void ha_client_cancel(ha_client_t *client, int kind)
{
    cancel(client, kind);
}

void ha_client_notify(ha_client_t *client, unsigned what)
{
    changed(client, what);
}

static void drop_registries(ha_client_t *client)
{
    cJSON_Delete(client->areas);
    cJSON_Delete(client->registry);
    cJSON_Delete(client->devices);
    client->areas = client->registry = client->devices = NULL;
}

static void subscribe(ha_client_t *client)
{
    if (client->state != HA_ONLINE) {
        return;
    }
    if (client->subscription) {
        cJSON *message = cJSON_CreateObject();
        cJSON_AddNumberToObject(message, "subscription", client->subscription);
        client->subscription = 0;
        request(client, REQUEST_CALL, "unsubscribe_events", message);
    }
    cancel(client, REQUEST_SUBSCRIBE);
    const ha_view_t *view = ha_client_view(client);
    cJSON *ids = view ? ha_view_entity_ids(view) : cJSON_CreateArray();
    /* An empty list would subscribe to all entities. */
    if (cJSON_GetArraySize(ids) == 0) {
        cJSON_Delete(ids);
        client->stale = false;
        return;
    }
    cJSON *message = cJSON_CreateObject();
    cJSON_AddItemToObject(message, "entity_ids", ids);
    client->snapshot_pending = true;
    client->subscription =
        request(client, REQUEST_SUBSCRIBE, "subscribe_entities", message);
}

static void load_dashboard(ha_client_t *client)
{
    client->reload_ms = 0;
    client->loading = true;
    cancel(client, REQUEST_CONFIG);
    cancel(client, REQUEST_AREAS);
    cancel(client, REQUEST_REGISTRY);
    cancel(client, REQUEST_DEVICES);
    drop_registries(client);
    cJSON *message = cJSON_CreateObject();
    if (client->url_path) {
        cJSON_AddStringToObject(message, "url_path", client->url_path);
    } else {
        cJSON_AddNullToObject(message, "url_path");
    }
    request(client, REQUEST_CONFIG, "lovelace/config", message);
}

static void load_areas(ha_client_t *client)
{
    request(client, REQUEST_AREAS, "config/area_registry/list", NULL);
    request(client, REQUEST_REGISTRY, "config/entity_registry/list_for_display", NULL);
    request(client, REQUEST_DEVICES, "config/device_registry/list", NULL);
}

/* Takes ownership of the content of dashboard. */
static void show_dashboard(ha_client_t *client, ha_dashboard_t *dashboard, bool areas)
{
    ha_dashboard_clear(&client->dashboard);
    client->dashboard = *dashboard;
    client->area_view = areas;
    client->loading = false;
    if (client->view_index >= dashboard->count) {
        client->view_index = 0;
    }
    subscribe(client);
    changed(client, HA_CHANGED_VIEW);
}

static void on_config(ha_client_t *client, const cJSON *config)
{
    ha_dashboard_t dashboard = {0};
    if (ha_dashboard_parse(&dashboard, config)) {
        show_dashboard(client, &dashboard, false);
    } else {
        load_areas(client);
    }
}

static void on_config_error(ha_client_t *client, const char *code)
{
    if (strcmp(code, "config_not_found") == 0) {
        load_areas(client);
    } else if (strcmp(code, "unknown_command") == 0) {
        /* Home Assistant accepts connections before the dashboards are ready. */
        client->reload_ms = client->now_ms + RELOAD_DELAY_MS;
        client->reload_ms += client->reload_ms == 0;
        show_message(client, "Home Assistant is starting");
    } else {
        client->loading = false;
        show_message(client, "Dashboard could not be loaded");
        changed(client, HA_CHANGED_VIEW);
    }
}

static void on_registry(ha_client_t *client, int kind, const cJSON *result)
{
    cJSON **slot = kind == REQUEST_AREAS      ? &client->areas
                   : kind == REQUEST_REGISTRY ? &client->registry
                                              : &client->devices;
    cJSON_Delete(*slot);
    /* After an error continue with an empty result. */
    *slot = result ? cJSON_Duplicate(result, true) : cJSON_CreateArray();
    if (!client->areas || !client->registry || !client->devices) {
        return;
    }
    ha_dashboard_t dashboard = {0};
    ha_areas_build(&dashboard, client->areas, client->registry, client->devices);
    drop_registries(client);
    show_dashboard(client, &dashboard, true);
}

static void clear_dashboard_list(ha_client_t *client)
{
    for (size_t i = 0; i < client->dashboard_count; i++) {
        free(client->dashboards[i].url_path);
        free(client->dashboards[i].title);
    }
    client->dashboard_count = 0;
}

static void add_dashboard(ha_client_t *client, const char *url_path, const char *title)
{
    client->dashboards =
        ha_grow(client->dashboards, client->dashboard_count, &client->dashboard_capacity,
                sizeof(*client->dashboards));
    client->dashboards[client->dashboard_count++] =
        (ha_dashboard_info_t){ha_strdup(url_path), ha_strdup(title)};
}

static void on_dashboards(ha_client_t *client, const cJSON *result)
{
    clear_dashboard_list(client);
    add_dashboard(client, NULL, "Overview");
    const cJSON *item;
    cJSON_ArrayForEach(item, result) {
        const char *path = text(item, "url_path");
        const char *title = text(item, "title");
        if (path) {
            add_dashboard(client, path, title ? title : path);
        }
    }
    changed(client, HA_CHANGED_DASHBOARD_LIST);
}

static void on_history(ha_client_t *client, size_t slot, const cJSON *result)
{
    ha_history_t *history = client->histories[slot];
    if (!history) {
        return;
    }
    history->loading = false;
    history->done = true;
    for (size_t line = 0; line < history->lines; line++) {
        int counts[HA_HISTORY_POINTS] = {0};
        float *values = history->values[line];
        const cJSON *item;
        /* Sensors without statistics are missing in the result. */
        cJSON_ArrayForEach(item,
                           cJSON_GetObjectItemCaseSensitive(result, history->ids[line])) {
            const cJSON *start = cJSON_GetObjectItemCaseSensitive(item, "start");
            const cJSON *mean = cJSON_GetObjectItemCaseSensitive(item, "mean");
            if (!cJSON_IsNumber(start) || !cJSON_IsNumber(mean)) {
                continue;
            }
            double position = (start->valuedouble / 1000 - (double)history->start_s) *
                              (double)history->points / (double)history->length_s;
            if (position < 0 || position >= (double)history->points) {
                continue;
            }
            size_t i = (size_t)position;
            float value = (float)mean->valuedouble;
            values[i] = counts[i] ? values[i] + (value - values[i]) / (float)(counts[i] + 1)
                                  : value;
            counts[i]++;
        }
    }
    changed(client, HA_CHANGED_HISTORY);
}

static void set_language(ha_client_t *client, const char *language)
{
    snprintf(client->language, sizeof(client->language), "%s", language);
    changed(client, HA_CHANGED_LANGUAGE);
}

static void on_user_language(ha_client_t *client, const cJSON *result)
{
    const char *language =
        text(cJSON_GetObjectItemCaseSensitive(result, "value"), "language");
    if (language) {
        set_language(client, language);
    } else {
        /* The user never chose one, so take the language of the system. */
        request(client, REQUEST_SYSTEM_LANGUAGE, "get_config", NULL);
    }
}

/* Text for the user about a refused request. */
static const char *problem_text(const cJSON *error)
{
    const char *code = text(error, "code");
    const char *detail = text(error, "message");
    return code && strcmp(code, "unauthorized") == 0
               ? "Not allowed for this Home Assistant user"
           : detail ? detail
                    : "Action failed";
}

static void on_result(ha_client_t *client, const cJSON *message)
{
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(message, "id");
    int kind = 0;
    size_t slot = 0;
    for (size_t i = 0; cJSON_IsNumber(id) && i < HA_MAX_PENDING; i++) {
        if (client->pending[i].id != 0 && client->pending[i].id == id->valuedouble) {
            kind = client->pending[i].kind;
            slot = client->pending[i].slot;
            client->pending[i] = (ha_pending_t){0};
        }
    }
    const cJSON *result = cJSON_GetObjectItemCaseSensitive(message, "result");
    const cJSON *error = cJSON_GetObjectItemCaseSensitive(message, "error");
    bool ok = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(message, "success"));
    const char *code = text(error, "code");
    code = code ? code : "unknown";

    switch (kind) {
    case REQUEST_DASHBOARDS:
        on_dashboards(client, ok ? result : NULL);
        break;
    case REQUEST_CONFIG:
        if (ok) {
            on_config(client, result);
        } else {
            on_config_error(client, code);
        }
        break;
    case REQUEST_AREAS:
    case REQUEST_REGISTRY:
    case REQUEST_DEVICES:
        on_registry(client, kind, ok ? result : NULL);
        break;
    case REQUEST_USER_LANGUAGE:
        on_user_language(client, ok ? result : NULL);
        break;
    case REQUEST_SYSTEM_LANGUAGE:
        if (ok && text(result, "language")) {
            set_language(client, text(result, "language"));
        }
        break;
    case REQUEST_TRANSLATIONS:
        if (ok) {
            ha_translations_set(&client->translations,
                                cJSON_GetObjectItemCaseSensitive(result, "resources"));
            changed(client, HA_CHANGED_TRANSLATIONS);
        }
        break;
    case REQUEST_HISTORY:
        on_history(client, slot, ok ? result : NULL);
        break;
    case REQUEST_SUBSCRIBE:
        if (!ok) {
            client->subscription = 0;
            show_message(client, "States could not be loaded");
        }
        break;
    case REQUEST_CALL:
        if (!ok) {
            show_message(client, problem_text(error));
        }
        break;
    case REQUEST_MAINTENANCE:
    case REQUEST_JOB:
    case REQUEST_STARTED:
        ha_maintenance_answer(client, kind, result, ok ? NULL : problem_text(error));
        break;
    default:
        break;
    }
}

static void on_event(ha_client_t *client, const cJSON *message)
{
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(message, "id");
    if (cJSON_IsNumber(id) &&
        ha_maintenance_event(client, id->valuedouble,
                             cJSON_GetObjectItemCaseSensitive(message, "event"))) {
        return;
    }
    if (!cJSON_IsNumber(id) || id->valuedouble != client->subscription) {
        return; /* From a view that was left. */
    }
    if (client->snapshot_pending) {
        ha_entities_clear(&client->entities);
        client->snapshot_pending = false;
        client->stale = false;
    }
    ha_entities_apply(&client->entities,
                      cJSON_GetObjectItemCaseSensitive(message, "event"));
    changed(client, HA_CHANGED_ENTITIES);
}

static void on_auth_required(ha_client_t *client)
{
    cJSON *message = cJSON_CreateObject();
    cJSON_AddStringToObject(message, "type", "auth");
    cJSON_AddStringToObject(message, "access_token", client->token);
    send_json(client, message);
    cJSON_Delete(message);
}

static void on_auth_ok(ha_client_t *client, const cJSON *message)
{
    const char *version = text(message, "ha_version");
    snprintf(client->version, sizeof(client->version), "%s", version ? version : "");
    client->state = HA_ONLINE;
    client->backoff_ms = BACKOFF_MIN_MS;
    changed(client, HA_CHANGED_STATE);
    request(client, REQUEST_DASHBOARDS, "lovelace/dashboards/list", NULL);
    load_dashboard(client);
    cJSON *key = cJSON_CreateObject();
    cJSON_AddStringToObject(key, "key", "language");
    request(client, REQUEST_USER_LANGUAGE, "frontend/get_user_data", key);
    ha_maintenance_connected(client);
}

static void handle(ha_client_t *client, const cJSON *message)
{
    const char *type = text(message, "type");
    if (!type) {
        return;
    }
    if (client->state == HA_AUTHENTICATING) {
        if (strcmp(type, "auth_required") == 0) {
            on_auth_required(client);
        } else if (strcmp(type, "auth_ok") == 0) {
            on_auth_ok(client, message);
        } else if (strcmp(type, "auth_invalid") == 0) {
            client->state = HA_BAD_TOKEN;
            ha_maintenance_rejected(client);
            client->config.close(client->config.context);
            changed(client, HA_CHANGED_STATE);
        }
    } else if (client->state == HA_ONLINE) {
        if (strcmp(type, "event") == 0) {
            on_event(client, message);
        } else if (strcmp(type, "result") == 0) {
            on_result(client, message);
        } else if (strcmp(type, "pong") == 0) {
            cancel(client, REQUEST_PING);
        }
    }
}

void ha_client_init(ha_client_t *client, const ha_client_config_t *config,
                    const char *token)
{
    *client = (ha_client_t){.config = *config, .token = ha_strdup(token),
                            .enabled = true, .backoff_ms = BACKOFF_MIN_MS};
}

void ha_client_free(ha_client_t *client)
{
    clear_dashboard_list(client);
    free(client->dashboards);
    free(client->url_path);
    free(client->token);
    drop_registries(client);
    ha_dashboard_clear(&client->dashboard);
    ha_entities_clear(&client->entities);
    ha_translations_clear(&client->translations);
    for (size_t i = 0; i < HA_MAX_HISTORIES; i++) {
        ha_client_drop_history(client, i);
    }
    ha_maintenance_free(client);
    *client = (ha_client_t){0};
}

/* The connection is gone. Keeps the shown values, but marks them as stale. */
static void disconnected(ha_client_t *client)
{
    if (client->state == HA_BAD_TOKEN || client->state == HA_OFFLINE) {
        return;
    }
    client->state = HA_OFFLINE;
    client->stale = true;
    client->loading = false;
    client->reload_ms = 0;
    client->subscription = 0;
    memset(client->pending, 0, sizeof(client->pending));
    for (size_t i = 0; i < HA_MAX_HISTORIES; i++) {
        if (client->histories[i]) {
            client->histories[i]->loading = false;
        }
    }
    ha_maintenance_disconnected(client);
    if (ha_maintenance_waits(client) && client->backoff_ms > BACKOFF_RESTART_MS) {
        client->backoff_ms = BACKOFF_RESTART_MS;
    }
    client->deadline_ms = client->now_ms + client->backoff_ms;
    client->backoff_ms = client->backoff_ms * 2 > BACKOFF_MAX_MS
                             ? BACKOFF_MAX_MS
                             : client->backoff_ms * 2;
    changed(client, HA_CHANGED_STATE);
}

void ha_client_opened(ha_client_t *client)
{
    lock(client);
    if (client->state == HA_CONNECTING) {
        client->state = HA_AUTHENTICATING;
        client->next_id = 0;
        client->received_ms = client->now_ms;
        changed(client, HA_CHANGED_STATE);
    }
    unlock(client);
}

void ha_client_closed(ha_client_t *client)
{
    lock(client);
    disconnected(client);
    unlock(client);
}

void ha_client_received(ha_client_t *client, const char *data, size_t length)
{
    cJSON *message =
        length <= HA_MAX_MESSAGE_BYTES ? cJSON_ParseWithLength(data, length) : NULL;
    if (!message) {
        ha_client_dropped_message(client);
        return;
    }
    lock(client);
    client->received_ms = client->now_ms;
    handle(client, message);
    unlock(client);
    cJSON_Delete(message);
}

void ha_client_dropped_message(ha_client_t *client)
{
    lock(client);
    client->received_ms = client->now_ms;
    if (client->loading) {
        client->loading = false;
        cancel(client, REQUEST_CONFIG);
        show_message(client, "Dashboard is too large for this device");
        changed(client, HA_CHANGED_VIEW);
    } else if (!ha_maintenance_lost(client)) {
        show_message(client, "A message was too large and was skipped");
    }
    unlock(client);
}

static void hang_up(ha_client_t *client)
{
    client->config.close(client->config.context);
    disconnected(client);
}

void ha_client_set_enabled(ha_client_t *client, bool enabled)
{
    if (client->enabled == enabled && client->state != HA_BAD_TOKEN) {
        return;
    }
    client->enabled = enabled;
    if (client->state == HA_BAD_TOKEN) {
        client->state = HA_OFFLINE;
        changed(client, HA_CHANGED_STATE);
    } else if (client->state != HA_OFFLINE) {
        hang_up(client);
    }
    client->backoff_ms = BACKOFF_MIN_MS;
    client->deadline_ms = 0;
}

void ha_client_set_token(ha_client_t *client, const char *token)
{
    char *copy = ha_strdup(token);
    free(client->token);
    client->token = copy;
    /* Belongs to the old server or user. */
    clear_dashboard_list(client);
}

void ha_client_tick(ha_client_t *client, uint32_t now_ms)
{
    lock(client);
    client->now_ms = now_ms;
    switch (client->state) {
    case HA_OFFLINE:
        if (!client->enabled) {
            break;
        }
        if (client->deadline_ms == 0 || reached(now_ms, client->deadline_ms)) {
            client->state = HA_CONNECTING;
            client->deadline_ms = now_ms + HANDSHAKE_TIMEOUT_MS;
            client->config.open(client->config.context);
            changed(client, HA_CHANGED_STATE);
        }
        break;
    case HA_CONNECTING:
    case HA_AUTHENTICATING:
        if (reached(now_ms, client->deadline_ms)) {
            hang_up(client);
        }
        break;
    case HA_ONLINE:
        if (client->reload_ms && reached(now_ms, client->reload_ms)) {
            load_dashboard(client);
        }
        if (!reached(now_ms, client->received_ms + PING_AFTER_MS)) {
            client->pinged_ms = 0;
        } else if (!client->pinged_ms) {
            client->pinged_ms = now_ms + (now_ms == 0);
            request(client, REQUEST_PING, "ping", NULL);
        } else if (reached(now_ms, client->pinged_ms + PONG_TIMEOUT_MS)) {
            client->pinged_ms = 0;
            hang_up(client);
        }
        break;
    case HA_BAD_TOKEN:
        break;
    }
    ha_maintenance_tick(client);
    unlock(client);
}

void ha_client_select_dashboard(ha_client_t *client, const char *url_path)
{
    char *copy = ha_strdup(url_path); /* May point to our own list. */
    free(client->url_path);
    client->url_path = copy;
    client->view_index = 0;
    if (client->state == HA_ONLINE) {
        ha_dashboard_clear(&client->dashboard);
        subscribe(client);
        load_dashboard(client);
        changed(client, HA_CHANGED_VIEW);
    }
}

void ha_client_select_view(ha_client_t *client, size_t index)
{
    if (index < client->dashboard.count) {
        client->view_index = index;
        subscribe(client);
        changed(client, HA_CHANGED_VIEW);
    }
}

const ha_view_t *ha_client_view(const ha_client_t *client)
{
    return client->view_index < client->dashboard.count
               ? &client->dashboard.views[client->view_index]
               : NULL;
}

bool ha_client_send_call(ha_client_t *client, int kind, const char *service,
                         const cJSON *data, const cJSON *target)
{
    const char *dot = service ? strchr(service, '.') : NULL;
    if (!dot) {
        return false;
    }
    char domain[48];
    snprintf(domain, sizeof(domain), "%.*s", (int)(dot - service), service);
    cJSON *message = cJSON_CreateObject();
    cJSON_AddStringToObject(message, "domain", domain);
    cJSON_AddStringToObject(message, "service", dot + 1);
    if (data) {
        cJSON_AddItemToObject(message, "service_data", cJSON_Duplicate(data, true));
    }
    if (target) {
        cJSON_AddItemToObject(message, "target", cJSON_Duplicate(target, true));
    }
    return request(client, kind, "call_service", message) != 0;
}

bool ha_client_call(ha_client_t *client, const char *service, const cJSON *data,
                    const cJSON *target)
{
    if (!service || !strchr(service, '.')) {
        return false;
    }
    if (!ha_client_send_call(client, REQUEST_CALL, service, data, target)) {
        show_message(client, "Not connected");
        return false;
    }
    return true;
}

bool ha_client_call_entity(ha_client_t *client, const char *service, const char *id,
                           cJSON *data)
{
    cJSON *target = cJSON_CreateObject();
    cJSON_AddStringToObject(target, "entity_id", id);
    bool sent = ha_client_call(client, service, data, target);
    cJSON_Delete(target);
    cJSON_Delete(data);
    return sent;
}

void ha_client_drop_history(ha_client_t *client, size_t slot)
{
    for (size_t i = 0; i < HA_MAX_PENDING; i++) {
        if (client->pending[i].kind == REQUEST_HISTORY && client->pending[i].slot == slot) {
            client->pending[i] = (ha_pending_t){0};
        }
    }
    ha_history_t *history = client->histories[slot];
    for (size_t i = 0; history && i < history->lines; i++) {
        free(history->ids[i]);
    }
    cJSON_free(history);
    client->histories[slot] = NULL;
}

void ha_client_load_history(ha_client_t *client, size_t slot, char *const *ids,
                            size_t count, unsigned hours, int64_t now_s)
{
    ha_client_drop_history(client, slot);
    /* On the device cJSON takes its memory from the large external RAM. */
    ha_history_t *history = cJSON_malloc(sizeof(*history));
    if (!history) {
        return;
    }
    *history = (ha_history_t){0};
    client->histories[slot] = history;
    hours = hours < 1 ? 1 : hours > HISTORY_MAX_HOURS ? HISTORY_MAX_HOURS : hours;
    /* Home Assistant keeps one value per 5 minutes for some days, then one per hour. */
    bool fine = hours <= HISTORY_FINE_HOURS;
    size_t points = fine ? hours * 12 : hours;
    history->points = points < HA_HISTORY_POINTS ? points : HA_HISTORY_POINTS;
    history->lines = count < HA_HISTORY_LINES ? count : HA_HISTORY_LINES;
    history->length_s = hours * 3600LL;
    history->start_s = now_s - history->length_s;

    cJSON *message = cJSON_CreateObject();
    cJSON *list = cJSON_AddArrayToObject(message, "statistic_ids");
    for (size_t i = 0; i < history->lines; i++) {
        history->ids[i] = ha_strdup(ids[i]);
        cJSON_AddItemToArray(list, cJSON_CreateString(ids[i]));
        for (size_t k = 0; k < HA_HISTORY_POINTS; k++) {
            history->values[i][k] = NAN;
        }
    }
    char start[32];
    struct tm utc;
    time_t start_s = (time_t)history->start_s;
    gmtime_r(&start_s, &utc);
    strftime(start, sizeof(start), "%Y-%m-%dT%H:%M:%SZ", &utc);
    cJSON_AddStringToObject(message, "start_time", start);
    cJSON_AddStringToObject(message, "period", fine ? "5minute" : "hour");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(message, "types"),
                         cJSON_CreateString("mean"));
    uint32_t id =
        request(client, REQUEST_HISTORY, "recorder/statistics_during_period", message);
    for (size_t i = 0; id && i < HA_MAX_PENDING; i++) {
        if (client->pending[i].id == id) {
            client->pending[i].slot = slot;
            history->loading = true;
        }
    }
}

void ha_client_load_translations(ha_client_t *client, const char *language)
{
    /* All domains together would be several megabytes. */
    static const char *const domains[] = {
        "alarm_control_panel", "automation",    "binary_sensor", "button",
        "calendar",            "climate",       "cover",         "device_tracker",
        "fan",                 "humidifier",    "input_boolean", "lawn_mower",
        "light",               "lock",          "media_player",  "person",
        "remote",              "schedule",      "script",        "siren",
        "sun",                 "switch",        "timer",         "update",
        "vacuum",              "valve",         "water_heater",  "weather"};
    cancel(client, REQUEST_TRANSLATIONS);
    cJSON *message = cJSON_CreateObject();
    cJSON_AddStringToObject(message, "language", language);
    cJSON_AddStringToObject(message, "category", "entity_component");
    cJSON_AddItemToObject(
        message, "integration",
        cJSON_CreateStringArray(domains, sizeof(domains) / sizeof(domains[0])));
    request(client, REQUEST_TRANSLATIONS, "frontend/get_translations", message);
}

bool ha_can_toggle(const char *id)
{
    static const char *const domains[] = {"light", "switch", "input_boolean", "fan",
                                          "cover", "script", "scene", "humidifier",
                                          "media_player", "automation", "siren",
                                          "button", "input_button", "lock", "valve"};
    for (size_t i = 0; i < sizeof(domains) / sizeof(domains[0]); i++) {
        if (ha_id_has_domain(id, domains[i])) {
            return true;
        }
    }
    return false;
}

bool ha_client_toggle(ha_client_t *client, const char *id)
{
    if (!ha_can_toggle(id)) {
        return false;
    }
    char service[48];
    if (ha_id_has_domain(id, "scene") || ha_id_has_domain(id, "script")) {
        snprintf(service, sizeof(service), "%.*s.turn_on", (int)strcspn(id, "."), id);
    } else if (ha_id_has_domain(id, "button") || ha_id_has_domain(id, "input_button")) {
        snprintf(service, sizeof(service), "%.*s.press", (int)strcspn(id, "."), id);
    } else if (ha_id_has_domain(id, "lock")) {
        const ha_entity_t *lock_entity = ha_entities_find(&client->entities, id);
        bool locked = lock_entity && strcmp(lock_entity->state, "locked") == 0;
        snprintf(service, sizeof(service), locked ? "lock.unlock" : "lock.lock");
    } else {
        snprintf(service, sizeof(service), "%.*s.toggle", (int)strcspn(id, "."), id);
    }
    return ha_client_call_entity(client, service, id, NULL);
}

bool ha_client_perform(ha_client_t *client, const ha_action_t *action)
{
    return action->type == HA_ACTION_PERFORM &&
           ha_client_call(client, action->service, action->data, action->target);
}
