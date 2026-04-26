/**
 * @file ea_err.c
 * @brief 统一错误码实现
 *
 * 本文件实现错误码到字符串的转换功能。
 */

#include "ea_err.h"

#include <stddef.h>

/**
 * @brief 错误码字符串映射表
 *
 * 使用数组索引映射错误码到字符串。
 * 部分索引可能为 NULL（未使用的错误码）。
 */
static const char *s_err_strings[] = {
    [0]                    = "OK",           /**< 成功 */
    [1]                    = "GENERIC",      /**< 通用错误 */
    [2]                    = "NO_MEM",       /**< 内存不足 */
    [3]                    = "TIMEOUT",      /**< 超时 */
    [4]                    = "INVALID",      /**< 参数无效 */
    [5]                    = "NOT_FOUND",    /**< 未找到 */
    [6]                    = "BUSY",         /**< 忙 */
    [7]                    = "STATE",        /**< 状态错误 */
    [0x1001]               = "SPI_LOCKED",   /**< SPI 锁定 */
    [0x1002]               = "SPI_TIMEOUT",  /**< SPI 超时 */
    [0x2001]               = "DISPLAY_INIT", /**< 显示初始化失败 */
    [0x2002]               = "DISPLAY_PARAM",/**< 显示参数错误 */
    [0x2003]               = "DISPLAY_HW",   /**< 显示硬件错误 */
    [0x2004]               = "DISPLAY_BUSY", /**< 显示忙 */
    [0x3001]               = "NET_LINK_DOWN",/**< 网络链路断开 */
    [0x3002]               = "NET_CONNECT",  /**< 网络连接失败 */
    [0x3003]               = "NET_TIMEOUT",  /**< 网络超时 */
    [0x3004]               = "NET_PARSE",    /**< 解析失败 */
    [0x3005]               = "NET_NO_TASK",  /**< 无任务 */
    [0x3006]               = "NET_SERVER",   /**< 服务器错误 */
    [0x4001]               = "STORAGE_INIT", /**< 存储初始化失败 */
    [0x4002]               = "STORAGE_READ", /**< 存储读取失败 */
    [0x4003]               = "STORAGE_WRITE",/**< 存储写入失败 */
    [0x5001]               = "PROV_WIFI",    /**< 配网 WiFi 错误 */
    [0x5002]               = "PROV_HTTP",    /**< 配网 HTTP 错误 */
    [0x6001]               = "APP_INIT",     /**< 应用初始化失败 */
};

const char *ea_err_to_str(ea_err_t err)
{
    /* 遍历数组查找匹配的错误码 */
    for (size_t i = 0; i < sizeof(s_err_strings) / sizeof(s_err_strings[0]); i++) {
        if (s_err_strings[i] != NULL && (ea_err_t)i == err) {
            return s_err_strings[i];
        }
    }
    return "UNKNOWN";
}
