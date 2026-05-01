/**
 * @file sd_playlist.c
 * @brief SD 卡播放列表实现
 *
 * 本模块实现离线模式下的播放列表管理功能。
 * 使用 cJSON 解析 JSON 文件，NVS 存储播放进度。
 */

#include "sd_playlist.h"
#include "sd_card.h"
#include "ea_err.h"
#include "ea_log.h"

#include "cJSON.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_random.h"
#include "dirent.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* ==================== 常量定义 ==================== */

/** 模块日志标签 */
static const char *TAG = "SD_PLAYLIST";

/** NVS 键名：播放进度 */
#define NVS_KEY_PROGRESS "progress"

/** NVS 键名：上次索引 */
#define NVS_KEY_LAST_INDEX "last_idx"

/** NVS 键名：播放次数 */
#define NVS_KEY_PLAYED_COUNT "played_cnt"

/* ==================== 静态变量 ==================== */

/** 播放列表实例 */
static playlist_t s_playlist = {0};

/** 模块是否已初始化 */
static bool s_initialized = false;

/** 播放统计 */
static playlist_stats_t s_stats = {0};

/* ==================== 内部函数声明 ==================== */

/**
 * @brief 解析 playlist.json 文件
 *
 * @return 操作结果
 */
static ea_err_t parse_playlist_file(void);

/**
 * @brief 解析 config.json 文件
 *
 * @return 操作结果
 */
static ea_err_t parse_config_file(void);

/**
 * @brief 创建默认配置
 */
static void create_default_config(void);

/**
 * @brief 扫描图片目录并添加项目
 *
 * @return 操作结果
 */
static ea_err_t scan_images_directory(void);

/**
 * @brief 检查文件是否为 ELBP 格式
 *
 * @param filename 文件名
 *
 * @return 是否为 ELBP 文件
 */
static bool is_elbp_file(const char *filename);

/**
 * @brief 随机选择下一项
 *
 * @return 下一项索引
 */
static uint16_t select_random_next(void);

/* ==================== 公开 API 实现 ==================== */

ea_err_t sd_playlist_init(uint16_t capacity)
{
    // 检查是否已初始化
    if (s_initialized) {
        EA_LOGW(TAG, "Playlist already initialized");
        return EA_ERR_STATE;
    }

    // 设置容量
    if (capacity == 0) {
        capacity = PLAYLIST_MAX_ITEMS;
    }

    // 初始化播放列表结构
    memset(&s_playlist, 0, sizeof(playlist_t));
    memset(&s_stats, 0, sizeof(playlist_stats_t));

    // 分配项目数组
    s_playlist.items = (playlist_item_t *)calloc(capacity, sizeof(playlist_item_t));
    if (s_playlist.items == NULL) {
        EA_LOGE(TAG, "Failed to allocate playlist items");
        return EA_ERR_NO_MEM;
    }

    s_playlist.capacity = capacity;
    s_playlist.state = PLAYLIST_STATE_IDLE;
    s_playlist.is_valid = false;

    // 创建默认配置
    create_default_config();

    s_initialized = true;

    EA_LOGI(TAG, "Playlist initialized, capacity: %d", capacity);
    return EA_OK;
}

ea_err_t sd_playlist_deinit(void)
{
    if (!s_initialized) {
        return EA_OK;
    }

    // 释放项目数组
    if (s_playlist.items != NULL) {
        free(s_playlist.items);
        s_playlist.items = NULL;
    }

    // 重置状态
    memset(&s_playlist, 0, sizeof(playlist_t));
    memset(&s_stats, 0, sizeof(playlist_stats_t));
    s_initialized = false;

    EA_LOGI(TAG, "Playlist deinitialized");
    return EA_OK;
}

ea_err_t sd_playlist_load(void)
{
    if (!s_initialized) {
        EA_LOGE(TAG, "Playlist not initialized");
        return EA_ERR_NOT_INITIALIZED;
    }

    // 检查 SD 卡是否已挂载
    if (!sd_card_is_mounted()) {
        EA_LOGE(TAG, "SD card not mounted");
        return EA_ERR_SD_MOUNT_FAILED;
    }

    s_playlist.state = PLAYLIST_STATE_LOADING;

    // 加载配置文件
    ea_err_t err = parse_config_file();
    if (err != EA_OK) {
        EA_LOGW(TAG, "Failed to load config, using defaults");
        create_default_config();
    }

    // 加载播放列表文件
    err = parse_playlist_file();
    if (err != EA_OK) {
        EA_LOGW(TAG, "Failed to load playlist, trying to rebuild");
        err = sd_playlist_rebuild();
        if (err != EA_OK) {
            s_playlist.state = PLAYLIST_STATE_ERROR;
            return err;
        }
    }

    // 加载上次保存的进度
    sd_playlist_load_progress();

    // 更新统计信息
    s_stats.total_items = s_playlist.item_count;
    s_stats.enabled_items = 0;
    for (uint16_t i = 0; i < s_playlist.item_count; i++) {
        if (s_playlist.items[i].enabled) {
            s_stats.enabled_items++;
        }
    }

    s_playlist.is_valid = true;
    s_playlist.state = PLAYLIST_STATE_READY;

    EA_LOGI(TAG, "Playlist loaded, %d items (%d enabled)",
            s_playlist.item_count, s_stats.enabled_items);

    return EA_OK;
}

ea_err_t sd_playlist_save_progress(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    // 打开 NVS
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(PLAYLIST_NVS_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK) {
        EA_LOGE(TAG, "Failed to open NVS: %s", esp_err_to_name(err));
        return EA_ERR_STORAGE_WRITE;
    }

    // 保存当前索引
    err = nvs_set_u16(nvs_handle, NVS_KEY_PROGRESS, s_playlist.current_index);
    if (err != ESP_OK) {
        EA_LOGE(TAG, "Failed to save progress: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_WRITE;
    }

    // 保存上次索引
    nvs_set_u16(nvs_handle, NVS_KEY_LAST_INDEX, s_playlist.last_index);

    // 保存播放次数
    nvs_set_u32(nvs_handle, NVS_KEY_PLAYED_COUNT, s_stats.played_count);

    // 提交更改
    err = nvs_commit(nvs_handle);
    nvs_close(nvs_handle);

    if (err != ESP_OK) {
        EA_LOGE(TAG, "Failed to commit NVS: %s", esp_err_to_name(err));
        return EA_ERR_STORAGE_WRITE;
    }

    EA_LOGI(TAG, "Progress saved: index=%d", s_playlist.current_index);
    return EA_OK;
}

ea_err_t sd_playlist_load_progress(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    // 打开 NVS
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(PLAYLIST_NVS_NAMESPACE, NVS_READONLY, &nvs_handle);
    if (err != ESP_OK) {
        EA_LOGD(TAG, "No saved progress found");
        return EA_ERR_NOT_FOUND;
    }

    // 读取保存的进度
    uint16_t saved_index = 0;
    err = nvs_get_u16(nvs_handle, NVS_KEY_PROGRESS, &saved_index);
    if (err == ESP_OK && saved_index < s_playlist.item_count) {
        s_playlist.current_index = saved_index;
        EA_LOGI(TAG, "Progress loaded: index=%d", saved_index);
    }

    // 读取播放次数
    uint32_t played_count_u32 = 0;
    nvs_get_u32(nvs_handle, NVS_KEY_PLAYED_COUNT, &played_count_u32);
    s_stats.played_count = (uint16_t)played_count_u32;

    nvs_close(nvs_handle);
    return EA_OK;
}

ea_err_t sd_playlist_get_next(uint16_t *next_index)
{
    if (!s_initialized || !s_playlist.is_valid) {
        return EA_ERR_INVALID_STATE;
    }

    if (s_playlist.item_count == 0) {
        return EA_ERR_NOT_FOUND;
    }

    uint16_t next;

    switch (s_playlist.config.play_mode) {
    case PLAY_MODE_RANDOM:
        next = select_random_next();
        break;

    case PLAY_MODE_SINGLE:
        next = s_playlist.current_index;
        break;

    case PLAY_MODE_SEQUENTIAL:
    default:
        next = (s_playlist.current_index + 1) % s_playlist.item_count;
        // 跳过禁用的项目
        uint16_t start = next;
        while (!s_playlist.items[next].enabled && next != start) {
            next = (next + 1) % s_playlist.item_count;
        }
        break;
    }

    if (next_index != NULL) {
        *next_index = next;
    }

    return EA_OK;
}

ea_err_t sd_playlist_get_item(uint16_t index, playlist_item_t *item)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (index >= s_playlist.item_count || item == NULL) {
        return EA_ERR_INVALID;
    }

    *item = s_playlist.items[index];
    return EA_OK;
}

ea_err_t sd_playlist_get_current(playlist_item_t *item)
{
    if (!s_initialized || !s_playlist.is_valid) {
        return EA_ERR_INVALID_STATE;
    }

    if (s_playlist.item_count == 0) {
        return EA_ERR_NOT_FOUND;
    }

    return sd_playlist_get_item(s_playlist.current_index, item);
}

ea_err_t sd_playlist_move_next(void)
{
    if (!s_initialized || !s_playlist.is_valid) {
        return EA_ERR_INVALID_STATE;
    }

    s_playlist.last_index = s_playlist.current_index;

    ea_err_t err = sd_playlist_get_next(&s_playlist.current_index);
    if (err != EA_OK) {
        return err;
    }

    // 更新统计
    s_stats.played_count++;

    EA_LOGD(TAG, "Moved to item %d", s_playlist.current_index);
    return EA_OK;
}

ea_err_t sd_playlist_set_index(uint16_t index)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (index >= s_playlist.item_count) {
        return EA_ERR_INVALID;
    }

    s_playlist.last_index = s_playlist.current_index;
    s_playlist.current_index = index;

    return EA_OK;
}

ea_err_t sd_playlist_reset(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    s_playlist.current_index = 0;
    s_playlist.last_index = 0;

    return EA_OK;
}

bool sd_playlist_is_valid(void)
{
    return s_initialized && s_playlist.is_valid;
}

playlist_state_t sd_playlist_get_state(void)
{
    return s_playlist.state;
}

uint16_t sd_playlist_get_count(void)
{
    return s_playlist.item_count;
}

uint16_t sd_playlist_get_current_index(void)
{
    return s_playlist.current_index;
}

ea_err_t sd_playlist_get_config(playlist_config_t *config)
{
    if (!s_initialized || config == NULL) {
        return EA_ERR_INVALID;
    }

    *config = s_playlist.config;
    return EA_OK;
}

ea_err_t sd_playlist_set_config(const playlist_config_t *config)
{
    if (!s_initialized || config == NULL) {
        return EA_ERR_INVALID;
    }

    // 验证参数
    if (config->play_interval_ms < MIN_PLAY_INTERVAL_MS ||
        config->play_interval_ms > MAX_PLAY_INTERVAL_MS) {
        EA_LOGW(TAG, "Invalid play interval, using default");
        return EA_ERR_INVALID;
    }

    if (config->brightness > 100) {
        EA_LOGW(TAG, "Invalid brightness, clamping to 100");
        return EA_ERR_INVALID;
    }

    s_playlist.config = *config;
    return EA_OK;
}

ea_err_t sd_playlist_save_config(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    // 检查 SD 卡是否已挂载
    if (!sd_card_is_mounted()) {
        return EA_ERR_SD_MOUNT_FAILED;
    }

    // 创建 JSON 对象
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return EA_ERR_NO_MEM;
    }

    // 添加配置项
    cJSON_AddNumberToObject(root, "play_mode", s_playlist.config.play_mode);
    cJSON_AddNumberToObject(root, "play_interval_ms", s_playlist.config.play_interval_ms);
    cJSON_AddBoolToObject(root, "auto_start", s_playlist.config.auto_start);
    cJSON_AddNumberToObject(root, "brightness", s_playlist.config.brightness);
    cJSON_AddNumberToObject(root, "refresh_interval_ms", s_playlist.config.refresh_interval_ms);

    // 转换为字符串
    char *json_str = cJSON_Print(root);
    cJSON_Delete(root);

    if (json_str == NULL) {
        return EA_ERR_NO_MEM;
    }

    // 写入文件
    FILE *f = fopen(CONFIG_FILE_PATH, "w");
    if (f == NULL) {
        free(json_str);
        return EA_ERR_SD_WRITE_FAILED;
    }

    fprintf(f, "%s", json_str);
    fclose(f);
    free(json_str);

    EA_LOGI(TAG, "Config saved to %s", CONFIG_FILE_PATH);
    return EA_OK;
}

ea_err_t sd_playlist_rebuild(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    // 检查 SD 卡是否已挂载
    if (!sd_card_is_mounted()) {
        return EA_ERR_SD_MOUNT_FAILED;
    }

    EA_LOGI(TAG, "Rebuilding playlist from %s", IMAGES_DIR_PATH);

    // 重置项目计数
    s_playlist.item_count = 0;

    // 扫描图片目录
    ea_err_t err = scan_images_directory();
    if (err != EA_OK) {
        EA_LOGE(TAG, "Failed to scan images directory");
        return err;
    }

    if (s_playlist.item_count == 0) {
        EA_LOGW(TAG, "No images found in playlist");
        return EA_ERR_NOT_FOUND;
    }

    // 创建新的 playlist.json
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return EA_ERR_NO_MEM;
    }

    cJSON *items = cJSON_CreateArray();
    if (items == NULL) {
        cJSON_Delete(root);
        return EA_ERR_NO_MEM;
    }

    for (uint16_t i = 0; i < s_playlist.item_count; i++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "filename", s_playlist.items[i].filename);
        cJSON_AddNumberToObject(item, "duration_ms", s_playlist.items[i].duration_ms);
        cJSON_AddNumberToObject(item, "rotation", s_playlist.items[i].rotation);
        cJSON_AddBoolToObject(item, "enabled", s_playlist.items[i].enabled);
        cJSON_AddItemToArray(items, item);
    }

    cJSON_AddItemToObject(root, "items", items);
    cJSON_AddNumberToObject(root, "version", ++s_playlist.version);

    // 写入文件
    char *json_str = cJSON_Print(root);
    cJSON_Delete(root);

    if (json_str == NULL) {
        return EA_ERR_NO_MEM;
    }

    FILE *f = fopen(PLAYLIST_FILE_PATH, "w");
    if (f == NULL) {
        free(json_str);
        return EA_ERR_SD_WRITE_FAILED;
    }

    fprintf(f, "%s", json_str);
    fclose(f);
    free(json_str);

    EA_LOGI(TAG, "Playlist rebuilt with %d items", s_playlist.item_count);
    return EA_OK;
}

ea_err_t sd_playlist_get_stats(playlist_stats_t *stats)
{
    if (!s_initialized || stats == NULL) {
        return EA_ERR_INVALID;
    }

    *stats = s_stats;
    return EA_OK;
}

const char *play_mode_to_str(play_mode_t mode)
{
    switch (mode) {
    case PLAY_MODE_SEQUENTIAL: return "SEQUENTIAL";
    case PLAY_MODE_RANDOM:     return "RANDOM";
    case PLAY_MODE_SINGLE:     return "SINGLE";
    default:                   return "UNKNOWN";
    }
}

const char *playlist_state_to_str(playlist_state_t state)
{
    switch (state) {
    case PLAYLIST_STATE_IDLE:    return "IDLE";
    case PLAYLIST_STATE_LOADING: return "LOADING";
    case PLAYLIST_STATE_READY:   return "READY";
    case PLAYLIST_STATE_PLAYING: return "PLAYING";
    case PLAYLIST_STATE_ERROR:   return "ERROR";
    default:                     return "UNKNOWN";
    }
}

/* ==================== 内部函数实现 ==================== */

static ea_err_t parse_playlist_file(void)
{
    // 打开文件
    FILE *f = fopen(PLAYLIST_FILE_PATH, "r");
    if (f == NULL) {
        EA_LOGD(TAG, "Playlist file not found: %s", PLAYLIST_FILE_PATH);
        return EA_ERR_SD_FILE_NOT_FOUND;
    }

    // 获取文件大小
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);

    // 分配缓冲区
    char *buffer = (char *)malloc(file_size + 1);
    if (buffer == NULL) {
        fclose(f);
        return EA_ERR_NO_MEM;
    }

    // 读取文件内容
    size_t read_size = fread(buffer, 1, file_size, f);
    fclose(f);
    buffer[read_size] = '\0';

    // 解析 JSON
    cJSON *root = cJSON_Parse(buffer);
    free(buffer);

    if (root == NULL) {
        EA_LOGE(TAG, "Failed to parse playlist JSON");
        return EA_ERR_NET_PARSE;
    }

    // 获取版本号
    cJSON *version = cJSON_GetObjectItem(root, "version");
    if (version != NULL) {
        s_playlist.version = (uint32_t)cJSON_GetNumberValue(version);
    }

    // 获取项目数组
    cJSON *items = cJSON_GetObjectItem(root, "items");
    if (items == NULL || !cJSON_IsArray(items)) {
        EA_LOGE(TAG, "Invalid playlist format: missing items array");
        cJSON_Delete(root);
        return EA_ERR_NET_PARSE;
    }

    // 解析每个项目
    int item_count = cJSON_GetArraySize(items);
    s_playlist.item_count = 0;

    for (int i = 0; i < item_count && s_playlist.item_count < s_playlist.capacity; i++) {
        cJSON *item = cJSON_GetArrayItem(items, i);
        if (item == NULL) {
            continue;
        }

        playlist_item_t *pl_item = &s_playlist.items[s_playlist.item_count];

        // 获取文件名
        cJSON *filename = cJSON_GetObjectItem(item, "filename");
        if (filename == NULL) {
            continue;
        }
        strncpy(pl_item->filename, cJSON_GetStringValue(filename), sizeof(pl_item->filename) - 1);

        // 构建完整路径
        snprintf(pl_item->full_path, sizeof(pl_item->full_path), "%s/%s",
                 IMAGES_DIR_PATH, pl_item->filename);

        // 获取播放时长
        cJSON *duration = cJSON_GetObjectItem(item, "duration_ms");
        pl_item->duration_ms = (duration != NULL) ? (uint32_t)cJSON_GetNumberValue(duration) : 0;

        // 获取旋转角度
        cJSON *rotation = cJSON_GetObjectItem(item, "rotation");
        pl_item->rotation = (rotation != NULL) ? (uint8_t)cJSON_GetNumberValue(rotation) : 0;

        // 获取启用状态
        cJSON *enabled = cJSON_GetObjectItem(item, "enabled");
        pl_item->enabled = (enabled != NULL) ? cJSON_IsTrue(enabled) : true;

        s_playlist.item_count++;
    }

    cJSON_Delete(root);

    EA_LOGI(TAG, "Parsed %d playlist items", s_playlist.item_count);
    return EA_OK;
}

static ea_err_t parse_config_file(void)
{
    // 打开文件
    FILE *f = fopen(CONFIG_FILE_PATH, "r");
    if (f == NULL) {
        EA_LOGD(TAG, "Config file not found: %s", CONFIG_FILE_PATH);
        return EA_ERR_SD_FILE_NOT_FOUND;
    }

    // 获取文件大小
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);

    // 分配缓冲区
    char *buffer = (char *)malloc(file_size + 1);
    if (buffer == NULL) {
        fclose(f);
        return EA_ERR_NO_MEM;
    }

    // 读取文件内容
    size_t read_size = fread(buffer, 1, file_size, f);
    fclose(f);
    buffer[read_size] = '\0';

    // 解析 JSON
    cJSON *root = cJSON_Parse(buffer);
    free(buffer);

    if (root == NULL) {
        EA_LOGE(TAG, "Failed to parse config JSON");
        return EA_ERR_NET_PARSE;
    }

    // 解析配置项
    cJSON *play_mode = cJSON_GetObjectItem(root, "play_mode");
    if (play_mode != NULL) {
        s_playlist.config.play_mode = (play_mode_t)cJSON_GetNumberValue(play_mode);
    }

    cJSON *play_interval = cJSON_GetObjectItem(root, "play_interval_ms");
    if (play_interval != NULL) {
        uint32_t interval = (uint32_t)cJSON_GetNumberValue(play_interval);
        if (interval >= MIN_PLAY_INTERVAL_MS && interval <= MAX_PLAY_INTERVAL_MS) {
            s_playlist.config.play_interval_ms = interval;
        }
    }

    cJSON *auto_start = cJSON_GetObjectItem(root, "auto_start");
    if (auto_start != NULL) {
        s_playlist.config.auto_start = cJSON_IsTrue(auto_start);
    }

    cJSON *brightness = cJSON_GetObjectItem(root, "brightness");
    if (brightness != NULL) {
        int b = (int)cJSON_GetNumberValue(brightness);
        s_playlist.config.brightness = (b > 100) ? 100 : ((b < 0) ? 0 : b);
    }

    cJSON *refresh_interval = cJSON_GetObjectItem(root, "refresh_interval_ms");
    if (refresh_interval != NULL) {
        s_playlist.config.refresh_interval_ms = (uint32_t)cJSON_GetNumberValue(refresh_interval);
    }

    cJSON_Delete(root);

    EA_LOGI(TAG, "Config loaded: mode=%s, interval=%lu ms",
            play_mode_to_str(s_playlist.config.play_mode),
            (unsigned long)s_playlist.config.play_interval_ms);

    return EA_OK;
}

static void create_default_config(void)
{
    s_playlist.config.play_mode = PLAY_MODE_SEQUENTIAL;
    s_playlist.config.play_interval_ms = DEFAULT_PLAY_INTERVAL_MS;
    s_playlist.config.auto_start = true;
    s_playlist.config.brightness = 100;
    s_playlist.config.refresh_interval_ms = 0;  // 不自动刷新

    EA_LOGD(TAG, "Default config created");
}

static ea_err_t scan_images_directory(void)
{
    DIR *dir = opendir(IMAGES_DIR_PATH);
    if (dir == NULL) {
        EA_LOGE(TAG, "Failed to open images directory: %s", IMAGES_DIR_PATH);
        return EA_ERR_SD_DIR_NOT_FOUND;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL && s_playlist.item_count < s_playlist.capacity) {
        // 跳过目录和隐藏文件
        if (entry->d_type == DT_DIR || entry->d_name[0] == '.') {
            continue;
        }

        // 检查是否为 ELBP 文件
        if (!is_elbp_file(entry->d_name)) {
            continue;
        }

        // 添加到播放列表
        playlist_item_t *item = &s_playlist.items[s_playlist.item_count];
        strncpy(item->filename, entry->d_name, sizeof(item->filename) - 1);
        snprintf(item->full_path, sizeof(item->full_path), "%s/%s",
                 IMAGES_DIR_PATH, entry->d_name);
        item->duration_ms = 0;  // 使用默认时长
        item->rotation = 0;
        item->enabled = true;

        s_playlist.item_count++;
    }

    closedir(dir);

    EA_LOGI(TAG, "Scanned %d images from directory", s_playlist.item_count);
    return EA_OK;
}

static bool is_elbp_file(const char *filename)
{
    if (filename == NULL) {
        return false;
    }

    // 检查文件扩展名（.elbp 或 .ELBP）
    size_t len = strlen(filename);
    if (len < 5) {
        return false;
    }

    const char *ext = filename + len - 5;
    return (strcmp(ext, ".elbp") == 0 || strcmp(ext, ".ELBP") == 0);
}

static uint16_t select_random_next(void)
{
    if (s_playlist.item_count <= 1) {
        return 0;
    }

    // 简单的伪随机选择
    uint16_t next;
    do {
        // 使用 ESP32 的硬件随机数生成器
        next = (uint16_t)(esp_random() % s_playlist.item_count);
    } while (next == s_playlist.current_index && s_stats.enabled_items > 1);

    return next;
}
