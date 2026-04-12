/**
 * @file epd_gdep040e01.c
 * @brief GDEP040E01 6色电子墨水屏驱动实现
 *
 * 本驱动负责 ESP32-S3 与 GDEP040E01 电子墨水屏的 SPI 通信控制。
 *
 * 硬件规格：
 *   - 分辨率：600 x 400 像素
 *   - 颜色：6色（黑、白、黄、红、蓝、绿）
 *   - 接口：SPI @ 4MHz
 *
 * 刷新流程：
 *   1. 写入图像数据 (CMD 0x10)
 *   2. 上电 (CMD 0x04)
 *   3. 下发刷新参数 (CMD 0x06)
 *   4. 触发刷新 (CMD 0x12)
 *   5. 等待完成 (BUSY)
 *   6. 断电 (CMD 0x02)
 *
 * @note 颜色索引为 8bit 存储，驱动内部打包为 4bit x2 传输
 */

#include "epd_gdep040e01.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "ea_err.h"
#include "ea_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define EPD_TAG "epd_gdep040e01"

/**
 * @brief DMA 单次传输最大字节数
 *
 * SPI 硬件对单次事务 bit 长度有限制，
 * 大帧数据需要拆分成多个事务发送。
 */
#define EPD_DMA_CHUNK_BYTES (2048U)

/**
 * @brief 默认引脚配置
 */
#ifndef CONFIG_EA_EPD_PIN_MOSI
#define CONFIG_EA_EPD_PIN_MOSI 8
#endif

#ifndef CONFIG_EA_EPD_PIN_SCLK
#define CONFIG_EA_EPD_PIN_SCLK 9
#endif

#ifndef CONFIG_EA_EPD_PIN_CS
#define CONFIG_EA_EPD_PIN_CS 10
#endif

#ifndef CONFIG_EA_EPD_PIN_DC
#define CONFIG_EA_EPD_PIN_DC 11
#endif

#ifndef CONFIG_EA_EPD_PIN_RST
#define CONFIG_EA_EPD_PIN_RST 12
#endif

#ifndef CONFIG_EA_EPD_PIN_BUSY
#define CONFIG_EA_EPD_PIN_BUSY 13
#endif

#ifndef CONFIG_EA_EPD_SPI_FREQ_HZ
#define CONFIG_EA_EPD_SPI_FREQ_HZ 4000000
#endif

#ifndef CONFIG_EA_EPD_BUSY_TIMEOUT_MS
#define CONFIG_EA_EPD_BUSY_TIMEOUT_MS 60000
#endif

#ifndef CONFIG_EA_DISPLAY_WIDTH
#define CONFIG_EA_DISPLAY_WIDTH 400
#endif

#ifndef CONFIG_EA_DISPLAY_HEIGHT
#define CONFIG_EA_DISPLAY_HEIGHT 600
#endif

/**
 * @brief 驱动上下文
 */
typedef struct {
    spi_device_handle_t spi;  /**< SPI 设备句柄 */
    bool inited;               /**< 初始化完成标志 */
} epd_ctx_t;

static epd_ctx_t s_epd;

/**
 * @brief SPI 互斥锁
 *
 * 用于多线程环境下保护 SPI 访问
 */
static SemaphoreHandle_t s_spi_mutex;

/**
 * @brief 根据旋转角度获取源图像像素
 *
 * @param frame 帧描述符
 * @param panel_x 面板X坐标
 * @param panel_y 面板Y坐标
 *
 * @return 源像素颜色，越界时返回白色
 */
static uint8_t epd_get_source_pixel(const display_frame_desc_t *frame,
                                    uint16_t panel_x,
                                    uint16_t panel_y)
{
    uint16_t src_x = 0;
    uint16_t src_y = 0;
    bool valid = true;

    switch (frame->rotation) {
        case DISPLAY_ROTATION_0:
            src_x = panel_x;
            src_y = panel_y;
            break;

        case DISPLAY_ROTATION_90:
            src_x = panel_y;
            src_y = (uint16_t)(frame->height - 1U - panel_x);
            break;

        case DISPLAY_ROTATION_180:
            src_x = (uint16_t)(frame->width - 1U - panel_x);
            src_y = (uint16_t)(frame->height - 1U - panel_y);
            break;

        case DISPLAY_ROTATION_270:
            src_x = (uint16_t)(frame->width - 1U - panel_y);
            src_y = panel_x;
            break;

        default:
            valid = false;
            break;
    }

    if (!valid || src_x >= frame->width || src_y >= frame->height) {
        return DISPLAY_COLOR_WHITE;
    }

    return frame->data[(size_t)src_y * frame->width + src_x];
}

/**
 * @brief 设置 DC 引脚电平
 *
 * @param is_data true=数据模式，false=命令模式
 */
static inline void epd_set_dc(bool is_data)
{
    gpio_set_level(CONFIG_EA_EPD_PIN_DC, is_data ? 1 : 0);
}

/**
 * @brief 设置 RST 引脚电平
 *
 * @param level 电平值
 */
static inline void epd_set_rst(uint32_t level)
{
    gpio_set_level(CONFIG_EA_EPD_PIN_RST, level);
}

/**
 * @brief 读取 BUSY 引脚电平
 *
 * @return true=忙碌，false=空闲
 */
static inline bool epd_is_busy(void)
{
    return gpio_get_level(CONFIG_EA_EPD_PIN_BUSY) == CONFIG_EA_EPD_BUSY_ACTIVE_LEVEL;
}

/**
 * @brief SPI 发送一个字节
 *
 * @param data 要发送的数据
 */
static void epd_spi_send_byte(uint8_t data)
{
    spi_transaction_t t = {
        .tx_buffer = &data,
        .length = 8,
    };
    spi_device_transmit(s_epd.spi, &t);
}

/**
 * @brief 发送命令
 *
 * @param cmd 命令码
 */
static void epd_write_cmd(uint8_t cmd)
{
    epd_set_dc(false);
    spi_transaction_t t = {
        .tx_buffer = &cmd,
        .length = 8,
    };
    spi_device_transmit(s_epd.spi, &t);
}

/**
 * @brief 发送数据
 *
 * @param data 数据字节
 */
static void epd_write_data(uint8_t data)
{
    epd_set_dc(true);
    spi_transaction_t t = {
        .tx_buffer = &data,
        .length = 8,
    };
    spi_device_transmit(s_epd.spi, &t);
}

/**
 * @brief DMA 方式发送多个数据字节
 *
 * 使用 DMA 队列提交并等待完成，确保数据完整传输。
 *
 * @param data 数据缓冲区
 * @param len 数据长度
 *
 * @return 操作结果
 */
static ea_err_t epd_write_data_buf_dma(const uint8_t *data, size_t len)
{
    if (len == 0) {
        return EA_OK;
    }

    epd_set_dc(true);

    size_t offset = 0;
    while (offset < len) {
        size_t chunk_len = len - offset;
        if (chunk_len > EPD_DMA_CHUNK_BYTES) {
            chunk_len = EPD_DMA_CHUNK_BYTES;
        }

        spi_transaction_t t = {
            .tx_buffer = data + offset,
            .length = chunk_len * 8,
        };

        esp_err_t err = spi_device_queue_trans(s_epd.spi, &t, portMAX_DELAY);
        if (err != ESP_OK) {
            ESP_LOGE(EPD_TAG, "DMA queue trans failed: %s", esp_err_to_name(err));
            return EA_ERR_DISPLAY_HW;
        }

        spi_transaction_t *ret_trans = NULL;
        err = spi_device_get_trans_result(s_epd.spi, &ret_trans, portMAX_DELAY);
        if (err != ESP_OK || ret_trans != &t) {
            ESP_LOGE(EPD_TAG, "DMA get result failed: %s", esp_err_to_name(err));
            return EA_ERR_DISPLAY_HW;
        }

        offset += chunk_len;
    }

    return EA_OK;
}

/**
 * @brief 颜色映射转换
 *
 * 将 8bit 颜色索引转换为驱动要求的格式。
 * GDEP040E01 使用 4bit 打包格式（2像素=1字节）。
 *
 * 映射关系：
 *   0x00 (BLACK)  -> 0x00
 *   0x11 (WHITE)  -> 0x01
 *   0x22 (YELLOW) -> 0x02
 *   0x33 (RED)    -> 0x03
 *   0x55 (BLUE)   -> 0x05
 *   0x66 (GREEN)  -> 0x06
 *
 * @param color 8bit 颜色索引
 *
 * @return 驱动颜色码 (4bit)
 */
uint8_t epd_color_map(uint8_t color)
{
    /**
     * 颜色索引高4位决定驱动码
     * 0x00 -> 0x00 (黑)
     * 0x11 -> 0x01 (白)
     * 0x22 -> 0x02 (黄)
     * 0x33 -> 0x03 (红)
     * 0x55 -> 0x05 (蓝)
     * 0x66 -> 0x06 (绿)
     */
    switch (color) {
        case DISPLAY_COLOR_BLACK:
            return 0x00;
        case DISPLAY_COLOR_WHITE:
            return 0x01;
        case DISPLAY_COLOR_YELLOW:
            return 0x02;
        case DISPLAY_COLOR_RED:
            return 0x03;
        case DISPLAY_COLOR_BLUE:
            return 0x05;
        case DISPLAY_COLOR_GREEN:
            return 0x06;
        default:
            return 0x01; /* 默认白色 */
    }
}

bool epd_wait_busy(uint32_t timeout_ms)
{
    uint32_t start = xTaskGetTickCount();

    while (epd_is_busy()) {
        uint32_t elapsed = (xTaskGetTickCount() - start) * portTICK_PERIOD_MS;
        if (elapsed > timeout_ms) {
            ESP_LOGE(EPD_TAG,
                     "Wait busy timeout, busy_pin=%d active=%d timeout_ms=%lu",
                     gpio_get_level(CONFIG_EA_EPD_PIN_BUSY),
                     CONFIG_EA_EPD_BUSY_ACTIVE_LEVEL,
                     (unsigned long)timeout_ms);
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    return true;
}

void epd_hw_reset(void)
{
    /**
     * 硬件复位序列：
     * 1. 拉低 RST 至少 10ms
     * 2. 拉高 RST
     * 3. 等待 120ms 让屏幕完成复位
     */
    epd_set_rst(0);
    vTaskDelay(pdMS_TO_TICKS(20));
    epd_set_rst(1);
    vTaskDelay(pdMS_TO_TICKS(120));
}

ea_err_t epd_init_sequence(void)
{
    /* 厂商 benchmark 初始化序列（按寄存器顺序对齐） */
    epd_write_cmd(0xAA);
    epd_write_data(0x49);
    epd_write_data(0x55);
    epd_write_data(0x20);
    epd_write_data(0x08);
    epd_write_data(0x09);
    epd_write_data(0x18);

    epd_write_cmd(EPD_CMD_PWR);
    epd_write_data(0x3F);

    epd_write_cmd(EPD_CMD_PSR);
    epd_write_data(0x5F);
    epd_write_data(0x69);

    epd_write_cmd(EPD_CMD_BTST1);
    epd_write_data(0x40);
    epd_write_data(0x1F);
    epd_write_data(0x1F);
    epd_write_data(0x2C);

    epd_write_cmd(EPD_CMD_BTST3);
    epd_write_data(0x6F);
    epd_write_data(0x1F);
    epd_write_data(0x1F);
    epd_write_data(0x22);

    epd_write_cmd(EPD_CMD_BTST2);
    epd_write_data(0x6F);
    epd_write_data(0x1F);
    epd_write_data(0x17);
    epd_write_data(0x17);

    epd_write_cmd(EPD_CMD_POFS);
    epd_write_data(0x00);
    epd_write_data(0x54);
    epd_write_data(0x00);
    epd_write_data(0x44);

    epd_write_cmd(EPD_CMD_TCON);
    epd_write_data(0x02);
    epd_write_data(0x00);

    epd_write_cmd(EPD_CMD_PLL);
    epd_write_data(0x08);

    epd_write_cmd(EPD_CMD_CDI);
    epd_write_data(0x3F);

    /* 控制器分辨率配置为 400x600（与业务层逻辑坐标一致） */
    epd_write_cmd(EPD_CMD_TRES);
    epd_write_data(0x01);
    epd_write_data(0x90);
    epd_write_data(0x02);
    epd_write_data(0x58);

    epd_write_cmd(EPD_CMD_PWS);
    epd_write_data(0x2F);

    epd_write_cmd(EPD_CMD_T_VDCS);
    epd_write_data(0x01);

    return EA_OK;
}

ea_err_t epd_driver_init(void)
{
    if (s_epd.inited) {
        return EA_OK;
    }

    /**
     * GPIO 初始化
     */
    gpio_config_t gpio_out_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_EA_EPD_PIN_DC) |
                        (1ULL << CONFIG_EA_EPD_PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&gpio_out_cfg);

    gpio_config_t gpio_in_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_EA_EPD_PIN_BUSY),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&gpio_in_cfg);

    /* 设置初始电平 */
    epd_set_rst(1);
    epd_set_dc(true);

    /**
     * SPI 总线初始化
     */
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = CONFIG_EA_EPD_PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = CONFIG_EA_EPD_PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = (CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT) / 2,
    };

    spi_device_interface_config_t dev_cfg = {
        .mode = 0,
        .clock_speed_hz = CONFIG_EA_EPD_SPI_FREQ_HZ,
        .spics_io_num = CONFIG_EA_EPD_PIN_CS,
        .queue_size = 1,
        .flags = SPI_DEVICE_NO_DUMMY,
    };

    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(EPD_TAG, "SPI bus init failed: %s", esp_err_to_name(err));
        return EA_ERR_SPI_INIT_FAILED;
    }

    err = spi_bus_add_device(SPI2_HOST, &dev_cfg, &s_epd.spi);
    if (err != ESP_OK) {
        ESP_LOGE(EPD_TAG, "SPI device add failed: %s", esp_err_to_name(err));
        return EA_ERR_SPI_INIT_FAILED;
    }

    s_spi_mutex = xSemaphoreCreateMutex();
    if (s_spi_mutex == NULL) {
        ESP_LOGE(EPD_TAG, "Create SPI mutex failed");
        return EA_ERR_NO_MEM;
    }

    /**
     * 硬件复位和初始化序列
     */
    epd_hw_reset();
    epd_init_sequence();

    s_epd.inited = true;
    ESP_LOGI(EPD_TAG,
             "Driver initialized, busy_active=%d busy_level=%d timeout_ms=%d",
             CONFIG_EA_EPD_BUSY_ACTIVE_LEVEL,
             gpio_get_level(CONFIG_EA_EPD_PIN_BUSY),
             CONFIG_EA_EPD_BUSY_TIMEOUT_MS);

    return EA_OK;
}

ea_err_t epd_driver_refresh_frame(const display_frame_desc_t *frame)
{
    if (!s_epd.inited) {
        return EA_ERR_DISPLAY_INIT;
    }

    if (frame == NULL || frame->data == NULL) {
        return EA_ERR_DISPLAY_PARAM;
    }

    ea_err_t ret = EA_OK;
    const uint16_t panel_width = CONFIG_EA_DISPLAY_WIDTH;
    const uint16_t panel_height = CONFIG_EA_DISPLAY_HEIGHT;
    const size_t pixel_count = (size_t)panel_width * (size_t)panel_height;

    if (frame->length < pixel_count) {
        return EA_ERR_DISPLAY_PARAM;
    }

    if (!((frame->rotation == DISPLAY_ROTATION_0 && frame->width == panel_width && frame->height == panel_height) ||
          (frame->rotation == DISPLAY_ROTATION_180 && frame->width == panel_width && frame->height == panel_height) ||
          (frame->rotation == DISPLAY_ROTATION_90 && frame->width == panel_height && frame->height == panel_width) ||
          (frame->rotation == DISPLAY_ROTATION_270 && frame->width == panel_height && frame->height == panel_width))) {
        ESP_LOGE(EPD_TAG,
                 "Invalid frame size for rotation=%d, frame=%ux%u panel=%ux%u",
                 (int)frame->rotation,
                 frame->width,
                 frame->height,
                 panel_width,
                 panel_height);
        return EA_ERR_DISPLAY_PARAM;
    }

    if (xSemaphoreTake(s_spi_mutex, portMAX_DELAY) != pdTRUE) {
        return EA_ERR_TIMEOUT;
    }

    /**
     * 线性顺序发送：按面板坐标扫描，依据 rotation 映射源像素。
     */
    epd_write_cmd(EPD_CMD_DTM);
    for (uint16_t y = 0; y < panel_height; y++) {
        for (uint16_t x = 0; x < panel_width; x += 2U) {
            uint8_t p1 = epd_get_source_pixel(frame, x, y);
            uint8_t p2 = epd_get_source_pixel(frame, (uint16_t)(x + 1U), y);
            uint8_t c1 = epd_color_map(p1) & 0x0FU;
            uint8_t c2 = epd_color_map(p2) & 0x0FU;
            epd_write_data((uint8_t)((c1 << 4U) | c2));
        }

        if ((y & 0x0FU) == 0U) {
            vTaskDelay(1);
        }
    }

    epd_write_cmd(EPD_CMD_PON);

    if (!epd_wait_busy(CONFIG_EA_EPD_BUSY_TIMEOUT_MS)) {
        ESP_LOGE(EPD_TAG, "Power on timeout");
        ret = EA_ERR_DISPLAY_HW;
        goto exit;
    }

    epd_write_cmd(EPD_CMD_BTST2);
    epd_write_data(0x6F);
    epd_write_data(0x1F);
    epd_write_data(0x17);
    epd_write_data(0x27);

    epd_write_cmd(EPD_CMD_DRF);
    epd_write_data(0x00);

    if (!epd_wait_busy(CONFIG_EA_EPD_BUSY_TIMEOUT_MS)) {
        ESP_LOGE(EPD_TAG, "Refresh timeout");
        ret = EA_ERR_DISPLAY_HW;
        goto exit;
    }

    epd_write_cmd(EPD_CMD_POF);
    epd_write_data(0x00);
    if (!epd_wait_busy(CONFIG_EA_EPD_BUSY_TIMEOUT_MS)) {
        ESP_LOGE(EPD_TAG, "Power off timeout");
        ret = EA_ERR_DISPLAY_HW;
    }

exit:
    xSemaphoreGive(s_spi_mutex);
    return ret;
}

ea_err_t epd_driver_refresh_region(const display_region_desc_t *region)
{
    (void)region;
    return EA_ERR_NOT_SUPPORTED;
}

ea_err_t epd_driver_set_power(display_power_state_t state)
{
    if (!s_epd.inited) {
        return EA_ERR_DISPLAY_INIT;
    }

    if (xSemaphoreTake(s_spi_mutex, portMAX_DELAY) != pdTRUE) {
        return EA_ERR_TIMEOUT;
    }

    switch (state) {
        case DISPLAY_POWER_OFF:
            epd_write_cmd(EPD_CMD_POF);
            break;

        case DISPLAY_POWER_ON:
            epd_write_cmd(EPD_CMD_PON);
            epd_wait_busy(CONFIG_EA_EPD_BUSY_TIMEOUT_MS);
            break;

        case DISPLAY_POWER_SLEEP:
            epd_write_cmd(EPD_CMD_DSLP);
            epd_write_data(0xA5);
            break;

        default:
            break;
    }

    xSemaphoreGive(s_spi_mutex);

    return EA_OK;
}

ea_err_t epd_driver_recover(void)
{
    if (!s_epd.inited) {
        return EA_ERR_DISPLAY_INIT;
    }

    if (xSemaphoreTake(s_spi_mutex, portMAX_DELAY) != pdTRUE) {
        return EA_ERR_TIMEOUT;
    }

    epd_hw_reset();
    epd_init_sequence();

    xSemaphoreGive(s_spi_mutex);

    return EA_OK;
}

const display_driver_t *epd_gdep040e01_get_driver(void)
{
    static const display_driver_t driver = {
        .init = epd_driver_init,
        .refresh_frame = epd_driver_refresh_frame,
        .refresh_region = epd_driver_refresh_region,
        .set_power = epd_driver_set_power,
        .recover = epd_driver_recover,
    };

    return &driver;
}

bool epd_spi_acquire(uint32_t timeout_ms)
{
    if (s_spi_mutex == NULL) {
        return false;
    }
    if (timeout_ms == 0U) {
        return xSemaphoreTake(s_spi_mutex, portMAX_DELAY) == pdTRUE;
    }
    return xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void epd_spi_release(void)
{
    if (s_spi_mutex != NULL) {
        xSemaphoreGive(s_spi_mutex);
    }
}
