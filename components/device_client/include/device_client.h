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
/**
 * @brief 显示任务分块信息
 */
typedef struct {
    int block_index;            /**< 块索引 */
    int offset;                 /**< 数据偏移量（字节） */
    int length;                 /**< 块长度（字节） */
    uint32_t crc32;            /**< CRC32校验值 */
} display_block_info_t;

/**
 * @brief 显示任务信息
 */
typedef struct {
    char display_code[32];     /**< 显示任务编码 */
    char attachment_code[32];   /**< 附件编码 */
    int width;                 /**< 图片宽度（像素） */
    int height;                /**< 图片高度（像素） */
    int block_size;            /**< 分块大小（字节） */
    int block_count;           /**< 总分块数 */
    int total_size;             /**< 设备流总字节数 */
    display_block_info_t blocks[64]; /**< 分块列表（最多64块） */
} display_task_info_t;

typedef struct {
    bool registered;           /**< 是否已注册 */
    char verify_code[7];       /**< 6位验证码 */
    char device_code[32];      /**< 设备编码 */
    char device_name[64];      /**< 设备名称 */
    char status[16];           /**< 设备状态 */
    int code_expire_sec;       /**< 验证码剩余有效期（秒） */
    char code_version[32];     /**< 验证码版本号 */
    bool has_display_task;     /**< 是否有待执行的显示任务 */
    display_task_info_t display_task; /**< 显示任务信息 */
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

/**
 * @brief 获取显示任务详情（分块列表）
 *
 * @param display_code 显示任务编码
 * @param out_task 输出任务详情
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_fetch_display_info(const char *display_code,
                                          display_task_info_t *out_task);

/**
 * @brief 下载指定分块数据
 *
 * @param display_code 显示任务编码
 * @param block_index 分块索引（从0开始）
 * @param out_buf 输出缓冲区
 * @param buf_size 缓冲区大小
 * @param out_len 实际读取长度
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_download_block(const char *display_code,
                                      int block_index,
                                      uint8_t *out_buf,
                                      size_t buf_size,
                                      size_t *out_len);

/**
 * @brief 上报分块下载完成
 *
 * @param display_code 显示任务编码
 * @param block_index 分块索引（从0开始）
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_complete_block(const char *display_code,
                                      int block_index);

/**
 * @brief 确认显示任务完成
 *
 * @param display_code 显示任务编码
 *
 * @return EA_OK 成功
 */
ea_err_t device_client_complete_display(const char *display_code);

#ifdef __cplusplus
}
#endif

#endif
