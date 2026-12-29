/* Texts in the language of the user. The English text in the code is the key. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_format.h"
#include "ui_private.h"

#define MAX_LANGUAGES 12

static const char s_german[] = {
#embed "languages/de.json"
    , '\0'};

static ha_client_t *s_client;
static char s_code[CONFIG_LANGUAGE_SIZE] = "en";
static cJSON *s_built_in; /* NULL: English. */
static cJSON *s_file;     /* From the SD card, counts first. */

static char s_on_card[MAX_LANGUAGES][CONFIG_LANGUAGE_SIZE];
static size_t s_on_card_count;

/* --- Loading --- */

/* Returns the next conversion of a printf format such as "%d", or NULL. */
static const char *next_conversion(const char **format, size_t *length)
{
    for (const char *c = *format; (c = strchr(c, '%')) != NULL;) {
        if (c[1] == '%') {
            c += 2;
            continue;
        }
        *length = 1 + strspn(c + 1, "0123456789.-+ #lhz");
        *length += c[*length] != '\0';
        *format = c + *length;
        return c;
    }
    return NULL;
}

/* A translation with other conversions than the English text could crash the device. */
static bool same_conversions(const char *a, const char *b)
{
    size_t length_a = 0, length_b = 0;
    const char *in_a, *in_b;
    do {
        in_a = next_conversion(&a, &length_a);
        in_b = next_conversion(&b, &length_b);
        if (!in_a || !in_b) {
            return in_a == in_b;
        }
    } while (length_a == length_b && strncmp(in_a, in_b, length_a) == 0);
    return false;
}

static cJSON *parse(const char *json)
{
    cJSON *texts = json ? cJSON_Parse(json) : NULL;
    if (!cJSON_IsObject(texts)) {
        cJSON_Delete(texts);
        return NULL;
    }
    cJSON *next;
    for (cJSON *item = texts->child; item; item = next) {
        next = item->next;
        if (!cJSON_IsString(item) || !item->valuestring[0] ||
            !same_conversions(item->string, item->valuestring)) {
            cJSON_Delete(cJSON_DetachItemViaPointer(texts, item));
        }
    }
    return texts;
}

bool ui_same_language(const char *a, const char *b)
{
    /* "de-CH" uses the texts of "de". */
    size_t length = strcspn(a, "-");
    return length == strcspn(b, "-") && strncmp(a, b, length) == 0;
}

bool ui_set_language(const char *code, const char *json)
{
    if (!config_check_language(code) || !code[0]) {
        return false;
    }
    snprintf(s_code, sizeof(s_code), "%s", code);
    cJSON_Delete(s_file);
    cJSON_Delete(s_built_in);
    s_file = parse(json);
    s_built_in = ui_same_language(code, "de") ? parse(s_german) : NULL;
    ui_language_changed();
    return !json || s_file;
}

const char *ui_language(void)
{
    return s_code;
}

void ui_add_language(const char *code)
{
    if (s_on_card_count < MAX_LANGUAGES && config_check_language(code) && code[0] &&
        strcmp(code, "de") != 0 && strcmp(code, "en") != 0) {
        snprintf(s_on_card[s_on_card_count++], sizeof(s_on_card[0]), "%s", code);
    }
}

const char *ui_language_option(size_t index)
{
    static const char *const built_in[] = {"en", "de"};
    return index < 2                     ? built_in[index]
           : index - 2 < s_on_card_count ? s_on_card[index - 2]
                                         : NULL;
}

/* --- Texts --- */

static const char *find(const cJSON *texts, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(texts, key));
}

const char *tr(const char *text)
{
    const char *found = find(s_file, text);
    found = found ? found : find(s_built_in, text);
    return found ? found : text;
}

char ui_decimal_point(void)
{
    return tr("_decimal")[0] == ',' ? ',' : '.';
}

const char *ui_translate_error(const char *text, char *buffer, size_t size)
{
    const char *whole = tr(text);
    /* The reason comes last: "layout.json: colors.text: unknown field". */
    const char *reason = NULL;
    for (const char *next = text; (next = strstr(next, ": ")) != NULL; next += 2) {
        reason = next;
    }
    if (whole != text || !reason) {
        return whole;
    }
    snprintf(buffer, size, "%.*s: %s", (int)(reason - text), text, tr(reason + 2));
    return buffer;
}

const char *ui_translate_value(const char *id, const char *kind, const char *value)
{
    char key[160];
    snprintf(key, sizeof(key), "%.*s.entity_component._.%s.%s", (int)strcspn(id, "."), id,
             kind, value);
    return s_client ? ha_translations_find(&s_client->translations, key) : NULL;
}

const char *ui_translate_state(const ha_entity_t *entity)
{
    const char *device_class = ha_entity_text(entity, "device_class");
    if (device_class && s_client) {
        char key[160];
        snprintf(key, sizeof(key), "%.*s.entity_component.%s.state.%s",
                 (int)strcspn(entity->id, "."), entity->id, device_class, entity->state);
        const char *text = ha_translations_find(&s_client->translations, key);
        if (text) {
            return text;
        }
    }
    return ui_translate_value(entity->id, "state", entity->state);
}

void ui_language_create(ha_client_t *client)
{
    s_client = client;
}
