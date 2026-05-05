/**
 * @file album_ui.h
 * @brief 相册屏幕提示与维护刷新接口
 */

#ifndef ALBUM_UI_H
#define ALBUM_UI_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 显示配网提示界面
 *
 * @return 无
 */
void album_ui_show_provisioning(void);

/**
 * @brief 显示 WiFi 连接成功界面
 *
 * @return 无
 */
void album_ui_show_success(void);

/**
 * @brief 显示设备绑定验证码界面
 *
 * @param verify_code 6 位验证码字符串
 *
 * @return 无
 */
void album_ui_show_verify_code(const char *verify_code);

/**
 * @brief 显示设备 SN 不一致错误界面
 *
 * @return 无
 */
void album_ui_show_sn_mismatch(void);

/**
 * @brief 按周期执行防烧屏全白刷新
 *
 * @return 无
 */
void album_ui_run_anti_burn_cycle_if_needed(void);

/**
 * @brief 立即执行一次全白刷新
 *
 * @return 无
 */
void album_ui_force_white_refresh(void);

/**
 * @brief 显示临时色块测试界面（编译开关启用时生效）
 *
 * @return 无
 */
void album_ui_show_temp_color_blocks_once(void);

/**
 * @brief 显示 OTA 更新进度界面
 *
 * @param progress 下载进度百分比（0-100）
 * @param status_text 状态文字（如"检查更新中..."、"下载中..."）
 *
 * @return 无
 */
void album_ui_show_ota_progress(int progress, const char *status_text);

#ifdef __cplusplus
}
#endif

#endif /* ALBUM_UI_H */
