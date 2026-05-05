/**
 * @file album_ota.c
 * @brief OTA 固件更新模块实现
 *
 * 本模块实现固件版本检查、下载和安装的完整流程。
 * 与心跳模块完全独立，仅在启动时检查一次。
 */

#include "album_ota.h"

#include <string.h>
#include <stdio.h>

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_ota_ops.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ea_err.h"
#include "ea_log.h"

/* ==================== 常量定义 ==================== */

/** 模块日志标签 */
static const char *TAG = "ALBUM_OTA";

/** 固件检查 API 路径 */
#define API_FIRMWARE_CHECK_PATH "/v1/album/devices/client/firmware/check"

/** OTA 任务栈大小 */
#define OTA_TASK_STACK_SIZE CONFIG_EA_OTA_TASK_STACK_SIZE

/** OTA 任务优先级 */
#define OTA_TASK_PRIORITY CONFIG_EA_OTA_TASK_PRIORITY

/** HTTP 响应缓冲区大小 */
#define HTTP_RESP_BUF_SIZE 2048

/** 版本号最大长度 */
#define VERSION_MAX_LEN 32

/** URL 最大长度 */
#define URL_MAX_LEN 256

/* ==================== 静态变量 ==================== */

/** 当前 OTA 状态 */
static album_ota_state_t s_ota_state = ALBUM_OTA_IDLE;

/** 下载进度百分比 */
static int s_ota_progress = 0;

/** OTA 任务句柄 */
static TaskHandle_t s_ota_task_handle = NULL;

/** HTTP 响应缓冲区 */
static char s_resp_buf[HTTP_RESP_BUF_SIZE];

/** HTTP 响应已接收长度 */
static int s_resp_len = 0;

/** OTA 进度回调 */
static album_ota_progress_cb_t s_progress_cb = NULL;

/** OTA 进度回调用户数据 */
static void *s_progress_cb_data = NULL;

/* ==================== 内部函数声明 ==================== */

/**
 * @brief OTA 检查任务函数
 */
static void ota_check_task(void *pvParameters);

/**
 * @brief 向服务端查询固件版本信息
 *
 * @param[out] info 版本信息输出
 *
 * @return 查询结果
 */
static ea_err_t firmware_check_request(album_ota_info_t *info);

/**
 * @brief 执行 OTA 固件下载并写入分区
 *
 * @param url 固件下载 URL
 *
 * @return 下载结果
 */
static ea_err_t firmware_download_and_install(const char *url);

/**
 * @brief HTTP 事件处理器
 */
static esp_err_t http_event_handler(esp_http_client_event_t *evt);

/* ==================== 公开 API 实现 ==================== */

void album_ota_register_progress_cb(album_ota_progress_cb_t callback, void *user_data)
{
    s_progress_cb = callback;
    s_progress_cb_data = user_data;
}

/** 通知进度变化 */
static void notify_progress(int progress, album_ota_state_t state)
{
    s_ota_progress = progress;
    s_ota_state = state;
    if (s_progress_cb != NULL) {
        s_progress_cb(progress, state, s_progress_cb_data);
    }
}

ea_err_t album_ota_start_check(void)
{
    // 已有任务在运行
    if (s_ota_task_handle != NULL) {
        EA_LOGW(TAG, "OTA check already in progress");
        return EA_ERR_STATE;
    }

    s_ota_state = ALBUM_OTA_CHECKING;
    s_ota_progress = 0;

    BaseType_t ret = xTaskCreatePinnedToCore(
        ota_check_task,
        "album_ota",
        OTA_TASK_STACK_SIZE,
        NULL,
        OTA_TASK_PRIORITY,
        &s_ota_task_handle,
        1
    );

    if (ret != pdPASS) {
        EA_LOGE(TAG, "Failed to create OTA task");
        s_ota_state = ALBUM_OTA_FAILED;
        s_ota_task_handle = NULL;
        return EA_ERR_NO_MEM;
    }

    return EA_OK;
}

album_ota_state_t album_ota_get_state(void)
{
    return s_ota_state;
}

int album_ota_get_progress(void)
{
    if (s_ota_state == ALBUM_OTA_DOWNLOADING ||
        s_ota_state == ALBUM_OTA_UPDATING) {
        return s_ota_progress;
    }
    return 0;
}

ea_err_t album_ota_confirm(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == NULL) {
        EA_LOGE(TAG, "Failed to get running partition");
        return EA_ERR_INVALID;
    }

    esp_ota_img_states_t ota_state;
    if (esp_ota_get_state_partition(running, &ota_state) != ESP_OK) {
        EA_LOGE(TAG, "Failed to get OTA state");
        return EA_ERR_INVALID;
    }

    if (ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
        EA_LOGI(TAG, "Confirming OTA update, marking app valid");
        esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
        if (err != ESP_OK) {
            EA_LOGE(TAG, "Failed to confirm OTA: %s", esp_err_to_name(err));
            return EA_ERR_INVALID;
        }
        return EA_OK;
    }

    EA_LOGI(TAG, "No pending OTA confirmation needed (state=%d)", ota_state);
    return EA_OK;
}

bool album_ota_is_pending_confirm(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == NULL) {
        return false;
    }

    esp_ota_img_states_t ota_state;
    if (esp_ota_get_state_partition(running, &ota_state) != ESP_OK) {
        return false;
    }

    return (ota_state == ESP_OTA_IMG_PENDING_VERIFY);
}

/* ==================== 内部函数实现 ==================== */

static void ota_check_task(void *pvParameters)
{
    (void)pvParameters;

    EA_LOGI(TAG, "OTA check task started");

    // 检查当前是否为待确认状态
    if (album_ota_is_pending_confirm()) {
        EA_LOGI(TAG, "Running from OTA partition, confirming app valid");
        ea_err_t err = album_ota_confirm();
        if (err == EA_OK) {
            EA_LOGI(TAG, "OTA confirmed, app marked valid");
        } else {
            EA_LOGE(TAG, "OTA confirmation failed, will rollback on next reboot");
        }
        notify_progress(0, ALBUM_OTA_IDLE);
        s_ota_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    // 查询服务端版本信息
    notify_progress(0, ALBUM_OTA_CHECKING);
    album_ota_info_t info = {0};
    ea_err_t err = firmware_check_request(&info);

    if (err != EA_OK) {
        EA_LOGW(TAG, "Firmware check failed: %d", err);
        notify_progress(0, ALBUM_OTA_FAILED);
        s_ota_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    if (!info.need_update) {
        EA_LOGI(TAG, "Firmware is up to date (current: %s)", CONFIG_EA_FIRMWARE_VERSION);
        notify_progress(0, ALBUM_OTA_IDLE);
        s_ota_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    EA_LOGI(TAG, "New firmware available: %s -> %s",
            CONFIG_EA_FIRMWARE_VERSION, info.latest_version);
    EA_LOGI(TAG, "Download URL: %s", info.firmware_url);
    notify_progress(5, ALBUM_OTA_UPDATING);
    err = firmware_download_and_install(info.firmware_url);

    if (err != EA_OK) {
        EA_LOGE(TAG, "Firmware download/install failed: %d", err);
        notify_progress(0, ALBUM_OTA_FAILED);
        s_ota_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    notify_progress(100, ALBUM_OTA_DOWNLOAD_DONE);
    EA_LOGI(TAG, "Firmware downloaded, restarting in 3 seconds...");

    vTaskDelay(pdMS_TO_TICKS(3000));
    esp_restart();

    // 不会到达
    s_ota_task_handle = NULL;
    vTaskDelete(NULL);
}

static ea_err_t firmware_check_request(album_ota_info_t *info)
{
    if (info == NULL) {
        return EA_ERR_INVALID;
    }

    memset(info, 0, sizeof(album_ota_info_t));

    // 获取 MAC 地址
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char mac_str[18] = {0};
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    // 构建请求 JSON
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return EA_ERR_NO_MEM;
    }
    cJSON_AddStringToObject(root, "model", CONFIG_EA_DEVICE_MODEL);
    cJSON_AddStringToObject(root, "currentVersion", CONFIG_EA_FIRMWARE_VERSION);
    cJSON_AddStringToObject(root, "mac", mac_str);

    char *payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (payload == NULL) {
        return EA_ERR_NO_MEM;
    }

    // 发送 HTTP POST
    s_resp_len = 0;
    memset(s_resp_buf, 0, sizeof(s_resp_buf));

    char url[URL_MAX_LEN + sizeof(API_FIRMWARE_CHECK_PATH)];
    snprintf(url, sizeof(url), "%s%s", CONFIG_EA_API_BASE_URL, API_FIRMWARE_CHECK_PATH);

    esp_http_client_config_t http_cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .event_handler = http_event_handler,
        .user_data = s_resp_buf,
        .timeout_ms = 10000,
    };

    esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
    if (client == NULL) {
        cJSON_free(payload);
        return EA_ERR_SD_MOUNT_FAILED;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Connection", "close");
    esp_http_client_set_post_field(client, payload, strlen(payload));

    esp_err_t err = esp_http_client_perform(client);
    int status_code = esp_http_client_get_status_code(client);

    cJSON_free(payload);
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        EA_LOGE(TAG, "Firmware check HTTP request failed: %s", esp_err_to_name(err));
        return EA_ERR_SD_MOUNT_FAILED;
    }

    if (status_code != 200) {
        EA_LOGE(TAG, "Firmware check returned status %d", status_code);
        return EA_ERR_SD_MOUNT_FAILED;
    }

    // 解析响应 JSON
    cJSON *resp = cJSON_Parse(s_resp_buf);
    if (resp == NULL) {
        EA_LOGE(TAG, "Failed to parse firmware check response");
        return EA_ERR_INVALID;
    }

    cJSON *need_update = cJSON_GetObjectItem(resp, "needUpdate");
    if (need_update != NULL && cJSON_IsTrue(need_update)) {
        info->need_update = true;

        cJSON *version = cJSON_GetObjectItem(resp, "version");
        if (version != NULL && cJSON_IsString(version)) {
            snprintf(info->latest_version, sizeof(info->latest_version),
                     "%s", version->valuestring);
        }

        cJSON *url_item = cJSON_GetObjectItem(resp, "url");
        if (url_item != NULL && cJSON_IsString(url_item)) {
            snprintf(info->firmware_url, sizeof(info->firmware_url),
                     "%s", url_item->valuestring);
        }

        cJSON *notes = cJSON_GetObjectItem(resp, "releaseNotes");
        if (notes != NULL && cJSON_IsString(notes)) {
            snprintf(info->release_notes, sizeof(info->release_notes),
                     "%s", notes->valuestring);
        }
    }

    cJSON_Delete(resp);
    return EA_OK;
}

static ea_err_t firmware_download_and_install(const char *url)
{
    if (url == NULL || strlen(url) == 0) {
        EA_LOGE(TAG, "Invalid firmware URL");
        return EA_ERR_INVALID;
    }

    EA_LOGI(TAG, "Starting firmware download: %s", url);

    esp_http_client_config_t http_cfg = {
        .url = url,
        .timeout_ms = CONFIG_EA_OTA_DOWNLOAD_TIMEOUT_MS,
        .keep_alive_enable = false,
#ifdef CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP
        .transport_type = HTTP_TRANSPORT_OVER_TCP,
#endif
    };

    // 允许 HTTP 下载（内网环境）
    esp_err_t err = esp_https_ota(&http_cfg);
    if (err != ESP_OK) {
        EA_LOGE(TAG, "OTA download failed: %s", esp_err_to_name(err));
        return EA_ERR_INVALID;
    }

    return EA_OK;
}

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    switch (evt->event_id) {
    case HTTP_EVENT_ON_DATA:
        if (evt->user_data != NULL && evt->data_len > 0) {
            char *buf = (char *)evt->user_data;
            int remaining = HTTP_RESP_BUF_SIZE - s_resp_len - 1;
            if (remaining > 0) {
                int copy_len = evt->data_len < remaining ? evt->data_len : remaining;
                memcpy(buf + s_resp_len, evt->data, copy_len);
                s_resp_len += copy_len;
                buf[s_resp_len] = '\0';
            }
        }
        break;
    default:
        break;
    }
    return ESP_OK;
}