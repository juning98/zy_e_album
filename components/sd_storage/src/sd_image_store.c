/**
 * @file sd_image_store.c
 * @brief SD 卡图片存储实现
 *
 * 本模块实现从 SD 卡读取 ELBP 格式图片的功能。
 * 采用分块读取和 CRC32 校验确保数据完整性。
 */

#include "sd_image_store.h"
#include "sd_card.h"
#include "ea_err.h"
#include "ea_log.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* ==================== 常量定义 ==================== */

/** 模块日志标签 */
static const char *TAG = "SD_IMAGE";

/** CRC32 查找表 */
static const uint32_t s_crc32_table[256] = {
    0x00000000, 0x77073096, 0xEE0E612C, 0x990951BA,
    0x076DC419, 0x706AF48F, 0xE963A535, 0x9E6495A3,
    0x0EDB8832, 0x79DCB8A4, 0xE0D5E91E, 0x97D2D988,
    0x09B64C2B, 0x7EB17CBD, 0xE7B82D07, 0x90BF1D91,
    0x1DB71064, 0x6AB020F2, 0xF3B97148, 0x84BE41DE,
    0x1ADAD47D, 0x6DDDE4EB, 0xF4D4B551, 0x83D385C7,
    0x136C9856, 0x646BA8C0, 0xFD62F97A, 0x8A65C9EC,
    0x14015C4F, 0x63066CD9, 0xFA0F3D63, 0x8D080DF5,
    0x3B6E20C8, 0x4C69105E, 0xD56041E4, 0xA2677172,
    0x3C03E4D1, 0x4B04D447, 0xD20D85FD, 0xA50AB56B,
    0x35B5A8FA, 0x42B2986C, 0xDBBBC9D6, 0xACBCF940,
    0x32D86CE3, 0x45DF5C75, 0xDCD60DCF, 0xABD13D59,
    0x26D930AC, 0x51DE003A, 0xC8D75180, 0xBFD06116,
    0x21B4F4B5, 0x56B3C423, 0xCFBA9599, 0xB8BDA50F,
    0x2802B89E, 0x5F058808, 0xC60CD9B2, 0xB10BE924,
    0x2F6F7C87, 0x58684C11, 0xC1611DAB, 0xB6662D3D,
    0x76DC4190, 0x01DB7106, 0x98D220BC, 0xEFD5102A,
    0x71B18589, 0x06B6B51F, 0x9FBFE4A5, 0xE8B8D433,
    0x7807C9A2, 0x0F00F934, 0x9609A88E, 0xE10E9818,
    0x7F6A0DBB, 0x086D3D2D, 0x91646C97, 0xE6635C01,
    0x6B6B51F4, 0x1C6C6162, 0x856530D8, 0xF262004E,
    0x6C0695ED, 0x1B01A57B, 0x8208F4C1, 0xF50FC457,
    0x65B0D9C6, 0x12B7E950, 0x8BBEB8EA, 0xFCB9887C,
    0x62DD1DDF, 0x15DA2D49, 0x8CD37CF3, 0xFBD44C65,
    0x4DB26158, 0x3AB551CE, 0xA3BC0074, 0xD4BB30E2,
    0x4ADFA541, 0x3DD895D7, 0xA4D1C46D, 0xD3D6F4FB,
    0x4369E96A, 0x346ED9FC, 0xAD678846, 0xDA60B8D0,
    0x44042D73, 0x33031DE5, 0xAA0A4C5F, 0xDD0D7C99,
    0x5005713C, 0x270241AA, 0xBE0B1010, 0xC90C2086,
    0x5768B525, 0x206F85B3, 0xB966D409, 0xCE61E49F,
    0x5EDEF90E, 0x29D9C998, 0xB0D09822, 0xC7D7A8B4,
    0x59B33D17, 0x2EB40D81, 0xB7BD5C3B, 0xC0BA6CAD,
    0xEDB88320, 0x9ABFB3B6, 0x03B6E20C, 0x74B1D29A,
    0xEAD54739, 0x9DD277AF, 0x04DB2615, 0x73DC1683,
    0xE3630B12, 0x94643B84, 0x0D6D6A3E, 0x7A6A5AA8,
    0xE40ECF0B, 0x9309FF9D, 0x0A00AE27, 0x7D079EB1,
    0xF00F9344, 0x8708A3D2, 0x1E01F268, 0x6906C2FE,
    0xF762575D, 0x806567CB, 0x196C3671, 0x6E6B06E7,
    0xFED41B76, 0x89D32BE0, 0x10DA7A5A, 0x67DD4ACC,
    0xF9B9DF6F, 0x8EBEEFF9, 0x17B7BE43, 0x60B08ED5,
    0xD6D6A3E8, 0xA1D1937E, 0x38D8C2C4, 0x4FDFF252,
    0xD1BB67F1, 0xA6BC5767, 0x3FB506DD, 0x48B2364B,
    0xD80D2BDA, 0xAF0A1B4C, 0x36034AF6, 0x41047A60,
    0xDF60EFC3, 0xA867DF55, 0x316E8EEF, 0x4669BE79,
    0xCB61B38C, 0xBC66831A, 0x256FD2A0, 0x5268E236,
    0xCC0C7795, 0xBB0B4703, 0x220216B9, 0x5505262F,
    0xC5BA3BBE, 0xB2BD0B28, 0x2BB45A92, 0x5CB36A04,
    0xC2D7FFA7, 0xB5D0CF31, 0x2CD99E8B, 0x5BDEAE1D,
    0x9B64C2B0, 0xEC63F226, 0x756AA39C, 0x026D930A,
    0x9C0906A9, 0xEB0E363F, 0x72076785, 0x05005713,
    0x95BF4A82, 0xE2B87A14, 0x7BB12BAE, 0x0CB61B38,
    0x92D28E9B, 0xE5D5BE0D, 0x7CDCEFB7, 0x0BDBDF21,
    0x86D3D2D4, 0xF1D4E242, 0x68DDB3F8, 0x1FDA836E,
    0x81BE16CD, 0xF6B9265B, 0x6FB077E1, 0x18B74777,
    0x88085AE6, 0xFF0F6A70, 0x66063BCA, 0x11010B5C,
    0x8F659EFF, 0xF862AE69, 0x616BFFD3, 0x166CCF45,
    0xA00AE278, 0xD70DD2EE, 0x4E048354, 0x3903B3C2,
    0xA7672661, 0xD06016F7, 0x4969474D, 0x3E6E77DB,
    0xAED16A4A, 0xD9D65ADC, 0x40DF0B66, 0x37D83BF0,
    0xA9BCAE53, 0xDede9EC5, 0x47D7897F, 0x30D0B8E9,
    0xBDDA8B1C, 0xCADD9B8A, 0x53D49030, 0x24D380A6,
    0xBA17E605, 0xCD109593, 0x541F6E59, 0x231865CF,
    0xB00C2718, 0xC70B8A84, 0x5E0588D8, 0x29024E0E,
    0xB104E981, 0xC6039B17, 0x5F0C2F8D, 0x280B5B1B
};

/* ==================== 内部函数声明 ==================== */

/**
 * @brief 计算 CRC32
 *
 * @param data 数据指针
 * @param length 数据长度
 * @param init_val 初始值
 *
 * @return CRC32 值
 */
static uint32_t calc_crc32_internal(const uint8_t *data, size_t length, uint32_t init_val);

/**
 * @brief 读取文件头
 *
 * @param ctx 分块读取上下文
 *
 * @return 操作结果
 */
static ea_err_t read_file_header(sd_chunk_ctx_t *ctx);

/* ==================== 公开 API 实现 ==================== */

ea_err_t sd_image_load_chunk_init(const char *file_path, sd_chunk_ctx_t *ctx)
{
    // 参数检查
    if (file_path == NULL || ctx == NULL) {
        EA_LOGE(TAG, "Invalid parameters");
        return EA_ERR_INVALID;
    }

    // 检查 SD 卡是否已挂载
    if (!sd_card_is_mounted()) {
        EA_LOGE(TAG, "SD card not mounted");
        return EA_ERR_SD_MOUNT_FAILED;
    }

    // 初始化上下文
    memset(ctx, 0, sizeof(sd_chunk_ctx_t));
    strncpy(ctx->file_path, file_path, sizeof(ctx->file_path) - 1);
    ctx->file_path[sizeof(ctx->file_path) - 1] = '\0';
    ctx->state = CHUNK_STATE_IDLE;
    ctx->header_valid = false;

    // 打开文件
    ctx->file_handle = fopen(file_path, "rb");
    if (ctx->file_handle == NULL) {
        EA_LOGE(TAG, "Failed to open file: %s", file_path);
        ctx->last_error = EA_ERR_SD_FILE_NOT_FOUND;
        ctx->state = CHUNK_STATE_ERROR;
        return EA_ERR_SD_FILE_NOT_FOUND;
    }

    // 读取文件头
    ea_err_t err = read_file_header(ctx);
    if (err != EA_OK) {
        fclose(ctx->file_handle);
        ctx->file_handle = NULL;
        ctx->last_error = err;
        ctx->state = CHUNK_STATE_ERROR;
        return err;
    }

    // 计算总块数
    uint32_t data_size = ctx->header.data_size;
    ctx->total_chunks = (data_size + IMAGE_CHUNK_SIZE - 1) / IMAGE_CHUNK_SIZE;
    if (ctx->total_chunks == 0) {
        ctx->total_chunks = 1;
    }

    // 初始化 CRC 计算
    ctx->calc_crc32 = 0xFFFFFFFF;

    // 设置状态为读取中
    ctx->state = CHUNK_STATE_READING;
    ctx->current_chunk = 0;
    ctx->bytes_read = 0;

    EA_LOGI(TAG, "Chunk load initialized: %s, total chunks: %lu",
            file_path, (unsigned long)ctx->total_chunks);

    return EA_OK;
}

chunk_state_t sd_image_load_chunk_poll(sd_chunk_ctx_t *ctx,
                                        uint8_t *buffer,
                                        size_t buffer_size,
                                        size_t *bytes_read)
{
    // 参数检查
    if (ctx == NULL || buffer == NULL) {
        if (bytes_read != NULL) {
            *bytes_read = 0;
        }
        return CHUNK_STATE_ERROR;
    }

    // 初始化输出
    if (bytes_read != NULL) {
        *bytes_read = 0;
    }

    // 检查状态
    if (ctx->state != CHUNK_STATE_READING) {
        return ctx->state;
    }

    // 检查文件句柄
    if (ctx->file_handle == NULL) {
        EA_LOGE(TAG, "File handle is NULL");
        ctx->last_error = EA_ERR_SD_READ_FAILED;
        ctx->state = CHUNK_STATE_ERROR;
        return CHUNK_STATE_ERROR;
    }

    // 检查是否已完成
    if (ctx->current_chunk >= ctx->total_chunks) {
        ctx->state = CHUNK_STATE_COMPLETE;
        return CHUNK_STATE_COMPLETE;
    }

    // 计算本次读取大小
    size_t to_read = IMAGE_CHUNK_SIZE;
    if (to_read > buffer_size) {
        to_read = buffer_size;
    }

    // 计算剩余数据
    uint32_t remaining = ctx->header.data_size - ctx->bytes_read;
    if (to_read > remaining) {
        to_read = remaining;
    }

    // 读取数据
    size_t read_count = fread(buffer, 1, to_read, ctx->file_handle);
    if (read_count == 0 && !feof(ctx->file_handle)) {
        // 读取错误
        EA_LOGE(TAG, "Failed to read file: %s", ctx->file_path);
        ctx->last_error = EA_ERR_SD_READ_FAILED;
        ctx->state = CHUNK_STATE_ERROR;
        return CHUNK_STATE_ERROR;
    }

    // 更新 CRC
    if (read_count > 0) {
        ctx->calc_crc32 = calc_crc32_internal(buffer, read_count, ctx->calc_crc32);
    }

    // 更新状态
    ctx->bytes_read += read_count;
    ctx->current_chunk++;

    // 输出读取字节数
    if (bytes_read != NULL) {
        *bytes_read = read_count;
    }

    // 检查是否完成
    if (ctx->bytes_read >= ctx->header.data_size) {
        // 最终 CRC 值
        ctx->calc_crc32 ^= 0xFFFFFFFF;

        // 校验 CRC
        if (ctx->header.data_crc32 != 0 && ctx->calc_crc32 != ctx->header.data_crc32) {
            EA_LOGE(TAG, "CRC mismatch: expected 0x%08lX, got 0x%08lX",
                    (unsigned long)ctx->header.data_crc32, (unsigned long)ctx->calc_crc32);
            ctx->last_error = EA_ERR_SD_CRC_MISMATCH;
            ctx->state = CHUNK_STATE_ERROR;
            return CHUNK_STATE_ERROR;
        }

        EA_LOGI(TAG, "Chunk load complete, CRC OK");
        ctx->state = CHUNK_STATE_COMPLETE;
        return CHUNK_STATE_COMPLETE;
    }

    return CHUNK_STATE_READING;
}

ea_err_t sd_image_load_chunk_deinit(sd_chunk_ctx_t *ctx)
{
    if (ctx == NULL) {
        return EA_ERR_INVALID;
    }

    // 关闭文件
    if (ctx->file_handle != NULL) {
        fclose(ctx->file_handle);
        ctx->file_handle = NULL;
    }

    // 重置状态
    ctx->state = CHUNK_STATE_IDLE;
    ctx->current_chunk = 0;
    ctx->bytes_read = 0;

    EA_LOGD(TAG, "Chunk load context cleaned up");
    return EA_OK;
}

ea_err_t sd_image_validate_header(const image_header_t *header)
{
    if (header == NULL) {
        return EA_ERR_INVALID;
    }

    // 检查魔数
    if (header->magic != IMAGE_MAGIC) {
        EA_LOGE(TAG, "Invalid magic: 0x%08lX (expected 0x%08lX)",
                (unsigned long)header->magic, (unsigned long)IMAGE_MAGIC);
        return EA_ERR_INVALID;
    }

    // 检查版本（仅支持版本 1）
    if (header->version != 1) {
        EA_LOGE(TAG, "Unsupported version: %d", header->version);
        return EA_ERR_INVALID;
    }

    // 检查尺寸限制
    if (header->width == 0 || header->height == 0 ||
        header->width > IMAGE_MAX_WIDTH || header->height > IMAGE_MAX_HEIGHT) {
        EA_LOGE(TAG, "Invalid image size: %dx%d", header->width, header->height);
        return EA_ERR_INVALID;
    }

    // 检查像素格式
    if (header->pixel_format > PIXEL_FORMAT_RGB_565) {
        EA_LOGE(TAG, "Invalid pixel format: %d", header->pixel_format);
        return EA_ERR_INVALID;
    }

    // 检查旋转角度（注意：uint8_t 最大 255，270 超出范围）
    // 270 度旋转用值 3 表示（0=0°, 1=90°, 2=180°, 3=270°）
    // 或者文件格式应使用 uint16_t 存储
    if (header->rotation > 3) {
        EA_LOGW(TAG, "Invalid rotation: %d, will be treated as 0", header->rotation);
    }

    // 验证文件头 CRC
    uint32_t calc_crc = calc_crc32_internal((const uint8_t *)header,
                                             IMAGE_HEADER_SIZE - sizeof(uint32_t),
                                             0xFFFFFFFF);
    calc_crc ^= 0xFFFFFFFF;

    if (header->header_crc32 != 0 && calc_crc != header->header_crc32) {
        EA_LOGE(TAG, "Header CRC mismatch: expected 0x%08lX, got 0x%08lX",
                (unsigned long)header->header_crc32, (unsigned long)calc_crc);
        return EA_ERR_SD_CRC_MISMATCH;
    }

    return EA_OK;
}

ea_err_t sd_image_get_info(const char *file_path, image_info_t *info)
{
    if (file_path == NULL || info == NULL) {
        return EA_ERR_INVALID;
    }

    // 检查 SD 卡是否已挂载
    if (!sd_card_is_mounted()) {
        return EA_ERR_SD_MOUNT_FAILED;
    }

    // 打开文件
    FILE *f = fopen(file_path, "rb");
    if (f == NULL) {
        return EA_ERR_SD_FILE_NOT_FOUND;
    }

    // 获取文件大小
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);

    // 读取文件头
    image_header_t header;
    size_t read_count = fread(&header, 1, sizeof(header), f);
    fclose(f);

    if (read_count != sizeof(header)) {
        return EA_ERR_SD_READ_FAILED;
    }

    // 验证文件头
    ea_err_t err = sd_image_validate_header(&header);
    if (err != EA_OK) {
        return err;
    }

    // 填充信息
    info->width = header.width;
    info->height = header.height;
    info->pixel_format = header.pixel_format;
    info->rotation = header.rotation;
    info->data_size = header.data_size;
    info->file_size = (uint32_t)file_size;

    return EA_OK;
}

ea_err_t sd_image_load_full(const char *file_path,
                            image_header_t *header,
                            uint8_t *buffer,
                            size_t buffer_size,
                            size_t *bytes_read)
{
    // 参数检查
    if (file_path == NULL || buffer == NULL) {
        return EA_ERR_INVALID;
    }

    if (bytes_read != NULL) {
        *bytes_read = 0;
    }

    // 检查 SD 卡是否已挂载
    if (!sd_card_is_mounted()) {
        return EA_ERR_SD_MOUNT_FAILED;
    }

    // 打开文件
    FILE *f = fopen(file_path, "rb");
    if (f == NULL) {
        return EA_ERR_SD_FILE_NOT_FOUND;
    }

    // 读取文件头
    image_header_t local_header;
    size_t read_count = fread(&local_header, 1, sizeof(local_header), f);
    if (read_count != sizeof(local_header)) {
        fclose(f);
        return EA_ERR_SD_READ_FAILED;
    }

    // 验证文件头
    ea_err_t err = sd_image_validate_header(&local_header);
    if (err != EA_OK) {
        fclose(f);
        return err;
    }

    // 检查缓冲区大小
    if (buffer_size < local_header.data_size) {
        fclose(f);
        return EA_ERR_NO_MEM;
    }

    // 读取数据
    read_count = fread(buffer, 1, local_header.data_size, f);
    fclose(f);

    if (read_count != local_header.data_size) {
        return EA_ERR_SD_READ_FAILED;
    }

    // 校验 CRC
    uint32_t calc_crc = sd_image_calc_crc32(buffer, local_header.data_size);
    if (local_header.data_crc32 != 0 && calc_crc != local_header.data_crc32) {
        EA_LOGE(TAG, "CRC mismatch in full load");
        return EA_ERR_SD_CRC_MISMATCH;
    }

    // 返回文件头
    if (header != NULL) {
        *header = local_header;
    }

    if (bytes_read != NULL) {
        *bytes_read = read_count;
    }

    return EA_OK;
}

uint32_t sd_image_calc_crc32(const uint8_t *data, size_t length)
{
    return calc_crc32_internal(data, length, 0xFFFFFFFF) ^ 0xFFFFFFFF;
}

uint8_t sd_image_get_progress(const sd_chunk_ctx_t *ctx)
{
    if (ctx == NULL || ctx->total_chunks == 0) {
        return 0;
    }

    return (uint8_t)((ctx->current_chunk * 100) / ctx->total_chunks);
}

const char *pixel_format_to_str(pixel_format_t format)
{
    switch (format) {
    case PIXEL_FORMAT_MONO:    return "MONO";
    case PIXEL_FORMAT_GRAY_4:  return "GRAY_4";
    case PIXEL_FORMAT_GRAY_16: return "GRAY_16";
    case PIXEL_FORMAT_RGB_565: return "RGB_565";
    default:                   return "UNKNOWN";
    }
}

/* ==================== 内部函数实现 ==================== */

static uint32_t calc_crc32_internal(const uint8_t *data, size_t length, uint32_t init_val)
{
    uint32_t crc = init_val;

    for (size_t i = 0; i < length; i++) {
        crc = (crc >> 8) ^ s_crc32_table[(crc ^ data[i]) & 0xFF];
    }

    return crc;
}

static ea_err_t read_file_header(sd_chunk_ctx_t *ctx)
{
    // 读取文件头
    size_t read_count = fread(&ctx->header, 1, sizeof(image_header_t), ctx->file_handle);
    if (read_count != sizeof(image_header_t)) {
        EA_LOGE(TAG, "Failed to read file header");
        return EA_ERR_SD_READ_FAILED;
    }

    // 验证文件头
    ea_err_t err = sd_image_validate_header(&ctx->header);
    if (err != EA_OK) {
        EA_LOGE(TAG, "Invalid file header: %d", err);
        return err;
    }

    ctx->header_valid = true;

    EA_LOGI(TAG, "Image header: %dx%d, format=%s, rotation=%d",
            ctx->header.width, ctx->header.height,
            pixel_format_to_str(ctx->header.pixel_format),
            ctx->header.rotation);

    return EA_OK;
}
