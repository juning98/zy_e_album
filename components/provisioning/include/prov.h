/**
 * @file prov.h
 * @brief 配网组件公共接口
 *
 * 提供WiFi配网功能，包括AP模式、Web服务器、NVS存储和STA连接。
 */

#ifndef PROV_H
#define PROV_H

#include <stdbool.h>
#include <stdint.h>

#include "ea_err.h"

/** 配网状态枚举 */
typedef enum {
    PROV_STATE_IDLE = 0,           /**< 空闲状态 */
    PROV_STATE_STARTING,           /**< 启动中 */
    PROV_STATE_WAITING,            /**< 等待用户配网 */
    PROV_STATE_CONFIG_RECEIVED,    /**< 配置已接收 */
    PROV_STATE_CONNECTING,         /**< 连接WiFi中 */
    PROV_STATE_SUCCESS,            /**< 连接成功 */
    PROV_STATE_FAILED,            /**< 连接失败 */
} prov_state_t;

/**
 * @brief 配网状态变化回调函数类型
 *
 * @param state 新状态
 * @param user_data 用户数据
 */
typedef void (*prov_state_callback_t)(prov_state_t state, void *user_data);

/** WiFi配置结构体 */
typedef struct {
    char ssid[32];    /**< WiFi名称 */
    char password[64]; /**< WiFi密码 */
} prov_wifi_config_t;

/** 配网上下文 opaque类型 */
typedef struct prov_ctx_t prov_ctx_t;

/**
 * @brief 初始化配网上下文
 *
 * @return 配网上下文指针，失败返回NULL
 *
 * 分配内存，初始化事件组，检查NVS中是否有WiFi配置。
 */
prov_ctx_t *prov_init(void);

/**
 * @brief 反初始化配网上下文
 *
 * @param ctx 配网上下文
 *
 * 停止配网，删除事件组，释放内存。
 */
void prov_deinit(prov_ctx_t *ctx);

/**
 * @brief 启动配网流程
 *
 * @param ctx 配网上下文
 *
 * @return EA_OK成功，EA_ERR_INVALID参数无效
 *
 * 根据NVS配置状态决定启动AP模式还是直接连接STA。
 */
ea_err_t prov_start(prov_ctx_t *ctx);

/**
 * @brief 停止配网，释放资源
 *
 * @param ctx 配网上下文
 *
 * 停止Web服务器、WiFi，销毁netif，重置状态。
 */
void prov_stop(prov_ctx_t *ctx);

/**
 * @brief 检查是否有WiFi配置
 *
 * @param ctx 配网上下文
 *
 * @return true有配置，false无配置
 */
bool prov_has_wifi_config(prov_ctx_t *ctx);

/**
 * @brief 获取WiFi配置
 *
 * @param ctx 配网上下文
 * @param config 输出参数，WiFi配置结构体指针
 *
 * @return EA_OK成功，EA_ERR_INVALID参数无效，EA_ERR_STATE无配置
 */
ea_err_t prov_get_wifi_config(prov_ctx_t *ctx, prov_wifi_config_t *config);

/**
 * @brief 等待收到WiFi配置
 *
 * @param ctx 配网上下文
 * @param timeout_ms 超时时间（毫秒），0表示无限等待
 *
 * @return EA_OK收到配置，EA_ERR_INVALID参数无效，EA_ERR_TIMEOUT超时
 */
ea_err_t prov_wait_for_config(prov_ctx_t *ctx, uint32_t timeout_ms);

/**
 * @brief 获取当前配网状态
 *
 * @param ctx 配网上下文
 *
 * @return 当前状态，ctx为NULL时返回PROV_STATE_IDLE
 */
prov_state_t prov_get_state(prov_ctx_t *ctx);

/**
 * @brief 注册状态变化回调
 *
 * @param ctx 配网上下文
 * @param cb 回调函数
 * @param user_data 用户数据
 */
void prov_set_state_callback(prov_ctx_t *ctx, prov_state_callback_t cb, void *user_data);

/**
 * @brief 将配网状态转换为字符串
 *
 * @param state 配网状态
 *
 * @return 状态对应的字符串表示
 */
const char *prov_state_to_string(prov_state_t state);

/**
 * @brief 清除存储的WiFi配置
 *
 * @return EA_OK成功，错误码失败
 */
ea_err_t prov_clear_config(void);

#endif