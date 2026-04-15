/**
 * @file device_client.c
 * @brief 设备注册与心跳客户端实现
 */

#include "device_client.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ea_log.h"

#define TAG "device_client"

#define API_REGISTER_PATH "/v1/album/devices/client/register"
#define API_HEARTBEAT_PATH "/v1/album/devices/client/heartbeat"

#ifndef CONFIG_EA_API_BASE_URL
#define CONFIG_EA_API_BASE_URL "http://10.7.1.171:8080"
#endif

#ifndef CONFIG_EA_DEVICE_MODEL
#define CONFIG_EA_DEVICE_MODEL "ESP32-S3"
#endif

#ifndef CONFIG_EA_FIRMWARE_VERSION
#define CONFIG_EA_FIRMWARE_VERSION "v1.0.0"
#endif

#define DEVICE_NVS_NAMESPACE "device"
#define DEVICE_NVS_KEY_CODE "device_code"

/**
 * @brief HTTP响应收集上下文
 */
typedef struct {
    char *buf;
    size_t len;
    size_t used;
    bool truncated;
} device_http_resp_ctx_t;

/**
 * @brief HTTP事件回调，用于收集响应体
 */
static esp_err_t device_client_http_event_handler(esp_http_client_event_t *evt)
{
    if (evt == NULL || evt->user_data == NULL) {
        return ESP_OK;
    }

    device_http_resp_ctx_t *ctx = (device_http_resp_ctx_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data != NULL && evt->data_len > 0) {
        size_t remain = (ctx->len > ctx->used) ? (ctx->len - ctx->used - 1U) : 0U;
        size_t copy_len = (evt->data_len < (int)remain) ? (size_t)evt->data_len : remain;
        if (copy_len > 0U) {
            memcpy(ctx->buf + ctx->used, evt->data, copy_len);
            ctx->used += copy_len;
            ctx->buf[ctx->used] = '\0';
        }
        if ((size_t)evt->data_len > copy_len) {
            ctx->truncated = true;
        }
    }

    return ESP_OK;
}

static void device_client_build_identity(char *mac, size_t mac_len,
                                         char *sn, size_t sn_len,
                                         char *ip, size_t ip_len)
{
    uint8_t sta_mac[6] = {0};
    if (esp_read_mac(sta_mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(mac, mac_len, "%02X:%02X:%02X:%02X:%02X:%02X",
                 sta_mac[0], sta_mac[1], sta_mac[2], sta_mac[3], sta_mac[4], sta_mac[5]);
        snprintf(sn, sn_len, "ESP32-%02X%02X%02X%02X", sta_mac[2], sta_mac[3], sta_mac[4], sta_mac[5]);
    } else {
        snprintf(mac, mac_len, "00:00:00:00:00:00");
        snprintf(sn, sn_len, "ESP32-00000000");
    }

    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (sta != NULL) {
        esp_netif_ip_info_t ip_info;
        if (esp_netif_get_ip_info(sta, &ip_info) == ESP_OK) {
            snprintf(ip, ip_len, IPSTR, IP2STR(&ip_info.ip));
            return;
        }
    }

    snprintf(ip, ip_len, "0.0.0.0");
}

static bool device_client_is_wifi_connected(void)
{
    wifi_ap_record_t ap_info;
    return esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK;
}

static ea_err_t device_client_http_post(const char *path,
                                        const char *payload,
                                        char *response,
                                        size_t response_len)
{
    char url[192];
    snprintf(url, sizeof(url), "%s%s", CONFIG_EA_API_BASE_URL, path);

    device_http_resp_ctx_t resp_ctx = {
        .buf = response,
        .len = response_len,
        .used = 0U,
        .truncated = false,
    };

    if (response_len > 0U) {
        response[0] = '\0';
    }

    EA_LOGI(TAG, "HTTP POST url=%s", url);
    EA_LOGI(TAG, "HTTP payload=%s", payload);

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
        .event_handler = device_client_http_event_handler,
        .user_data = &resp_ctx,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        return EA_ERR_NO_MEM;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_http_client_set_header(client, "Connection", "close");
    esp_http_client_set_post_field(client, payload, (int)strlen(payload));

    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK) {
        EA_LOGE(TAG, "HTTP perform failed: %s, url=%s", esp_err_to_name(err), url);
        esp_http_client_cleanup(client);
        return EA_ERR_NET_CONNECT;
    }

    int status_code = esp_http_client_get_status_code(client);
    int content_length = esp_http_client_get_content_length(client);

    if (resp_ctx.used == 0U && response_len > 1U) {
        int read_len = esp_http_client_read_response(client, response, (int)response_len - 1);
        if (read_len > 0) {
            resp_ctx.used = (size_t)read_len;
            response[resp_ctx.used] = '\0';
        }
    }

    EA_LOGI(TAG, "HTTP status=%d content_length=%d body_len=%u", status_code, content_length, (unsigned)resp_ctx.used);
    EA_LOGI(TAG, "HTTP body=%s", response);
    if (resp_ctx.truncated) {
        EA_LOGW(TAG, "HTTP body truncated, buf=%u used=%u", (unsigned)response_len, (unsigned)resp_ctx.used);
    }

    esp_http_client_cleanup(client);

    if (status_code != 200) {
        EA_LOGE(TAG, "HTTP status=%d url=%s body=%s", status_code, url, response);
        return EA_ERR_NET_CONNECT;
    }

    return EA_OK;
}

static ea_err_t device_client_parse_info(const char *json, device_client_info_t *out_info)
{
    if (json == NULL) {
        EA_LOGE(TAG, "JSON parse failed, body=<null>");
        return EA_ERR_NET_PARSE;
    }

    while (*json != '\0' && isspace((unsigned char)*json)) {
        json++;
    }

    if (*json == '\0') {
        EA_LOGE(TAG, "JSON parse failed, body is empty");
        return EA_ERR_NET_PARSE;
    }

    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        EA_LOGE(TAG, "JSON parse failed, body=%s", json);
        return EA_ERR_NET_PARSE;
    }

    cJSON *code = cJSON_GetObjectItem(root, "code");
    cJSON *msg = cJSON_GetObjectItem(root, "msg");

    if (!cJSON_IsNumber(code)) {
        EA_LOGE(TAG, "Unexpected response format, body=%s", json);
        cJSON_Delete(root);
        return EA_ERR_NET_PARSE;
    }

    if (code->valueint != 200) {
        const char *server_msg = (cJSON_IsString(msg) && msg->valuestring != NULL) ? msg->valuestring : "unknown";
        EA_LOGE(TAG, "Server error code=%d msg=%s", code->valueint, server_msg);
        cJSON_Delete(root);
        return EA_ERR_NET_SERVER;
    }

    cJSON *data = cJSON_GetObjectItem(root, "data");
    if (!cJSON_IsObject(data)) {
        EA_LOGE(TAG, "Unexpected response format, body=%s", json);
        cJSON_Delete(root);
        return EA_ERR_NET_PARSE;
    }

    memset(out_info, 0, sizeof(*out_info));

    cJSON *registered = cJSON_GetObjectItem(data, "registered");
    if (cJSON_IsBool(registered)) {
        out_info->registered = cJSON_IsTrue(registered);
    }

    cJSON *verify_code = cJSON_GetObjectItem(data, "verifyCode");
    if (cJSON_IsString(verify_code) && verify_code->valuestring != NULL) {
        snprintf(out_info->verify_code, sizeof(out_info->verify_code), "%s", verify_code->valuestring);
    }

    cJSON *device_code = cJSON_GetObjectItem(data, "deviceCode");
    if (cJSON_IsString(device_code) && device_code->valuestring != NULL) {
        snprintf(out_info->device_code, sizeof(out_info->device_code), "%s", device_code->valuestring);
    }

    cJSON *device_name = cJSON_GetObjectItem(data, "deviceName");
    if (cJSON_IsString(device_name) && device_name->valuestring != NULL) {
        snprintf(out_info->device_name, sizeof(out_info->device_name), "%s", device_name->valuestring);
    }

    cJSON *status = cJSON_GetObjectItem(data, "status");
    if (cJSON_IsString(status) && status->valuestring != NULL) {
        snprintf(out_info->status, sizeof(out_info->status), "%s", status->valuestring);
    }

    cJSON *code_expire_sec = cJSON_GetObjectItem(data, "codeExpireSec");
    if (cJSON_IsNumber(code_expire_sec)) {
        out_info->code_expire_sec = code_expire_sec->valueint;
    }

    cJSON *code_version = cJSON_GetObjectItem(data, "codeVersion");
    if (cJSON_IsString(code_version) && code_version->valuestring != NULL) {
        snprintf(out_info->code_version, sizeof(out_info->code_version), "%s", code_version->valuestring);
    }

    cJSON *device = cJSON_GetObjectItem(data, "device");
    if (cJSON_IsObject(device)) {
        cJSON *dn = cJSON_GetObjectItem(device, "deviceName");
        cJSON *dc = cJSON_GetObjectItem(device, "deviceCode");
        cJSON *st = cJSON_GetObjectItem(device, "status");
        if (cJSON_IsString(dn) && dn->valuestring != NULL) {
            snprintf(out_info->device_name, sizeof(out_info->device_name), "%s", dn->valuestring);
        }
        if (cJSON_IsString(dc) && dc->valuestring != NULL) {
            snprintf(out_info->device_code, sizeof(out_info->device_code), "%s", dc->valuestring);
        }
        if (cJSON_IsString(st) && st->valuestring != NULL) {
            snprintf(out_info->status, sizeof(out_info->status), "%s", st->valuestring);
        }
    }

    cJSON *display_task = cJSON_GetObjectItem(data, "displayTask");
    if (cJSON_IsObject(display_task)) {
        out_info->has_display_task = true;
        cJSON *dc_code = cJSON_GetObjectItem(display_task, "displayCode");
        cJSON *att_code = cJSON_GetObjectItem(display_task, "attachmentCode");
        cJSON *w = cJSON_GetObjectItem(display_task, "width");
        cJSON *h = cJSON_GetObjectItem(display_task, "height");
        cJSON *bs = cJSON_GetObjectItem(display_task, "blockSize");
        cJSON *bc = cJSON_GetObjectItem(display_task, "blockCount");
        cJSON *ts = cJSON_GetObjectItem(display_task, "totalSize");

        if (cJSON_IsString(dc_code) && dc_code->valuestring != NULL) {
            snprintf(out_info->display_task.display_code, sizeof(out_info->display_task.display_code), "%s", dc_code->valuestring);
        }
        if (cJSON_IsString(att_code) && att_code->valuestring != NULL) {
            snprintf(out_info->display_task.attachment_code, sizeof(out_info->display_task.attachment_code), "%s", att_code->valuestring);
        }
        if (cJSON_IsNumber(w)) {
            out_info->display_task.width = w->valueint;
        }
        if (cJSON_IsNumber(h)) {
            out_info->display_task.height = h->valueint;
        }
        if (cJSON_IsNumber(bs)) {
            out_info->display_task.block_size = bs->valueint;
        }
        if (cJSON_IsNumber(bc)) {
            out_info->display_task.block_count = bc->valueint;
        }
        if (cJSON_IsNumber(ts)) {
            out_info->display_task.total_size = ts->valueint;
        }
    }

    cJSON_Delete(root);
    return EA_OK;
}

ea_err_t device_client_register(device_client_info_t *out_info)
{
    if (out_info == NULL) {
        return EA_ERR_INVALID;
    }

    if (!device_client_is_wifi_connected()) {
        EA_LOGW(TAG, "WiFi not connected, skip register request");
        return EA_ERR_NET_LINK_DOWN;
    }

    char mac[18];
    char sn[20];
    char ip[16];
    char payload[256];
    char response[512];

    device_client_build_identity(mac, sizeof(mac), sn, sizeof(sn), ip, sizeof(ip));

    snprintf(payload, sizeof(payload),
             "{\"mac\":\"%s\",\"sn\":\"%s\",\"model\":\"%s\",\"firmware\":\"%s\",\"ip\":\"%s\"}",
             mac, sn, CONFIG_EA_DEVICE_MODEL, CONFIG_EA_FIRMWARE_VERSION, ip);

    ea_err_t err = device_client_http_post(API_REGISTER_PATH, payload, response, sizeof(response));
    if (err != EA_OK) {
        return err;
    }

    err = device_client_parse_info(response, out_info);
    if (err == EA_OK) {
        EA_LOGI(TAG, "register result: registered=%d verifyCode=%s deviceCode=%s",
                out_info->registered,
                out_info->verify_code,
                out_info->device_code);
    }
    return err;
}

ea_err_t device_client_heartbeat(device_client_info_t *out_info)
{
    if (out_info == NULL) {
        return EA_ERR_INVALID;
    }

    if (!device_client_is_wifi_connected()) {
        EA_LOGW(TAG, "WiFi not connected, skip heartbeat request");
        return EA_ERR_NET_LINK_DOWN;
    }

    char mac[18];
    char sn[20];
    char ip[16];
    char payload[192];
    char response[512];
    char stored_device_code[32] = {0};

    device_client_build_identity(mac, sizeof(mac), sn, sizeof(sn), ip, sizeof(ip));
    if (device_client_load_device_code(stored_device_code, sizeof(stored_device_code)) == EA_OK &&
        stored_device_code[0] != '\0') {
        snprintf(payload, sizeof(payload),
                 "{\"mac\":\"%s\",\"sn\":\"%s\",\"ip\":\"%s\",\"deviceCode\":\"%s\"}",
                 mac, sn, ip, stored_device_code);
    } else {
        snprintf(payload, sizeof(payload), "{\"mac\":\"%s\",\"sn\":\"%s\",\"ip\":\"%s\"}", mac, sn, ip);
    }

    ea_err_t err = device_client_http_post(API_HEARTBEAT_PATH, payload, response, sizeof(response));
    if (err != EA_OK) {
        return err;
    }

    err = device_client_parse_info(response, out_info);
    if (err == EA_OK) {
        EA_LOGI(TAG, "heartbeat result: registered=%d deviceCode=%s status=%s hasTask=%d",
                out_info->registered,
                out_info->device_code,
                out_info->status,
                out_info->has_display_task);
        if (out_info->has_display_task) {
            EA_LOGI(TAG, "displayTask: code=%s w=%d h=%d blocks=%d total=%d",
                    out_info->display_task.display_code,
                    out_info->display_task.width,
                    out_info->display_task.height,
                    out_info->display_task.block_count,
                    out_info->display_task.total_size);
        }
    }
    return err;
}

ea_err_t device_client_save_device_code(const char *device_code)
{
    if (device_code == NULL || device_code[0] == '\0') {
        return EA_ERR_INVALID;
    }

    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(DEVICE_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return EA_ERR_STORAGE_WRITE;
    }

    err = nvs_set_str(nvs, DEVICE_NVS_KEY_CODE, device_code);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }

    nvs_close(nvs);
    return (err == ESP_OK) ? EA_OK : EA_ERR_STORAGE_WRITE;
}

ea_err_t device_client_load_device_code(char *out_device_code, size_t out_len)
{
    if (out_device_code == NULL || out_len == 0U) {
        return EA_ERR_INVALID;
    }

    out_device_code[0] = '\0';

    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(DEVICE_NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        return EA_ERR_NOT_FOUND;
    }

    size_t len = out_len;
    err = nvs_get_str(nvs, DEVICE_NVS_KEY_CODE, out_device_code, &len);
    nvs_close(nvs);

    if (err == ESP_OK) {
        return EA_OK;
    }
    return (err == ESP_ERR_NVS_NOT_FOUND) ? EA_ERR_NOT_FOUND : EA_ERR_STORAGE_READ;
}

ea_err_t device_client_http_get(const char *path,
                                char *response,
                                size_t response_len)
{
    char url[256];
    snprintf(url, sizeof(url), "%s%s", CONFIG_EA_API_BASE_URL, path);

    device_http_resp_ctx_t resp_ctx = {
        .buf = response,
        .len = response_len,
        .used = 0U,
        .truncated = false,
    };

    if (response_len > 0U) {
        response[0] = '\0';
    }

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 10000,
        .event_handler = device_client_http_event_handler,
        .user_data = &resp_ctx,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        return EA_ERR_NO_MEM;
    }

    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Connection", "close");

    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK) {
        EA_LOGE(TAG, "HTTP GET failed: %s, url=%s", esp_err_to_name(err), url);
        esp_http_client_cleanup(client);
        return EA_ERR_NET_CONNECT;
    }

    int status_code = esp_http_client_get_status_code(client);

    if (resp_ctx.used == 0U && response_len > 1U) {
        int read_len = esp_http_client_read_response(client, response, (int)response_len - 1);
        if (read_len > 0) {
            resp_ctx.used = (size_t)read_len;
            response[resp_ctx.used] = '\0';
        }
    }

    esp_http_client_cleanup(client);

    if (resp_ctx.truncated) {
        EA_LOGW(TAG, "HTTP GET body truncated, buf=%u used=%u url=%s",
                (unsigned)response_len, (unsigned)resp_ctx.used, url);
    }

    if (status_code != 200) {
        EA_LOGE(TAG, "HTTP GET status=%d url=%s", status_code, url);
        return EA_ERR_NET_CONNECT;
    }

    return EA_OK;
}

ea_err_t device_client_fetch_display_info(const char *display_code,
                                          display_task_info_t *out_task)
{
    if (display_code == NULL || out_task == NULL) {
        return EA_ERR_INVALID;
    }

    char path[128];
    snprintf(path, sizeof(path), "/v1/album/devices/client/display/%s/info", display_code);

    enum { DISPLAY_INFO_RESP_BUF_SIZE = 8192 };
    char *response = (char *)malloc(DISPLAY_INFO_RESP_BUF_SIZE);
    if (response == NULL) {
        return EA_ERR_NO_MEM;
    }

    ea_err_t err = device_client_http_get(path, response, DISPLAY_INFO_RESP_BUF_SIZE);
    if (err != EA_OK) {
        free(response);
        return err;
    }

    cJSON *root = cJSON_Parse(response);
    if (root == NULL) {
        EA_LOGE(TAG, "Display info JSON parse failed, body_len=%u body=%s",
                (unsigned)strlen(response), response);
        free(response);
        return EA_ERR_NET_PARSE;
    }

    free(response);

    cJSON *code = cJSON_GetObjectItem(root, "code");
    if (!cJSON_IsNumber(code) || code->valueint != 200) {
        cJSON_Delete(root);
        return EA_ERR_NET_SERVER;
    }

    cJSON *data = cJSON_GetObjectItem(root, "data");
    if (!cJSON_IsObject(data)) {
        cJSON_Delete(root);
        return EA_ERR_NET_PARSE;
    }

    memset(out_task, 0, sizeof(*out_task));

    cJSON *dc = cJSON_GetObjectItem(data, "displayCode");
    if (cJSON_IsString(dc) && dc->valuestring != NULL) {
        snprintf(out_task->display_code, sizeof(out_task->display_code), "%s", dc->valuestring);
    }
    cJSON *ac = cJSON_GetObjectItem(data, "attachmentCode");
    if (cJSON_IsString(ac) && ac->valuestring != NULL) {
        snprintf(out_task->attachment_code, sizeof(out_task->attachment_code), "%s", ac->valuestring);
    }
    cJSON *w = cJSON_GetObjectItem(data, "width");
    if (cJSON_IsNumber(w)) {
        out_task->width = w->valueint;
    }
    cJSON *h = cJSON_GetObjectItem(data, "height");
    if (cJSON_IsNumber(h)) {
        out_task->height = h->valueint;
    }
    cJSON *bs = cJSON_GetObjectItem(data, "blockSize");
    if (cJSON_IsNumber(bs)) {
        out_task->block_size = bs->valueint;
    }
    cJSON *bc = cJSON_GetObjectItem(data, "blockCount");
    if (cJSON_IsNumber(bc)) {
        out_task->block_count = bc->valueint;
    }
    cJSON *ts = cJSON_GetObjectItem(data, "totalSize");
    if (cJSON_IsNumber(ts)) {
        out_task->total_size = ts->valueint;
    }

    cJSON *blocks = cJSON_GetObjectItem(data, "blocks");
    if (cJSON_IsArray(blocks)) {
        int arr_count = cJSON_GetArraySize(blocks);
        if (out_task->block_count > 0 && out_task->block_count != arr_count) {
            EA_LOGW(TAG, "blockCount mismatch: declared=%d array=%d", out_task->block_count, arr_count);
        }

        int count = arr_count;
        if (count > 64) {
            EA_LOGW(TAG, "blocks array too large: %d, truncating to 64", count);
            count = 64;
        }

        out_task->block_count = count;
        for (int i = 0; i < count; i++) {
            cJSON *blk = cJSON_GetArrayItem(blocks, i);
            if (cJSON_IsObject(blk)) {
                cJSON *bi = cJSON_GetObjectItem(blk, "blockIndex");
                cJSON *off = cJSON_GetObjectItem(blk, "offset");
                cJSON *len = cJSON_GetObjectItem(blk, "length");
                cJSON *crc = cJSON_GetObjectItem(blk, "crc32");
                out_task->blocks[i].block_index = cJSON_IsNumber(bi) ? bi->valueint : i;
                if (cJSON_IsNumber(off)) out_task->blocks[i].offset = off->valueint;
                if (cJSON_IsNumber(len)) out_task->blocks[i].length = len->valueint;
                if (cJSON_IsNumber(crc)) out_task->blocks[i].crc32 = (uint32_t)crc->valuedouble;
            }
        }
    }

    cJSON_Delete(root);
    EA_LOGI(TAG, "Display info: code=%s size=%dx%d blocks=%d total=%d",
            out_task->display_code, out_task->width, out_task->height,
            out_task->block_count, out_task->total_size);
    return EA_OK;
}

ea_err_t device_client_download_block(const char *display_code,
                                      int block_index,
                                      uint8_t *out_buf,
                                      size_t buf_size,
                                      size_t *out_len)
{
    if (display_code == NULL || out_buf == NULL || out_len == NULL) {
        return EA_ERR_INVALID;
    }

    char path[128];
    snprintf(path, sizeof(path), "/v1/album/devices/client/display/%s/block/%d",
             display_code, block_index);

    char url[256];
    snprintf(url, sizeof(url), "%s%s", CONFIG_EA_API_BASE_URL, path);

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 15000,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        return EA_ERR_NO_MEM;
    }

    esp_http_client_set_header(client, "Accept", "application/octet-stream");
    esp_http_client_set_header(client, "Connection", "close");

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        EA_LOGE(TAG, "Block download failed: %s, block=%d", esp_err_to_name(err), block_index);
        esp_http_client_cleanup(client);
        return EA_ERR_NET_CONNECT;
    }

    int content_length = esp_http_client_fetch_headers(client);

    int status_code = esp_http_client_get_status_code(client);
    if (status_code != 200) {
        EA_LOGE(TAG, "Block download status=%d, block=%d", status_code, block_index);
        esp_http_client_cleanup(client);
        return EA_ERR_NET_CONNECT;
    }

    if (content_length > 0 && (size_t)content_length > buf_size) {
        EA_LOGE(TAG, "Block too large: block=%d len=%d buf=%u", block_index, content_length, (unsigned)buf_size);
        esp_http_client_cleanup(client);
        return EA_ERR_INVALID;
    }

    size_t total_read = 0;
    while (total_read < buf_size) {
        int read_len = esp_http_client_read(client,
                                            (char *)out_buf + total_read,
                                            (int)(buf_size - total_read));
        if (read_len < 0) {
            EA_LOGE(TAG, "Block read error, block=%d", block_index);
            esp_http_client_cleanup(client);
            return EA_ERR_NET_CONNECT;
        }
        if (read_len == 0) {
            if (esp_http_client_is_complete_data_received(client)) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        total_read += (size_t)read_len;
    }

    esp_http_client_cleanup(client);

    if (total_read == 0U) {
        EA_LOGE(TAG, "Block read failed, block=%d", block_index);
        return EA_ERR_NET_PARSE;
    }

    *out_len = total_read;
    EA_LOGI(TAG, "Block downloaded: index=%d len=%u/%d", block_index, (unsigned)total_read, content_length);
    return EA_OK;
}

ea_err_t device_client_complete_block(const char *display_code,
                                      int block_index)
{
    if (display_code == NULL || block_index < 0) {
        return EA_ERR_INVALID;
    }

    char mac[18];
    char sn[20];
    char ip[16];
    char payload[192];
    char response[256];
    char device_code[32] = {0};

    device_client_build_identity(mac, sizeof(mac), sn, sizeof(sn), ip, sizeof(ip));

    if (device_client_load_device_code(device_code, sizeof(device_code)) == EA_OK &&
        device_code[0] != '\0') {
        snprintf(payload, sizeof(payload),
                 "{\"deviceCode\":\"%s\",\"mac\":\"%s\",\"blockIndex\":%d}",
                 device_code, mac, block_index);
    } else {
        snprintf(payload, sizeof(payload),
                 "{\"mac\":\"%s\",\"blockIndex\":%d}",
                 mac, block_index);
    }

    char path[160];
    snprintf(path, sizeof(path),
             "/v1/album/devices/client/display/%s/block/%d/complete",
             display_code, block_index);

    ea_err_t err = device_client_http_post(path, payload, response, sizeof(response));
    if (err != EA_OK) {
        return err;
    }

    EA_LOGI(TAG, "Block complete reported: display=%s block=%d", display_code, block_index);
    return EA_OK;
}

ea_err_t device_client_complete_display(const char *display_code)
{
    if (display_code == NULL) {
        return EA_ERR_INVALID;
    }

    char mac[18];
    char sn[20];
    char ip[16];
    char payload[160];
    char response[256];
    char device_code[32] = {0};

    device_client_build_identity(mac, sizeof(mac), sn, sizeof(sn), ip, sizeof(ip));
    if (device_client_load_device_code(device_code, sizeof(device_code)) == EA_OK &&
        device_code[0] != '\0') {
        snprintf(payload, sizeof(payload), "{\"deviceCode\":\"%s\",\"mac\":\"%s\"}", device_code, mac);
    } else {
        snprintf(payload, sizeof(payload), "{\"mac\":\"%s\"}", mac);
    }

    char path[128];
    snprintf(path, sizeof(path), "/v1/album/devices/client/display/%s/complete", display_code);

    ea_err_t err = device_client_http_post(path, payload, response, sizeof(response));
    if (err != EA_OK) {
        return err;
    }

    EA_LOGI(TAG, "Display complete: displayCode=%s", display_code);
    return EA_OK;
}
