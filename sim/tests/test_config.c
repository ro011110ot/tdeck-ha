/* Unit tests of the settings. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #condition);       \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

static config_t s_config;
static char s_error[CONFIG_ERROR_SIZE];

static bool parse(const char *json)
{
    return config_parse(&s_config, json, strlen(json), s_error);
}

static void expect_error(const char *json, const char *text)
{
    config_t before = s_config;
    CHECK(!parse(json));
    if (!strstr(s_error, text)) {
        fprintf(stderr, "expected \"%s\", got \"%s\"\n", text, s_error);
        exit(1);
    }
    CHECK(memcmp(&before, &s_config, sizeof(before)) == 0);
}

static void test_example_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    CHECK(file);
    char text[CONFIG_MAX_JSON_BYTES];
    size_t length = fread(text, 1, sizeof(text), file);
    fclose(file);
    config_set_defaults(&s_config);
    CHECK(config_parse(&s_config, text, length, s_error));
    CHECK(config_is_complete(&s_config));
}

static void test_errors_name_the_field(void)
{
    config_set_defaults(&s_config);
    expect_error("{", "not valid JSON");
    expect_error("[]", "not valid JSON");
    expect_error("{\"wlan\":{}}", "wlan: unknown section");
    expect_error("{\"wifi\":5}", "wifi: must be an object");
    expect_error("{\"wifi\":{\"pasword\":\"x\"}}", "wifi.pasword: unknown field");
    expect_error("{\"wifi\":{\"ssid\":\"changed\",\"password\":\"short\"}}",
                 "wifi.password: needs at least 8");
    expect_error("{\"device\":{\"language\":\"../x\"}}", "device.language");
    expect_error("{\"wifi\":{\"ssid\":1}}", "wifi.ssid: must be a text");
    expect_error("{\"wifi\":{\"ssid\":\"123456789012345678901234567890123\"}}",
                 "longer than 32");
    expect_error("{\"home_assistant\":{\"url\":\"ha.local\"}}", "home_assistant.url");
    expect_error("{\"home_assistant\":{\"ca_file\":\"../x\"}}", "ca_file");
    expect_error("{\"device\":{\"pin\":\"12a4\"}}", "device.pin: needs 4 to 8 digits");
    expect_error("{\"device\":{\"brightness\":17}}", "whole number from 1 to 16");
    expect_error("{\"device\":{\"brightness\":2.5}}", "whole number");
    expect_error("{\"maintenance\":{\"enabled\":1}}", "true or false");
}

static void test_missing_fields_stay(void)
{
    config_set_defaults(&s_config);
    CHECK(!config_is_complete(&s_config));
    CHECK(parse("{\"wifi\":{\"ssid\":\"net\",\"password\":\"password\"},"
                "\"home_assistant\":{\"url\":\"http://ha:8123\",\"token\":\"t\"}}"));
    CHECK(config_is_complete(&s_config));
    CHECK(parse("{\"device\":{\"name\":\"Küche\"},\"wifi\":{\"password\":\"\"}}"));
    CHECK(strcmp(s_config.wifi_ssid, "net") == 0);
    CHECK(s_config.wifi_password[0] == '\0'); /* Open network. */
    CHECK(s_config.brightness == 12 && !s_config.maintenance);
}

static void test_round_trip(void)
{
    config_t before = s_config;
    char *json = config_to_json(&s_config);
    config_set_defaults(&s_config);
    CHECK(parse(json));
    CHECK(strcmp(before.name, s_config.name) == 0);
    CHECK(strcmp(before.token, s_config.token) == 0);
    CHECK(config_has_secrets(json, strlen(json)));
    char *clean = config_remove_secrets(json, strlen(json));
    CHECK(!config_has_secrets(clean, strlen(clean)));
    CHECK(strstr(clean, "net") && !strstr(clean, "token"));
    CHECK(!config_remove_secrets("{", 1) && !config_has_secrets("{", 1));
    free(json);
    free(clean);
}

static void test_urls(void)
{
    char url[64];
    CHECK(config_websocket_url("https://ha.example/", url, sizeof(url)));
    CHECK(strcmp(url, "wss://ha.example/api/websocket") == 0);
    CHECK(config_websocket_url("http://10.0.0.2:8123/base", url, sizeof(url)));
    CHECK(strcmp(url, "ws://10.0.0.2:8123/base/api/websocket") == 0);
    CHECK(!config_websocket_url("https://ha.example", url, 20));
    const char *bad[] = {"", "https://", "ftp://x", "https://user:x@host", "https://a b",
                         "https://a:0", "https://a:99999", "https://a:x", "https:///x"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!config_check_url(bad[i]));
    }
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    test_example_file(argv[1]);
    test_errors_name_the_field();
    test_missing_fields_stay();
    test_round_trip();
    test_urls();
    puts("all tests passed");
    return 0;
}
