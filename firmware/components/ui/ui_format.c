#include "ui_format.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ui_private.h"

typedef struct {
    const char *name;
    const char *utf8;
} icon_t;

static const icon_t s_icons[] = {
#include "icon_table.inc"
};

static int compare_icons(const void *name, const void *icon)
{
    return strcmp(name, ((const icon_t *)icon)->name);
}

const char *ui_icon(const char *name)
{
    const icon_t *icon = bsearch(name, s_icons, sizeof(s_icons) / sizeof(s_icons[0]),
                                 sizeof(s_icons[0]), compare_icons);
    return icon ? icon->utf8 : ui_icon("shape");
}

typedef struct {
    const char *key;
    const char *off;
    const char *on; /* NULL: the same icon. */
} choice_t;

static const char *choose(const choice_t *choices, size_t count, const char *key, bool on)
{
    for (size_t i = 0; key && i < count; i++) {
        if (strcmp(choices[i].key, key) == 0) {
            return on && choices[i].on ? choices[i].on : choices[i].off;
        }
    }
    return NULL;
}
#define CHOOSE(choices, key, on) \
    choose(choices, sizeof(choices) / sizeof(choices[0]), key, on)

const char *ui_entity_icon(const ha_entity_t *entity, const char *id)
{
    static const choice_t classes[] = {
        {"battery", "battery", NULL},
        {"carbon_dioxide", "molecule-co2", NULL},
        {"current", "current-ac", NULL},
        {"data_rate", "speedometer", NULL},
        {"door", "door-closed", "door-open"},
        {"duration", "timer-outline", NULL},
        {"energy", "lightning-bolt", NULL},
        {"garage", "garage", "garage-open"},
        {"garage_door", "garage", "garage-open"},
        {"humidity", "water-percent", NULL},
        {"illuminance", "brightness-6", NULL},
        {"moisture", "water", NULL},
        {"motion", "motion-sensor-off", "motion-sensor"},
        {"occupancy", "home-outline", "home"},
        {"power", "flash", NULL},
        {"presence", "home-outline", "home"},
        {"pressure", "gauge", NULL},
        {"problem", "check-circle", "alert-circle"},
        {"smoke", "smoke-detector", "alert"},
        {"temperature", "thermometer", NULL},
        {"timestamp", "clock-outline", NULL},
        {"voltage", "flash", NULL},
        {"window", "window-closed", "window-open"},
    };
    static const choice_t domains[] = {
        {"alarm_control_panel", "shield-home", NULL},
        {"automation", "robot", NULL},
        {"binary_sensor", "check-circle", "alert-circle"},
        {"button", "gesture-tap-button", NULL},
        {"camera", "video", NULL},
        {"climate", "thermostat", NULL},
        {"cover", "window-shutter", "window-shutter-open"},
        {"fan", "fan", NULL},
        {"input_boolean", "toggle-switch-off", "toggle-switch"},
        {"input_button", "gesture-tap-button", NULL},
        {"input_datetime", "calendar-clock", NULL},
        {"input_number", "numeric", NULL},
        {"light", "lightbulb", NULL},
        {"lock", "lock", "lock-open"},
        {"media_player", "speaker", NULL},
        {"person", "account", NULL},
        {"scene", "palette", NULL},
        {"script", "script-text", NULL},
        {"sensor", "eye", NULL},
        {"switch", "toggle-switch-off", "toggle-switch"},
        {"update", "download", NULL},
        {"vacuum", "robot-vacuum", NULL},
        {"water_heater", "water-boiler", NULL},
        {"weather", "weather-partly-cloudy", NULL},
    };
    const char *own = ha_entity_text(entity, "icon");
    if (own && strncmp(own, "mdi:", 4) == 0) {
        return own + 4;
    }
    bool on = ui_is_active(entity);
    const char *icon = CHOOSE(classes, ha_entity_text(entity, "device_class"), on);
    if (!icon && id) {
        char domain[32];
        snprintf(domain, sizeof(domain), "%.*s", (int)strcspn(id, "."), id);
        icon = CHOOSE(domains, domain, on);
    }
    return icon ? icon : "shape";
}

const char *ui_entity_name(const ha_entity_t *entity, const char *id)
{
    const char *name = ha_entity_text(entity, "friendly_name");
    return name ? name : id ? id : "";
}

bool ui_is_active(const ha_entity_t *entity)
{
    static const char *const inactive[] = {"off",         "closed",  "locked",
                                           "unavailable", "unknown", "idle",
                                           "standby",     "paused",  "docked",
                                           "not_home",    "disarmed"};
    if (!entity || ha_id_has_domain(entity->id, "sensor") ||
        ha_id_has_domain(entity->id, "input_datetime") ||
        ha_id_has_domain(entity->id, "scene") ||
        ha_id_has_domain(entity->id, "button")) {
        return false;
    }
    for (size_t i = 0; i < sizeof(inactive) / sizeof(inactive[0]); i++) {
        if (strcmp(entity->state, inactive[i]) == 0) {
            return false;
        }
    }
    return true;
}

void ui_number_text(double value, char *buffer, size_t size)
{
    int decimals = fabs(value) >= 100 ? 0 : fabs(value) >= 10 ? 1 : 2;
    snprintf(buffer, size, "%.*f", decimals, value);
    if (strchr(buffer, '.')) {
        size_t end = strlen(buffer);
        while (buffer[end - 1] == '0') {
            buffer[--end] = '\0';
        }
        if (buffer[end - 1] == '.') {
            buffer[end - 1] = '\0';
        }
    }
    if (strcmp(buffer, "-0") == 0) {
        snprintf(buffer, size, "0");
    }
    char *point = strchr(buffer, '.');
    if (point) {
        *point = ui_decimal_point();
    }
}

static const char *binary_text(const char *device_class, bool on)
{
    static const choice_t texts[] = {
        {"door", N_("Closed"), N_("Open")},       {"garage_door", N_("Closed"), N_("Open")},
        {"window", N_("Closed"), N_("Open")},     {"opening", N_("Closed"), N_("Open")},
        {"motion", N_("Clear"), N_("Detected")},  {"occupancy", N_("Clear"), N_("Detected")},
        {"smoke", N_("Clear"), N_("Detected")},   {"moisture", N_("Dry"), N_("Wet")},
        {"problem", N_("OK"), N_("Problem")},     {"connectivity", N_("Disconnected"), N_("Connected")},
        {"presence", N_("Away"), N_("Home")},     {"lock", N_("Locked"), N_("Unlocked")},
        {"battery", N_("Normal"), N_("Low")},     {"plug", N_("Unplugged"), N_("Plugged in")},
    };
    const char *text = CHOOSE(texts, device_class, on);
    return tr(text ? text : on ? "On" : "Off");
}

void ui_make_readable(char *text)
{
    for (char *c = text; *c; c++) {
        *c = *c == '_' ? ' ' : *c;
    }
    text[0] = (char)toupper((unsigned char)text[0]);
}

static void climate_text(const ha_entity_t *entity, char *buffer, size_t size)
{
    char current[16] = "?", target[16], high[16], mode[40];
    double low = ha_entity_number(entity, "target_temp_low", NAN);
    double top = ha_entity_number(entity, "target_temp_high", NAN);
    bool off = strcmp(entity->state, "off") == 0;
    double now = ha_entity_number(entity, "current_temperature", NAN);
    double wanted = ha_entity_number(entity, "temperature", NAN);
    if (!isnan(now)) {
        ui_number_text(now, current, sizeof(current));
    }
    if (!off && isnan(wanted) && !isnan(low) && !isnan(top)) {
        ui_number_text(low, target, sizeof(target));
        ui_number_text(top, high, sizeof(high));
        snprintf(buffer, size, "%s° / %s-%s°", current, target, high);
    } else if (off || isnan(wanted)) {
        const char *text = ui_translate_state(entity);
        snprintf(mode, sizeof(mode), "%s", text ? text : entity->state);
        if (!text) {
            ui_make_readable(mode);
        }
        snprintf(buffer, size, "%s° %s", current, mode);
    } else {
        ui_number_text(wanted, target, sizeof(target));
        snprintf(buffer, size, "%s° / %s°", current, target);
    }
}

/* Converts "2026-12-28T06:30:00+01:00" to local time. Returns false for other texts. */
static bool local_time_text(const char *iso, char *buffer, size_t size)
{
    int year, month, day, hour, minute, second = 0, used = 0;
    if (sscanf(iso, "%d-%d-%dT%d:%d:%d%n", &year, &month, &day, &hour, &minute, &second,
               &used) != 6) {
        return false;
    }
    const char *zone = iso + used + strcspn(iso + used, "+-Z");
    int zone_hour = 0, zone_minute = 0;
    if (*zone == '+' || *zone == '-') {
        sscanf(zone + 1, "%d:%d", &zone_hour, &zone_minute);
    }
    int offset = (zone_hour * 60 + zone_minute) * (*zone == '-' ? -60 : 60);
    /* Days since 1970 for the Gregorian calendar, with the year starting in March. */
    int y = month <= 2 ? year - 1 : year;
    int era_day = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int64_t days = 365LL * y + y / 4 - y / 100 + y / 400 + era_day - 719468;
    time_t utc = days * 86400 + hour * 3600 + minute * 60 + second - offset;
    struct tm local;
    localtime_r(&utc, &local);
    return strftime(buffer, size, "%d.%m. %H:%M", &local) > 0;
}

void ui_state_text(const ha_entity_t *entity, char *buffer, size_t size)
{
    if (!entity) {
        snprintf(buffer, size, "%s", tr("Not found"));
        return;
    }
    const char *state = entity->state;
    const char *device_class = ha_entity_text(entity, "device_class");
    const char *unit = ha_entity_text(entity, "unit_of_measurement");
    bool special = strcmp(state, "unavailable") == 0 || strcmp(state, "unknown") == 0;

    if (!special && ha_id_has_domain(entity->id, "climate")) {
        climate_text(entity, buffer, size);
        return;
    }
    double brightness = ha_entity_number(entity, "brightness", NAN);
    if (ha_id_has_domain(entity->id, "light") && strcmp(state, "on") == 0 &&
        !isnan(brightness)) {
        snprintf(buffer, size, "%d %%", (int)lround(brightness * 100 / 255));
        return;
    }
    if (ha_id_has_domain(entity->id, "scene") || ha_id_has_domain(entity->id, "button") ||
        ha_id_has_domain(entity->id, "input_button")) {
        snprintf(buffer, size, "%s", strcmp(state, "unavailable") ? tr("Press") : tr("Unavailable"));
        return;
    }
    if (special) {
        snprintf(buffer, size, "%s",
                 state[3] == 'v' ? tr("Unavailable") : tr("Unknown"));
        return;
    }
    const char *translated =
        ha_id_has_domain(entity->id, "sensor") ? NULL : ui_translate_state(entity);
    if (translated) {
        snprintf(buffer, size, "%s", translated);
        return;
    }
    if (strcmp(state, "on") == 0 || strcmp(state, "off") == 0) {
        snprintf(buffer, size, "%s",
                 binary_text(ha_id_has_domain(entity->id, "binary_sensor") ? device_class
                                                                           : NULL,
                             state[1] == 'n'));
        return;
    }
    /* "07:30:00" and "2026-12-28 07:30:00" without seconds. */
    if (ha_id_has_domain(entity->id, "input_datetime") && strlen(state) >= 8 &&
        state[strlen(state) - 3] == ':') {
        snprintf(buffer, size, "%.*s", (int)strlen(state) - 3, state);
        return;
    }
    if (device_class && strcmp(device_class, "timestamp") == 0 &&
        local_time_text(state, buffer, size)) {
        return;
    }
    char *end;
    double value = strtod(state, &end);
    if (end != state && *end == '\0') {
        char number[24];
        ui_number_text(value, number, sizeof(number));
        snprintf(buffer, size, "%s%s%s", number, unit ? " " : "", unit ? unit : "");
        return;
    }
    snprintf(buffer, size, "%s", state);
    /* States such as "not_home" are identifiers, free text of sensors is not. */
    if (!ha_id_has_domain(entity->id, "sensor")) {
        ui_make_readable(buffer);
    }
}
