/* Page of one entity: state, controls and history. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ui_format.h"
#include "ui_private.h"

#define MAX_CONTROLS 6
#define TICK_MS 100
#define SEND_AFTER_MS 500 /* Pause after the last change before it is sent. */
#define SETTLE_MS 3000    /* Time for Home Assistant to report the new value. */
#define SIDE_WIDTH 48     /* Touch areas for minus and plus. */
#define ROW_HEIGHT 40
#define CHART_HEIGHT 104
#define BAR_STEPS 1000
#define DEFAULT_HOURS 24
#define DAY_S 86400

typedef enum {
    CONTROL_BRIGHTNESS,
    CONTROL_COLOR_TEMP,
    CONTROL_TEMPERATURE,
    CONTROL_LOW,
    CONTROL_HIGH,
    CONTROL_POSITION,
    CONTROL_VOLUME,
    CONTROL_SPEED,
    CONTROL_NUMBER,
    CONTROL_DATE,
    CONTROL_HOUR,
    CONTROL_MINUTE,
    CONTROL_COUNT,
} kind_t;

typedef struct {
    kind_t kind;
    double value; /* NAN: unknown. */
    double min, max, step;
    lv_obj_t *label, *bar;
    bool unsent;
    bool settling; /* Sent, but maybe not reported back yet. */
    uint32_t changed_at;
} control_t;

static const struct {
    const char *label, *unit;
    bool bar; /* A touch in the middle sets the value by its position. */
} s_kinds[CONTROL_COUNT] = {
    [CONTROL_BRIGHTNESS] = {N_("Brightness"), " %", true},
    [CONTROL_COLOR_TEMP] = {N_("White"), " K", true},
    [CONTROL_TEMPERATURE] = {N_("Target"), "°", false},
    [CONTROL_LOW] = {N_("Heat to"), "°", false},
    [CONTROL_HIGH] = {N_("Cool to"), "°", false},
    [CONTROL_POSITION] = {N_("Position"), " %", true},
    [CONTROL_VOLUME] = {N_("Volume"), " %", true},
    [CONTROL_SPEED] = {N_("Speed"), " %", true},
    [CONTROL_NUMBER] = {N_("Value"), "", false},
    [CONTROL_DATE] = {N_("Date"), "", false},
    [CONTROL_HOUR] = {N_("Hour"), "", false},
    [CONTROL_MINUTE] = {N_("Minute"), "", false},
};

typedef struct {
    const char *domain;
    unsigned feature; /* Bit in supported_features. */
    const char *icon;
    const char *service;
} button_t;

static const button_t s_buttons[] = {
    {"cover", 1, "window-shutter-open", "cover.open_cover"},
    {"cover", 8, "stop", "cover.stop_cover"},
    {"cover", 2, "window-shutter", "cover.close_cover"},
    {"media_player", 16, "skip-previous", "media_player.media_previous_track"},
    {"media_player", 1 | 16384, "play-pause", "media_player.media_play_pause"},
    {"media_player", 32, "skip-next", "media_player.media_next_track"},
};

/* Entities with a list of options. */
typedef struct {
    const char *domain;
    const char *options; /* Attribute with the list. */
    const char *current; /* Attribute, NULL: the state. */
    const char *label;
    const char *service;
    const char *field;
} choice_t;

static const choice_t s_choices[] = {
    {"climate", "hvac_modes", NULL, N_("Mode"), "climate.set_hvac_mode", "hvac_mode"},
    {"climate", "preset_modes", "preset_mode", N_("Preset"), "climate.set_preset_mode",
     "preset_mode"},
    {"input_select", "options", NULL, N_("Option"), "input_select.select_option", "option"},
    {"select", "options", NULL, N_("Option"), "select.select_option", "option"},
    {"media_player", "source_list", "source", N_("Source"), "media_player.select_source",
     "source"},
};
#define CHOICE_COUNT (sizeof(s_choices) / sizeof(s_choices[0]))

static const struct {
    uint32_t rgb;
    int hue, saturation;
} s_colors[] = {
    {0xFFFFFF, 0, 0},     {0xFF3030, 0, 100},   {0xFF9020, 30, 100}, {0xFFE030, 52, 100},
    {0x30D040, 120, 100}, {0x20D0E0, 185, 100}, {0x4060FF, 235, 100}, {0xE050E0, 300, 80},
};
#define COLOR_COUNT (sizeof(s_colors) / sizeof(s_colors[0]))

static ha_client_t *s_client;

static struct {
    char *entity, *name;
    lv_obj_t *page, *value, *icon;
    lv_obj_t *choice_labels[CHOICE_COUNT];
    control_t controls[MAX_CONTROLS];
    size_t control_count;
    control_t *typed; /* Control whose value is being typed. */
    lv_timer_t *timer;
} s_details;

/* Page with the lines of a graph card. */
static struct {
    lv_obj_t *chart;
    lv_obj_t *values[HA_HISTORY_LINES];
} s_graph;

static const ha_entity_t *current_entity(void)
{
    return ha_entities_find(&s_client->entities, s_details.entity);
}

static bool is(const char *domain)
{
    return ha_id_has_domain(s_details.entity, domain);
}

static const cJSON *attribute(const ha_entity_t *entity, const char *name)
{
    return entity ? cJSON_GetObjectItemCaseSensitive(entity->attributes, name) : NULL;
}

/* --- Reading values --- */

/* Days since 1970 and back, for the Gregorian calendar. */
static int64_t days_from_date(int year, int month, int day)
{
    year -= month <= 2;
    int day_of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    return 365LL * year + year / 4 - year / 100 + year / 400 + day_of_year - 719468;
}

static struct tm date_from_days(double days)
{
    time_t seconds = (time_t)(days * DAY_S);
    struct tm date;
    gmtime_r(&seconds, &date);
    return date;
}

static bool has_color_mode(const ha_entity_t *entity, const char *const *modes, size_t count)
{
    const cJSON *mode;
    cJSON_ArrayForEach(mode, attribute(entity, "supported_color_modes")) {
        for (size_t i = 0; cJSON_IsString(mode) && i < count; i++) {
            if (strcmp(mode->valuestring, modes[i]) == 0) {
                return true;
            }
        }
    }
    return false;
}

static bool has_color(const ha_entity_t *entity)
{
    static const char *const modes[] = {"hs", "rgb", "xy", "rgbw", "rgbww"};
    return has_color_mode(entity, modes, 5);
}

static bool read_light(control_t *control, const ha_entity_t *entity)
{
    static const char *const dimmable[] = {"brightness", "white", "color_temp"};
    static const char *const white[] = {"color_temp"};
    if (control->kind == CONTROL_BRIGHTNESS) {
        double brightness = ha_entity_number(entity, "brightness", 0);
        control->max = 100;
        control->step = 5;
        control->value = brightness > 0 ? fmax(1, round(brightness * 100 / 255)) : 0;
        return has_color_mode(entity, dimmable, 3) || has_color(entity);
    }
    control->min = ha_entity_number(entity, "min_color_temp_kelvin", 2000);
    control->max = ha_entity_number(entity, "max_color_temp_kelvin", 6500);
    control->step = 100;
    control->value = ha_entity_number(entity, "color_temp_kelvin", NAN);
    return has_color_mode(entity, white, 1);
}

static bool read_climate(control_t *control, const ha_entity_t *entity)
{
    static const char *const names[] = {"temperature", "target_temp_low",
                                        "target_temp_high"};
    control->min = ha_entity_number(entity, "min_temp", 7);
    control->max = ha_entity_number(entity, "max_temp", 35);
    control->step = ha_entity_number(entity, "target_temp_step", 0.5);
    control->value = ha_entity_number(entity, names[control->kind - CONTROL_TEMPERATURE],
                                      NAN);
    bool range = !isnan(ha_entity_number(entity, "target_temp_low", NAN));
    return control->kind == CONTROL_TEMPERATURE ? !range && attribute(entity, "temperature")
                                                : range;
}

static bool read_datetime(control_t *control, const ha_entity_t *entity)
{
    bool has_date = cJSON_IsTrue(attribute(entity, "has_date"));
    bool has_time = cJSON_IsTrue(attribute(entity, "has_time"));
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
    const char *text = entity->state;
    bool known = !has_date || sscanf(text, "%d-%d-%d", &year, &month, &day) == 3;
    const char *clock = has_date ? strchr(text, ' ') : text;
    known = known && (!has_time || (clock && sscanf(clock, "%d:%d", &hour, &minute) == 2));
    control->step = 1;
    switch (control->kind) {
    case CONTROL_DATE:
        control->max = (double)days_from_date(2099, 12, 31);
        control->value = known ? (double)days_from_date(year, month, day)
                               : (double)(time(NULL) / DAY_S);
        return has_date;
    case CONTROL_HOUR:
        control->max = 23;
        control->value = known ? hour : 0;
        return has_time;
    default:
        control->max = 59;
        control->step = 5;
        control->value = known ? minute : 0;
        return has_time;
    }
}

/* Fills in range and value. Returns false if the entity does not have this control. */
static bool read_control(control_t *control, const ha_entity_t *entity)
{
    unsigned features = (unsigned)ha_entity_number(entity, "supported_features", 0);
    control->min = 0;
    control->max = 100;
    control->step = 5;
    switch (control->kind) {
    case CONTROL_BRIGHTNESS:
    case CONTROL_COLOR_TEMP:
        return is("light") && read_light(control, entity);
    case CONTROL_TEMPERATURE:
    case CONTROL_LOW:
    case CONTROL_HIGH:
        return is("climate") && read_climate(control, entity);
    case CONTROL_POSITION:
        control->value = ha_entity_number(entity, "current_position", NAN);
        return is("cover") && (features & 4);
    case CONTROL_VOLUME:
        control->value = round(ha_entity_number(entity, "volume_level", NAN) * 100);
        return is("media_player") && (features & 4);
    case CONTROL_SPEED:
        control->value = ha_entity_number(entity, "percentage", 0);
        control->step = fmax(1, ha_entity_number(entity, "percentage_step", 5));
        return is("fan") && (features & 1);
    case CONTROL_NUMBER: {
        char *end;
        control->value = strtod(entity->state, &end);
        control->value = end == entity->state ? NAN : control->value;
        control->min = ha_entity_number(entity, "min", 0);
        control->max = ha_entity_number(entity, "max", 100);
        control->step = ha_entity_number(entity, "step", 1);
        return is("input_number") || is("number");
    }
    case CONTROL_DATE:
    case CONTROL_HOUR:
    case CONTROL_MINUTE:
        return is("input_datetime") && read_datetime(control, entity);
    case CONTROL_COUNT:
        break;
    }
    return false;
}

/* --- Sending values --- */

static control_t *find_control(kind_t kind)
{
    for (size_t i = 0; i < s_details.control_count; i++) {
        if (s_details.controls[i].kind == kind) {
            return &s_details.controls[i];
        }
    }
    return NULL;
}

static void mark_sent(control_t *control)
{
    control->unsent = false;
    control->settling = true;
    control->changed_at = lv_tick_get();
}

/* The parts of a group are one value for Home Assistant and must be sent together. */
static void mark_group_sent(kind_t first, kind_t last)
{
    for (kind_t kind = first; kind <= last; kind++) {
        control_t *control = find_control(kind);
        if (control) {
            mark_sent(control);
        }
    }
}

static void send_datetime(void)
{
    const control_t *date = find_control(CONTROL_DATE);
    const control_t *hour = find_control(CONTROL_HOUR);
    const control_t *minute = find_control(CONTROL_MINUTE);
    char day[16] = "", clock[16] = "", text[40];
    if (date) {
        struct tm value = date_from_days(date->value);
        strftime(day, sizeof(day), "%Y-%m-%d", &value);
    }
    if (hour && minute) {
        snprintf(clock, sizeof(clock), "%02d:%02d:00", (int)hour->value,
                 (int)minute->value);
    }
    snprintf(text, sizeof(text), "%s%s%s", day, day[0] && clock[0] ? " " : "", clock);
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data,
                            !day[0]     ? "time"
                            : !clock[0] ? "date"
                                        : "datetime",
                            text);
    ha_client_call_entity(s_client, "input_datetime.set_datetime", s_details.entity, data);
    mark_group_sent(CONTROL_DATE, CONTROL_MINUTE);
}

static void send_range(void)
{
    const control_t *low = find_control(CONTROL_LOW), *high = find_control(CONTROL_HIGH);
    cJSON *data = cJSON_CreateObject();
    if (low && high) {
        cJSON_AddNumberToObject(data, "target_temp_low", low->value);
        cJSON_AddNumberToObject(data, "target_temp_high", high->value);
    }
    ha_client_call_entity(s_client, "climate.set_temperature", s_details.entity, data);
    mark_group_sent(CONTROL_LOW, CONTROL_HIGH);
}

static void send_control(control_t *control)
{
    static const struct {
        const char *service, *field;
    } calls[CONTROL_COUNT] = {
        [CONTROL_BRIGHTNESS] = {"light.turn_on", "brightness_pct"},
        [CONTROL_COLOR_TEMP] = {"light.turn_on", "color_temp_kelvin"},
        [CONTROL_TEMPERATURE] = {"climate.set_temperature", "temperature"},
        [CONTROL_POSITION] = {"cover.set_cover_position", "position"},
        [CONTROL_VOLUME] = {"media_player.volume_set", "volume_level"},
        [CONTROL_SPEED] = {"fan.set_percentage", "percentage"},
        [CONTROL_NUMBER] = {"input_number.set_value", "value"},
    };
    const char *service = calls[control->kind].service;
    if (!service) {
        if (control->kind == CONTROL_LOW || control->kind == CONTROL_HIGH) {
            send_range();
        } else {
            send_datetime();
        }
        return;
    }
    if (control->kind == CONTROL_NUMBER && is("number")) {
        service = "number.set_value";
    }
    bool volume = control->kind == CONTROL_VOLUME;
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, calls[control->kind].field,
                            volume ? control->value / 100 : control->value);
    ha_client_call_entity(s_client, service, s_details.entity, data);
    mark_sent(control);
}

static void send_waiting(uint32_t after_ms)
{
    for (size_t i = 0; i < s_details.control_count; i++) {
        control_t *control = &s_details.controls[i];
        if (control->unsent && lv_tick_elaps(control->changed_at) >= after_ms) {
            send_control(control);
        }
    }
}

/* --- Controls --- */

static void value_text(const control_t *control, char *buffer, size_t size)
{
    if (isnan(control->value)) {
        snprintf(buffer, size, "-");
    } else if (control->kind == CONTROL_DATE) {
        struct tm date = date_from_days(control->value);
        static const char *const days[] = {N_("Sun"), N_("Mon"), N_("Tue"), N_("Wed"),
                                           N_("Thu"), N_("Fri"), N_("Sat")};
        snprintf(buffer, size, "%s %02d.%02d.%d", tr(days[date.tm_wday]), date.tm_mday,
                 date.tm_mon + 1, date.tm_year + 1900);
    } else if (control->kind == CONTROL_HOUR || control->kind == CONTROL_MINUTE) {
        snprintf(buffer, size, "%02d", (int)control->value);
    } else if (control->kind == CONTROL_COLOR_TEMP) {
        snprintf(buffer, size, "%d", (int)control->value);
    } else {
        ui_number_text(control->value, buffer, size);
    }
}

static void show_control(control_t *control)
{
    char text[32];
    value_text(control, text, sizeof(text));
    const char *unit = s_kinds[control->kind].unit;
    if (control->kind == CONTROL_NUMBER) {
        const char *own = ha_entity_text(current_entity(), "unit_of_measurement");
        lv_label_set_text_fmt(control->label, "%s: %s %s", tr(s_kinds[control->kind].label),
                              text, own ? own : "");
    } else {
        lv_label_set_text_fmt(control->label, "%s: %s%s", tr(s_kinds[control->kind].label),
                              text, isnan(control->value) ? "" : unit);
    }
    if (control->bar) {
        double part = (control->value - control->min) / (control->max - control->min);
        lv_bar_set_value(control->bar, isnan(part) ? 0 : (int32_t)(part * BAR_STEPS),
                         LV_ANIM_OFF);
    }
}

static void set_value(control_t *control, double value)
{
    if (value < control->min) {
        value = control->min;
    }
    control->value = value > control->max ? control->max : value;
    control->unsent = true;
    control->changed_at = lv_tick_get();
    show_control(control);
}

static void step_value(control_t *control, int direction)
{
    double value = control->value;
    if (isnan(value)) {
        set_value(control, control->min + round((control->max - control->min) / 2 /
                                                control->step) *
                                              control->step);
        return;
    }
    /* Go to the next multiple of the step. */
    double steps = (value - control->min) / control->step;
    steps = direction > 0 ? floor(steps + 1e-6) + 1 : ceil(steps - 1e-6) - 1;
    value = control->min + steps * control->step;
    if (control->kind == CONTROL_HOUR || control->kind == CONTROL_MINUTE) {
        /* Clocks have no end. */
        value = value > control->max   ? control->min
                : value < control->min ? control->min + floor((control->max - control->min) /
                                                              control->step) *
                                                            control->step
                                       : value;
    }
    set_value(control, value);
}

static const char *accept_value(const char *text)
{
    control_t *control = s_details.typed;
    int a, b, c, used = 0;
    size_t length = strlen(text);
    if (!s_details.page || !control) {
        return NULL;
    }
    if (control->kind == CONTROL_HOUR || control->kind == CONTROL_MINUTE) {
        control_t *hour = find_control(CONTROL_HOUR), *minute = find_control(CONTROL_MINUTE);
        if (sscanf(text, "%2d:%2d%n", &a, &b, &used) != 2 || (size_t)used != length ||
            a < 0 || a > 23 || b < 0 || b > 59) {
            return tr("Must look like 06:30");
        }
        if (hour && minute) {
            set_value(hour, a);
            set_value(minute, b);
        }
        return NULL;
    }
    if (control->kind == CONTROL_DATE) {
        if (sscanf(text, "%2d.%2d.%4d%n", &a, &b, &c, &used) != 3 ||
            (size_t)used != length || a < 1 || a > 31 || b < 1 || b > 12 || c < 1970) {
            return tr("Must look like 31.12.2026");
        }
        double days = (double)days_from_date(c, b, a);
        if (date_from_days(days).tm_mday != a) {
            return tr("This day does not exist");
        }
        set_value(control, days);
        return NULL;
    }
    char number[16], *end;
    snprintf(number, sizeof(number), "%s", text);
    char *comma = strchr(number, ',');
    if (comma) {
        *comma = '.';
    }
    double value = strtod(number, &end);
    if (end == number || *end || !(value >= control->min && value <= control->max)) {
        static char error[64];
        char min[16], max[16];
        ui_number_text(control->min, min, sizeof(min));
        ui_number_text(control->max, max, sizeof(max));
        snprintf(error, sizeof(error), tr("Must be a number from %s to %s"), min, max);
        return error;
    }
    set_value(control, value);
    return NULL;
}

static void after_typing(void)
{
}

static void type_value(control_t *control)
{
    char title[64];
    const char *hint = tr("Type a number");
    if (control->kind == CONTROL_HOUR || control->kind == CONTROL_MINUTE) {
        hint = tr("Hours and minutes, for example 06:30");
    } else if (control->kind == CONTROL_DATE) {
        hint = tr("Day, month and year, for example 31.12.2026");
    }
    s_details.typed = control;
    snprintf(title, sizeof(title), "%.60s", s_details.name);
    ui_open_text(title, hint, "", 12, accept_value, after_typing);
}

static void on_control(lv_event_t *event)
{
    control_t *control = lv_event_get_user_data(event);
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_KEY) {
        const uint32_t *key = lv_event_get_param(event);
        step_value(control, *key == LV_KEY_RIGHT ? 1 : -1);
        return;
    }
    lv_indev_t *touch = lv_indev_active();
    if (!touch) {
        if (code == LV_EVENT_SHORT_CLICKED) {
            type_value(control);
        }
        return;
    }
    lv_point_t point;
    lv_area_t area;
    lv_indev_get_point(touch, &point);
    lv_obj_get_coords(lv_event_get_target_obj(event), &area);
    if (point.x < area.x1 + SIDE_WIDTH) {
        step_value(control, -1);
    } else if (point.x > area.x2 - SIDE_WIDTH) {
        step_value(control, 1);
    } else if (code == LV_EVENT_SHORT_CLICKED && control->bar) {
        double part = (double)(point.x - area.x1 - SIDE_WIDTH) /
                      (lv_area_get_width(&area) - 2 * SIDE_WIDTH);
        double steps = round(part * (control->max - control->min) / control->step);
        set_value(control, control->min + steps * control->step);
    } else if (code == LV_EVENT_SHORT_CLICKED) {
        type_value(control);
    }
}

static lv_obj_t *add_control(lv_obj_t *page, control_t *control)
{
    lv_obj_t *row = ui_target(page, FULL_WIDTH, ROW_HEIGHT, on_control, control);
    lv_obj_add_event_cb(row, on_control, LV_EVENT_KEY, control);
    lv_obj_add_event_cb(row, on_control, LV_EVENT_LONG_PRESSED_REPEAT, control);
    ui_make_adjustable(row);
    lv_obj_t *minus = ui_label(row, &font_text_20, COLOR_FOCUS);
    lv_label_set_text(minus, "-");
    lv_obj_align(minus, LV_ALIGN_LEFT_MID, 20, 0);
    lv_obj_t *plus = ui_label(row, &font_text_20, COLOR_FOCUS);
    lv_label_set_text(plus, "+");
    lv_obj_align(plus, LV_ALIGN_RIGHT_MID, -18, 0);
    control->label = ui_label(row, &font_text_14, COLOR_TEXT);
    lv_obj_align(control->label, LV_ALIGN_CENTER, 0, s_kinds[control->kind].bar ? -5 : 0);
    if (s_kinds[control->kind].bar) {
        lv_obj_t *bar = lv_bar_create(row);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, FULL_WIDTH - 2 * SIDE_WIDTH, 5);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -5);
        lv_obj_set_clickable(bar, false);
        lv_obj_set_style_radius(bar, 2, LV_PART_MAIN);
        lv_obj_set_style_radius(bar, 2, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(bar, COLOR_PRESSED, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, COLOR_ACTIVE, LV_PART_INDICATOR);
        lv_bar_set_range(bar, 0, BAR_STEPS);
        control->bar = bar;
    }
    show_control(control);
    return row;
}

/* --- Buttons, colours and options --- */

static void on_button(lv_event_t *event)
{
    const button_t *button = lv_event_get_user_data(event);
    if (!ui_is_hold(event)) {
        ha_client_call_entity(s_client, button->service, s_details.entity, NULL);
    }
}

static lv_obj_t *add_buttons(lv_obj_t *page, const ha_entity_t *entity)
{
    unsigned features = (unsigned)ha_entity_number(entity, "supported_features", 0);
    lv_obj_t *first = NULL;
    for (size_t i = 0; i < sizeof(s_buttons) / sizeof(s_buttons[0]); i++) {
        const button_t *button = &s_buttons[i];
        if (is(button->domain) && (features & button->feature)) {
            lv_obj_t *target = ui_target(page, (FULL_WIDTH - 2 * GAP) / 3, ROW_HEIGHT,
                                         on_button, (void *)button);
            lv_obj_t *icon = ui_label(target, &font_icon_24, COLOR_TEXT);
            lv_label_set_text(icon, ui_icon(button->icon));
            lv_obj_center(icon);
            first = first ? first : target;
        }
    }
    return first;
}

static void on_color(lv_event_t *event)
{
    size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    if (!ui_is_hold(event)) {
        const double color[] = {s_colors[index].hue, s_colors[index].saturation};
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "hs_color", cJSON_CreateDoubleArray(color, 2));
        ha_client_call_entity(s_client, "light.turn_on", s_details.entity, data);
    }
}

static void add_colors(lv_obj_t *page)
{
    int32_t width = (FULL_WIDTH - ((int32_t)COLOR_COUNT - 1) * GAP) / (int32_t)COLOR_COUNT;
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        lv_obj_t *swatch = ui_target(page, width, 30, on_color, (void *)(uintptr_t)i);
        lv_obj_set_style_bg_color(swatch, lv_color_hex(s_colors[i].rgb), 0);
        lv_obj_set_style_outline_pad(swatch, 1, LV_STATE_FOCUS_KEY);
        if (i == 0) {
            lv_obj_set_flex_in_new_track(swatch, true);
        }
    }
}

static const choice_t *s_open_choice;

static const char *current_option(const choice_t *choice, const ha_entity_t *entity)
{
    const char *text = choice->current ? ha_entity_text(entity, choice->current)
                       : entity       ? entity->state
                                      : NULL;
    return text ? text : "-";
}

/* Modes of climate devices are identifiers, the other options are free text. */
static void option_text(const choice_t *choice, const char *option, char *buffer,
                        size_t size)
{
    if (strcmp(choice->domain, "climate") != 0) {
        snprintf(buffer, size, "%s", option);
        return;
    }
    const char *text = ui_translate_value(
        "climate.", choice->current ? "state_attributes.preset_mode.state" : "state", option);
    snprintf(buffer, size, "%s", text ? text : option);
    if (!text) {
        ui_make_readable(buffer);
    }
}

static void on_option(lv_event_t *event)
{
    int index = (int)(uintptr_t)lv_event_get_user_data(event);
    const cJSON *option =
        cJSON_GetArrayItem(attribute(current_entity(), s_open_choice->options), index);
    if (ui_is_hold(event) || !cJSON_IsString(option)) {
        return;
    }
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, s_open_choice->field, option->valuestring);
    ha_client_call_entity(s_client, s_open_choice->service, s_details.entity, data);
    ui_pop_page();
}

static void on_choice(lv_event_t *event)
{
    if (ui_is_hold(event)) {
        return;
    }
    const ha_entity_t *entity = current_entity();
    const choice_t *choice = lv_event_get_user_data(event);
    lv_obj_t *page = ui_push_page(NULL);
    if (!page) {
        return;
    }
    s_open_choice = choice;
    ui_add_heading(page, tr(choice->label));
    const cJSON *option;
    lv_obj_t *focus = NULL;
    uintptr_t index = 0;
    cJSON_ArrayForEach(option, attribute(entity, choice->options)) {
        const char *text = cJSON_IsString(option) ? option->valuestring : "?";
        bool selected = strcmp(text, current_option(choice, entity)) == 0;
        char shown[64];
        option_text(choice, text, shown, sizeof(shown));
        lv_obj_t *row = ui_add_row(page, selected ? "check" : "chevron-right", shown,
                                   on_option, (void *)index++);
        focus = selected || !focus ? row : focus;
    }
    ui_set_focus(focus);
}

static void update_choices(const ha_entity_t *entity)
{
    for (size_t i = 0; i < CHOICE_COUNT; i++) {
        if (s_details.choice_labels[i]) {
            char shown[64];
            option_text(&s_choices[i], current_option(&s_choices[i], entity), shown,
                        sizeof(shown));
            lv_label_set_text_fmt(s_details.choice_labels[i], "%s: %s", tr(s_choices[i].label),
                                  shown);
        }
    }
}

static lv_obj_t *add_choices(lv_obj_t *page, const ha_entity_t *entity)
{
    lv_obj_t *first = NULL;
    for (size_t i = 0; i < CHOICE_COUNT; i++) {
        s_details.choice_labels[i] = NULL;
        if (is(s_choices[i].domain) &&
            cJSON_GetArraySize(attribute(entity, s_choices[i].options)) > 0) {
            lv_obj_t *row =
                ui_add_row(page, "menu", "", on_choice, (void *)&s_choices[i]);
            s_details.choice_labels[i] = lv_obj_get_child(row, 1);
            first = first ? first : row;
        }
    }
    update_choices(entity);
    return first;
}

/* --- Graph --- */

static void on_graph_closed(void)
{
    memset(&s_graph, 0, sizeof(s_graph));
}

static lv_obj_t *add_graph(lv_obj_t *page, char *const *ids, size_t count, unsigned hours)
{
    hours = hours ? hours : DEFAULT_HOURS;
    lv_obj_t *chart = ui_add_chart(page, ids, count, hours, false);
    if (chart) {
        lv_obj_set_size(chart, FULL_WIDTH, CHART_HEIGHT);
        lv_obj_t *range = ui_label(page, &font_text_12, COLOR_DIM);
        lv_obj_set_width(range, FULL_WIDTH);
        lv_label_set_text_fmt(range, hours == 1 ? tr("Last hour") : tr("Last %u hours"), hours);
    }
    return chart;
}

static void on_back(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_pop_page();
    }
}

static void update_legend(void)
{
    for (size_t i = 0; i < HA_HISTORY_LINES && s_graph.values[i]; i++) {
        const char *id = ui_chart_id(s_graph.chart, i);
        const ha_entity_t *entity = ha_entities_find(&s_client->entities, id);
        char text[64];
        ui_state_text(entity, text, sizeof(text));
        lv_label_set_text_fmt(s_graph.values[i], "%s: %s", ui_entity_name(entity, id),
                              text);
    }
}

void ui_show_graph(char *const *ids, size_t count, unsigned hours)
{
    lv_obj_t *page = count > 0 ? ui_push_page(on_graph_closed) : NULL;
    if (!page) {
        return;
    }
    s_graph.chart = add_graph(page, ids, count, hours);
    for (size_t i = 0; ui_chart_id(s_graph.chart, i); i++) {
        s_graph.values[i] = ui_label(page, &font_text_14, ui_chart_color(i));
        lv_label_set_long_mode(s_graph.values[i], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(s_graph.values[i], FULL_WIDTH,
                        lv_font_get_line_height(&font_text_14));
    }
    update_legend();
    ui_set_focus(ui_add_row(page, "arrow-left", tr("Back"), on_back, NULL));
    lv_obj_scroll_to_y(page, 0, LV_ANIM_OFF);
}

/* --- Page --- */

static void on_toggle(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_run_toggle(s_details.entity, s_details.name);
    }
}

static bool can_toggle(const ha_entity_t *entity, bool has_buttons)
{
    unsigned features = (unsigned)ha_entity_number(entity, "supported_features", 0);
    bool on_off = is("media_player") && (features & (128 | 256));
    return ha_can_toggle(s_details.entity) && (!has_buttons || on_off);
}

static const char *toggle_text(void)
{
    return is("scene") || is("script") || is("button") || is("input_button") ? tr("Run")
                                                                             : tr("Toggle");
}

static void on_closed(void)
{
    send_waiting(0); /* Do not lose the last change. */
    lv_timer_delete(s_details.timer);
    s_details.timer = NULL;
    s_details.page = NULL;
    s_details.control_count = 0;
}

static void tick(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    send_waiting(SEND_AFTER_MS);
    for (size_t i = 0; i < s_details.control_count; i++) {
        control_t *control = &s_details.controls[i];
        if (control->settling && lv_tick_elaps(control->changed_at) >= SETTLE_MS) {
            control->settling = false;
            ui_details_update(); /* The value may have been refused. */
        }
    }
}

void ui_details_update(void)
{
    update_legend();
    if (!s_details.page) {
        return;
    }
    char text[96];
    const ha_entity_t *entity = current_entity();
    ui_state_text(entity, text, sizeof(text));
    lv_label_set_text(s_details.value, text);
    lv_label_set_text(s_details.icon,
                      ui_icon(ui_entity_icon(entity, s_details.entity)));
    lv_obj_set_style_text_color(s_details.icon,
                                ui_is_active(entity) ? COLOR_ACTIVE : COLOR_DIM, 0);
    update_choices(entity);
    for (size_t i = 0; entity && i < s_details.control_count; i++) {
        control_t *control = &s_details.controls[i];
        if (!control->unsent && !control->settling) {
            read_control(control, entity);
            show_control(control);
        }
    }
}

static lv_obj_t *add_controls(lv_obj_t *page, const ha_entity_t *entity)
{
    lv_obj_t *first = NULL;
    memset(s_details.controls, 0, sizeof(s_details.controls));
    for (kind_t kind = 0; kind < CONTROL_COUNT && s_details.control_count < MAX_CONTROLS;
         kind++) {
        control_t *control = &s_details.controls[s_details.control_count];
        control->kind = kind;
        if (read_control(control, entity)) {
            s_details.control_count++;
            lv_obj_t *row = add_control(page, control);
            first = first ? first : row;
        }
    }
    return first;
}

static bool is_measurement(const ha_entity_t *entity)
{
    return is("sensor") && ha_entity_text(entity, "unit_of_measurement");
}

void ui_show_details(const char *entity_id, const char *name)
{
    if (!entity_id || s_details.page) {
        return;
    }
    char *copy = strdup(entity_id);
    lv_obj_t *page = copy ? ui_push_page(on_closed) : NULL;
    if (!page) {
        free(copy);
        return;
    }
    const ha_entity_t *entity = ha_entities_find(&s_client->entities, copy);
    char *name_copy = strdup(name ? name : ui_entity_name(entity, copy));
    free(s_details.entity);
    free(s_details.name);
    s_details.entity = copy;
    s_details.name = name_copy;
    s_details.page = page;
    s_details.control_count = 0;
    s_details.timer = lv_timer_create(tick, TICK_MS, NULL);

    ui_add_heading(page, name_copy ? name_copy : copy);
    lv_obj_t *box = ui_box(page);
    lv_obj_set_size(box, FULL_WIDTH, 32);
    s_details.icon = ui_label(box, &font_icon_24, COLOR_DIM);
    lv_obj_align(s_details.icon, LV_ALIGN_LEFT_MID, 8, 0);
    s_details.value = ui_label(box, &font_text_20, COLOR_TEXT);
    lv_label_set_long_mode(s_details.value, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(s_details.value, FULL_WIDTH - 48,
                    lv_font_get_line_height(&font_text_20));
    lv_obj_align(s_details.value, LV_ALIGN_LEFT_MID, 44, 0);

    lv_obj_t *targets[5] = {0};
    bool usable = ha_entity_is_available(entity);
    if (usable) {
        targets[0] = add_buttons(page, entity);
    }
    if (can_toggle(entity, targets[0] != NULL)) {
        targets[1] = ui_add_row(page, "power", toggle_text(), on_toggle, NULL);
    }
    if (usable) {
        targets[2] = add_controls(page, entity);
        if (is("light") && has_color(entity)) {
            add_colors(page);
        }
    }
    targets[3] = add_choices(page, usable ? entity : NULL);
    if (is_measurement(entity)) {
        add_graph(page, &s_details.entity, 1, DEFAULT_HOURS);
    }
    targets[4] = ui_add_row(page, "arrow-left", tr("Back"), on_back, NULL);
    lv_obj_set_flex_in_new_track(targets[4], true);
    for (int i = 0; i < 5; i++) {
        if (targets[i]) {
            ui_set_focus(targets[i]);
            break;
        }
    }
    lv_obj_t *id = ui_label(page, &font_text_12, COLOR_DIM);
    lv_obj_set_width(id, FULL_WIDTH);
    lv_label_set_text(id, copy);
    lv_obj_scroll_to_y(page, 0, LV_ANIM_OFF);
    ui_details_update();
}

void ui_details_create(ha_client_t *client)
{
    s_client = client;
}
