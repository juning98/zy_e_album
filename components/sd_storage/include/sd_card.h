/**
 * @file sd_card.h
 * @brief SD 卡驱动接口定义
 *
 * 本模块定义了 SD 卡的轮询式非阻塞初始化接口。
 * 采用状态机模式，支持在主循环中逐步完成 SD 卡初始化，
 * 避免阻塞其他任务的执行。
 *
 * 架构说明：
 *   - 轮询式初始化：将初始化过程分解为多个步骤，每次调用执行一步
 *   - 状态跟踪：通过状态枚举跟踪当前初始化进度
 *   - 错误恢复：初始化失败后可重新尝试
 *
 * GPIO 配置（SPI3_HOST）：
 *   - MOSI: GPIO 38
 *   - SCLK: GPIO 39
 *   - MISO: GPIO 40
 *   - CS:   GPIO 1
 *
 * @note 使用 SPI 模式通信，兼容性好
 *
 * @see ofsm.h
 */

#ifndef SD_CARD_H
#define SD_CARD_H

#include <stdbool.h>
#include <stdint.h>

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 常量定义 ==================== */

/** SD 卡挂载点路径 */
#define SD_CARD_MOUNT_POINT "/sdcard"

/** SD 卡初始化最大重试次数 */
#define SD_CARD_MAX_RETRY_COUNT 5

/** SD 卡上电稳定延迟（毫秒） */
#define SD_CARD_POWER_UP_DELAY_MS 500

/** SD 卡初始化重试间隔（毫秒） */
#define SD_CARD_RETRY_DELAY_MS 1000

/* ==================== 枚举定义 ==================== */

/**
 * @brief SD 卡轮询状态枚举
 *
 * 定义 SD 卡初始化过程中所有可能的状态。
 */
typedef enum {
    SD_POLL_STATE_IDLE = 0,     /**< 空闲状态：未开始初始化 */
    SD_POLL_STATE_SPI_INIT,     /**< SPI 初始化状态：正在初始化 SPI 总线 */
    SD_POLL_STATE_CARD_DETECT,  /**< 卡检测状态：正在检测 SD 卡 */
    SD_POLL_STATE_MOUNT,        /**< 挂载状态：正在挂载文件系统 */
    SD_POLL_STATE_DONE,         /**< 完成状态：初始化成功完成 */
    SD_POLL_STATE_FAILED        /**< 失败状态：初始化失败 */
} sd_poll_state_t;

/* ==================== 结构体定义 ==================== */

/**
 * @brief SD 卡配置结构体
 *
 * 包含 SD 卡初始化所需的全部配置参数。
 */
typedef struct {
    int spi_mosi;               /**< SPI MOSI 引脚 */
    int spi_miso;               /**< SPI MISO 引脚 */
    int spi_clk;                /**< SPI CLK 引脚 */
    int spi_cs;                 /**< SPI CS 引脚 */
    const char *mount_point;    /**< 挂载点路径 */
    int max_files;              /**< 最大同时打开文件数 */
} sd_card_config_t;

/**
 * @brief SD 卡状态结构体
 *
 * 包含 SD 卡当前的运行状态信息。
 */
typedef struct {
    sd_poll_state_t poll_state; /**< 当前轮询状态 */
    bool is_mounted;            /**< 是否已挂载 */
    uint32_t retry_count;       /**< 当前重试次数 */
    uint32_t total_size_kb;     /**< SD 卡总容量（KB） */
    uint32_t free_size_kb;      /**< SD 卡可用空间（KB） */
    ea_err_t last_error;        /**< 最后一次错误码 */
} sd_card_status_t;

/* ==================== 公开 API ==================== */

/**
 * @brief 获取默认配置
 *
 * 返回 SD 卡的默认配置参数。
 *
 * @param[out] config 配置结构体指针，用于接收默认配置
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_INVALID: 参数无效
 */
ea_err_t sd_card_get_default_config(sd_card_config_t *config);

/**
 * @brief 初始化 SD 卡模块
 *
 * 初始化 SD 卡模块内部数据结构，准备开始轮询式初始化。
 *
 * @param config 配置结构体指针，为 NULL 则使用默认配置
 *
 * @return 初始化结果
 *   - EA_OK: 初始化成功，可以开始轮询
 *   - EA_ERR_INVALID: 参数无效
 *   - EA_ERR_NO_MEM: 内存不足
 *   - EA_ERR_STATE: 已经初始化
 *
 * @note 必须在调用 sd_card_init_poll() 前先调用此函数
 */
ea_err_t sd_card_init(const sd_card_config_t *config);

/**
 * @brief 执行一次初始化轮询
 *
 * 执行 SD 卡初始化的一个步骤。采用非阻塞模式，
 * 每次调用只执行一个步骤，适合在主循环中调用。
 *
 * @return 当前轮询状态
 *   - SD_POLL_STATE_DONE: 初始化完成
 *   - SD_POLL_STATE_FAILED: 初始化失败
 *   - 其他状态: 初始化进行中，需要继续轮询
 *
 * @note 必须先调用 sd_card_init() 初始化模块
 * @note 轮询完成后可调用 sd_card_get_status() 获取状态
 */
sd_poll_state_t sd_card_init_poll(void);

/**
 * @brief 卸载 SD 卡
 *
 * 卸载文件系统并释放 SPI 总线资源。
 *
 * @return 卸载结果
 *   - EA_OK: 卸载成功
 *   - EA_ERR_SD_UNMOUNT_FAILED: 卸载失败
 *   - EA_ERR_NOT_INITIALIZED: 模块未初始化
 */
ea_err_t sd_card_deinit(void);

/**
 * @brief 检查 SD 卡是否已挂载
 *
 * @return 是否已挂载
 *   - true: 已挂载
 *   - false: 未挂载
 */
bool sd_card_is_mounted(void);

/**
 * @brief 获取当前轮询状态
 *
 * 返回 SD 卡初始化的当前状态。
 *
 * @return 当前轮询状态
 */
sd_poll_state_t sd_card_get_poll_state(void);

/**
 * @brief 获取 SD 卡状态
 *
 * 返回 SD 卡的详细状态信息。
 *
 * @param[out] status 状态结构体指针，用于接收状态信息
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_INVALID: 参数无效
 */
ea_err_t sd_card_get_status(sd_card_status_t *status);

/**
 * @brief 重置初始化状态
 *
 * 将 SD 卡模块重置为空闲状态，允许重新开始初始化。
 *
 * @return 操作结果
 *   - EA_OK: 成功
 */
ea_err_t sd_card_reset(void);

/**
 * @brief 将轮询状态转换为字符串
 *
 * @param state 轮询状态枚举值
 *
 * @return 状态对应的字符串描述
 */
const char *sd_poll_state_to_str(sd_poll_state_t state);

#ifdef __cplusplus
}
#endif

#endif /* SD_CARD_H */
