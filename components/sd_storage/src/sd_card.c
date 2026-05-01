/**
 * @file sd_card.c
 * @brief SD 卡驱动实现
 *
 * 本模块实现 SD 卡的轮询式非阻塞初始化。
 * 使用 SPI 模式通信，通过 SPI3_HOST 与 SD 卡交互。
 *
 * ESP-IDF v6.0 兼容版本。
 */

#include "sd_card.h"
#include "ea_err.h"
#include "ea_log.h"

#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"

#include <string.h>

/* ==================== 常量定义 ==================== */

/** 模块日志标签 */
static const char *TAG = "SD_CARD";

/** 默认 SPI MOSI 引脚（避开 PSRAM） */
#define DEFAULT_SPI_MOSI 39

/** 默认 SPI MISO 引脚（避开 PSRAM） */
#define DEFAULT_SPI_MISO 41

/** 默认 SPI CLK 引脚（避开 PSRAM） */
#define DEFAULT_SPI_CLK 40

/** 默认 SPI CS 引脚（避开 PSRAM） */
#define DEFAULT_SPI_CS 42

/** 默认挂载点 */
#define DEFAULT_MOUNT_POINT "/sdcard"

/** 默认最大文件数 */
#define DEFAULT_MAX_FILES 5

/** SPI 主机号 */
#define SD_SPI_HOST SPI3_HOST

/* ==================== 静态变量 ==================== */

/** 模块是否已初始化 */
static bool s_initialized = false;

/** SD 卡配置 */
static sd_card_config_t s_config = {0};

/** 当前轮询状态 */
static sd_poll_state_t s_poll_state = SD_POLL_STATE_IDLE;

/** 是否已挂载 */
static bool s_is_mounted = false;

/** 当前重试次数 */
static uint32_t s_retry_count = 0;

/** 最后一次错误码 */
static ea_err_t s_last_error = EA_OK;

/** SD 卡句柄 */
static sdmmc_card_t *s_card = NULL;

/* ==================== 内部函数声明 ==================== */

/**
 * @brief 执行挂载步骤
 *
 * @return 操作结果
 */
static ea_err_t do_mount(void);

/**
 * @brief 更新 SD 卡容量信息
 */
static void update_capacity_info(void);

/* ==================== 公开 API 实现 ==================== */

ea_err_t sd_card_get_default_config(sd_card_config_t *config)
{
    if (config == NULL) {
        return EA_ERR_INVALID;
    }

    config->spi_mosi = DEFAULT_SPI_MOSI;
    config->spi_miso = DEFAULT_SPI_MISO;
    config->spi_clk = DEFAULT_SPI_CLK;
    config->spi_cs = DEFAULT_SPI_CS;
    config->mount_point = DEFAULT_MOUNT_POINT;
    config->max_files = DEFAULT_MAX_FILES;

    return EA_OK;
}

ea_err_t sd_card_init(const sd_card_config_t *config)
{
    // 检查是否已初始化
    if (s_initialized) {
        EA_LOGW(TAG, "SD card module already initialized");
        return EA_ERR_STATE;
    }

    // 保存配置
    if (config != NULL) {
        s_config = *config;
    } else {
        // 使用默认配置
        sd_card_get_default_config(&s_config);
    }

    // 验证配置参数
    if (s_config.spi_mosi < 0 || s_config.spi_miso < 0 ||
        s_config.spi_clk < 0 || s_config.spi_cs < 0) {
        EA_LOGE(TAG, "Invalid GPIO configuration");
        return EA_ERR_INVALID;
    }

    if (s_config.mount_point == NULL) {
        s_config.mount_point = DEFAULT_MOUNT_POINT;
    }

    // 初始化状态
    s_poll_state = SD_POLL_STATE_IDLE;
    s_is_mounted = false;
    s_retry_count = 0;
    s_last_error = EA_OK;
    s_card = NULL;

    s_initialized = true;

    EA_LOGI(TAG, "SD card module initialized");
    EA_LOGI(TAG, "SPI GPIO: MOSI=%d, MISO=%d, CLK=%d, CS=%d",
            s_config.spi_mosi, s_config.spi_miso, s_config.spi_clk, s_config.spi_cs);

    return EA_OK;
}

sd_poll_state_t sd_card_init_poll(void)
{
    // 检查是否已初始化
    if (!s_initialized) {
        EA_LOGE(TAG, "SD card module not initialized");
        s_poll_state = SD_POLL_STATE_FAILED;
        s_last_error = EA_ERR_NOT_INITIALIZED;
        return s_poll_state;
    }

    // 根据当前状态执行相应步骤
    switch (s_poll_state) {
    case SD_POLL_STATE_IDLE:
        // 开始初始化，进入 SPI 初始化状态
        EA_LOGI(TAG, "Starting SD card initialization");
        s_poll_state = SD_POLL_STATE_SPI_INIT;
        s_retry_count = 0;
        break;

    case SD_POLL_STATE_SPI_INIT:
        // ESP-IDF v6.0: SPI 初始化和挂载合并在 esp_vfs_fat_sdspi_mount 中
        // 跳过单独的 SPI 初始化步骤，直接进入卡检测
        s_poll_state = SD_POLL_STATE_CARD_DETECT;
        s_retry_count = 0;
        break;

    case SD_POLL_STATE_CARD_DETECT:
        // 执行挂载（包含卡检测）
        {
            ea_err_t err = do_mount();
            if (err == EA_OK) {
                EA_LOGI(TAG, "SD card mounted successfully");
                s_poll_state = SD_POLL_STATE_DONE;
                s_is_mounted = true;
                update_capacity_info();
            } else if (err == EA_ERR_SD_NO_CARD) {
                // 无卡，等待插入
                EA_LOGD(TAG, "No SD card detected, waiting...");
                // 保持当前状态，下次继续检测
            } else {
                // 其他错误
                s_retry_count++;
                if (s_retry_count >= SD_CARD_MAX_RETRY_COUNT) {
                    EA_LOGE(TAG, "Mount failed after %d retries", s_retry_count);
                    s_poll_state = SD_POLL_STATE_FAILED;
                    s_last_error = err;
                } else {
                    EA_LOGW(TAG, "Mount failed, retry %d/%d", s_retry_count, SD_CARD_MAX_RETRY_COUNT);
                }
            }
        }
        break;

    case SD_POLL_STATE_MOUNT:
        // 挂载状态在 CARD_DETECT 阶段完成
        break;

    case SD_POLL_STATE_DONE:
        // 已完成，不做任何操作
        break;

    case SD_POLL_STATE_FAILED:
        // 已失败，不做任何操作
        break;

    default:
        EA_LOGE(TAG, "Unknown poll state: %d", s_poll_state);
        s_poll_state = SD_POLL_STATE_FAILED;
        s_last_error = EA_ERR_STATE;
        break;
    }

    return s_poll_state;
}

ea_err_t sd_card_deinit(void)
{
    // 检查是否已初始化
    if (!s_initialized) {
        EA_LOGW(TAG, "SD card module not initialized");
        return EA_ERR_NOT_INITIALIZED;
    }

    ea_err_t ret = EA_OK;

    // 如果已挂载，先卸载文件系统
    if (s_is_mounted) {
        // ESP-IDF v6.0: 使用 esp_vfs_fat_sdcard_unmount
        esp_err_t err = esp_vfs_fat_sdcard_unmount(s_config.mount_point, s_card);
        if (err != ESP_OK) {
            EA_LOGW(TAG, "Failed to unmount filesystem: %s", esp_err_to_name(err));
            ret = EA_ERR_SD_UNMOUNT_FAILED;
        } else {
            EA_LOGI(TAG, "Filesystem unmounted");
        }
        s_is_mounted = false;
    }

    // 释放 SPI 总线
    esp_err_t err = spi_bus_free(SD_SPI_HOST);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        EA_LOGW(TAG, "Failed to free SPI bus: %s", esp_err_to_name(err));
    }

    // 重置状态
    s_poll_state = SD_POLL_STATE_IDLE;
    s_card = NULL;
    s_initialized = false;

    EA_LOGI(TAG, "SD card module deinitialized");
    return ret;
}

bool sd_card_is_mounted(void)
{
    return s_is_mounted;
}

sd_poll_state_t sd_card_get_poll_state(void)
{
    return s_poll_state;
}

ea_err_t sd_card_get_status(sd_card_status_t *status)
{
    if (status == NULL) {
        return EA_ERR_INVALID;
    }

    status->poll_state = s_poll_state;
    status->is_mounted = s_is_mounted;
    status->retry_count = s_retry_count;
    status->last_error = s_last_error;

    // 获取容量信息
    if (s_is_mounted && s_card != NULL) {
        status->total_size_kb = (uint32_t)(s_card->csd.capacity / 1024);
        // 可用空间需要通过文件系统获取，这里简化处理
        status->free_size_kb = 0;  // TODO: 通过 f_getfree() 获取
    } else {
        status->total_size_kb = 0;
        status->free_size_kb = 0;
    }

    return EA_OK;
}

ea_err_t sd_card_reset(void)
{
    // 如果已挂载，先卸载
    if (s_is_mounted) {
        esp_vfs_fat_sdcard_unmount(s_config.mount_point, s_card);
        s_is_mounted = false;
    }

    // 释放 SPI 总线
    spi_bus_free(SD_SPI_HOST);

    // 重置状态
    s_poll_state = SD_POLL_STATE_IDLE;
    s_retry_count = 0;
    s_last_error = EA_OK;
    s_card = NULL;

    EA_LOGI(TAG, "SD card module reset");
    return EA_OK;
}

const char *sd_poll_state_to_str(sd_poll_state_t state)
{
    switch (state) {
    case SD_POLL_STATE_IDLE:        return "IDLE";
    case SD_POLL_STATE_SPI_INIT:    return "SPI_INIT";
    case SD_POLL_STATE_CARD_DETECT: return "CARD_DETECT";
    case SD_POLL_STATE_MOUNT:       return "MOUNT";
    case SD_POLL_STATE_DONE:        return "DONE";
    case SD_POLL_STATE_FAILED:      return "FAILED";
    default:                        return "UNKNOWN";
    }
}

/* ==================== 内部函数实现 ==================== */

static ea_err_t do_mount(void)
{
    // ESP-IDF v6.0: 配置 SDSPI 设备
    sdspi_device_config_t device_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
    device_cfg.host_id = SD_SPI_HOST;
    device_cfg.gpio_cs = s_config.spi_cs;

    // 配置 SDMMC 主机
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SD_SPI_HOST;

    // 配置 SPI 总线
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = s_config.spi_mosi,
        .miso_io_num = s_config.spi_miso,
        .sclk_io_num = s_config.spi_clk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };

    // 配置 FAT 挂载
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = s_config.max_files,
        .allocation_unit_size = 16 * 1024,
    };

    // ESP-IDF v6.0: 使用 esp_vfs_fat_sdspi_mount
    // 此函数会自动初始化 SPI 总线、检测卡、挂载文件系统
    esp_err_t ret = esp_vfs_fat_sdspi_mount(s_config.mount_point, &host, &device_cfg, &mount_config, &s_card);

    if (ret == ESP_OK) {
        EA_LOGI(TAG, "SD card mounted at %s", s_config.mount_point);
        return EA_OK;
    } else if (ret == ESP_ERR_NOT_FOUND) {
        // 无卡
        return EA_ERR_SD_NO_CARD;
    } else {
        EA_LOGE(TAG, "Failed to mount SD card: %s", esp_err_to_name(ret));
        return EA_ERR_SD_MOUNT_FAILED;
    }
}

static void update_capacity_info(void)
{
    if (s_card == NULL) {
        return;
    }

    // 打印卡信息
    EA_LOGI(TAG, "Card type: %s", s_card->is_sdio ? "SDIO" : (s_card->is_mmc ? "MMC" : "SD"));
    EA_LOGI(TAG, "Card name: %s", s_card->cid.name);

    // 打印容量信息
    uint64_t total_bytes = (uint64_t)s_card->csd.capacity * s_card->csd.sector_size;
    EA_LOGI(TAG, "Total capacity: %llu bytes (%.2f MB)", total_bytes, (double)total_bytes / (1024 * 1024));
}
