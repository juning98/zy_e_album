/**
 * @file sd_image_store.h
 * @brief SD 卡图片存储接口定义
 *
 * 本模块定义了从 SD 卡读取 ELBP 格式图片的接口。
 * 采用分块读取方式，支持非阻塞式加载大图片。
 *
 * ELBP 文件格式：
 *   - 文件头：32 字节，包含元数据
 *   - 图片数据：紧随文件头，按行存储
 *   - 支持分块读取，每块最大 4KB
 *
 * 架构说明：
 *   - 分块读取：将大图片分解为小块逐步加载
 *   - CRC 校验：确保数据完整性
 *   - 非阻塞：轮询式读取，不阻塞主循环
 *
 * @note 配合 display 组件使用，读取后送入帧缓冲
 *
 * @see sd_card.h
 */

#ifndef SD_IMAGE_STORE_H
#define SD_IMAGE_STORE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 常量定义 ==================== */

/** 文件头大小（32 字节） */
#define IMAGE_HEADER_SIZE 32

/** 图片魔数 "ELBP" */
#define IMAGE_MAGIC 0x454C4250

/** 分块读取块大小 */
#define IMAGE_CHUNK_SIZE 4096

/** 最大图片宽度 */
#define IMAGE_MAX_WIDTH 800

/** 最大图片高度 */
#define IMAGE_MAX_HEIGHT 600

/* ==================== 枚举定义 ==================== */

/**
 * @brief 图片像素格式枚举
 */
typedef enum {
    PIXEL_FORMAT_MONO = 0,      /**< 单色黑白 */
    PIXEL_FORMAT_GRAY_4 = 1,    /**< 4 级灰度 */
    PIXEL_FORMAT_GRAY_16 = 2,   /**< 16 级灰度 */
    PIXEL_FORMAT_RGB_565 = 3,   /**< RGB565 彩色 */
    PIXEL_FORMAT_EINK_6COLOR = 4 /**< 6 色墨水屏（黑白黄红蓝绿） */
} pixel_format_t;

/**
 * @brief 分块读取状态枚举
 */
typedef enum {
    CHUNK_STATE_IDLE = 0,      /**< 空闲状态：未开始读取 */
    CHUNK_STATE_READING,       /**< 读取状态：正在读取数据 */
    CHUNK_STATE_COMPLETE,      /**< 完成状态：读取完成 */
    CHUNK_STATE_ERROR          /**< 错误状态：读取失败 */
} chunk_state_t;

/* ==================== 结构体定义 ==================== */

/**
 * @brief 图片文件头结构体（32 字节）
 *
 * ELBP 文件格式的文件头，包含图片元数据。
 */
typedef struct __attribute__((packed)) {
    uint32_t magic;            /**< 魔数，应为 IMAGE_MAGIC ("ELBP") */
    uint16_t version;          /**< 格式版本号 */
    uint16_t width;            /**< 图片宽度 */
    uint16_t height;           /**< 图片高度 */
    uint8_t  pixel_format;     /**< 像素格式 */
    uint8_t  rotation;         /**< 旋转角度 (0/90/180/270) */
    uint32_t data_size;        /**< 图片数据大小（不含文件头） */
    uint32_t data_crc32;       /**< 图片数据 CRC32 校验值 */
    uint32_t reserved[2];      /**< 保留字段 */
    uint32_t header_crc32;     /**< 文件头 CRC32 校验值 */
} image_header_t;

/**
 * @brief 分块读取上下文结构体
 *
 * 管理分块读取过程的状态信息。
 */
typedef struct {
    char file_path[256];       /**< 文件路径 */
    FILE *file_handle;         /**< 文件句柄 */
    image_header_t header;     /**< 文件头信息 */
    uint32_t total_chunks;     /**< 总块数 */
    uint32_t current_chunk;    /**< 当前块索引 */
    uint32_t bytes_read;       /**< 已读取字节数 */
    chunk_state_t state;       /**< 读取状态 */
    ea_err_t last_error;       /**< 最后一次错误码 */
    uint32_t calc_crc32;       /**< 计算中的 CRC32 值 */
    bool header_valid;         /**< 文件头是否有效 */
} sd_chunk_ctx_t;

/**
 * @brief 图片信息结构体
 *
 * 简化的图片信息，用于快速查询。
 */
typedef struct {
    uint16_t width;            /**< 图片宽度 */
    uint16_t height;           /**< 图片高度 */
    uint8_t  pixel_format;     /**< 像素格式 */
    uint8_t  rotation;         /**< 旋转角度 */
    uint32_t data_size;        /**< 数据大小 */
    uint32_t file_size;        /**< 文件总大小 */
} image_info_t;

/* ==================== 公开 API ==================== */

/**
 * @brief 初始化分块读取上下文
 *
 * 初始化分块读取上下文，准备从指定文件读取图片。
 *
 * @param[in] file_path 图片文件路径（绝对路径）
 * @param[in,out] ctx 分块读取上下文指针
 *
 * @return 初始化结果
 *   - EA_OK: 初始化成功
 *   - EA_ERR_INVALID: 参数无效
 *   - EA_ERR_SD_FILE_NOT_FOUND: 文件未找到
 *   - EA_ERR_SD_MOUNT_FAILED: SD 卡未挂载
 *
 * @note 初始化后会自动读取并验证文件头
 */
ea_err_t sd_image_load_chunk_init(const char *file_path, sd_chunk_ctx_t *ctx);

/**
 * @brief 执行一次分块读取轮询
 *
 * 读取一个数据块到缓冲区。
 *
 * @param[in,out] ctx 分块读取上下文指针
 * @param[out] buffer 数据缓冲区指针
 * @param[in] buffer_size 缓冲区大小
 * @param[out] bytes_read 实际读取的字节数
 *
 * @return 当前读取状态
 *   - CHUNK_STATE_READING: 读取中，需要继续轮询
 *   - CHUNK_STATE_COMPLETE: 读取完成
 *   - CHUNK_STATE_ERROR: 读取失败
 *
 * @note 缓冲区大小建议不小于 IMAGE_CHUNK_SIZE
 */
chunk_state_t sd_image_load_chunk_poll(sd_chunk_ctx_t *ctx,
                                        uint8_t *buffer,
                                        size_t buffer_size,
                                        size_t *bytes_read);

/**
 * @brief 清理分块读取上下文
 *
 * 关闭文件句柄并重置上下文状态。
 *
 * @param[in,out] ctx 分块读取上下文指针
 *
 * @return 操作结果
 *   - EA_OK: 成功
 */
ea_err_t sd_image_load_chunk_deinit(sd_chunk_ctx_t *ctx);

/**
 * @brief 验证文件头有效性
 *
 * 检查文件头是否有效，包括魔数、版本、CRC 等。
 *
 * @param[in] header 文件头指针
 *
 * @return 验证结果
 *   - EA_OK: 文件头有效
 *   - EA_ERR_SD_CRC_MISMATCH: CRC 校验失败
 *   - EA_ERR_INVALID: 格式不正确
 */
ea_err_t sd_image_validate_header(const image_header_t *header);

/**
 * @brief 获取图片信息
 *
 * 从文件中读取图片元数据，不读取图片数据。
 *
 * @param[in] file_path 图片文件路径
 * @param[out] info 图片信息结构体指针
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_SD_FILE_NOT_FOUND: 文件未找到
 *   - EA_ERR_INVALID: 文件格式错误
 */
ea_err_t sd_image_get_info(const char *file_path, image_info_t *info);

/**
 * @brief 一次性加载整个图片
 *
 * 将整个图片数据加载到缓冲区（阻塞式）。
 * 适合小图片或初始化场景。
 *
 * @param[in] file_path 图片文件路径
 * @param[out] header 文件头指针，用于接收元数据（可为 NULL）
 * @param[out] buffer 数据缓冲区指针
 * @param[in] buffer_size 缓冲区大小
 * @param[out] bytes_read 实际读取的字节数（可为 NULL）
 *
 * @return 操作结果
 *   - EA_OK: 成功
 *   - EA_ERR_SD_FILE_NOT_FOUND: 文件未找到
 *   - EA_ERR_SD_CRC_MISMATCH: CRC 校验失败
 *   - EA_ERR_NO_MEM: 缓冲区不足
 */
ea_err_t sd_image_load_full(const char *file_path,
                            image_header_t *header,
                            uint8_t *buffer,
                            size_t buffer_size,
                            size_t *bytes_read);

/**
 * @brief 计算数据 CRC32
 *
 * 计算指定数据的 CRC32 校验值。
 *
 * @param[in] data 数据指针
 * @param[in] length 数据长度
 *
 * @return CRC32 校验值
 */
uint32_t sd_image_calc_crc32(const uint8_t *data, size_t length);

/**
 * @brief 获取分块读取进度
 *
 * @param[in] ctx 分块读取上下文指针
 *
 * @return 读取进度（0-100）
 */
uint8_t sd_image_get_progress(const sd_chunk_ctx_t *ctx);

/**
 * @brief 将像素格式转换为字符串
 *
 * @param format 像素格式枚举值
 *
 * @return 格式对应的字符串描述
 */
const char *pixel_format_to_str(pixel_format_t format);

#ifdef __cplusplus
}
#endif

#endif /* SD_IMAGE_STORE_H */
