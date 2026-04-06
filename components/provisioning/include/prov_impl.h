/**
 * @file prov_impl.h
 * @brief 配网组件私有接口
 *
 * 包含NVS操作和内部函数声明。
 */

#ifndef PROV_IMPL_H
#define PROV_IMPL_H

#include "prov.h"

/** NVS命名空间 */
#define PROV_NVS_NAMESPACE "prov"
/** NVS中SSID的键名 */
#define PROV_NVS_KEY_SSID "wifi_ssid"
/** NVS中密码的键名 */
#define PROV_NVS_KEY_PASS "wifi_pass"
/** WiFi最大重试次数 */
#define PROV_WIFI_RETRY_MAX 3

/**
 * @brief 保存WiFi配置到NVS
 *
 * @param ssid WiFi SSID
 * @param password WiFi密码
 *
 * @return EA_OK成功，EA_ERR_STORAGE_WRITE失败
 */
ea_err_t prov_nvs_save_wifi_config(const char *ssid, const char *password);

/**
 * @brief 从NVS加载WiFi配置
 *
 * @param ssid 输出参数，SSID缓冲区
 * @param ssid_len SSID缓冲区长度
 * @param password 输出参数，密码缓冲区
 * @param pass_len 密码缓冲区长度
 *
 * @return EA_OK成功，EA_ERR_STORAGE_READ失败
 */
ea_err_t prov_nvs_load_wifi_config(char *ssid, size_t ssid_len, char *password, size_t pass_len);

/**
 * @brief 清除NVS中的WiFi配置
 *
 * @return EA_OK成功，EA_ERR_STORAGE_WRITE失败
 */
ea_err_t prov_nvs_clear_wifi_config(void);

/**
 * @brief 检查NVS中是否有WiFi配置
 *
 * @return true有配置，false无配置
 */
bool prov_nvs_has_wifi_config(void);

#endif