#include <stdatomic.h>

#include "board.h"
#include "board_private.h"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"

#define I2C_TIMEOUT_MS 20
#define I2C_CLOCK_HZ 100000

#define KEYBOARD_ADDRESS 0x55
/* Never send 0x20 to 0x23: they start the firmware update of the keyboard. */
#define KEYBOARD_CMD_BACKLIGHT 0x01

#define GT911_REG_PRODUCT_ID 0x8140
#define GT911_REG_STATUS 0x814E
#define GT911_REG_POINT 0x8150
#define GT911_STATUS_READY 0x80
#define GT911_STATUS_COUNT 0x0F

static const char *TAG = "input";

const uint8_t board_trackball_gpios[BOARD_TRACKBALL_LINES] = {3, 2, 15, 1};

static board_inputs_t s_inputs;
static i2c_master_dev_handle_t s_touch;
static i2c_master_dev_handle_t s_keyboard;
static atomic_uint_least32_t s_pulses[BOARD_TRACKBALL_LINES];

static void IRAM_ATTR trackball_isr(void *line)
{
    atomic_fetch_add(&s_pulses[(uintptr_t)line], 1);
}

static void init_trackball(void)
{
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    for (uintptr_t i = 0; i < BOARD_TRACKBALL_LINES; i++) {
        const gpio_config_t line = {
            .pin_bit_mask = 1ULL << board_trackball_gpios[i],
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .intr_type = GPIO_INTR_NEGEDGE,
        };
        ESP_ERROR_CHECK(gpio_config(&line));
        ESP_ERROR_CHECK(gpio_isr_handler_add(board_trackball_gpios[i], trackball_isr,
                                             (void *)i));
    }
    const gpio_config_t click = {
        .pin_bit_mask = 1ULL << PIN_TRACKBALL_CLICK,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&click));
}

static i2c_master_dev_handle_t add_device(i2c_master_bus_handle_t bus, uint8_t address)
{
    i2c_master_dev_handle_t device;
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = I2C_CLOCK_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &config, &device));
    return device;
}

static bool touch_get(uint16_t reg, uint8_t *data, size_t size)
{
    const uint8_t address[] = {reg >> 8, reg & 0xFF};
    return i2c_master_transmit_receive(s_touch, address, sizeof(address), data, size,
                                       I2C_TIMEOUT_MS) == ESP_OK;
}

void board_inputs_init(void)
{
    init_trackball();

    i2c_master_bus_handle_t bus;
    const i2c_master_bus_config_t config = {
        .i2c_port = -1,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&config, &bus));

    /* The touch address depends on the INT level at power-up. */
    const uint8_t touch_addresses[] = {0x5D, 0x14};
    for (size_t i = 0; i < sizeof(touch_addresses) && !s_inputs.touch_found; i++) {
        if (i2c_master_probe(bus, touch_addresses[i], I2C_TIMEOUT_MS) == ESP_OK) {
            s_inputs.touch_found = true;
            s_inputs.touch_address = touch_addresses[i];
            s_touch = add_device(bus, touch_addresses[i]);
        }
    }
    if (s_inputs.touch_found) {
        uint8_t id[4] = {0};
        bool ok = touch_get(GT911_REG_PRODUCT_ID, id, sizeof(id));
        ESP_LOGI(TAG, "touch at 0x%02X, product id %s: %.4s", s_inputs.touch_address,
                 ok ? "read" : "failed", (const char *)id);
    } else {
        ESP_LOGE(TAG, "touch controller not found");
    }

    s_inputs.keyboard_found =
        i2c_master_probe(bus, KEYBOARD_ADDRESS, I2C_TIMEOUT_MS) == ESP_OK;
    if (s_inputs.keyboard_found) {
        s_keyboard = add_device(bus, KEYBOARD_ADDRESS);
        ESP_LOGI(TAG, "keyboard found");
    } else {
        ESP_LOGE(TAG, "keyboard not found");
    }
}

const board_inputs_t *board_inputs(void)
{
    return &s_inputs;
}

bool board_touch_read(int32_t *x, int32_t *y)
{
    static bool pressed;
    static int32_t last_x, last_y;
    uint8_t status;

    if (!s_touch || !touch_get(GT911_REG_STATUS, &status, 1)) {
        pressed = false;
    } else if (status & GT911_STATUS_READY) {
        uint8_t point[4];
        pressed = (status & GT911_STATUS_COUNT) > 0 &&
                  touch_get(GT911_REG_POINT, point, sizeof(point));
        if (pressed) {
            /* The controller reports portrait coordinates (240 x 320). */
            int32_t raw_x = point[0] | point[1] << 8;
            int32_t raw_y = point[2] | point[3] << 8;
            last_x = raw_y < BOARD_WIDTH ? raw_y : BOARD_WIDTH - 1;
            last_y = raw_x < BOARD_HEIGHT ? BOARD_HEIGHT - 1 - raw_x : 0;
        }
        const uint8_t release[] = {GT911_REG_STATUS >> 8, GT911_REG_STATUS & 0xFF, 0};
        i2c_master_transmit(s_touch, release, sizeof(release), I2C_TIMEOUT_MS);
    }
    /* No new sample: the last state is still valid. */
    *x = last_x;
    *y = last_y;
    return pressed;
}

char board_keyboard_read(void)
{
    uint8_t key = 0;
    if (!s_keyboard || i2c_master_receive(s_keyboard, &key, 1, I2C_TIMEOUT_MS) != ESP_OK) {
        return 0;
    }
    return (char)key;
}

void board_keyboard_backlight_set(uint8_t duty)
{
    if (s_keyboard) {
        const uint8_t command[] = {KEYBOARD_CMD_BACKLIGHT, duty};
        i2c_master_transmit(s_keyboard, command, sizeof(command), I2C_TIMEOUT_MS);
    }
}

void board_trackball_read(uint32_t pulses[BOARD_TRACKBALL_LINES])
{
    for (size_t i = 0; i < BOARD_TRACKBALL_LINES; i++) {
        pulses[i] = atomic_load(&s_pulses[i]);
    }
}

bool board_trackball_pressed(void)
{
    return gpio_get_level(PIN_TRACKBALL_CLICK) == 0;
}
