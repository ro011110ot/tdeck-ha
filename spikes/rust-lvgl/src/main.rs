//! Feasibility spike: one button and one label with `lvgl-rust` on the T-Deck Plus.
use std::ptr;
use std::sync::{Mutex, MutexGuard};
use std::time::{Duration, Instant};

use esp_idf_svc::sys as idf;
use lvgl_rust::{
    Display, DisplayCell, DisplayFormat, DrawBuf, DrawBuffers, Error, Flush, FlushRequest, Lvgl,
    LvglAccess, RenderMode, WidgetExt, tick_inc,
    widgets::{Button, Label},
};

static LVGL: Mutex<()> = Mutex::new(());
struct Guard(#[allow(dead_code)] MutexGuard<'static, ()>);
// SAFETY: every LVGL call of the program holds this mutex.
unsafe impl LvglAccess for Guard {}

struct Panel {
    io: idf::esp_lcd_panel_io_handle_t,
    panel: idf::esp_lcd_panel_handle_t,
}
// SAFETY: the handles are only used from `flush`, under the LVGL lock.
unsafe impl Send for Panel {}

impl Flush for Panel {
    fn flush(&mut self, mut req: FlushRequest<'_>) {
        let a = req.area();
        let data = req.pixels().as_ptr().cast();
        unsafe {
            idf::esp_nofail!(idf::esp_lcd_panel_draw_bitmap(
                self.panel, a.x1, a.y1, a.x2 + 1, a.y2 + 1, data
            ));
            // A parameter transfer waits until all queued pixel transfers are done.
            idf::esp_nofail!(idf::esp_lcd_panel_io_tx_param(self.io, 0, ptr::null(), 0));
        }
    }
}

static PANEL: DisplayCell<Panel> = DisplayCell::new();
static BUFFER: DrawBuf<{ 320 * 2 * 24 }> = DrawBuf::new();

fn output_high(pin: i32) {
    unsafe {
        idf::esp_nofail!(idf::gpio_set_direction(pin, idf::gpio_mode_t_GPIO_MODE_OUTPUT));
        idf::esp_nofail!(idf::gpio_set_level(pin, 1));
    }
}

fn init_panel() -> Panel {
    // Peripheral power first, then deselect LCD, SD and LoRa on the shared bus.
    for pin in [10, 12, 39, 9] {
        output_high(pin);
    }
    std::thread::sleep(Duration::from_millis(100));
    unsafe {
        let mut bus: idf::spi_bus_config_t = Default::default();
        bus.__bindgen_anon_1.mosi_io_num = 41;
        bus.__bindgen_anon_2.miso_io_num = 38;
        bus.sclk_io_num = 40;
        bus.__bindgen_anon_3.quadwp_io_num = -1;
        bus.__bindgen_anon_4.quadhd_io_num = -1;
        bus.max_transfer_sz = 320 * 2 * 24;
        idf::esp_nofail!(idf::spi_bus_initialize(
            idf::spi_host_device_t_SPI2_HOST,
            &bus,
            idf::spi_common_dma_t_SPI_DMA_CH_AUTO
        ));
        let io_cfg = idf::esp_lcd_panel_io_spi_config_t {
            cs_gpio_num: 12,
            dc_gpio_num: 11,
            pclk_hz: 40_000_000,
            trans_queue_depth: 4,
            lcd_cmd_bits: 8,
            lcd_param_bits: 8,
            ..Default::default()
        };
        let mut io = ptr::null_mut();
        idf::esp_nofail!(idf::esp_lcd_new_panel_io_spi(
            idf::spi_host_device_t_SPI2_HOST as _,
            &io_cfg,
            &mut io
        ));
        let mut cfg: idf::esp_lcd_panel_dev_config_t = Default::default();
        cfg.reset_gpio_num = -1;
        cfg.bits_per_pixel = 16;
        let mut panel = ptr::null_mut();
        idf::esp_nofail!(idf::esp_lcd_new_panel_st7789(io, &cfg, &mut panel));
        idf::esp_nofail!(idf::esp_lcd_panel_reset(panel));
        idf::esp_nofail!(idf::esp_lcd_panel_init(panel));
        idf::esp_nofail!(idf::esp_lcd_panel_invert_color(panel, true));
        idf::esp_nofail!(idf::esp_lcd_panel_swap_xy(panel, true));
        idf::esp_nofail!(idf::esp_lcd_panel_mirror(panel, true, false));
        idf::esp_nofail!(idf::esp_lcd_panel_disp_on_off(panel, true));
        output_high(42);
        Panel { io, panel }
    }
}

fn build_ui() -> Result<(), Error> {
    let panel = init_panel();
    let mut guard = Guard(LVGL.lock().unwrap());
    let mut lv = lvgl_rust::init(&mut guard)?;
    let display = Display::create(
        &mut lv, &PANEL, panel, 320, 240,
        DrawBuffers::single(&BUFFER), RenderMode::Partial,
    )?;
    display.set_color_format(&mut lv, DisplayFormat::Rgb565Swapped)?;
    let mut screen = lv.screen_active_mut().expect("the display has a screen");
    let button = Button::create(&mut screen)?.handle()?;
    let mut button = button.get_mut(&mut lv)?;
    button.set_size(160, 50);
    button.center();
    Label::create(&mut button)?.set_text_str("Hello T-Deck")?;
    Ok(())
}

fn main() {
    idf::link_patches();
    build_ui().expect("UI setup failed");
    let mut last = Instant::now();
    loop {
        {
            let mut guard = Guard(LVGL.lock().unwrap());
            let elapsed = last.elapsed().as_millis() as u32;
            last += Duration::from_millis(u64::from(elapsed));
            tick_inc(elapsed);
            Lvgl::enter(&mut guard).expect("no nested session").timer_handler();
        }
        std::thread::sleep(Duration::from_millis(10));
    }
}
