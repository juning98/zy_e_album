/**
 * @file epd_gdep040e01.h
 * @brief GDEP040E01 6色电子墨水屏驱动接口
 *
 * 本驱动负责 ESP32-S3 与 GDEP040E01 电子墨水屏的 SPI 通信控制。
 *
 * 硬件规格：
 *   - 分辨率：600 x 400 像素
 *   - 颜色：6色（黑、白、黄、红、蓝、绿）
 *   - 接口：SPI @ 4MHz（可配置）
 *
 * 刷新流程：
 *   1. 写入图像数据 (CMD 0x10)
 *   2. 上电 (CMD 0x04)
 *   3. 下发刷新参数 (CMD 0x06)
 *   4. 触发刷新 (CMD 0x12)
 *   5. 等待完成 (BUSY)
 *   6. 断电 (CMD 0x02)
 *
 * @note 颜色索引为 8bit 存储，驱动内部打包为 4bit x2 传输
 *
 * @see display.h
 */

#ifndef EPD_GDEP040E01_H
#define EPD_GDEP040E01_H

#include <stdbool.h>
#include <stdint.h>

#include "display.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief GDEP040E01 命令码定义
 *
 * | 宏定义         | 值     | 功能说明                              |
 * |---------------|--------|-------------------------------------|
 * | EPD_CMD_PSR   | 0x00   | 面板设置 (Panel Setting)              |
 * | EPD_CMD_PWR   | 0x01   | 电源控制 (Power Control)              |
 * | EPD_CMD_POF   | 0x02   | 断电 (Power Off)                      |
 * | EPD_CMD_POFS  | 0x03   | 断电序列 (Power Off Sequence)          |
 * | EPD_CMD_PON   | 0x04   | 上电 (Power On)                       |
 * | EPD_CMD_BTST1 | 0x05   | 启动信号控制1 (Boost Control 1)        |
 * | EPD_CMD_BTST2 | 0x06   | 启动信号控制2 (Boost Control 2)        |
 * | EPD_CMD_DSLP  | 0x07   | 深度休眠 (Deep Sleep)                 |
 * | EPD_CMD_BTST3 | 0x08   | 启动信号控制3 (Boost Control 3)        |
 * | EPD_CMD_DTM   | 0x10   | 写图像内存 (Data Start Transmission)   |
 * | EPD_CMD_DRF   | 0x12   | 显示刷新 (Display Refresh)             |
 * | EPD_CMD_PLL   | 0x30   | PLL控制 (PLL Control)                  |
 * | EPD_CMD_CDI   | 0x50   | VCOM数据间隔 (VCOM Data Interval)      |
 * | EPD_CMD_TCON  | 0x60   | TCON设置 (Gate/Source Control)         |
 * | EPD_CMD_TRES  | 0x61   | 分辨率设置 (Resolution Setting)         |
 * | EPD_CMD_T_VDCS| 0x84   | T_VDCS控制                            |
 * | EPD_CMD_PWS   | 0xE3   | 电源优化 (Power Saving)                |
 */
#define EPD_CMD_PSR    0x00U
#define EPD_CMD_PWR    0x01U
#define EPD_CMD_POF    0x02U
#define EPD_CMD_POFS   0x03U
#define EPD_CMD_PON    0x04U
#define EPD_CMD_BTST1  0x05U
#define EPD_CMD_BTST2  0x06U
#define EPD_CMD_DSLP   0x07U
#define EPD_CMD_BTST3  0x08U
#define EPD_CMD_DTM    0x10U
#define EPD_CMD_DRF    0x12U
#define EPD_CMD_PLL    0x30U
#define EPD_CMD_CDI    0x50U
#define EPD_CMD_TCON   0x60U
#define EPD_CMD_TRES   0x61U
#define EPD_CMD_T_VDCS 0x84U
#define EPD_CMD_PWS    0xE3U

/**
 * @brief 驱动初始化
 *
 * 初始化 SPI 总线、GPIO 引脚、驱动上下文。
 * 该函数在 display_init() 中自动调用。
 *
 * @return 初始化结果
 */
ea_err_t epd_driver_init(void);

/**
 * @brief 全屏刷新
 *
 * 执行一次完整屏幕刷新流程：
 *   1. 写入图像数据
 *   2. 上电
 *   3. 触发刷新
 *   4. 等待完成
 *   5. 断电
 *
 * @param frame 帧描述符
 *
 * @return 刷新结果
 */
ea_err_t epd_driver_refresh_frame(const display_frame_desc_t *frame);

/**
 * @brief 局部刷新
 *
 * @note GDEP040E01 暂不支持局部刷新
 *
 * @param region 区域描述符
 *
 * @return 始终返回 EA_ERR_NOT_SUPPORTED
 */
ea_err_t epd_driver_refresh_region(const display_region_desc_t *region);

/**
 * @brief 电源控制
 *
 * @param state 电源状态
 *
 * @return 操作结果
 */
ea_err_t epd_driver_set_power(display_power_state_t state);

/**
 * @brief 故障恢复
 *
 * 当刷新失败后，尝试恢复驱动状态。
 *
 * @return 恢复结果
 */
ea_err_t epd_driver_recover(void);

/**
 * @brief 获取驱动实例
 *
 * @return 驱动结构体指针
 */
const display_driver_t *epd_gdep040e01_get_driver(void);

/**
 * @brief 等待 BUSY 引脚释放
 *
 * @param timeout_ms 超时时间（毫秒）
 *
 * @return 等待成功返回 true，超时返回 false
 */
bool epd_wait_busy(uint32_t timeout_ms);

/**
 * @brief 硬件复位
 *
 * 拉低 RST 引脚至少 10ms，然后拉高并等待 120ms。
 */
void epd_hw_reset(void);

/**
 * @brief 执行初始化序列
 *
 * 下发所有必要的初始化命令配置屏幕。
 *
 * @return 操作结果
 */
ea_err_t epd_init_sequence(void);

/**
 * @brief 颜色映射转换
 *
 * 将 8bit 颜色索引转换为驱动要求的格式。
 * GDEP040E01 使用 4bit 打包格式（2像素=1字节）。
 *
 * @param color 8bit 颜色索引
 *
 * @return 驱动颜色码
 */
uint8_t epd_color_map(uint8_t color);

/**
 * @brief SPI 总线申请
 *
 * @param timeout_ms 超时时间（毫秒）
 *
 * @return 申请成功返回 true
 */
bool epd_spi_acquire(uint32_t timeout_ms);

/**
 * @brief SPI 总线释放
 */
void epd_spi_release(void);

#ifdef __cplusplus
}
#endif

#endif
