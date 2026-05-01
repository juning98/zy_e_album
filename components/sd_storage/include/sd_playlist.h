/**
 * @file sd_playlist.h
 * @brief SD 卡播放列表接口定义
 *
 * 本模块定义了离线模式下的播放列表管理接口。
 * 支持从 SD 卡读取播放列表配置，并记录播放进度到 NVS。
 *
 * 播放列表文件结构：
 *   - playlist.json: 播放列表定义
 *   - config.json: 播放配置
 *   - images/: 图片目录
 *
 * 架构说明：
 *   - 播放列表：JSON 格式，定义图片顺序和属性
 *   - 进度存储：使用 NVS 存储，不写入 SD 卡
 *   - 损坏恢复：检测到损坏时自动重建播放列表
 *
 * @note 配合状态机 (ofsm) 使用，驱动图片轮播
 *
 * @see ofsm.h
 */

#ifndef SD_PLAYLIST_H
#define SD_PLAYLIST_H

#include <stdbool.h>
#include <stdint.h>

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 常量定义 ==================== */

/** 播放列表文件路径 */
#define PLAYLIST_FILE_PATH "/sdcard/playlist.json"

/** 配置文件路径 */
#define CONFIG_FILE_PATH "/sdcard/config.json"

/** 图片目录路径 */
#define IMAGES_DIR_PATH "/sdcard/images"

/** 最大播放列表项数 */
#define PLAYLIST_MAX_ITEMS 256

/** NVS 命名空间 */
#define PLAYLIST_NVS_NAMESPACE "playlist"

/** NVS 进度键名 */
#define PLAYLIST_NVS_PROGRESS_KEY "progress"

/** 默认播放间隔（毫秒） */
#ifndef DEFAULT_PLAY_INTERVAL_MS
#define DEFAULT_PLAY_INTERVAL_MS 60000
#endif

/** 最小播放间隔（毫秒） */
#define MIN_PLAY_INTERVAL_MS 5000

/** 最大播放间隔（毫秒） */
#define MAX_PLAY_INTERVAL_MS 3600000

/* ==================== 枚举定义 ==================== */

/**
 * @brief 播放模式枚举
 */
typedef enum {
    PLAY_MODE_SEQUENTIAL = 0,   /**< 顺序播放 */
    PLAY_MODE_RANDOM = 1,       /**< 随机播放 */
    PLAY_MODE_SINGLE = 2        /**< 单张播放 */
} play_mode_t;

/**
 * @brief 播放列表状态枚举
 */
typedef enum {
    PLAYLIST_STATE_IDLE = 0,    /**< 空闲状态 */
    PLAYLIST_STATE_LOADING,     /**< 加载中 */
    PLAYLIST_STATE_READY,       /**< 就绪状态 */
    PLAYLIST_STATE_PLAYING,     /**< 播放中 */
    PLAYLIST_STATE_ERROR        /**< 错误状态 */
} playlist_state_t;

/* ==================== 结构体定义 ==================== */

/**
 * @brief 播放列表项结构体
 *
 * 描述单个图片的播放属性。
 */
typedef struct {
    char filename[64];          /**< 文件名 */
    char full_path[128];        /**< 完整路径（缓存） */
    uint32_t duration_ms;       /**< 播放时长（毫秒），0 表示使用默认值 */
    uint8_t rotation;           /**< 旋转角度 (0/90/180/270) */
    bool enabled;               /**< 是否启用 */
    uint32_t crc32;             /**< 文件 CRC32（用于变化检测） */
} playlist_item_t;

/**
 * @brief 播放配置结构体
 *
 * 从 config.json 读取的全局配置。
 */
typedef struct {
    play_mode_t play_mode;      /**< 播放模式 */
    uint32_t play_interval_ms;  /**< 默认播放间隔（毫秒） */
    bool auto_start;            /**< 是否自动开始播放 */
    uint8_t brightness;         /**< 亮度 (0-100) */
    uint32_t refresh_interval_ms; /**< 屏幕刷新间隔（毫秒） */
} playlist_config_t;

/**
 * @brief 播放列表结构体
 *
 * 管理整个播放列表的状态和数据。
 */
typedef struct {
    playlist_item_t *items;     /**< 播放列表项数组 */
    uint16_t item_count;        /**< 项目数量 */
    uint16_t capacity;          /**< 数组容量 */
    uint16_t current_index;     /**< 当前播放索引 */
    uint16_t last_index;        /**< 上次播放索引 */
    playlist_config_t config;   /**< 播放配置 */
    playlist_state_t state;     /**< 播放列表状态 */
    uint32_t version;           /**< 播放列表版本号 */
    bool is_valid;              /**< 是否有效 */
} playlist_t;

/**
 * @brief 播放列表统计信息
 */
typedef struct {
    uint16_t total_items;       /**< 总项目数 */
    uint16_t enabled_items;     /**< 启用项目数 */
    uint16_t played_count;      /**< 已播放次数 */
    uint32_t total_duration_ms; /**< 总播放时长（毫秒） */
} playlist_stats_t;

/* ==================== 公开 API ==================== */

/**
 * @brief 初始化播放列表
 *
 * 初始化播放列表模块，分配内存，准备加载播放列表。
 *
 * @param[in] capacity 最大项目数，0 使用默认值 PLAYLIST_MAX_ITEMS
 *
 * @return 初始化结果
 *   - EA_OK: 初始化成功
 *   - EA_ERR_NO_MEM: 内存不足
 *   - EA_ERR_STATE: 已初始化
 */
ea_err_t sd_playlist_init(uint16_t capacity);

/**
 * @brief 反初始化播放列表
 *
 * 释放播放列表资源。
 *
 * @return 操作结果
 */
ea_err_t sd_playlist_deinit(void);

/**
 * @brief 加载播放列表
 *
 * 从 SD 卡加载播放列表和配置文件。
 *
 * @return 加载结果
 *   - EA_OK: 加载成功
 *   - EA_ERR_SD_FILE_NOT_FOUND: 文件未找到
 *   - EA_ERR_SD_MOUNT_FAILED: SD 卡未挂载
 *   - EA_ERR_NET_PARSE: JSON 解析失败
 *
 * @note 如果文件损坏，会尝试重建播放列表
 */
ea_err_t sd_playlist_load(void);

/**
 * @brief 保存播放进度
 *
 * 将当前播放进度保存到 NVS。
 *
 * @return 操作结果
 *   - EA_OK: 保存成功
 *   - EA_ERR_STORAGE_WRITE: 写入失败
 */
ea_err_t sd_playlist_save_progress(void);

/**
 * @brief 加载播放进度
 *
 * 从 NVS 加载上次保存的播放进度。
 *
 * @return 操作结果
 *   - EA_OK: 加载成功
 *   - EA_ERR_NOT_FOUND: 无保存的进度
 */
ea_err_t sd_playlist_load_progress(void);

/**
 * @brief 获取下一张图片索引
 *
 * 根据播放模式返回下一张图片的索引。
 *
 * @param[out] next_index 下一张图片索引
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_NOT_FOUND: 播放列表为空
 *   - EA_ERR_INVALID_STATE: 播放列表未加载
 */
ea_err_t sd_playlist_get_next(uint16_t *next_index);

/**
 * @brief 获取指定索引的播放项
 *
 * @param[in] index 项目索引
 * @param[out] item 播放项结构体指针
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_INVALID: 索引越界
 */
ea_err_t sd_playlist_get_item(uint16_t index, playlist_item_t *item);

/**
 * @brief 获取当前播放项
 *
 * @param[out] item 播放项结构体指针
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_INVALID_STATE: 无当前项
 */
ea_err_t sd_playlist_get_current(playlist_item_t *item);

/**
 * @brief 移动到下一项
 *
 * 更新当前索引到下一项。
 *
 * @return 操作结果
 *   - EA_OK: 成功
 */
ea_err_t sd_playlist_move_next(void);

/**
 * @brief 设置当前索引
 *
 * @param[in] index 目标索引
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_INVALID: 索引越界
 */
ea_err_t sd_playlist_set_index(uint16_t index);

/**
 * @brief 重置播放列表
 *
 * 将当前索引重置为 0。
 *
 * @return 操作结果
 */
ea_err_t sd_playlist_reset(void);

/**
 * @brief 检查播放列表是否有效
 *
 * @return 是否有效
 */
bool sd_playlist_is_valid(void);

/**
 * @brief 获取播放列表状态
 *
 * @return 播放列表状态
 */
playlist_state_t sd_playlist_get_state(void);

/**
 * @brief 获取播放列表项目数
 *
 * @return 项目数量
 */
uint16_t sd_playlist_get_count(void);

/**
 * @brief 获取当前索引
 *
 * @return 当前索引
 */
uint16_t sd_playlist_get_current_index(void);

/**
 * @brief 获取播放配置
 *
 * @param[out] config 配置结构体指针
 *
 * @return 操作结果
 */
ea_err_t sd_playlist_get_config(playlist_config_t *config);

/**
 * @brief 设置播放配置
 *
 * @param[in] config 配置结构体指针
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_INVALID: 参数无效
 *
 * @note 不会自动保存到文件，需要调用 sd_playlist_save_config()
 */
ea_err_t sd_playlist_set_config(const playlist_config_t *config);

/**
 * @brief 保存配置到 SD 卡
 *
 * 将当前配置保存到 config.json。
 *
 * @return 操作结果
 */
ea_err_t sd_playlist_save_config(void);

/**
 * @brief 重建播放列表
 *
 * 扫描 images 目录，重建损坏或缺失的播放列表。
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_SD_DIR_NOT_FOUND: 目录不存在
 */
ea_err_t sd_playlist_rebuild(void);

/**
 * @brief 获取播放列表统计信息
 *
 * @param[out] stats 统计信息结构体指针
 *
 * @return 操作结果
 */
ea_err_t sd_playlist_get_stats(playlist_stats_t *stats);

/**
 * @brief 将播放模式转换为字符串
 *
 * @param mode 播放模式枚举值
 *
 * @return 模式对应的字符串描述
 */
const char *play_mode_to_str(play_mode_t mode);

/**
 * @brief 将播放列表状态转换为字符串
 *
 * @param state 状态枚举值
 *
 * @return 状态对应的字符串描述
 */
const char *playlist_state_to_str(playlist_state_t state);

#ifdef __cplusplus
}
#endif

#endif /* SD_PLAYLIST_H */
