#include "album_ui.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "display.h"
#include "ea_err.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "album_ui";

/** 防烧屏全白刷新间隔（毫秒） */
#define DISPLAY_ANTI_BURN_INTERVAL_MS (4ULL * 60ULL * 60ULL * 1000ULL)

/** 临时颜色块屏幕显示 0: 关闭 1: 开启 */
#define ENABLE_TEMP_COLOR_BLOCKS_SCREEN 0

/** 最近一次防烧屏全白刷新时间戳（毫秒），0 表示尚未初始化 */
static int64_t s_last_whitening_ms = 0;

#if (ENABLE_TEMP_COLOR_BLOCKS_SCREEN == 1)
/** 临时色块测试界面是否已经显示，避免重复刷屏 */
static bool s_temp_color_blocks_shown = false;
#endif

void album_ui_show_provisioning(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(119, 28, "ZYE ALBUM", 3, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(110, 84, "WIFI SETUP", 3, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    display_draw_hline(24, 132, 376, DISPLAY_COLOR_BLACK);

    display_draw_text_5x7(24, 156, "SSID:", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(120, 156, CONFIG_EA_PROV_AP_SSID, 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_text_5x7(24, 204, "PASS:", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(120, 204, CONFIG_EA_PROV_AP_PASSWORD, 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_text_5x7(24, 252, "WEB:", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(120, 252, "192.168.4.1", 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(24, 316, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(24, 340, "OPEN WEB PAGE", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(24, 388, "LONG PRESS 3S", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }
    ESP_LOGI(TAG, "Provisioning info displayed");
}

void album_ui_show_success(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(119, 92, "ZYE ALBUM", 3, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(24, 176, 376, DISPLAY_COLOR_GREEN);
    display_draw_text_5x7(44, 220, "WIFI CONNECTED", 2, DISPLAY_COLOR_GREEN, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }
    ESP_LOGI(TAG, "Success info displayed");
}

void album_ui_show_verify_code(const char *verify_code)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(74, 44, "DEVICE NOT PAIRED", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_hline(24, 108, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(30, 144, "VERIFY CODE", 3, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    if (verify_code != NULL && verify_code[0] != '\0') {
        display_draw_text_5x7(110, 224, verify_code, 4, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
    } else {
        display_draw_text_5x7(86, 224, "------", 4, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
    }

    display_draw_hline(24, 334, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(24, 364, "OPEN APP TO BIND", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }

    ESP_LOGI(TAG, "Verify code displayed: %s", (verify_code != NULL) ? verify_code : "<null>");
}

void album_ui_show_sn_mismatch(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(50, 84, "DEVICE ID MISMATCH", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
    display_draw_hline(24, 142, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(32, 178, "SN NOT MATCH SERVER", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(58, 220, "CHECK DEVICE SN", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }
}

void album_ui_run_anti_burn_cycle_if_needed(void)
{
    int64_t now_ms = esp_timer_get_time() / 1000;

    if (s_last_whitening_ms == 0) {
        s_last_whitening_ms = now_ms;
        return;
    }

    if ((now_ms - s_last_whitening_ms) < (int64_t)DISPLAY_ANTI_BURN_INTERVAL_MS) {
        return;
    }

    ESP_LOGI(TAG, "Anti-burn cycle triggered, refreshing full white screen");
    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGW(TAG, "Anti-burn white refresh failed: %d", err);
        return;
    }

    s_last_whitening_ms = now_ms;
    ESP_LOGI(TAG, "Anti-burn white refresh completed");
}

void album_ui_force_white_refresh(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed before force white refresh");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Force white refresh failed: %d", err);
        return;
    }

    s_last_whitening_ms = esp_timer_get_time() / 1000;
    ESP_LOGI(TAG, "Force white refresh completed");
}

void album_ui_show_temp_color_blocks_once(void)
{
#if (ENABLE_TEMP_COLOR_BLOCKS_SCREEN == 1)
    if (s_temp_color_blocks_shown) {
        return;
    }

    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed before color blocks screen");
        return;
    }

    uint8_t *frame_buf = display_get_framebuffer();
    if (frame_buf == NULL) {
        ESP_LOGE(TAG, "Frame buffer not available for color blocks screen");
        return;
    }

    const uint16_t panel_width = CONFIG_EA_DISPLAY_WIDTH;
    const uint16_t panel_height = CONFIG_EA_DISPLAY_HEIGHT;
    const int rows = 4;
    const int cols = 3;

    const display_color_t palette[] = {
        DISPLAY_COLOR_WHITE,
        DISPLAY_COLOR_BLACK,
        DISPLAY_COLOR_RED,
        DISPLAY_COLOR_YELLOW,
        DISPLAY_COLOR_BLUE,
        DISPLAY_COLOR_GREEN,
        DISPLAY_COLOR_WHITE,
        DISPLAY_COLOR_RED,
        DISPLAY_COLOR_YELLOW,
        DISPLAY_COLOR_BLUE,
        DISPLAY_COLOR_GREEN,
        DISPLAY_COLOR_BLACK,
    };

    for (uint16_t y = 0; y < panel_height; y++) {
        int row = (int)((uint32_t)y * (uint32_t)rows / (uint32_t)panel_height);
        if (row >= rows) {
            row = rows - 1;
        }
        for (uint16_t x = 0; x < panel_width; x++) {
            int col = (int)((uint32_t)x * (uint32_t)cols / (uint32_t)panel_width);
            if (col >= cols) {
                col = cols - 1;
            }
            int block_idx = row * cols + col;
            frame_buf[(size_t)y * panel_width + x] = (uint8_t)palette[block_idx];
        }
    }

    for (int c = 1; c < cols; c++) {
        uint16_t x = (uint16_t)((uint32_t)panel_width * (uint32_t)c / (uint32_t)cols);
        display_draw_vline(x, 0, panel_height - 1, DISPLAY_COLOR_BLACK);
    }
    for (int r = 1; r < rows; r++) {
        uint16_t y = (uint16_t)((uint32_t)panel_height * (uint32_t)r / (uint32_t)rows);
        display_draw_hline(0, y, panel_width - 1, DISPLAY_COLOR_BLACK);
    }

    ea_err_t err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Color blocks screen update failed: %d", err);
        return;
    }

    s_temp_color_blocks_shown = true;
    ESP_LOGI(TAG, "Color blocks screen displayed");
#endif
}

void album_ui_show_ota_progress(int progress, const char *status_text)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    // 标题
    display_draw_text_5x7(100, 20, "FIRMWARE UPDATE", 3, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    // 状态文字
    if (status_text != NULL) {
        display_draw_text_5x7(24, 70, status_text, 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    }

    // 进度百分比文字
    char pct_text[16];
    snprintf(pct_text, sizeof(pct_text), "%d%%", progress);
    display_draw_text_5x7(300, 70, pct_text, 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    // 进度条外框（使用横线和竖线绘制）
    uint16_t bar_x = 24;
    uint16_t bar_y = 120;
    uint16_t bar_w = 352;
    uint16_t bar_h = 30;
    uint16_t bar_right = bar_x + bar_w;
    uint16_t bar_bottom = bar_y + bar_h;
    display_draw_hline(bar_x, bar_y, bar_right, DISPLAY_COLOR_BLACK);
    display_draw_hline(bar_x, bar_bottom, bar_right, DISPLAY_COLOR_BLACK);
    display_draw_vline(bar_x, bar_y, bar_bottom, DISPLAY_COLOR_BLACK);
    display_draw_vline(bar_right, bar_y, bar_bottom, DISPLAY_COLOR_BLACK);

    // 版本信息
    display_draw_text_5x7(24, 180, "Current:", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(130, 180, CONFIG_EA_FIRMWARE_VERSION, 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    // 提示
    display_draw_text_5x7(24, 360, "DO NOT POWER OFF", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "OTA progress screen update failed: %d", err);
        return;
    }
}
