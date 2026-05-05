# TF 卡离线模式需求文档

> 创建时间：2026-04-26
> 版本：v2.1
> 状态：核心功能已完成，CRC校验和SD卡时序已优化

---

## 1. 背景

### 1.1 问题分析

当前电子相册仅支持 WiFi 联网模式，功耗较高：

| 工作状态 | 电流 | 持续时长 | 单次耗能 |
|----------|------|----------|----------|
| 整机待机（休眠） | 50mA | 24小时 | 3.96 Wh/天 |
| 水墨屏刷新 | 50mA | 30秒 | 0.0014 Wh/次 |
| SPI 串口通讯 | 80mA | 10秒 | 0.0007 Wh/次 |
| **HTTP 服务请求（WiFi）** | **115mA** | 5秒 | 0.0005 Wh/次 |

**核心问题**：WiFi HTTP 请求功耗高，低功耗场景不适用。

### 1.2 解决方案

增加 TF 卡离线模式：
- 联网模式：WiFi 拉取图片（实时性高）
- 离线模式：TF 卡本地播放（功耗低）

---

## 2. 硬件资源

### 2.1 TF 卡 SPI 引脚

| 信号 | GPIO | 说明 |
|------|------|------|
| SD_CS（片选） | GPIO1 | - |
| SPI MOSI | GPIO38 | 数据输出 |
| SPI SCK | GPIO39 | 时钟 |
| SPI MISO | GPIO40 | 数据输入 |

**SPI 总线**：SPI3_HOST（独立于电子墨水屏的 SPI2_HOST）

### 2.2 模式切换 GPIO

| GPIO | 功能 | 电平含义 |
|------|------|----------|
| GPIO41 | 模式切换开关 | 高电平=离线模式，低电平=联网模式 |

**功耗分析**：
- 开关断开（默认）：GPIO 高电平（内部上拉）→ 离线模式 → **零额外功耗**
- 开关闭合：GPIO 低电平（接地）→ 联网模式 → 约 110μA 额外功耗（联网时功耗远大于此）

### 2.3 手动下一张按钮 GPIO

| GPIO | 功能 | 触发方式 |
|------|------|----------|
| GPIO42 | 手动下一张按钮 | 按下触发（低电平有效，内部上拉） |

### 2.4 完整 GPIO 使用情况

| GPIO | 用途 | 模块 |
|------|------|------|
| GPIO0 | Boot 按钮 / 长按重新配网 | main |
| GPIO1 | TF 卡 CS | sd_storage |
| GPIO4 | 白刷按钮 | main |
| GPIO8 | 电子墨水屏 MOSI | display |
| GPIO9 | 电子墨水屏 SCLK | display |
| GPIO10 | 电子墨水屏 CS | display |
| GPIO11 | 电子墨水屏 DC | display |
| GPIO12 | 电子墨水屏 RST | display |
| GPIO13 | 电子墨水屏 BUSY | display |
| GPIO38 | TF 卡 MOSI | sd_storage |
| GPIO39 | TF 卡 SCLK | sd_storage |
| GPIO40 | TF 卡 MISO | sd_storage |
| GPIO41 | 模式切换开关 | main |
| GPIO42 | 手动下一张按钮 | main |

---

## 3. 功能需求

### 3.1 模式切换

| 模式 | 触发条件 | 行为 |
|------|----------|------|
| 联网模式 | GPIO41 = 低电平 | 现有逻辑不变（配网、注册、心跳、拉图） |
| 离线模式 | GPIO41 = 高电平 | 从 TF 卡读取图片并播放 |

**模式切换时机**：
- 系统启动时检测 GPIO 状态，决定进入哪种模式
- 运行中模式切换：检测到 GPIO 状态变化，在安全点切换模式

### 3.2 离线模式功能

#### 3.2.1 图片存储格式

| 项目 | 规格 |
|------|------|
| 文件系统 | FAT32 |
| 存储目录 | `/album/images/` |
| 图片尺寸 | 600×400 像素 |

**图片文件头格式（32 字节，小端序）**：

| 偏移 | 长度 | 字段 | 说明 |
|------|------|------|------|
| 0x00 | 4 | magic | 魔数 `0x454C4250` ("ELBP") |
| 0x04 | 2 | version | 格式版本 (0x0001) |
| 0x06 | 2 | width | 图片宽度 |
| 0x08 | 2 | height | 图片高度 |
| 0x0A | 1 | pixel_format | 像素格式 (0=单色, 1=4灰, 2=16灰, 3=RGB565, 4=6色墨水屏) |
| 0x0B | 1 | rotation | 旋转角度编码 (0=0°, 1=90°, 2=180°, 3=270°) |
| 0x0C | 4 | data_size | 像素数据长度（不含文件头） |
| 0x10 | 4 | data_crc32 | 像素数据 CRC32 校验（ISO 3309） |
| 0x14 | 8 | reserved | 保留字段（全0） |
| 0x1C | 4 | header_crc32 | 文件头前28字节 CRC32 校验（ISO 3309） |
| 0x20 | N | pixel_data | 像素数据 |

**文件头结构体**：

```c
#define IMAGE_MAGIC     0x454C4250  // "ELBP"
#define IMAGE_HEADER_SIZE 32

typedef struct __attribute__((packed)) {
    uint32_t magic;            // 魔数
    uint16_t version;          // 格式版本
    uint16_t width;            // 图片宽度
    uint16_t height;           // 图片高度
    uint8_t  pixel_format;     // 像素格式 (0-4)
    uint8_t  rotation;         // 旋转角度编码 (0-3)
    uint32_t data_size;        // 像素数据长度
    uint32_t data_crc32;       // 像素数据 CRC32
    uint32_t reserved[2];      // 保留字段
    uint32_t header_crc32;     // 文件头 CRC32
} image_header_t;              // 32 bytes
```

**像素编码转换（服务端→设备端）**：

| 颜色 | 服务端编码 | 设备端编码 | 驱动码 |
|------|-----------|-----------|--------|
| 黑色 | 0x00 | 0x00 | BLACK |
| 白色 | 0xFF | 0x11 | WHITE |
| 黄色 | 0xFC | 0x22 | YELLOW |
| 红色 | 0xE0 | 0x33 | RED |
| 蓝色 | 0x03 | 0x55 | BLUE |
| 绿色 | 0x1C | 0x66 | GREEN |

> 注意：ELBP 文件中存储的是服务端编码，设备端加载时在 `ofsm_states.c` 中转换为设备端编码。

#### 3.2.2 播放列表管理

| 项目 | 规格 |
|------|------|
| 播放列表文件 | `/album/playlist.json` |
| 配置文件 | `/album/config.json` |
| 进度文件 | `/album/progress.bin`（独立持久化） |
| 播放顺序 | 按文件名顺序循环 |
| 进度持久化 | 记录当前播放索引，断电重启后继续 |

**playlist.json 格式**：
```json
{
  "images": ["001.bin", "002.bin", "003.bin"],
  "current_index": 0
}
```

**config.json 格式**：
```json
{
  "play_interval_ms": 3600000,
  "auto_play": true
}
```

**progress.bin 格式（原子写入）**：

| 偏移 | 长度 | 字段 | 说明 |
|------|------|------|------|
| 0x00 | 4 | magic | 魔数 `0x50524F47` ("PROG") |
| 0x04 | 4 | current_index | 当前播放索引 |
| 0x08 | 4 | play_count | 播放次数 |
| 0x0C | 4 | timestamp | 时间戳 |
| 0x10 | 4 | crc32 | CRC32 校验 |

**原子写入策略**：
- 双备份文件：`progress.0.bin` 和 `progress.1.bin`
- 写入时交替更新，读取时选择有效的最新文件

#### 3.2.3 播放触发方式

| 触发方式 | 说明 |
|----------|------|
| 定时自动播放 | 默认 1 小时切换，可通过配置调整 |
| 按钮手动触发 | GPIO42 按下立即切换下一张 |
| 启动恢复 | 上电后从上次位置继续播放 |

#### 3.2.4 配置项

| 配置项 | 默认值 | 说明 |
|--------|--------|------|
| 播放间隔 | 3600000ms (1小时) | 自动切换图片的时间间隔 |
| 自动播放 | true | 是否启用自动播放 |

---

## 4. 软件架构

### 4.1 架构概述

采用 **事件驱动状态机** 架构，解决同步阻塞问题：

```
┌─────────────────────────────────────────────────────────────────┐
│                     离线播放状态机 (OFSM)                        │
├─────────────────────────────────────────────────────────────────┤
│                                                                 │
│  ┌─────────┐    EV_TIMER     ┌─────────┐    LOAD_OK    ┌───────┐│
│  │  IDLE   │ ──────────────► │ LOADING │ ────────────► │DISPLAY││
│  └─────────┘                 └─────────┘               └───────┘│
│       ▲                           │                          │   │
│       │                      LOAD_FAIL                      │   │
│       │                           ▼                          │   │
│       │                     ┌─────────┐                      │   │
│       │                     │  ERROR  │                      │   │
│       │                     └─────────┘                      │   │
│       │                           │                          │   │
│       │                      RECOVER                         │   │
│       │                           │                          ▼   │
│       └───────────────────────   └────────────────────────────┘ │
│                                                                 │
│  事件源：定时器 / 按钮 / TF卡插拔 / 模式切换 / 显示完成          │
└─────────────────────────────────────────────────────────────────┘
```

### 4.2 状态机设计

#### 4.2.1 状态定义

```c
typedef enum {
    OFSM_STATE_INIT = 0,      // 初始化：SD 卡检测与挂载
    OFSM_STATE_INIT_FAILED,   // 初始化失败（安全点）
    OFSM_STATE_IDLE,          // 空闲：等待触发（安全点）
    OFSM_STATE_LOADING,       // 加载中：读取图片数据
    OFSM_STATE_DISPLAY,       // 显示中：屏幕刷新
    OFSM_STATE_ERROR,         // 错误：异常状态（安全点）
    OFSM_STATE_SHUTDOWN,      // 关闭：切换到联网模式
} ofsm_state_t;
```

#### 4.2.2 事件定义

```c
typedef enum {
    OFSM_EV_NONE = 0,
    OFSM_EV_TIMER,           // 定时器触发
    OFSM_EV_BUTTON_NEXT,     // 按钮：下一张
    OFSM_EV_SD_INSERTED,     // TF卡插入
    OFSM_EV_SD_REMOVED,      // TF卡拔出
    OFSM_EV_LOAD_COMPLETE,   // 加载完成
    OFSM_EV_LOAD_FAILED,     // 加载失败
    OFSM_EV_DISPLAY_DONE,    // 显示完成
    OFSM_EV_MODE_SWITCH,     // 模式切换请求
    OFSM_EV_RECOVER,         // 恢复请求
} ofsm_event_t;
```

#### 4.2.3 状态转换表

| 当前状态 | 事件 | 下一状态 | 动作 |
|----------|------|----------|------|
| INIT | TIMER | INIT | 轮询继续初始化（SD卡轮询式挂载） |
| INIT | LOAD_COMPLETE | LOADING | 初始化成功，开始加载 |
| INIT | LOAD_FAILED | INIT_FAILED | 初始化失败 |
| INIT | MODE_SWITCH | SHUTDOWN | 退出离线模式 |
| INIT | RECOVER | INIT | 触发初始化流程 |
| INIT_FAILED | TIMER | INIT | 重试初始化 |
| IDLE | TIMER/BUTTON_NEXT | LOADING | 开始加载图片 |
| IDLE | SD_REMOVED | ERROR | 显示"请插入 TF 卡" |
| IDLE | MODE_SWITCH | SHUTDOWN | 执行模式切换 |
| LOADING | LOAD_COMPLETE | DISPLAY | 提交显示请求 |
| LOADING | LOAD_FAILED | ERROR | 记录错误，尝试恢复 |
| LOADING | SD_REMOVED | ERROR | 取消加载 |
| DISPLAY | DISPLAY_DONE | IDLE | 重置定时器，保存进度 |
| ERROR | SD_INSERTED | IDLE | 重新初始化 |
| ERROR | RECOVER | IDLE | 尝试恢复播放 |
| ERROR | MODE_SWITCH | SHUTDOWN | 退出离线模式 |

#### 4.2.4 状态超时定义

| 状态 | 超时时间 | 超时处理 |
|------|----------|----------|
| INIT | 无超时 | 由 sd_card_init_poll 内部管理重试 |
| INIT_FAILED | 定时重试 | 定时器触发重新初始化 |
| IDLE | 可配置（默认60秒） | 自动加载下一张 |
| LOADING | 6000ms | 跳过当前图片，进入 ERROR |
| DISPLAY | 30000ms | 超时视为完成，进入 IDLE |
| ERROR | 5000ms | 自动尝试恢复 |

```c
// 状态超时配置
static const struct {
    uint32_t timeout_ms;
    ofsm_state_t timeout_next;
    bool can_switch_mode;  // 是否允许在此状态切换模式
} state_config[] = {
    [OFSM_STATE_INIT]         = {0,     OFSM_STATE_INIT,        false}, // 无超时，轮询式
    [OFSM_STATE_INIT_FAILED]  = {0,     OFSM_STATE_INIT_FAILED, true},
    [OFSM_STATE_IDLE]         = {0,     OFSM_STATE_IDLE,        true},
    [OFSM_STATE_LOADING]      = {6000,  OFSM_STATE_ERROR,       false},
    [OFSM_STATE_DISPLAY]      = {30000, OFSM_STATE_IDLE,        false},
    [OFSM_STATE_ERROR]        = {5000,  OFSM_STATE_IDLE,        true},
};
```

### 4.3 新增组件

```
components/
└── sd_storage/
    ├── CMakeLists.txt
    ├── Kconfig.projbuild
    ├── include/
    │   ├── sd_card.h          # TF 卡基础操作
    │   ├── sd_image_store.h   # 图片存储管理
    │   ├── sd_playlist.h      # 播放列表管理
    │   ├── ofsm.h             # 状态机框架
    │   └── app_resource.h     # 资源保护
    └── src/
        ├── sd_card.c
        ├── sd_image_store.c
        ├── sd_playlist.c
        ├── ofsm.c             # 状态机核心
        └── ofsm_states.c      # 状态处理函数
```

### 4.4 组件职责

| 模块 | 职责 |
|------|------|
| `sd_card` | TF 卡初始化、挂载、卸载、热插拔检测 |
| `sd_image_store` | 图片文件的分块读取、校验 |
| `sd_playlist` | 播放列表解析、索引管理、进度持久化 |
| `ofsm` | 离线播放状态机核心引擎 |
| `app_resource` | 帧缓冲资源保护、模式切换协调 |

### 4.5 API 设计

#### sd_card.h

```c
/**
 * @brief SD 卡初始化超时配置
 */
#define SD_INIT_TIMEOUT_MS        5000
#define SD_SPI_INIT_TIMEOUT_MS    1000
#define SD_CARD_DETECT_TIMEOUT_MS 2000
#define SD_MOUNT_TIMEOUT_MS       3000
#define SD_READ_RETRY_COUNT       3
#define SD_READ_RETRY_DELAY_MS    100

/**
 * @brief 轮询式初始化 TF 卡
 *
 * 非阻塞调用，需周期性调用直到返回完成
 *
 * @return EA_OK 初始化完成
 * @return EA_ERR_SD_POLL_BUSY 正在进行中，需继续轮询
 */
ea_err_t sd_card_init_poll(void);

/**
 * @brief 获取轮询状态
 */
typedef enum {
    SD_POLL_IDLE,
    SD_POLL_SPI_INIT,
    SD_POLL_CARD_DETECT,
    SD_POLL_MOUNT,
    SD_POLL_DONE,
    SD_POLL_FAILED
} sd_poll_state_t;

sd_poll_state_t sd_card_get_poll_state(void);

/**
 * @brief 卸载 TF 卡
 */
ea_err_t sd_card_deinit(void);

/**
 * @brief 检测 TF 卡是否已挂载
 */
bool sd_card_is_mounted(void);

/**
 * @brief 获取 TF 卡容量信息
 */
ea_err_t sd_card_get_info(uint32_t *total_kb, uint32_t *free_kb);
```

#### sd_image_store.h

```c
/**
 * @brief 分块读取参数
 */
#define SD_READ_CHUNK_SIZE   4096    // 单块大小 4KB
#define SD_IMAGE_CHUNK_COUNT 60      // 总块数 240KB / 4KB

/**
 * @brief 分块读取上下文
 */
typedef struct {
    int image_index;       // 当前图片索引
    int chunk_index;       // 当前块索引 (0-59)
    uint8_t *active_buf;   // 当前活动缓冲区
    uint8_t *ready_buf;    // 已就绪缓冲区
} sd_chunk_ctx_t;

/**
 * @brief 初始化分块读取
 */
ea_err_t sd_image_load_chunk_init(sd_chunk_ctx_t *ctx, int index);

/**
 * @brief 轮询式读取下一块（非阻塞）
 *
 * @return EA_OK 读取成功
 * @return EA_ERR_SD_POLL_BUSY 正在进行中
 */
ea_err_t sd_image_load_chunk_poll(sd_chunk_ctx_t *ctx, sd_load_status_t *status);

/**
 * @brief 获取就绪缓冲区数据
 */
uint8_t* sd_image_load_chunk_get_data(sd_chunk_ctx_t *ctx);

/**
 * @brief 验证图片文件头
 */
ea_err_t sd_image_validate_header(const image_header_t *header);

/**
 * @brief 获取图片数量
 */
int sd_image_count(void);

/**
 * @brief 获取图片列表
 */
int sd_image_get_list(char names[][32], int max_count);
```

#### sd_playlist.h

```c
/**
 * @brief 进度文件原子写入策略
 */
#define PLAYLIST_FILE       "/album/playlist.json"
#define PLAYLIST_TMP_FILE   "/album/playlist.json.tmp"
#define PLAYLIST_BAK_FILE   "/album/playlist.json.bak"
#define PROGRESS_FILE_0     "/album/progress.0.bin"
#define PROGRESS_FILE_1     "/album/progress.1.bin"

/**
 * @brief 初始化播放列表
 */
ea_err_t sd_playlist_init(void);

/**
 * @brief 获取下一张图片索引
 */
int sd_playlist_get_next(void);

/**
 * @brief 获取当前图片索引
 */
int sd_playlist_get_current(void);

/**
 * @brief 原子保存播放进度
 */
ea_err_t sd_playlist_save_atomic(void);

/**
 * @brief 安全加载播放进度
 */
ea_err_t sd_playlist_load_safe(void);

/**
 * @brief 获取播放间隔（毫秒）
 */
uint32_t sd_playlist_get_interval(void);

/**
 * @brief 处理 playlist.json 损坏
 */
ea_err_t sd_playlist_recover(void);
```

#### ofsm.h

```c
/**
 * @brief 初始化离线播放状态机
 */
ea_err_t ofsm_init(const ofsm_config_t *config);

/**
 * @brief 启动状态机任务
 */
ea_err_t ofsm_start(void);

/**
 * @brief 停止状态机任务
 */
ea_err_t ofsm_stop(void);

/**
 * @brief 发送事件到状态机
 */
ea_err_t ofsm_send_event(ofsm_event_t event, uint32_t timeout_ms);

/**
 * @brief 获取当前状态
 */
ofsm_state_t ofsm_get_state(void);

/**
 * @brief 检查是否处于安全切换点
 */
bool ofsm_is_safe_switch_point(void);
```

#### app_resource.h

```c
/**
 * @brief 帧缓冲资源保护
 */
typedef struct {
    SemaphoreHandle_t lock;       // 互斥锁
    uint8_t *frame_buf;           // 帧缓冲指针
    size_t frame_buf_size;        // 缓冲大小
    volatile bool in_use;         // 使用中标志
} frame_buffer_ctx_t;

/**
 * @brief 双缓冲交换控制
 */
typedef struct {
    uint8_t *buf_front;           // 前缓冲（正在显示）
    uint8_t *buf_back;            // 后缓冲（正在写入）
    SemaphoreHandle_t swap_lock;  // 交换锁
    volatile bool swap_pending;   // 交换等待标志
} double_buffer_ctx_t;

/**
 * @brief 请求模式切换
 */
ea_err_t request_mode_switch(bool target_mode);

/**
 * @brief 获取帧缓冲使用权
 */
uint8_t* acquire_frame_buffer(uint32_t timeout_ms);

/**
 * @brief 释放帧缓冲使用权
 */
void release_frame_buffer(void);
```

### 4.6 双缓冲机制

```
┌─────────────────┐     ┌─────────────────┐
│  前缓冲 (240KB)  │     │  后缓冲 (240KB)  │
│  正在显示       │     │  正在加载        │
└────────┬────────┘     └────────┬────────┘
         │                       │
    ┌────▼────┐             ┌────▼────┐
    │ 显示中  │ ◄── 交换 ──► │ 加载中  │
    └─────────┘             └─────────┘
```

**交换流程**：
1. 后台加载完成，设置 `swap_pending = true`
2. 显示完成回调中检测 `swap_pending`
3. 获取 `swap_lock`，交换前后缓冲指针
4. 释放 `swap_lock`，触发下一帧加载

### 4.7 模式切换安全协议

**安全点定义**：
- `OFSM_STATE_IDLE`：无活跃 I/O 操作
- `OFSM_STATE_ERROR`：已释放资源
- `OFSM_STATE_INIT_FAILED`：资源未分配

**切换流程**：

```
模式切换请求
     │
     ▼
┌─────────────┐
│ 设置切换标志 │
└──────┬──────┘
       │
       ▼
┌─────────────┐
│ 等待安全点   │ ◄─── 超时 3 秒 ───► 强制切换
└──────┬──────┘
       │
       ▼
┌─────────────┐
│ 获取资源锁   │
└──────┬──────┘
       │
       ▼
┌─────────────┐
│ 清理当前模式 │
└──────┬──────┘
       │
       ▼
┌─────────────┐
│ 初始化新模式 │
└──────┬──────┘
       │
       ▼
┌─────────────┐
│ 释放资源锁   │
└─────────────┘
```

### 4.8 主程序集成

```c
void app_main(void) {
    // 1. 最早检测模式
    gpio_config_t mode_gpio = {
        .pin_bit_mask = 1ULL << GPIO_NUM_41,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&mode_gpio);
    
    bool is_offline = (gpio_get_level(GPIO_NUM_41) == 1);
    
    ESP_ERROR_CHECK(nvs_flash_init());
    
    if (is_offline) {
        // 离线模式初始化
        offline_mode_start();
    } else {
        // 联网模式（现有逻辑）
        prov_ctx_t *prov = prov_init();
        prov_set_state_callback(prov, prov_state_cb, prov);
        // ...
    }
}
```

---

## 5. 错误处理

### 5.1 新增错误码

```c
/* ==================== SD 卡相关错误码 (0x7000-0x7FFF) ==================== */

#define EA_ERR_SD_BASE              ((ea_err_t)0x7000)
#define EA_ERR_SD_INIT_FAILED       (EA_ERR_SD_BASE + 1)   // SD 卡初始化失败
#define EA_ERR_SD_MOUNT_FAILED      (EA_ERR_SD_BASE + 2)   // SD 卡挂载失败
#define EA_ERR_SD_NOT_MOUNTED       (EA_ERR_SD_BASE + 3)   // SD 卡未挂载
#define EA_ERR_SD_REMOVED           (EA_ERR_SD_BASE + 4)   // SD 卡已拔出
#define EA_ERR_SD_READ_FAILED       (EA_ERR_SD_BASE + 5)   // SD 卡读取失败
#define EA_ERR_SD_WRITE_FAILED      (EA_ERR_SD_BASE + 6)   // SD 卡写入失败
#define EA_ERR_SD_NO_IMAGES         (EA_ERR_SD_BASE + 7)   // 无可用图片
#define EA_ERR_SD_INVALID_INDEX     (EA_ERR_SD_BASE + 8)   // 无效的图片索引
#define EA_ERR_SD_IMAGE_CORRUPTED   (EA_ERR_SD_BASE + 9)   // 图片文件损坏
#define EA_ERR_SD_JSON_PARSE_FAILED (EA_ERR_SD_BASE + 10)  // JSON 解析失败
#define EA_ERR_SD_PLAYLIST_REBUILD  (EA_ERR_SD_BASE + 11)  // 播放列表重建
#define EA_ERR_SD_POLL_BUSY         (EA_ERR_SD_BASE + 12)  // 轮询进行中

/* ==================== 状态机相关错误码 (0x8000-0x8FFF) ==================== */

#define EA_ERR_OFSM_BASE            ((ea_err_t)0x8000)
#define EA_ERR_OFSM_INIT_FAILED     (EA_ERR_OFSM_BASE + 1) // 状态机初始化失败
#define EA_ERR_OFSM_INVALID_STATE   (EA_ERR_OFSM_BASE + 2) // 无效状态
#define EA_ERR_OFSM_INVALID_EVENT   (EA_ERR_OFSM_BASE + 3) // 无效事件
#define EA_ERR_OFSM_QUEUE_FULL      (EA_ERR_OFSM_BASE + 4) // 事件队列满
#define EA_ERR_OFSM_TIMEOUT         (EA_ERR_OFSM_BASE + 5) // 状态机超时
```

### 5.2 异常场景处理

| 场景 | 检测方式 | 恢复动作 |
|------|----------|----------|
| TF 卡未插入 | `sd_card_init_poll()` 失败 | 显示"请插入 TF 卡"，每 5 秒重试 |
| TF 卡格式错误 | 挂载失败 | 显示"请格式化为 FAT32"，不自动格式化 |
| 无图片文件 | `sd_image_count() == 0` | 显示"无图片"提示 |
| 图片文件损坏 | 文件头校验/CRC32 失败 | 跳过并记录日志，继续下一张 |
| 所有图片损坏 | 无有效图片 | 显示"无可用图片" |
| playlist.json 损坏 | cJSON 解析失败 | 扫描 `/album/images/` 重建列表 |
| config.json 损坏 | cJSON 解析失败 | 使用默认配置 |
| 进度文件损坏 | CRC32 校验失败 | 从备份文件恢复，或从头开始 |

### 5.3 TF 卡热插拔检测

**方案 A：软件轮询（默认）**

```c
#define SD_CHECK_INTERVAL_MS 5000

static void sd_poll_task(void *arg) {
    while (1) {
        bool mounted = sd_card_is_mounted();
        bool accessible = (stat("/album", &st) == 0);
        
        if (mounted && !accessible) {
            // TF 卡被拔出
            ofsm_send_event(OFSM_EV_SD_REMOVED, 0);
        }
        
        vTaskDelay(pdMS_TO_TICKS(SD_CHECK_INTERVAL_MS));
    }
}
```

### 5.4 GPIO42 按钮状态联动

| 系统状态 | 是否响应 | 动作 |
|----------|----------|------|
| INIT | 否 | 忽略 |
| IDLE | 是 | 立即加载下一张 |
| LOADING | 否 | 忽略（或排队） |
| DISPLAY | 否 | 忽略（或排队） |
| ERROR | 是 | 触发恢复 |

---

## 6. 内存预算

### 6.1 PSRAM 分配策略

ESP32-S3-N16R8 内存配置：
- 内部 RAM: 512KB
- PSRAM: 8MB

| 用途 | 大小 | 位置 | 说明 |
|------|------|------|------|
| 帧缓冲 | 240KB | PSRAM | 600×400×1byte |
| 后缓冲 | 240KB | PSRAM | 离线模式预加载 |
| HTTP 下载缓冲 | 32KB | PSRAM | 分块下载 |
| 文件读取缓冲 | 4KB | 内部 RAM | FAT 文件系统 |
| 任务栈 | 各 4KB | 内部 RAM | 多任务栈空间 |

**PSRAM 总使用**：约 512KB，剩余约 7.5MB

```c
// 内存分配宏
#define ALLOC_FRAME_BUF()   heap_caps_malloc(240*1024, MALLOC_CAP_SPIRAM)
#define ALLOC_BACK_BUF()    heap_caps_malloc(240*1024, MALLOC_CAP_SPIRAM)
```

---

## 7. Kconfig 配置项

```
menu "TF 卡离线模式配置"
    config EA_SD_ENABLED
        bool "启用 TF 卡离线模式"
        default y

    config EA_SD_SPI_FREQ_HZ
        int "SPI 时钟频率（Hz）"
        default 20000000
        range 1000000 40000000

    config EA_SD_PIN_MOSI
        int "MOSI 引脚 GPIO"
        default 38

    config EA_SD_PIN_MISO
        int "MISO 引脚 GPIO"
        default 40

    config EA_SD_PIN_SCLK
        int "SCLK 引脚 GPIO"
        default 39

    config EA_SD_PIN_CS
        int "CS 引脚 GPIO"
        default 1

    config EA_SD_MODE_GPIO
        int "模式切换 GPIO"
        default 41

    config EA_SD_NEXT_GPIO
        int "下一张按钮 GPIO"
        default 42

    config EA_SD_PLAY_INTERVAL_MS
        int "默认播放间隔（毫秒）"
        default 3600000

    config EA_SD_TASK_STACK
        int "离线播放任务栈大小"
        default 4096

    config EA_SD_EVENT_QUEUE_SIZE
        int "状态机事件队列深度"
        default 10
        range 5 32

    config EA_SD_INIT_TIMEOUT_MS
        int "SD 卡初始化超时（毫秒）"
        default 5000

    config EA_SD_LOAD_TIMEOUT_MS
        int "图片加载超时（毫秒）"
        default 6000

    config EA_SD_DISPLAY_TIMEOUT_MS
        int "显示超时（毫秒）"
        default 30000

    config EA_SD_MODE_SWITCH_TIMEOUT_MS
        int "模式切换超时（毫秒）"
        default 3000

    config EA_SD_ERROR_RECOVER_MS
        int "错误自动恢复间隔（毫秒）"
        default 5000

    config EA_SD_IMAGE_CRC_CHECK
        bool "启用图片 CRC32 校验"
        default y
        help
            启用后会增加约 240KB 数据的 CRC 计算，但能更准确识别损坏图片。

    config EA_SD_PROGRESS_BACKUP
        bool "启用进度双备份"
        default y
        help
            启用后进度文件会同时写入两个备份，防止断电损坏。
endmenu
```

---

## 8. 实现任务清单

### Phase 0：状态机框架（新增）

| # | 任务 | 优先级 | 依赖 | 状态 | 验收标准 |
|---|------|--------|------|------|----------|
| 0.1 | 实现 `ofsm.h` 状态机接口定义 | P0 | - | ✅ 完成 | 接口头文件通过编译 |
| 0.2 | 实现 `ofsm.c` 状态机核心引擎 | P0 | 0.1 | ✅ 完成 | 状态转换正确 |
| 0.3 | 实现事件队列（FreeRTOS Queue） | P0 | 0.1 | ✅ 完成 | 队列深度 ≥10 |
| 0.4 | 实现状态超时保护机制 | P0 | 0.2 | ✅ 完成 | 超时自动恢复 |
| 0.5 | 实现 `app_resource.h` 资源保护 | P0 | 0.1 | ✅ 完成 | 帧缓冲锁正常 |

### Phase 1：基础设施

| # | 任务 | 优先级 | 依赖 | 状态 | 验收标准 |
|---|------|--------|------|------|----------|
| 1.1 | 创建 `sd_storage` 组件目录结构 | P0 | - | ✅ 完成 | 目录结构完整 |
| 1.2 | 实现 `sd_card.c` - TF 卡轮询初始化 | P0 | 0.5 | ✅ 完成 | 初始化成功率 ≥99% |
| 1.3 | SD 卡上电时序优化（空CLK+延迟） | P0 | 1.2 | ✅ 完成 | 首次挂载成功 |
| 1.4 | 实现 TF 卡热插拔检测 | P0 | 1.2 | ⚠️ 待验证 | 检测响应 <5s |
| 1.5 | 新增 SD 卡错误码到 `ea_err.h` | P0 | - | ✅ 完成 | 错误码完整 |
| 1.6 | 创建 Kconfig.projbuild 配置 | P0 | 1.1 | ✅ 完成 | 所有配置项可用 |

### Phase 2：图片存储

| # | 任务 | 优先级 | 依赖 | 状态 | 验收标准 |
|---|------|--------|------|------|----------|
| 2.1 | 实现 `sd_image_store.c` - 分块读取 | P0 | 1.2 | ✅ 完成 | 读取 240KB <500ms |
| 2.2 | 实现图片文件头校验 | P0 | 2.1 | ✅ 完成 | 校验准确率 100% |
| 2.3 | 实现图片 CRC32 校验 | P0 | 2.1 | ✅ 完成 | CRC32查表已修正 |
| 2.4 | 实现损坏图片自动跳过 | P0 | 2.2 | ✅ 完成 | 跳过无阻塞 |

### Phase 3：播放列表

| # | 任务 | 优先级 | 依赖 | 状态 | 验收标准 |
|---|------|--------|------|------|----------|
| 3.1 | 实现 `sd_playlist.c` - 播放列表管理 | P0 | 1.2 | ✅ 完成 | JSON 解析正确 |
| 3.2 | 实现 playlist.json 损坏重建 | P1 | 3.1 | ✅ 完成 | 自动恢复 |
| 3.3 | 实现进度原子写入（双备份） | P1 | 3.1 | ✅ 完成 | 断电无丢失 |
| 3.4 | 实现 config.json 默认值恢复 | P1 | 3.1 | ✅ 完成 | 使用默认配置 |

### Phase 4：主程序集成

| # | 任务 | 优先级 | 依赖 | 状态 | 验收标准 |
|---|------|--------|------|------|----------|
| 4.1 | main.c 添加 GPIO41/42 初始化 | P0 | - | ✅ 完成 | GPIO 配置正确 |
| 4.2 | main.c 实现启动时模式检测 | P0 | 4.1 | ✅ 完成 | 模式检测正确 |
| 4.3 | 集成状态机任务替代同步阻塞 | P0 | 0.4, 2.1 | ✅ 完成 | 状态机驱动播放 |
| 4.4 | 实现定时器事件触发 | P0 | 4.3 | ✅ 完成 | 定时精度 ±100ms |
| 4.5 | 实现 GPIO42 按钮事件 | P0 | 4.3 | ✅ 完成 | 响应延迟 <50ms |
| 4.6 | 实现像素编码转换（服务端→设备端） | P0 | 4.3 | ✅ 完成 | 6色正确映射 |
| 4.7 | 实现旋转角度映射（0-3编码→度数） | P0 | 4.3 | ✅ 完成 | 4个角度正确 |

### Phase 5：模式切换

| # | 任务 | 优先级 | 依赖 | 状态 | 验收标准 |
|---|------|--------|------|------|----------|
| 5.1 | 实现模式切换安全点检测 | P0 | 0.5 | ⚠️ 需验证 | 仅安全点切换 |
| 5.2 | 实现离线→联网切换流程 | P0 | 5.1 | ⚠️ 需验证 | WiFi 正常启动 |
| 5.3 | 实现联网→离线切换流程 | P0 | 5.1 | ⚠️ 需验证 | TF 卡正常挂载 |
| 5.4 | 实现切换过程资源清理 | P1 | 5.1 | ⚠️ 需验证 | 无资源泄漏 |

### Phase 6：错误处理

| # | 任务 | 优先级 | 依赖 | 状态 | 验收标准 |
|---|------|--------|------|------|----------|
| 6.1 | 实现无 TF 卡提示界面 | P1 | 4.3 | ✅ 完成 | 显示正确 |
| 6.2 | 实现无图片提示界面 | P1 | 4.3 | ✅ 完成 | 显示正确 |
| 6.3 | 实现错误状态自动恢复 | P1 | 0.4 | ✅ 完成 | 5s 后恢复 |

---

## 9. 测试计划

| # | 测试项 | 优先级 | 预期结果 |
|---|--------|--------|----------|
| 1 | 离线模式启动（无 TF 卡） | P0 | 显示"请插入 TF 卡"提示 |
| 2 | 离线模式启动（TF 卡无图片） | P0 | 显示"无图片"提示 |
| 3 | 离线模式正常播放 | P0 | 循环播放 TF 卡中的图片 |
| 4 | 定时自动切换 | P0 | 间隔到达后自动显示下一张 |
| 5 | 按钮手动切换 | P0 | GPIO42 按下后立即显示下一张 |
| 6 | 断电重启恢复 | P0 | 从上次播放位置继续 |
| 7 | 联网模式正常工作 | P0 | 现有功能不受影响 |
| 8 | GPIO41 模式切换（运行时） | P0 | 开关状态变化后平滑切换 |
| 9 | TF 卡热插拔 | P0 | 拔卡暂停，插卡恢复播放 |
| 10 | 损坏图片跳过 | P0 | 自动跳过损坏图片 |
| 11 | playlist.json 损坏重建 | P1 | 自动扫描目录重建列表 |
| 12 | 进度文件原子写入 | P1 | 断电后进度不丢失 |
| 13 | 模式切换压力测试 | P1 | 连续切换 100 次无异常 |
| 14 | 按钮响应延迟测试 | P1 | 响应延迟 <50ms |

---

## 10. 架构决策记录（ADR）

### ADR-001: 事件驱动状态机架构

**决策**：采用事件驱动状态机替代同步阻塞模型

**理由**：
1. 电子墨水屏刷新耗时 20 秒，同步阻塞会导致看门狗超时
2. 状态机确保系统响应性，支持按钮和模式切换实时响应
3. 分块读取避免一次性占用大量 PSRAM

**替代方案**：
- 同步阻塞模型（已否决，存在三重阻塞问题）

**后果**：
- 增加代码复杂度，需要状态机框架
- 提升系统可靠性和用户体验

---

### ADR-002: 独立 SPI3_HOST 总线

**决策**：TF 卡使用独立的 SPI3_HOST 总线

**理由**：
1. 与电子墨水屏 SPI2_HOST 物理隔离，无竞争
2. 可同时读取 TF 卡和刷新屏幕
3. 调试简单，问题定位清晰

**替代方案**：
- 共享 SPI2_HOST：节省 GPIO，但存在仲裁复杂性和时序风险
- SDMMC 接口：传输更快，但需要更多 GPIO

---

### ADR-003: 双缓冲 + 分块读取

**决策**：采用双缓冲 + 4KB 分块读取策略

**理由**：
1. 实现加载与显示并行，无撕裂
2. 分块读取避免单次大内存分配
3. 轮询式 API 真正非阻塞

**内存开销**：480KB PSRAM（帧缓冲 + 后缓冲）

---

### ADR-004: 进度独立持久化

**决策**：进度存储在独立的 `progress.bin` 文件，采用双备份

**理由**：
1. 避免 playlist.json 频繁重写
2. 二进制文件写入更快、更可靠
3. 双备份防止断电损坏

---

## 11. 修订记录

| 日期 | 版本 | 修改内容 |
|------|------|----------|
| 2026-04-26 | v1.0 | 初版，完成需求确认 |
| 2026-04-26 | v2.0 | 架构重构：事件驱动状态机、分块读取、双缓冲、资源保护、原子写入 |
