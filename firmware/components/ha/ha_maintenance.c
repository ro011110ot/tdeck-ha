#include "ha_maintenance.h"

#include <stdio.h>

#include "ha_client_private.h"
#include "ha_util.h"

#define STOP_TIMEOUT_MS 300000
#define POLL_MS 2000
#define UPDATE_FEATURE_INSTALL 1
#define UPDATE_FEATURE_BACKUP 8

typedef struct {
    const char *domain, *service;
    bool check_first;
    bool may_disconnect; /* Losing the connection is part of the job. */
    bool must_disconnect;
} job_info_t;

static const job_info_t s_jobs[HA_JOB_COUNT] = {
    [HA_JOB_CHECK] = {"homeassistant", "check_config", false, false, false},
    [HA_JOB_RELOAD] = {"homeassistant", "reload_all", false, false, false},
    [HA_JOB_RESTART] = {"homeassistant", "restart", true, true, true},
    [HA_JOB_BACKUP] = {"backup", "create_automatic", false, false, false},
    [HA_JOB_UPDATE] = {"update", "install", false, true, false},
    /* The app may be the proxy in front of Home Assistant. */
    [HA_JOB_APP_RESTART] = {"hassio", "app_restart", false, true, false},
    [HA_JOB_REBOOT] = {"hassio", "host_reboot", true, true, true},
    [HA_JOB_SHUTDOWN] = {"hassio", "host_shutdown", false, true, true},
};

static const cJSON *get(const cJSON *object, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(object, key);
}

static const char *text(const cJSON *object, const char *key)
{
    return cJSON_GetStringValue(get(object, key));
}

/* Shortens without leaving half of a UTF-8 character. */
static void copy_text(char *target, size_t size, const char *source)
{
    source = source ? source : "";
    size_t length = strlen(source);
    if (length >= size) {
        length = size - 1;
        while (length > 0 && (source[length] & 0xC0) == 0x80) {
            length--;
        }
    }
    memcpy(target, source, length);
    target[length] = '\0';
}

static void report(ha_client_t *client)
{
    ha_client_notify(client, HA_CHANGED_MAINTENANCE);
}

/* --- Overview --- */

static void watch_updates(ha_client_t *client, const cJSON *registry)
{
    ha_maintenance_t *m = client->maintenance;
    cJSON *ids = cJSON_CreateArray();
    const cJSON *item;
    cJSON_ArrayForEach(item, get(registry, "entities")) {
        const char *id = text(item, "ei");
        if (ha_id_has_domain(id, "update")) {
            cJSON_AddItemToArray(ids, cJSON_CreateString(id));
        }
    }
    ha_entities_clear(&m->updates);
    /* An empty list would subscribe to all entities. */
    if (cJSON_GetArraySize(ids) == 0) {
        cJSON_Delete(ids);
        return;
    }
    cJSON *message = cJSON_CreateObject();
    cJSON_AddItemToObject(message, "entity_ids", ids);
    m->subscription =
        ha_client_request(client, REQUEST_WATCH, "subscribe_entities", message);
}

static void unwatch_updates(ha_client_t *client)
{
    ha_maintenance_t *m = client->maintenance;
    if (m->subscription && client->state == HA_ONLINE) {
        cJSON *message = cJSON_CreateObject();
        cJSON_AddNumberToObject(message, "subscription", m->subscription);
        ha_client_request(client, 0, "unsubscribe_events", message);
    }
    m->subscription = 0;
}

static void read_services(ha_maintenance_t *m, const cJSON *services)
{
    m->services_known = services != NULL;
    for (int i = 0; i < HA_JOB_COUNT; i++) {
        m->available[i] =
            m->admin && get(get(services, s_jobs[i].domain), s_jobs[i].service);
    }
    m->old_app_action =
        !m->available[HA_JOB_APP_RESTART] && m->admin &&
        get(get(services, "hassio"), "addon_restart");
    m->available[HA_JOB_APP_RESTART] |= m->old_app_action;
}

static void read_repairs(ha_maintenance_t *m, const cJSON *result)
{
    m->repair_count = 0;
    const cJSON *issue;
    cJSON_ArrayForEach(issue, get(result, "issues")) {
        if (cJSON_IsTrue(get(issue, "ignored"))) {
            continue;
        }
        if (m->repair_count < HA_MAX_NOTES) {
            ha_note_t *note = &m->repairs[m->repair_count];
            const char *key = text(issue, "translation_key");
            const char *domain = text(issue, "issue_domain");
            copy_text(note->source, sizeof(note->source),
                      domain ? domain : text(issue, "domain"));
            copy_text(note->text, sizeof(note->text), key ? key : text(issue, "issue_id"));
        }
        m->repair_count++;
    }
}

static void read_errors(ha_maintenance_t *m, const cJSON *result)
{
    m->error_count = 0;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, result) {
        const char *level = text(entry, "level");
        if (!level || (strcmp(level, "ERROR") != 0 && strcmp(level, "CRITICAL") != 0)) {
            continue;
        }
        if (m->error_count < HA_MAX_NOTES) {
            ha_note_t *note = &m->errors[m->error_count];
            copy_text(note->source, sizeof(note->source), text(entry, "name"));
            copy_text(note->text, sizeof(note->text),
                      cJSON_GetStringValue(cJSON_GetArrayItem(get(entry, "message"), 0)));
        }
        m->error_count++;
    }
}

static void read_apps(ha_maintenance_t *m, const cJSON *result)
{
    m->app_count = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, get(result, "addons")) {
        const char *slug = text(item, "slug");
        const char *state = text(item, "state");
        ha_app_t *app = &m->apps[m->app_count];
        if (!slug || strlen(slug) >= sizeof(app->slug) || m->app_count == HA_MAX_APPS) {
            continue;
        }
        strcpy(app->slug, slug);
        copy_text(app->name, sizeof(app->name), text(item, "name"));
        app->running = state && strcmp(state, "started") == 0;
        m->app_count++;
    }
}

static bool send_step(ha_client_t *client)
{
    cJSON *message = NULL;
    const char *type = NULL;
    switch (client->maintenance->step) {
    case HA_LOAD_USER:
        type = "auth/current_user";
        break;
    case HA_LOAD_REGISTRY:
        type = "config/entity_registry/list_for_display";
        break;
    case HA_LOAD_SERVICES:
        type = "get_services";
        break;
    case HA_LOAD_REPAIRS:
        type = "repairs/list_issues";
        break;
    case HA_LOAD_ERRORS:
        type = "system_log/list";
        break;
    case HA_LOAD_APPS:
        type = "supervisor/api";
        message = cJSON_CreateObject();
        cJSON_AddStringToObject(message, "endpoint", "/addons");
        cJSON_AddStringToObject(message, "method", "get");
        break;
    case HA_LOAD_DONE:
        return false;
    }
    return ha_client_request(client, REQUEST_MAINTENANCE, type, message) != 0;
}

/* One request at a time: some answers are large, and a lost one can be told apart. */
static void load(ha_client_t *client)
{
    ha_maintenance_t *m = client->maintenance;
    ha_client_cancel(client, REQUEST_MAINTENANCE);
    unwatch_updates(client);
    m->step = HA_LOAD_USER;
    m->sent = false; /* Sent by ha_maintenance_tick(). */
}

static void on_step(ha_client_t *client, const cJSON *result)
{
    ha_maintenance_t *m = client->maintenance;
    switch (m->step) {
    case HA_LOAD_USER:
        m->admin = cJSON_IsTrue(get(result, "is_admin"));
        break;
    case HA_LOAD_REGISTRY:
        watch_updates(client, result);
        break;
    case HA_LOAD_SERVICES:
        read_services(m, result);
        break;
    case HA_LOAD_REPAIRS:
        read_repairs(m, result);
        break;
    case HA_LOAD_ERRORS:
        read_errors(m, result);
        break;
    case HA_LOAD_APPS:
        read_apps(m, result);
        break;
    case HA_LOAD_DONE:
        return;
    }
    m->step++;
    /* These need an administrator, and the last one the Supervisor. */
    if (m->step == HA_LOAD_ERRORS && !m->admin) {
        m->step = HA_LOAD_DONE;
    } else if (m->step == HA_LOAD_APPS && !m->available[HA_JOB_APP_RESTART]) {
        m->step = HA_LOAD_DONE;
    }
    m->sent = send_step(client);
    report(client);
}

void ha_maintenance_open(ha_client_t *client)
{
    if (!client->maintenance) {
        /* On the device cJSON takes its memory from the large external RAM. */
        client->maintenance = cJSON_malloc(sizeof(*client->maintenance));
        if (!client->maintenance) {
            abort();
        }
        *client->maintenance = (ha_maintenance_t){0};
    }
    client->maintenance->open = true;
    load(client);
}

void ha_maintenance_close(ha_client_t *client)
{
    if (client->maintenance) {
        client->maintenance->open = false;
        ha_client_cancel(client, REQUEST_MAINTENANCE);
        unwatch_updates(client);
    }
}

bool ha_update_is_available(const ha_entity_t *update)
{
    return strcmp(update->state, "on") == 0;
}

bool ha_update_has_backup(const ha_entity_t *update)
{
    int features = (int)ha_entity_number(update, "supported_features", 0);
    return features & UPDATE_FEATURE_BACKUP;
}

size_t ha_maintenance_update_count(const ha_client_t *client)
{
    const ha_maintenance_t *m = client->maintenance;
    size_t count = 0;
    for (size_t i = 0; m && i < m->updates.count; i++) {
        count += ha_update_is_available(&m->updates.items[i]);
    }
    return count;
}

/* --- Jobs --- */

static void set_phase(ha_client_t *client, ha_phase_t phase)
{
    ha_maintenance_t *m = client->maintenance;
    m->phase = phase;
    m->phase_ms = client->now_ms;
    if (phase == HA_PHASE_DONE || phase == HA_PHASE_FAILED) {
        m->finished_ms = client->now_ms;
        if (m->open && client->state == HA_ONLINE) {
            load(client);
        }
    }
    report(client);
}

static void fail(ha_client_t *client, const char *problem)
{
    copy_text(client->maintenance->problem, sizeof(client->maintenance->problem), problem);
    set_phase(client, HA_PHASE_FAILED);
}

static bool call(ha_client_t *client, ha_job_t job)
{
    ha_maintenance_t *m = client->maintenance;
    char service[48];
    snprintf(service, sizeof(service), "%s.%s", s_jobs[job].domain, s_jobs[job].service);
    cJSON *data = NULL, *target = NULL;
    if (job == HA_JOB_UPDATE) {
        target = cJSON_CreateObject();
        cJSON_AddStringToObject(target, "entity_id", m->argument);
        const ha_entity_t *update = ha_entities_find(&m->updates, m->argument);
        if (update && ha_update_has_backup(update)) {
            data = cJSON_CreateObject();
            cJSON_AddTrueToObject(data, "backup");
        }
    } else if (job == HA_JOB_APP_RESTART) {
        data = cJSON_CreateObject();
        cJSON_AddStringToObject(data, m->old_app_action ? "addon" : "app", m->argument);
        if (m->old_app_action) {
            strcpy(service, "hassio.addon_restart");
        }
    }
    bool sent = ha_client_send_call(client, REQUEST_JOB, service, data, target);
    cJSON_Delete(data);
    cJSON_Delete(target);
    return sent;
}

static void start(ha_client_t *client, ha_phase_t phase, ha_job_t job)
{
    if (call(client, job)) {
        set_phase(client, phase);
    } else {
        fail(client, "Not connected");
    }
}

bool ha_maintenance_is_busy(const ha_client_t *client)
{
    const ha_maintenance_t *m = client->maintenance;
    return m && m->phase >= HA_PHASE_CHECKING && m->phase <= HA_PHASE_STARTING;
}

bool ha_maintenance_run(ha_client_t *client, ha_job_t job, const char *argument)
{
    ha_maintenance_t *m = client->maintenance;
    argument = argument ? argument : "";
    if (!m || ha_maintenance_is_busy(client) || !m->available[job] ||
        strlen(argument) >= sizeof(m->argument)) {
        return false;
    }
    if (job == HA_JOB_UPDATE) {
        const ha_entity_t *update = ha_entities_find(&m->updates, argument);
        int features = (int)ha_entity_number(update, "supported_features", 0);
        if (!update || !(features & UPDATE_FEATURE_INSTALL)) {
            return false;
        }
    }
    strcpy(m->argument, argument);
    m->job = job;
    m->problem[0] = '\0';
    m->returned = false;
    m->started_ms = client->now_ms;
    if (s_jobs[job].check_first) {
        start(client, HA_PHASE_CHECKING, HA_JOB_CHECK);
    } else {
        start(client, HA_PHASE_RUNNING, job);
    }
    return true;
}

static void on_job(ha_client_t *client, bool ok, const char *problem)
{
    ha_maintenance_t *m = client->maintenance;
    if (!ok) {
        fail(client, problem);
    } else if (m->phase == HA_PHASE_CHECKING) {
        start(client, HA_PHASE_RUNNING, m->job);
    } else {
        set_phase(client, s_jobs[m->job].must_disconnect ? HA_PHASE_STOPPING
                                                         : HA_PHASE_DONE);
    }
}

/* --- Called by the client --- */

void ha_maintenance_answer(ha_client_t *client, int kind, const cJSON *result,
                           const char *problem)
{
    ha_maintenance_t *m = client->maintenance;
    if (!m) {
        return;
    }
    if (kind == REQUEST_MAINTENANCE) {
        on_step(client, problem ? NULL : result);
    } else if (kind == REQUEST_JOB) {
        on_job(client, !problem, problem);
    } else if (kind == REQUEST_STARTED && m->phase == HA_PHASE_STARTING) {
        const char *state = text(result, "state");
        if (state && strcmp(state, "RUNNING") == 0) {
            m->returned = true;
            set_phase(client, HA_PHASE_DONE);
        }
    }
}

bool ha_maintenance_event(ha_client_t *client, double id, const cJSON *event)
{
    ha_maintenance_t *m = client->maintenance;
    if (!m || !m->subscription || id != m->subscription) {
        return false;
    }
    ha_entities_apply(&m->updates, event);
    report(client);
    return true;
}

void ha_maintenance_connected(ha_client_t *client)
{
    ha_maintenance_t *m = client->maintenance;
    if (!m) {
        return;
    }
    m->subscription = 0;
    if (m->open) {
        load(client);
    }
    if (m->phase == HA_PHASE_OFFLINE) {
        m->polled_ms = client->now_ms - POLL_MS;
        set_phase(client, HA_PHASE_STARTING);
    }
}

void ha_maintenance_disconnected(ha_client_t *client)
{
    ha_maintenance_t *m = client->maintenance;
    if (!m) {
        return;
    }
    m->subscription = 0;
    m->sent = false;
    if (m->phase == HA_PHASE_STARTING) {
        set_phase(client, HA_PHASE_OFFLINE);
    } else if (m->phase == HA_PHASE_CHECKING) {
        fail(client, "Connection lost, nothing was changed");
    } else if (m->phase == HA_PHASE_RUNNING || m->phase == HA_PHASE_STOPPING) {
        if (!s_jobs[m->job].may_disconnect) {
            fail(client, "Connection lost, the result is unknown");
        } else {
            set_phase(client, m->job == HA_JOB_SHUTDOWN ? HA_PHASE_DONE
                                                        : HA_PHASE_OFFLINE);
        }
    }
    report(client);
}

void ha_maintenance_rejected(ha_client_t *client)
{
    if (ha_maintenance_is_busy(client)) {
        fail(client, "Home Assistant rejected the access token");
    }
}

bool ha_maintenance_lost(ha_client_t *client)
{
    ha_maintenance_t *m = client->maintenance;
    if (!m || !m->sent) {
        return false;
    }
    ha_client_cancel(client, REQUEST_MAINTENANCE);
    on_step(client, NULL);
    return true;
}

void ha_maintenance_tick(ha_client_t *client)
{
    ha_maintenance_t *m = client->maintenance;
    if (!m) {
        return;
    }
    if (m->phase == HA_PHASE_STOPPING &&
        client->now_ms - m->phase_ms > STOP_TIMEOUT_MS) {
        fail(client, "Home Assistant is still running");
    }
    if (client->state != HA_ONLINE) {
        return;
    }
    if (m->phase == HA_PHASE_STARTING && client->now_ms - m->polled_ms >= POLL_MS) {
        m->polled_ms = client->now_ms;
        ha_client_cancel(client, REQUEST_STARTED);
        ha_client_request(client, REQUEST_STARTED, "get_config", NULL);
    }
    /* Dashboards first. */
    if (m->open && !m->sent && !client->loading && m->step != HA_LOAD_DONE) {
        m->sent = send_step(client);
    }
}

bool ha_maintenance_waits(const ha_client_t *client)
{
    return client->maintenance && client->maintenance->phase == HA_PHASE_OFFLINE;
}

void ha_maintenance_free(ha_client_t *client)
{
    if (client->maintenance) {
        ha_entities_clear(&client->maintenance->updates);
        cJSON_free(client->maintenance);
        client->maintenance = NULL;
    }
}
