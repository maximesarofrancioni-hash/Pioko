/* Pyoko's display: Waveshare ESP32-S3-Touch-AMOLED-2.41 (V2, PCB "Rev2.0"), 600 x 450 RM690B0 AMOLED over QSPI.
 *
 * The Pi 4 draws Pyoko's screens on a 150 x 112 canvas and sends the rows that change over SPI
 * (../pyoko_link.h); this firmware receives them as an SPI slave and shows the canvas at 4x, 600 x 448, each canvas
 * pixel a 4 x 4 block, the page's look. Nothing else runs here.
 *
 * Wiring (the board's J8 header -> the Pi's 40-pin header):
 *   GPIO1  SCLK      <- Pi GPIO11 (pin 23)
 *   GPIO2  MOSI      <- Pi GPIO10 (pin 19)
 *   GPIO4  CS        <- Pi GPIO8  (pin 24, CE0)
 *   GPIO5  HANDSHAKE -> Pi GPIO25 (pin 22)
 *   GND              -- Pi GND    (pin 20)
 *   3V3              <- Pi 3V3    (pin 17), to power it from the Pi (not while its USB-C is plugged in)
 *
 * The display pins are the V2 board's (Waveshare's examples): QSPI CS 9, CLK 10, D0-D3 11-14, TE 21; I2C SDA 47,
 * SCL 48; a TCA9554 expander (0x20) whose pin 0 resets the panel. V1 boards are wired differently. */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "driver/spi_slave.h"
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_sh8601.h"
#include "esp_io_expander_tca9554.h"
#include "../../pyoko_link.h"

/* ---- settings */
#define LINK_SCLK        1
#define LINK_MOSI        2
#define LINK_CS          4
#define LINK_HANDSHAKE   5
#define FLIP_180         0       /* 1 if the picture is upside down for the way the board is mounted */
#define USE_TE           1       /* start each frame on the panel's tearing-effect pulse (20 ms timeout if it never comes) */
#define BRIGHTNESS       0xC0    /* 0..255 */

/* ---- the V2 board */
#define LCD_HOST         SPI2_HOST
#define LINK_HOST        SPI3_HOST
#define LCD_CS           9
#define LCD_CLK          10
#define LCD_D0           11
#define LCD_D1           12
#define LCD_D2           13
#define LCD_D3           14
#define LCD_TE           21
#define I2C_SDA          47
#define I2C_SCL          48
#define BAT_HOLD         16      /* keeps the board on when it runs from its battery */
#define PANEL_W          600
#define PANEL_H          450
#define PANEL_Y_GAP      16      /* the RM690B0's rows start 16 lines in (landscape) */
#define K                4       /* canvas -> panel scale */
#define BAND             4       /* canvas rows per panel transfer: 600 x 16 px */

static const char *TAG = "pyoko";

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_flushed, s_te;
static uint8_t s_canvas[PYOKO_LINK_H][PYOKO_LINK_W * 2];
static bool s_dirty[PYOKO_LINK_H];
static uint16_t *s_band[2];

/* Waveshare's RM690B0 setup for this panel, landscape (MADCTL 0x30) */
static const sh8601_lcd_init_cmd_t s_init[] = {
    {0xFE, (uint8_t[]){0x20}, 1, 0},
    {0x26, (uint8_t[]){0x0A}, 1, 0},
    {0x24, (uint8_t[]){0x80}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},          /* RGB565 */
    {0xC2, (uint8_t[]){0x00}, 1, 10},
    {0x35, (uint8_t[]){0x00}, 0, 0},          /* tearing effect on (TE pin) */
    {0x51, (uint8_t[]){0x00}, 1, 10},
    {0x11, (uint8_t[]){0x00}, 0, 80},         /* sleep out */
    {0x2A, (uint8_t[]){0x00, 0x10, 0x00, 0xD1}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x00, 0x57}, 4, 0},
    {0x29, (uint8_t[]){0x00}, 0, 10},         /* display on */
    {0x36, (uint8_t[]){FLIP_180 ? 0xF0 : 0x30}, 1, 0},
};

static bool on_flushed(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_flushed, &woken);
    return woken == pdTRUE;
}

static void IRAM_ATTR on_te(void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_te, &woken);
    if (woken) portYIELD_FROM_ISR();
}

static void brightness(uint8_t v)
{
    esp_lcd_panel_io_tx_param(s_io, (0x02u << 24) | (0x51u << 8), &v, 1);
}

static void panel_init(void)
{
    gpio_config_t hold = {.pin_bit_mask = 1ull << BAT_HOLD, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&hold);
    gpio_set_level(BAT_HOLD, 1);

    /* the panel's reset is on the I/O expander */
    i2c_master_bus_handle_t i2c;
    i2c_master_bus_config_t ic = {.clk_source = I2C_CLK_SRC_DEFAULT, .sda_io_num = I2C_SDA, .scl_io_num = I2C_SCL,
                                  .i2c_port = I2C_NUM_0, .flags.enable_internal_pullup = true};
    ESP_ERROR_CHECK(i2c_new_master_bus(&ic, &i2c));
    esp_io_expander_handle_t exp;
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca9554(i2c, ESP_IO_EXPANDER_I2C_TCA9554_ADDRESS_000, &exp));
    esp_io_expander_set_dir(exp, IO_EXPANDER_PIN_NUM_0 | IO_EXPANDER_PIN_NUM_1, IO_EXPANDER_OUTPUT);
    esp_io_expander_set_level(exp, IO_EXPANDER_PIN_NUM_0 | IO_EXPANDER_PIN_NUM_1, 1);
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_io_expander_set_level(exp, IO_EXPANDER_PIN_NUM_0, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_io_expander_set_level(exp, IO_EXPANDER_PIN_NUM_0, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    spi_bus_config_t bus = {.sclk_io_num = LCD_CLK, .data0_io_num = LCD_D0, .data1_io_num = LCD_D1,
                            .data2_io_num = LCD_D2, .data3_io_num = LCD_D3,
                            .max_transfer_sz = PANEL_W * BAND * K * 2 + 64};
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_spi_config_t io = {.cs_gpio_num = LCD_CS, .dc_gpio_num = -1, .spi_mode = 0,
                                        .pclk_hz = 40 * 1000 * 1000, .trans_queue_depth = 4,
                                        .on_color_trans_done = on_flushed, .lcd_cmd_bits = 32, .lcd_param_bits = 8,
                                        .flags.quad_mode = true};
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io, &s_io));
    sh8601_vendor_config_t vendor = {.init_cmds = s_init, .init_cmds_size = sizeof s_init / sizeof s_init[0],
                                     .flags.use_qspi_interface = 1};
    esp_lcd_panel_dev_config_t dev = {.reset_gpio_num = -1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
                                      .bits_per_pixel = 16, .vendor_config = &vendor};
    ESP_ERROR_CHECK(esp_lcd_new_panel_sh8601(s_io, &dev, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    esp_lcd_panel_disp_on_off(s_panel, true);

    for (int i = 0; i < 2; i++) {
        s_band[i] = heap_caps_malloc(PANEL_W * BAND * K * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        assert(s_band[i]);
    }
    s_flushed = xSemaphoreCreateCounting(2, 2);
    s_te = xSemaphoreCreateBinary();
#if USE_TE
    gpio_config_t te = {.pin_bit_mask = 1ull << LCD_TE, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_POSEDGE};
    gpio_config(&te);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(LCD_TE, on_te, NULL);
#endif
    /* black, the whole panel (the canvas leaves 2 rows under it) */
    memset(s_band[0], 0, PANEL_W * BAND * K * 2);
    for (int y = 0; y < PANEL_H; y += BAND * K) {
        int h = PANEL_H - y < BAND * K ? PANEL_H - y : BAND * K;
        xSemaphoreTake(s_flushed, portMAX_DELAY);
        esp_lcd_panel_draw_bitmap(s_panel, 0, PANEL_Y_GAP + y, PANEL_W, PANEL_Y_GAP + y + h, s_band[0]);
    }
    xSemaphoreTake(s_flushed, portMAX_DELAY); xSemaphoreTake(s_flushed, portMAX_DELAY);
    xSemaphoreGive(s_flushed); xSemaphoreGive(s_flushed);
    brightness(BRIGHTNESS);
}

/* the canvas rows that changed, 4x, in bands of BAND canvas rows */
static void flush(void)
{
#if USE_TE
    xSemaphoreTake(s_te, 0);                         /* a stale pulse */
    xSemaphoreTake(s_te, pdMS_TO_TICKS(20));
#endif
    int which = 0;
    for (int y0 = 0; y0 < PYOKO_LINK_H; ) {
        if (!s_dirty[y0]) { y0++; continue; }
        int n = 0;
        while (y0 + n < PYOKO_LINK_H && n < BAND && s_dirty[y0 + n]) s_dirty[y0 + n++] = false;
        xSemaphoreTake(s_flushed, portMAX_DELAY);    /* this buffer's previous transfer is done */
        uint16_t *out = s_band[which];
        for (int r = 0; r < n; r++) {
            const uint16_t *src = (const uint16_t *)s_canvas[y0 + r];   /* bytes kept as sent: the panel's order */
            uint16_t *line = out + r * K * PANEL_W;
            for (int x = 0; x < PYOKO_LINK_W; x++) {
                uint16_t c = src[x];
                line[x * 4] = c; line[x * 4 + 1] = c; line[x * 4 + 2] = c; line[x * 4 + 3] = c;
            }
            for (int k = 1; k < K; k++) memcpy(line + k * PANEL_W, line, PANEL_W * 2);
        }
        int py = PANEL_Y_GAP + y0 * K;
        esp_lcd_panel_draw_bitmap(s_panel, 0, py, PANEL_W, py + n * K, out);
        which ^= 1;
        y0 += n;
    }
}

/* the link: HANDSHAKE is high while a receive buffer is queued */
static void IRAM_ATTR on_setup(spi_slave_transaction_t *t) { gpio_set_level(LINK_HANDSHAKE, 1); }
static void IRAM_ATTR on_done(spi_slave_transaction_t *t) { gpio_set_level(LINK_HANDSHAKE, 0); }

void app_main(void)
{
    panel_init();

    gpio_config_t hs = {.pin_bit_mask = 1ull << LINK_HANDSHAKE, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&hs);
    gpio_set_level(LINK_HANDSHAKE, 0);
    gpio_set_pull_mode(LINK_MOSI, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(LINK_SCLK, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(LINK_CS, GPIO_PULLUP_ONLY);
    spi_bus_config_t bus = {.mosi_io_num = LINK_MOSI, .miso_io_num = -1, .sclk_io_num = LINK_SCLK,
                            .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = PYOKO_LINK_PACKET};
    spi_slave_interface_config_t sl = {.mode = 0, .spics_io_num = LINK_CS, .queue_size = 3,
                                       .post_setup_cb = on_setup, .post_trans_cb = on_done};
    ESP_ERROR_CHECK(spi_slave_initialize(LINK_HOST, &bus, &sl, SPI_DMA_CH_AUTO));

    enum { NBUF = 3 };
    static spi_slave_transaction_t tr[NBUF];
    for (int i = 0; i < NBUF; i++) {
        tr[i].length = PYOKO_LINK_PACKET * 8;
        tr[i].rx_buffer = heap_caps_malloc(PYOKO_LINK_PACKET, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        tr[i].tx_buffer = NULL;
        ESP_ERROR_CHECK(spi_slave_queue_trans(LINK_HOST, &tr[i], portMAX_DELAY));
    }
    ESP_LOGI(TAG, "display ready, waiting for the Pi");

    unsigned bad = 0, frames = 0;
    for (;;) {
        spi_slave_transaction_t *t;
        if (spi_slave_get_trans_result(LINK_HOST, &t, portMAX_DELAY) != ESP_OK) continue;
        const uint8_t *p = t->rx_buffer;
        int y = p[2], n = p[3];
        bool ok = p[0] == 'P' && p[1] == 'Y' && t->trans_len == PYOKO_LINK_PACKET * 8
                  && n >= 1 && n <= PYOKO_LINK_ROWS && y + n <= PYOKO_LINK_H;
        uint8_t flags = p[4];
        if (ok) {
            unsigned sum = 0;
            for (int i = 0; i < n * PYOKO_LINK_W * 2; i++) sum += p[PYOKO_LINK_HEADER + i];
            ok = (uint16_t)sum == (uint16_t)(p[6] | p[7] << 8);
        }
        if (ok) {
            memcpy(s_canvas[y], p + PYOKO_LINK_HEADER, (size_t)n * PYOKO_LINK_W * 2);
            for (int i = 0; i < n; i++) s_dirty[y + i] = true;
        } else if (++bad % 64 == 1) ESP_LOGW(TAG, "bad packets: %u", bad);
        spi_slave_queue_trans(LINK_HOST, t, portMAX_DELAY);   /* the buffer is copied: queue it again */
        if (ok && (flags & PYOKO_LINK_END)) {
            flush();
            if (++frames == 1) ESP_LOGI(TAG, "first frame from the Pi");
        }
    }
}
