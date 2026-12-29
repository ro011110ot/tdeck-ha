/* Unit tests of the portable Home Assistant client with a fake transport. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ha_client.h"

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #condition);       \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

/* --- Fake transport --- */

static struct {
    int opened, closed, sent_count;
    cJSON *sent[64];
    unsigned changes;
} s_fake;
static ha_client_t s_client;
static uint32_t s_now;

static void fake_open(void *context)
{
    (void)context;
    s_fake.opened++;
}

static void fake_close(void *context)
{
    (void)context;
    s_fake.closed++;
}

static void fake_send(void *context, const char *text, size_t length)
{
    (void)context;
    CHECK(s_fake.sent_count < 64);
    s_fake.sent[s_fake.sent_count++] = cJSON_ParseWithLength(text, length);
}

static void fake_lock(void *context)
{
    (void)context;
}

static void fake_changed(void *context, unsigned what)
{
    (void)context;
    s_fake.changes |= what;
}

static void tick(uint32_t milliseconds)
{
    s_now += milliseconds;
    ha_client_tick(&s_client, s_now);
}

static void receive(const char *text)
{
    ha_client_received(&s_client, text, strlen(text));
}

/* The last request of a type, or NULL. */
static const cJSON *sent(const char *type)
{
    for (int i = s_fake.sent_count - 1; i >= 0; i--) {
        const char *actual =
            cJSON_GetStringValue(cJSON_GetObjectItem(s_fake.sent[i], "type"));
        if (strcmp(actual, type) == 0) {
            return s_fake.sent[i];
        }
    }
    return NULL;
}

static void answer(const char *type, const char *rest)
{
    const cJSON *request = sent(type);
    CHECK(request);
    size_t size = strlen(rest) + 100;
    char *text = malloc(size);
    snprintf(text, size, "{\"id\":%d,%s}", cJSON_GetObjectItem(request, "id")->valueint,
             rest);
    receive(text);
    free(text);
}

#define OK(result) "\"type\":\"result\",\"success\":true,\"result\":" result
#define FAIL(code) \
    "\"type\":\"result\",\"success\":false,\"error\":{\"code\":\"" code "\"}"

static void setup(void)
{
    memset(&s_fake, 0, sizeof(s_fake));
    s_now = 1000;
    const ha_client_config_t config = {.open = fake_open, .send = fake_send,
                                       .close = fake_close, .lock = fake_lock,
                                       .unlock = fake_lock, .changed = fake_changed};
    ha_client_init(&s_client, &config, "secret");
}

static void teardown(void)
{
    ha_client_free(&s_client);
    for (int i = 0; i < s_fake.sent_count; i++) {
        cJSON_Delete(s_fake.sent[i]);
    }
}

static void log_in(void)
{
    tick(0);
    ha_client_opened(&s_client);
    receive("{\"type\":\"auth_required\"}");
    receive("{\"type\":\"auth_ok\",\"ha_version\":\"2026.12.3\"}");
    CHECK(s_client.state == HA_ONLINE);
}

#define TWO_VIEWS                                                                \
    "{\"views\":[{\"title\":\"A\",\"cards\":[{\"type\":\"tile\",\"entity\":"     \
    "\"light.a\"}]},{\"title\":\"B\",\"cards\":[{\"type\":\"tile\",\"entity\":"  \
    "\"light.b\"}]}]}"

/* --- Client --- */

static void test_login_and_subscription(void)
{
    setup();
    log_in();
    const cJSON *auth = sent("auth");
    CHECK(strcmp(cJSON_GetObjectItem(auth, "access_token")->valuestring, "secret") == 0);
    CHECK(!cJSON_HasObjectItem(auth, "id"));
    CHECK(cJSON_IsNull(cJSON_GetObjectItem(sent("lovelace/config"), "url_path")));
    answer("lovelace/config", OK(TWO_VIEWS));
    const cJSON *ids = cJSON_GetObjectItem(sent("subscribe_entities"), "entity_ids");
    CHECK(cJSON_GetArraySize(ids) == 1);

    answer("subscribe_entities", OK("null"));
    answer("subscribe_entities",
           "\"type\":\"event\",\"event\":{\"a\":{\"light.a\":{\"s\":\"on\",\"a\":{"
           "\"brightness\":10,\"x\":1}}}}");
    answer("subscribe_entities",
           "\"type\":\"event\",\"event\":{\"c\":{\"light.a\":{\"+\":{\"a\":{"
           "\"brightness\":20}},\"-\":{\"a\":[\"x\"]}}}}");
    const ha_entity_t *light = ha_entities_find(&s_client.entities, "light.a");
    CHECK(light && strcmp(light->state, "on") == 0);
    CHECK(ha_entity_number(light, "brightness", 0) == 20);
    CHECK(isnan(ha_entity_number(light, "x", NAN)));

    /* Another view: leave the old subscription, take the new one. */
    int old = cJSON_GetObjectItem(sent("subscribe_entities"), "id")->valueint;
    ha_client_select_view(&s_client, 1);
    const cJSON *leave = sent("unsubscribe_events");
    CHECK(leave && cJSON_GetObjectItem(leave, "subscription")->valueint == old);
    ids = cJSON_GetObjectItem(sent("subscribe_entities"), "entity_ids");
    CHECK(strcmp(cJSON_GetArrayItem(ids, 0)->valuestring, "light.b") == 0);
    /* A late event of the old subscription must not change anything. */
    char late[160];
    snprintf(late, sizeof(late),
             "{\"id\":%d,\"type\":\"event\",\"event\":{\"r\":[\"light.a\"]}}", old);
    receive(late);
    CHECK(ha_entities_find(&s_client.entities, "light.a"));
    /* IDs must strictly increase. */
    int last = 0;
    for (int i = 0; i < s_fake.sent_count; i++) {
        const cJSON *id = cJSON_GetObjectItem(s_fake.sent[i], "id");
        CHECK(!id || id->valueint > last);
        last = id ? id->valueint : last;
    }
    teardown();
}

static void test_wrong_token_is_final(void)
{
    setup();
    tick(0);
    ha_client_opened(&s_client);
    receive("{\"type\":\"auth_required\"}");
    receive("{\"type\":\"auth_invalid\"}");
    ha_client_closed(&s_client);
    for (int i = 0; i < 100; i++) {
        tick(60000);
    }
    CHECK(s_client.state == HA_BAD_TOKEN && s_fake.opened == 1);
    teardown();
}

static void test_disabled_and_new_token(void)
{
    setup();
    ha_client_set_enabled(&s_client, false);
    tick(600000);
    CHECK(s_client.state == HA_OFFLINE && s_fake.opened == 0);
    ha_client_set_enabled(&s_client, true);
    tick(1);
    CHECK(s_fake.opened == 1);
    ha_client_opened(&s_client);
    receive("{\"type\":\"auth_required\"}");
    receive("{\"type\":\"auth_invalid\"}");
    ha_client_closed(&s_client);
    /* New settings: offline, new token, connect. */
    ha_client_set_enabled(&s_client, false);
    ha_client_set_token(&s_client, "new");
    CHECK(s_client.state == HA_OFFLINE);
    /* The old connection may still deliver something. */
    receive("{\"type\":\"auth_ok\",\"ha_version\":\"1\"}");
    ha_client_closed(&s_client);
    tick(60000);
    CHECK(s_client.state == HA_OFFLINE && s_fake.opened == 1);
    ha_client_set_enabled(&s_client, true);
    tick(1);
    CHECK(s_fake.opened == 2);
    ha_client_opened(&s_client);
    receive("{\"type\":\"auth_required\"}");
    CHECK(strcmp(cJSON_GetObjectItem(sent("auth"), "access_token")->valuestring, "new") ==
          0);
    teardown();
}

static void test_reconnect_with_backoff(void)
{
    setup();
    tick(0);
    CHECK(s_fake.opened == 1);
    uint32_t expected[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};
    for (int i = 0; i < 8; i++) {
        ha_client_closed(&s_client);
        tick(expected[i] - 1);
        CHECK(s_fake.opened == i + 1);
        tick(1);
        CHECK(s_fake.opened == i + 2);
    }
    /* A successful login resets the waiting time. */
    ha_client_opened(&s_client);
    receive("{\"type\":\"auth_ok\"}");
    /* The old values stay marked until new states arrive. */
    CHECK(s_client.stale);
    answer("lovelace/config", OK(TWO_VIEWS));
    CHECK(s_client.stale);
    answer("subscribe_entities", "\"type\":\"event\",\"event\":{\"a\":{}}");
    CHECK(!s_client.stale);
    ha_client_closed(&s_client);
    CHECK(s_client.stale && s_client.state == HA_OFFLINE);
    tick(1000);
    CHECK(s_client.state == HA_CONNECTING);
    /* No answer during the handshake. */
    tick(20000);
    CHECK(s_client.state == HA_OFFLINE && s_fake.closed == 1);
    teardown();
}

static void test_ping(void)
{
    setup();
    log_in();
    tick(24000);
    CHECK(!sent("ping"));
    tick(1000);
    answer("ping", "\"type\":\"pong\"");
    tick(12000);
    CHECK(s_client.state == HA_ONLINE);
    tick(13000);
    tick(10000);
    CHECK(s_client.state == HA_OFFLINE && s_fake.closed == 1);
    teardown();
}

static void test_areas_replace_missing_config(void)
{
    setup();
    log_in();
    answer("lovelace/config", FAIL("config_not_found"));
    answer("config/area_registry/list",
           OK("[{\"area_id\":\"k\",\"name\":\"Kitchen\"}]"));
    answer("config/entity_registry/list_for_display",
           OK("{\"entities\":[{\"ei\":\"light.a\",\"di\":\"d\"},{\"ei\":\"light.b\","
              "\"ai\":\"other\",\"di\":\"d\"},{\"ei\":\"sensor.c\",\"ai\":\"k\",\"ec\":1},"
              "{\"ei\":\"sensor.d\",\"ai\":\"k\",\"hb\":true},{\"ei\":\"zone.e\","
              "\"ai\":\"k\"}]}"));
    CHECK(s_client.dashboard.count == 0);
    answer("config/device_registry/list", OK("[{\"id\":\"d\",\"area_id\":\"k\"}]"));
    CHECK(s_client.area_view && s_client.dashboard.count == 1);
    CHECK(s_client.dashboard.views[0].count == 1);
    CHECK(strcmp(s_client.dashboard.views[0].items[0].entity, "light.a") == 0);
    teardown();
}

static void test_starting_home_assistant(void)
{
    setup();
    log_in();
    answer("lovelace/config", FAIL("unknown_command"));
    int before = s_fake.sent_count;
    tick(4000);
    CHECK(s_fake.sent_count == before);
    tick(1000);
    CHECK(s_fake.sent_count == before + 1);
    answer("lovelace/config", OK(TWO_VIEWS));
    CHECK(s_client.dashboard.count == 2);
    teardown();
}

static void test_bad_messages(void)
{
    setup();
    log_in();
    receive("not json");
    CHECK(s_client.message[0] && !s_client.loading);
    receive("[]");
    receive("{\"type\":\"result\"}");
    receive("{\"type\":\"result\",\"id\":\"x\",\"success\":true}");
    receive("{\"type\":\"event\",\"id\":0,\"event\":{\"a\":5}}");
    CHECK(s_client.state == HA_ONLINE);
    teardown();
}

static void test_calls(void)
{
    setup();
    CHECK(!ha_client_toggle(&s_client, "light.a")); /* Offline. */
    log_in();
    CHECK(ha_client_toggle(&s_client, "light.a"));
    const cJSON *call = sent("call_service");
    CHECK(strcmp(cJSON_GetObjectItem(call, "service")->valuestring, "toggle") == 0);
    CHECK(!ha_client_toggle(&s_client, "sensor.a"));
    answer("call_service", FAIL("unauthorized"));
    CHECK(strstr(s_client.message, "Not allowed"));
    CHECK(ha_client_toggle(&s_client, "scene.a"));
    CHECK(strcmp(cJSON_GetObjectItem(sent("call_service"), "service")->valuestring,
                 "turn_on") == 0);
    teardown();
}

static void test_history(void)
{
    setup();
    log_in();
    char *ids[] = {"sensor.a", "sensor.b"};
    ha_client_load_history(&s_client, 1, ids, 2, 1, 1700003600);
    const ha_history_t *history = s_client.histories[1];
    CHECK(history && history->loading && history->points == 12 && history->lines == 2);
    const cJSON *request = sent("recorder/statistics_during_period");
    CHECK(strcmp(cJSON_GetObjectItem(request, "start_time")->valuestring,
                 "2023-11-14T22:13:20Z") == 0);
    /* Values before the range, in the first and last part, and one without a mean. */
    answer("recorder/statistics_during_period",
           "\"type\":\"result\",\"success\":true,\"result\":{\"sensor.a\":["
           "{\"start\":1699999999000,\"mean\":9},{\"start\":1700000000000,\"mean\":1},"
           "{\"start\":1700000100000,\"mean\":3},{\"start\":1700000300000,\"mean\":null},"
           "{\"start\":1700003599000,\"mean\":5},{\"start\":1700003600000,\"mean\":7}]}");
    CHECK(!history->loading && history->done);
    CHECK(history->values[0][0] == 2 && isnan(history->values[0][1]));
    CHECK(history->values[0][11] == 5 && isnan(history->values[1][0]));

    /* An answer for a history that was dropped is ignored. */
    ha_client_load_history(&s_client, 1, ids, 1, 24, 1700003600);
    ha_client_drop_history(&s_client, 1);
    answer("recorder/statistics_during_period", OK("{}"));
    CHECK(!s_client.histories[1]);
    ha_client_load_history(&s_client, 0, ids, 1, 168, 1700003600);
    CHECK(s_client.histories[0]->points == HA_HISTORY_POINTS);
    ha_client_closed(&s_client);
    CHECK(!s_client.histories[0]->loading && !s_client.histories[0]->done);
    teardown();
}

/* --- Dashboard parser --- */

static ha_dashboard_t parse(const char *text)
{
    ha_dashboard_t dashboard = {0};
    cJSON *config = cJSON_Parse(text);
    CHECK(config);
    ha_dashboard_parse(&dashboard, config);
    cJSON_Delete(config);
    return dashboard;
}

static void test_card_mapping(void)
{
    ha_dashboard_t d = parse(
        "{\"views\":[{\"path\":\"p\",\"badges\":[\"sensor.badge\"],\"sections\":[{"
        "\"cards\":[{\"type\":\"heading\",\"heading\":\"H\"},"
        "{\"type\":\"vertical-stack\",\"cards\":[{\"type\":\"gauge\",\"entity\":"
        "\"sensor.g\",\"max\":50,\"severity\":{\"red\":40}}]},"
        "{\"type\":\"entities\",\"title\":\"T\",\"entities\":[\"switch.a\",{\"entity\":"
        "\"switch.b\",\"name\":\"B\"},{\"type\":\"divider\"}]},"
        "{\"type\":\"glance\",\"entities\":[\"switch.a\"]},"
        "{\"type\":\"history-graph\",\"entities\":[{\"entity\":\"sensor.h\"}]},"
        "{\"type\":\"custom:light-entity-card\",\"entity\":\"light.x\"},"
        "{\"type\":\"custom:unknown\",\"entity\":\"light.y\"},{\"no\":\"type\"},"
        "{\"type\":\"tile\",\"entity\":\"light.z\",\"disabled\":true}]}]}]}");
    const ha_item_type_t expected[] = {
        HA_ITEM_BADGE, HA_ITEM_HEADING, HA_ITEM_GAUGE, HA_ITEM_HEADING, HA_ITEM_ROW,
        HA_ITEM_ROW, HA_ITEM_TILE, HA_ITEM_GRAPH, HA_ITEM_TILE, HA_ITEM_PLACEHOLDER,
        HA_ITEM_PLACEHOLDER};
    CHECK(d.count == 1 && d.views[0].count == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < d.views[0].count; i++) {
        CHECK(d.views[0].items[i].type == expected[i]);
    }
    CHECK(strcmp(d.views[0].title, "p") == 0);
    CHECK(d.views[0].items[2].max == 50 && d.views[0].items[2].red == 40);
    CHECK(isnan(d.views[0].items[2].green));
    CHECK(strcmp(d.views[0].items[5].name, "B") == 0);
    cJSON *ids = ha_view_entity_ids(&d.views[0]);
    CHECK(cJSON_GetArraySize(ids) == 7); /* switch.a only once. */
    cJSON_Delete(ids);
    ha_dashboard_clear(&d);
}

static void test_actions(void)
{
    ha_dashboard_t d = parse(
        "{\"views\":[{\"cards\":[{\"type\":\"button\",\"name\":\"N\",\"tap_action\":{"
        "\"action\":\"call-service\",\"service\":\"light.turn_on\",\"service_data\":{"
        "\"brightness\":5},\"confirmation\":true},\"hold_action\":{\"action\":\"url\"}},"
        "{\"type\":\"tile\",\"entity\":\"a.b\",\"tap_action\":{\"action\":"
        "\"perform-action\",\"perform_action\":\"broken\"},\"hold_action\":{"
        "\"action\":\"navigate\",\"navigation_path\":\"/x/y\"}}]}]}");
    const ha_item_t *items = d.views[0].items;
    CHECK(items[0].tap.type == HA_ACTION_PERFORM && items[0].tap.confirm);
    CHECK(cJSON_GetObjectItem(items[0].tap.data, "brightness")->valueint == 5);
    CHECK(items[0].hold.type == HA_ACTION_UNSUPPORTED && !items[0].hold.confirm);
    CHECK(items[1].tap.type == HA_ACTION_UNSUPPORTED);
    CHECK(items[1].hold.type == HA_ACTION_NAVIGATE);
    ha_dashboard_clear(&d);
}

static void test_strategies_and_empty(void)
{
    ha_dashboard_t d = parse("{\"strategy\":{\"type\":\"map\"}}");
    CHECK(d.count == 0);
    d = parse("{\"views\":\"broken\"}");
    CHECK(d.count == 0);
    d = parse("{\"views\":[{\"strategy\":{\"type\":\"area\"}},5]}");
    CHECK(d.count == 1 && d.views[0].has_strategy && d.views[0].count == 0);
    ha_dashboard_clear(&d);
}

static void test_limits(void)
{
    cJSON *config = cJSON_Parse("{\"views\":[{\"cards\":[]}]}");
    cJSON *view = cJSON_GetArrayItem(cJSON_GetObjectItem(config, "views"), 0);
    cJSON *cards = cJSON_GetObjectItem(view, "cards");
    for (int i = 0; i < 500; i++) {
        cJSON_AddItemToArray(cards, cJSON_Parse("{\"type\":\"tile\",\"entity\":\"a.b\"}"));
    }
    ha_dashboard_t d = {0};
    ha_dashboard_parse(&d, config);
    CHECK(d.views[0].count == HA_MAX_ITEMS_PER_VIEW && d.views[0].truncated);
    ha_dashboard_clear(&d);
    /* Deep nesting must neither crash nor loop. */
    cJSON *card = cJSON_Parse("{\"type\":\"tile\",\"entity\":\"a.b\"}");
    for (int i = 0; i < 200; i++) {
        cJSON *stack = cJSON_Parse("{\"type\":\"conditional\",\"conditions\":[]}");
        cJSON_AddItemToObject(stack, "card", card);
        card = stack;
    }
    cJSON_AddItemToArray(cards, card);
    ha_dashboard_parse(&d, config);
    ha_dashboard_clear(&d);
    cJSON_Delete(config);
}

static bool visible(const char *condition, const char *state)
{
    char text[600];
    snprintf(text, sizeof(text),
             "{\"views\":[{\"cards\":[{\"type\":\"tile\",\"entity\":\"a.b\","
             "\"visibility\":[%s]}]}]}",
             condition);
    ha_dashboard_t d = parse(text);
    snprintf(text, sizeof(text), "{\"a\":{\"s.x\":{\"s\":\"%s\"}}}", state);
    cJSON *event = cJSON_Parse(text);
    ha_entities_t entities = {0};
    ha_entities_apply(&entities, event);
    bool result = ha_item_visible(&d.views[0].items[0], &entities);
    ha_entities_clear(&entities);
    cJSON_Delete(event);
    ha_dashboard_clear(&d);
    return result;
}

#define STATE_ON "{\"condition\":\"state\",\"entity\":\"s.x\",\"state\":\"on\"}"
#define NUMERIC "{\"condition\":\"numeric_state\",\"entity\":\"s.x\",\"above\":5}"
#define SCREEN "{\"condition\":\"screen\",\"media_query\":\"x\"}"

static void test_visibility(void)
{
    CHECK(visible(STATE_ON, "on") && !visible(STATE_ON, "off"));
    CHECK(visible(NUMERIC, "6") && !visible(NUMERIC, "5"));
    CHECK(!visible(NUMERIC, "unknown"));
    CHECK(visible("{\"condition\":\"state\",\"entity\":\"s.x\",\"state\":[\"a\",\"b\"]}",
                  "b"));
    CHECK(!visible("{\"condition\":\"state\",\"entity\":\"s.x\",\"state_not\":\"a\"}",
                   "a"));
    CHECK(visible(SCREEN, "on")); /* Unknown on the device: show. */
    CHECK(visible("{\"condition\":\"not\",\"conditions\":[" SCREEN "]}", "on"));
    CHECK(!visible("{\"condition\":\"not\",\"conditions\":[" STATE_ON "]}", "on"));
    CHECK(visible("{\"condition\":\"or\",\"conditions\":[" STATE_ON "," NUMERIC "]}",
                  "7"));
    CHECK(!visible("{\"condition\":\"and\",\"conditions\":[" SCREEN "," STATE_ON "]}",
                   "off"));
}

/* --- Maintenance --- */

#define SERVICES                                                                    \
    "{\"homeassistant\":{\"check_config\":{},\"restart\":{}},\"backup\":"           \
    "{\"create_automatic\":{}},\"update\":{\"install\":{}},\"hassio\":"             \
    "{\"addon_restart\":{},\"host_shutdown\":{}}}"

static void open_maintenance(void)
{
    setup();
    log_in();
    answer("lovelace/config", OK(TWO_VIEWS));
    ha_maintenance_open(&s_client);
    tick(100);
    answer("auth/current_user", OK("{\"is_admin\":true}"));
    answer("config/entity_registry/list_for_display",
           OK("{\"entities\":[{\"ei\":\"update.a\"},{\"ei\":\"light.a\"}]}"));
    const cJSON *watch = sent("subscribe_entities");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(watch, "entity_ids")) == 1);
    answer("subscribe_entities",
           "\"type\":\"event\",\"event\":{\"a\":{\"update.a\":{\"s\":\"on\",\"a\":"
           "{\"supported_features\":1}}}}");
    answer("get_services", OK(SERVICES));
    answer("repairs/list_issues", OK("{\"issues\":[]}"));
    answer("system_log/list", OK("[]"));
    answer("supervisor/api", OK("{\"addons\":[{\"slug\":\"x\",\"name\":\"X\"}]}"));
    CHECK(s_client.maintenance->step == HA_LOAD_DONE);
    CHECK(ha_maintenance_update_count(&s_client) == 1);
}

static bool last_service_is(const char *service)
{
    const cJSON *call = sent("call_service");
    return call &&
           strcmp(cJSON_GetObjectItem(call, "service")->valuestring, service) == 0;
}

static void reconnect(void)
{
    tick(6000); /* The longest pause while a restart is expected. */
    log_in();
}

static void test_maintenance_restart(void)
{
    open_maintenance();
    const ha_maintenance_t *m = s_client.maintenance;
    CHECK(!ha_maintenance_run(&s_client, HA_JOB_REBOOT, NULL)); /* Not offered. */
    CHECK(ha_maintenance_run(&s_client, HA_JOB_RESTART, NULL));
    CHECK(m->phase == HA_PHASE_CHECKING && last_service_is("check_config"));
    CHECK(!ha_maintenance_run(&s_client, HA_JOB_CHECK, NULL)); /* One at a time. */
    answer("call_service", OK("null"));
    CHECK(m->phase == HA_PHASE_RUNNING && last_service_is("restart"));
    answer("call_service", OK("null"));
    CHECK(m->phase == HA_PHASE_STOPPING);
    ha_client_closed(&s_client);
    CHECK(m->phase == HA_PHASE_OFFLINE);
    for (int i = 0; i < 8; i++) { /* Still off: the pauses stay short. */
        int opened = s_fake.opened;
        tick(6000);
        CHECK(s_fake.opened == opened + 1);
        ha_client_closed(&s_client);
    }
    reconnect();
    CHECK(m->phase == HA_PHASE_STARTING);
    tick(10);
    answer("get_config", OK("{\"state\":\"STARTING\"}"));
    CHECK(m->phase == HA_PHASE_STARTING);
    ha_client_closed(&s_client); /* A proxy may close it once more. */
    CHECK(m->phase == HA_PHASE_OFFLINE);
    reconnect();
    tick(10);
    answer("get_config", OK("{\"state\":\"RUNNING\"}"));
    CHECK(m->phase == HA_PHASE_DONE && m->returned);
    teardown();
}

static void test_maintenance_failures(void)
{
    open_maintenance();
    const ha_maintenance_t *m = s_client.maintenance;
    /* Lost before the restart was requested. */
    CHECK(ha_maintenance_run(&s_client, HA_JOB_RESTART, NULL));
    ha_client_closed(&s_client);
    CHECK(m->phase == HA_PHASE_FAILED && !last_service_is("restart"));
    CHECK(!ha_maintenance_is_busy(&s_client));
    reconnect();
    CHECK(!last_service_is("restart")); /* Never repeated on its own. */

    CHECK(ha_maintenance_run(&s_client, HA_JOB_BACKUP, NULL));
    ha_client_closed(&s_client);
    CHECK(m->phase == HA_PHASE_FAILED && strstr(m->problem, "unknown"));
    reconnect();

    CHECK(ha_maintenance_run(&s_client, HA_JOB_BACKUP, NULL));
    answer("call_service", FAIL("unauthorized"));
    CHECK(m->phase == HA_PHASE_FAILED && strstr(m->problem, "Not allowed"));

    /* Accepted, but Home Assistant does not stop. */
    CHECK(ha_maintenance_run(&s_client, HA_JOB_RESTART, NULL));
    answer("call_service", OK("null"));
    answer("call_service", OK("null"));
    CHECK(m->phase == HA_PHASE_STOPPING);
    for (int i = 0; i < 31; i++) {
        tick(10000);
        receive("{\"id\":0,\"type\":\"pong\"}"); /* The connection is fine. */
    }
    CHECK(m->phase == HA_PHASE_FAILED);
    teardown();
}

static void test_maintenance_arguments(void)
{
    open_maintenance();
    const ha_maintenance_t *m = s_client.maintenance;
    CHECK(!ha_maintenance_run(&s_client, HA_JOB_UPDATE, "update.unknown"));
    CHECK(ha_maintenance_run(&s_client, HA_JOB_UPDATE, "update.a"));
    CHECK(!cJSON_HasObjectItem(sent("call_service"), "service_data")); /* No backup. */
    answer("call_service", OK("null"));
    CHECK(m->phase == HA_PHASE_DONE);
    /* The name before Home Assistant 2026. */
    CHECK(ha_maintenance_run(&s_client, HA_JOB_APP_RESTART, "x"));
    CHECK(last_service_is("addon_restart"));
    CHECK(cJSON_HasObjectItem(cJSON_GetObjectItem(sent("call_service"), "service_data"),
                              "addon"));
    answer("call_service", OK("null"));
    CHECK(ha_maintenance_run(&s_client, HA_JOB_SHUTDOWN, NULL));
    ha_client_closed(&s_client);
    CHECK(m->phase == HA_PHASE_DONE && !m->returned);
    teardown();
}

int main(void)
{
    test_maintenance_restart();
    test_maintenance_failures();
    test_maintenance_arguments();
    test_login_and_subscription();
    test_wrong_token_is_final();
    test_disabled_and_new_token();
    test_reconnect_with_backoff();
    test_ping();
    test_areas_replace_missing_config();
    test_starting_home_assistant();
    test_bad_messages();
    test_calls();
    test_history();
    test_card_mapping();
    test_actions();
    test_strategies_and_empty();
    test_limits();
    test_visibility();
    puts("all tests passed");
    return 0;
}
