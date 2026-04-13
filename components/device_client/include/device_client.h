/**
 * @file device_client.h
 * @brief 设备注册与心跳客户端接口
 */

#ifndef DEVICE_CLIENT_H
#define DEVICE_CLIENT_H

#include <stdbool.h>
#include <stddef.h>

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 设备注册状态信息
 */
typedef struct {
    bool registered;           /**< 是否已注册 */
    char verify_code[7];       /**< 6位验证码 */
    char device_code[32];      /**< 设备编码 */
    char device_name[64];      /**< 设备名称 */
    char status[16];           /**< 设备状态 */
    int code_expire_sec;       /**< 验证码剩余有效期（秒） */
    char code_version[32];     /**< 验证码版本号 */
} device_client_info_t;

/**
 * @brief 调用设备注册接口
 *
 * @param out_info 输出注册状态
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_register(device_client_info_t *out_info);

/**
 * @brief 调用设备心跳接口
 *
 * @param out_info 输出心跳状态
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_heartbeat(device_client_info_t *out_info);

/**
 * @brief 将设备编码写入NVS
 *
 * @param device_code 设备编码
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_save_device_code(const char *device_code);

/**
 * @brief 从NVS读取设备编码
 *
 * @param out_device_code 输出缓存
 * @param out_len 输出缓存长度
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_load_device_code(char *out_device_code, size_t out_len);

#ifdef __cplusplus
}
#endif

#endif
