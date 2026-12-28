#include "board.h"
#include "board_private.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"

#define SAMPLES 16
/* The battery is connected through a 1:1 voltage divider. */
#define DIVIDER 2

static const char *TAG = "battery";

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_calibration;
static adc_channel_t s_channel;

void board_battery_init(void)
{
    adc_unit_t unit;
    ESP_ERROR_CHECK(adc_oneshot_io_to_channel(PIN_BATTERY, &unit, &s_channel));
    const adc_oneshot_unit_init_cfg_t init = {.unit_id = unit};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init, &s_adc));
    const adc_oneshot_chan_cfg_t channel = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, s_channel, &channel));
    const adc_cali_curve_fitting_config_t calibration = {
        .unit_id = unit,
        .chan = s_channel,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_curve_fitting(&calibration, &s_calibration) != ESP_OK) {
        ESP_LOGE(TAG, "ADC has no calibration data");
        s_calibration = NULL;
    }
}

int board_battery_mv(void)
{
    if (!s_calibration) {
        return -1;
    }
    int sum = 0;
    for (int i = 0; i < SAMPLES; i++) {
        int mv;
        if (adc_oneshot_get_calibrated_result(s_adc, s_calibration, s_channel, &mv) !=
            ESP_OK) {
            return -1;
        }
        sum += mv;
    }
    return sum / SAMPLES * DIVIDER;
}
