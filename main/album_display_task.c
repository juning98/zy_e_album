#include "album_display_task.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "album_ui.h"
#include "display.h"
#include "ea_crc32.h"
#include "ea_err.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "album_display_task";

/** 显示任务单块下载最大重试次数 */
#define DISPLAY_TASK_MAX_RETRIES 3

/** 相册业务 NVS 命名空间 */
#define ALBUM_NVS_NAMESPACE "album"

/** 最近成功显示任务编码 NVS 键 */
#define ALBUM_NVS_KEY_LAST_DISPLAY "last_disp_code"

static void save_last_display_code(const char *display_code);

/**
 * @brief 将服务端调色板字节转换为设备端 display_color_t
 *
 * 服务端调色板：BLACK=0x00, WHITE=0xFF, YELLOW=0xFC,
 *               RED=0xE0, BLUE=0x03, GREEN=0x1C
 * 设备端调色板：BLACK=0x00, WHITE=0x11, YELLOW=0x22,
 *               RED=0x33, BLUE=0x55, GREEN=0x66
 *
 * @param pixel 服务端像素字节
 *
 * @return 设备端显示颜色
 */
static display_color_t stream_to_display_color(uint8_t pixel)
{
    switch (pixel) {
        case 0x00: return DISPLAY_COLOR_BLACK;
        case 0xFF: return DISPLAY_COLOR_WHITE;
        case 0xFC: return DISPLAY_COLOR_YELLOW;
        case 0xE0: return DISPLAY_COLOR_RED;
        case 0x03: return DISPLAY_COLOR_BLUE;
        case 0x1C: return DISPLAY_COLOR_GREEN;
        default:   return DISPLAY_COLOR_WHITE;
    }
}

/**
 * @brief 将服务端像素流转换为设备端帧缓冲格式
 *
 * @param frame_buf 帧缓冲区
 * @param stream_data 服务端原始像素流
 * @param pixel_count 像素总数
 *
 * @return 无
 */
static void convert_stream_to_framebuffer(uint8_t *frame_buf,
                                          const uint8_t *stream_data,
                                          size_t pixel_count)
{
    for (size_t i = 0; i < pixel_count; i++) {
        frame_buf[i] = (uint8_t)stream_to_display_color(stream_data[i]);
    }
}

/**
 * @brief 保存最近一次成功显示的任务编码
 *
 * @param display_code 显示任务编码
 *
 * @return 无
 */
static void save_last_display_code(const char *display_code)
{
    if (display_code == NULL || display_code[0] == '\0') {
        return;
    }

    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(ALBUM_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Open album NVS failed: %s", esp_err_to_name(err));
        return;
    }

    err = nvs_set_str(nvs, ALBUM_NVS_KEY_LAST_DISPLAY, display_code);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Save last display code failed: %s", esp_err_to_name(err));
    }
}

bool album_display_task_load_last_code(char *out_display_code, size_t out_len)
{
    if (out_display_code == NULL || out_len == 0U) {
        return false;
    }

    out_display_code[0] = '\0';

    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(ALBUM_NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        return false;
    }

    size_t len = out_len;
    err = nvs_get_str(nvs, ALBUM_NVS_KEY_LAST_DISPLAY, out_display_code, &len);
    nvs_close(nvs);

    return (err == ESP_OK && out_display_code[0] != '\0');
}

void album_display_task_process(const display_task_info_t *task)
{
    if (task == NULL || task->display_code[0] == '\0') {
        return;
    }

    const uint16_t panel_width = CONFIG_EA_DISPLAY_WIDTH;
    const uint16_t panel_height = CONFIG_EA_DISPLAY_HEIGHT;
    const size_t framebuffer_size = (size_t)panel_width * panel_height;

    ESP_LOGI(TAG, "Processing display task: code=%s %dx%d blocks=%d total=%d",
             task->display_code, task->width, task->height,
             task->block_count, task->total_size);

    display_task_info_t detail;
    ea_err_t err = device_client_fetch_display_info(task->display_code, &detail);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Fetch display info failed: %d", err);
        return;
    }

    if (detail.display_code[0] == '\0') {
        snprintf(detail.display_code, sizeof(detail.display_code), "%s", task->display_code);
    }

    int image_width = (detail.width > 0) ? detail.width : task->width;
    int image_height = (detail.height > 0) ? detail.height : task->height;
    int total_size = (detail.total_size > 0) ? detail.total_size : task->total_size;

    if (image_width <= 0 || image_height <= 0 || total_size <= 0) {
        ESP_LOGE(TAG, "Invalid image metadata: width=%d height=%d total=%d",
                 image_width, image_height, total_size);
        return;
    }

    size_t image_pixel_count = (size_t)image_width * (size_t)image_height;
    if (image_pixel_count != (size_t)total_size || image_pixel_count > framebuffer_size) {
        ESP_LOGE(TAG, "Image metadata conflict: pixels=%u total=%d panel=%u",
                 (unsigned)image_pixel_count, total_size, (unsigned)framebuffer_size);
        return;
    }

    size_t block_capacity = sizeof(detail.blocks) / sizeof(detail.blocks[0]);
    if (detail.block_count <= 0 || detail.block_count > (int)block_capacity) {
        ESP_LOGE(TAG, "Invalid block_count=%d capacity=%u",
                 detail.block_count, (unsigned)block_capacity);
        return;
    }

    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed before getting framebuffer");
        return;
    }

    album_ui_run_anti_burn_cycle_if_needed();

    uint8_t *frame_buf = display_get_framebuffer();
    if (frame_buf == NULL) {
        ESP_LOGE(TAG, "Frame buffer not available");
        return;
    }

    memset(frame_buf, DISPLAY_COLOR_WHITE, framebuffer_size);

    size_t total_downloaded = 0;

    for (int i = 0; i < detail.block_count; i++) {
        size_t block_len = 0;
        int retry_count = 0;
        bool block_ok = false;

        if (detail.blocks[i].offset < 0 || detail.blocks[i].length <= 0) {
            ESP_LOGE(TAG, "Invalid block %d range: offset=%d len=%d",
                     i, detail.blocks[i].offset, detail.blocks[i].length);
            return;
        }

        size_t block_offset = (size_t)detail.blocks[i].offset;
        size_t expected_len = (size_t)detail.blocks[i].length;
        if (block_offset > (size_t)total_size || expected_len > ((size_t)total_size - block_offset)) {
            ESP_LOGE(TAG, "Block %d overflow: offset=%u len=%u total=%u",
                     i, (unsigned)block_offset, (unsigned)expected_len, (unsigned)total_size);
            return;
        }

        uint8_t *block_buf = heap_caps_malloc(expected_len, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (block_buf == NULL) {
            ESP_LOGE(TAG, "Block %d alloc failed (%u bytes)", i, (unsigned)expected_len);
            return;
        }

        while (retry_count < DISPLAY_TASK_MAX_RETRIES && !block_ok) {
            block_len = 0;
            err = device_client_download_block(detail.display_code, i,
                                              block_buf, expected_len, &block_len);
            if (err != EA_OK) {
                retry_count++;
                ESP_LOGW(TAG, "Block %d download failed (retry %d/%d): %d",
                         i, retry_count, DISPLAY_TASK_MAX_RETRIES, err);
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            block_ok = true;
        }

        if (!block_ok) {
            ESP_LOGE(TAG, "Block %d download failed after %d retries", i, DISPLAY_TASK_MAX_RETRIES);
            heap_caps_free(block_buf);
            return;
        }

        if (block_len != expected_len) {
            ESP_LOGE(TAG, "Block %d length mismatch: actual=%u expected=%u",
                     i, (unsigned)block_len, (unsigned)expected_len);
            heap_caps_free(block_buf);
            return;
        }

        uint32_t calc_crc32 = ea_crc32(block_buf, block_len);
        if (calc_crc32 != detail.blocks[i].crc32) {
            ESP_LOGE(TAG, "Block %d CRC mismatch: calc=0x%08X expected=0x%08X",
                     i, calc_crc32, detail.blocks[i].crc32);
            heap_caps_free(block_buf);
            return;
        }

        memcpy(frame_buf + block_offset, block_buf, block_len);
        heap_caps_free(block_buf);
        total_downloaded += block_len;

        err = device_client_complete_block(detail.display_code, i);
        if (err != EA_OK) {
            ESP_LOGW(TAG, "Block %d complete report failed: %d", i, err);
        }

        ESP_LOGI(TAG, "Block %d/%d downloaded, offset=%u len=%u total=%u",
                 i, detail.block_count - 1,
                 (unsigned)detail.blocks[i].offset, (unsigned)block_len,
                 (unsigned)total_downloaded);
    }

    if (total_downloaded != (size_t)total_size) {
        ESP_LOGE(TAG, "Downloaded size mismatch: actual=%u expected=%u",
                 (unsigned)total_downloaded, (unsigned)total_size);
        return;
    }

    /* 服务端字节流转为设备端帧缓冲格式（按整帧像素转换） */
    convert_stream_to_framebuffer(frame_buf, frame_buf, (size_t)total_size);

    display_rotation_t rotation = DISPLAY_ROTATION_0;
    if (image_width > image_height) {
        rotation = DISPLAY_ROTATION_90;
        ESP_LOGI(TAG, "Landscape image (%dx%d), rotating 90 degrees",
                 image_width, image_height);
    } else {
        ESP_LOGI(TAG, "Portrait image (%dx%d), no rotation",
                 image_width, image_height);
    }

    display_frame_desc_t frame = {
        .data = frame_buf,
        .length = (size_t)total_size,
        .width = (uint16_t)image_width,
        .height = (uint16_t)image_height,
        .full_refresh = true,
        .rotation = rotation,
    };

    err = display_refresh_sync(&frame, 60000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Display refresh failed: %d", err);
        return;
    }

    ESP_LOGI(TAG, "Display refresh completed for task: %s", detail.display_code);

    err = device_client_complete_display(detail.display_code);
    if (err != EA_OK) {
        ESP_LOGW(TAG, "Complete display task failed: %d", err);
    } else {
        ESP_LOGI(TAG, "Display task completed: %s", detail.display_code);
        save_last_display_code(detail.display_code);
    }
}
