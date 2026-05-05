# 知言家电子相册 - 产品需求文档

## 环境要求

| 项目 | 要求 |
|------|------|
| ESP-IDF | **V6.0.0** |
| Python | >= 3.8 |
| 编译工具链 | Xtensa ESP32-S3 GCC (ESP-IDF内置) |

## 工作流程规则

| 规则 | 说明 |
|------|------|
| **编译烧录** | 用户自行执行编译和烧录，AI 不代劳 |
| **构建命令** | `cmd /c "cd /d <项目路径> && idf.py build"` |
| **烧录命令** | `cmd /c "cd /d <项目路径> && idf.py -p COM<X> flash"` |
| **学习导览** | 新增/调整主流程后同步维护 `docs/使用指南/ESP32代码导览.md` |

## 1. 产品概述

基于 ESP32-S3 + 4寸电子纸墨水屏的电子相册设备，通过 WiFi 从服务端自动拉取并显示壁纸。

## 2. 硬件规格

| 项目 | 参数 |
|------|------|
| 主控芯片 | ESP32-S3-N16R8 |
| 屏幕 | 4寸 E Ink Spectra 6 (GDEP040E01) |
| 分辨率 | 600 x 400 像素 |
| 存储 | 16MB Flash + 8MB PSRAM |
| 通信 | WiFi (2.4GHz) |
| 按钮 | GPIO0 Boot 按钮、GPIO4 白刷按钮；启用 TF 卡离线模式时使用 GPIO41/GPIO42 |

### 2.1 屏幕接线

| 引脚 | 功能 | ESP32-S3 GPIO |
|------|------|---------------|
| SDI (MOSI) | 串行数据输入 | GPIO 8 |
| SCK | SPI 时钟 | GPIO 9 |
| CS | 片选 | GPIO 10 |
| D/C | 数据/命令选择 | GPIO 11 |
| RES | 复位 | GPIO 12 |
| BUSY | 忙状态检测 | GPIO 13 |

## 3. 系统状态

| 状态 | 说明 |
|------|------|
| INIT | 系统初始化 |
| 配网 | AP 模式，等待用户配网 |
| 连接中 | WiFi 连接中 |
| 运行中 | 正常轮询显示 |
| 离线 | WiFi 断开，等待重连 |

## 4. 启动流程

```
上电
  │
  ▼
┌──────────────────┐
│  系统初始化      │
│  (SPI、按键、显示) │
└────────┬─────────┘
         ▼
┌──────────────────┐
│ 检查 WiFi 配置    │
│ (NVS)            │
└────────┬─────────┘
         │
    ┌────┴────┐
    ▼         ▼
  【有】     【无】
    │         │
    │         ▼
    │     启动 AP + Web 服务器
    │     进入配网状态
    │     (不设超时)
    └────┬────┘
         ▼
    连接 WiFi
         │
    ┌────┴────┐
    ▼         ▼
  【成功】  【失败】
    │         │
    │         ▼
    │     保持在配网模式
    │     (继续等待)
    ▼
 注册设备 ──→ 注册失败则重试
    │
    ▼
 轮询任务 ──→ 拉取图片 ──→ 显示
```

## 5. 功能需求

### 5.1 WiFi 配网

| 需求 | 说明 |
|------|------|
| 配网方式 | AP 模式 + Web 页面 |
| SSID | ESP32_ALBUM_CONFIG |
| 配网内容 | WiFi SSID、WiFi 密码 |
| 配置存储 | NVS |
| 超时策略 | 无超时，AP 持续开启直到配网成功 |

### 5.2 设备注册

| 需求 | 说明 |
|------|------|
| 注册时机 | WiFi 连接成功后首次 |
| 失败处理 | 轮询重试，直到成功 |
| 注册信息 | 设备型号、固件版本、MAC 地址、IP 地址 |

### 5.3 图片拉取

| 需求 | 说明 |
|------|------|
| 轮询间隔 | 10 秒 |
| 暂停条件 | 正在拉取、正在刷新屏幕 |
| 重试策略 | 指数退避 (1s → 2s → 4s → 8s → 最大 60s) |
| 断线重连 | 自动重连，成功后恢复轮询 |

### 5.4 显示策略

| 需求 | 说明 |
|------|------|
| 显示时机 | 拉取到新图立即刷新 |
| 刷新耗时 | 约 20 秒 |
| 防烧屏 | 每 4 小时刷白 → 再显示 |
| 离线显示 | 服务端挂了，保持最后一张显示 |

### 5.4.1 屏幕方向与图片旋转策略（新增）

| 项目 | 规则 |
|------|------|
| 屏幕方向 | 设备端固定竖屏逻辑坐标 `400 x 600` |
| 图片尺寸 | 服务端可能下发 `400x600`（竖图）或 `600x400`（横图） |
| 旋转决策 | **由服务端下发方向元数据决定**，设备端不做自动猜测 |
| 旋转执行层 | display 驱动层执行旋转映射，业务层仅透传元数据 |

#### 服务端方向元数据约定

| 字段 | 类型 | 说明 |
|------|------|------|
| `image_width` | int | 图片原始宽度 |
| `image_height` | int | 图片原始高度 |
| `rotation` | int | 旋转角度，仅允许 `0/90/180/270` |
| `fit_mode` | string | 适配模式，建议 `contain/cover`（可选） |
| `bg_color` | string | 留白填充色（可选，默认白色） |

#### 设备端异常处理

- 若 `rotation` 缺失或非法，按 `0` 度处理并记录告警日志。
- 若元数据与图片实际尺寸冲突，保持最后一帧并上报错误码。
- 配网界面与系统提示界面统一按 `400x600` 布局绘制。

### 5.5 局部刷新提示

| 需求 | 说明 |
|------|------|
| 提示方式 | 屏幕边缘区域刷白 + 填充提示文字 |
| 提示场景 | WiFi 断开、收到新任务、设备状态变更等 |

### 5.6 按钮功能

| 操作 | 功能 |
|------|------|
| 短按 | 在线模式下立即唤醒心跳任务，强制拉取并显示服务端最新任务 |
| 长按 (3秒) | 进入配网模式 |
| GPIO4 按下 | 立即执行一次全白刷新 |
| GPIO42 按下 | 离线模式下一张 |

## 6. 数据流

```
┌─────────┐     ┌─────────┐     ┌─────────┐     ┌─────────┐
│ 服务端  │────▶│ Network │────▶│ Display │────▶│  屏幕   │
│         │     │         │     │         │     │         │
└─────────┘     └─────────┘     └─────────┘     └─────────┘
                     │               ▲
                     │               │
                     ▼               │
               ┌─────────┐           │
               │ Storage │───────────┘
               │  (NVS)  │
               └─────────┘
```

## 7. 组件架构

```
┌─────────────────────────────────────────────────────┐
│                     main.c                          │
│                   (入口 & 初始化)                     │
└─────────────────────┬─────────────────────────────┘
                      │
          ┌───────────┼───────────┐
          ▼           ▼           ▼
    ┌──────────┐ ┌──────────┐ ┌──────────┐
    │ display  │ │ network  │ │ storage  │
    │ (显示)   │ │ (网络)   │ │ (存储)   │
    └────┬─────┘ └────┬─────┘ └────┬─────┘
         │           │           │
         └───────────┼───────────┘
                     ▼
              ┌────────────┐
              │   utils    │
              │ (公共工具)  │
              └────────────┘
                     ▲
                     │
          ┌───────────┴───────────┐
          ▼                       ▼
    ┌──────────────┐       ┌──────────────┐
    │  app_core    │       │ provisioning │
    │ (业务编排)    │       │  (配网服务)   │
    └──────────────┘       └──────────────┘
```

| 组件 | 职责 |
|------|------|
| main | 启动入口、任务创建、配网状态回调、模式编排 |
| album_button | GPIO0/GPIO4 按键扫描与事件缓存 |
| album_online | 在线注册、心跳轮询、强制拉取调度 |
| album_display_task | displayTask 分块下载、CRC 校验、元数据校验、刷新确认 |
| album_ui | 配网/成功/验证码/错误提示界面、防烧屏白刷 |
| album_offline | TF 卡离线模式启动、停止、GPIO41/GPIO42 监控 |
| display | 屏幕驱动、帧缓冲、刷新逻辑 |
| device_client | HTTP 客户端、设备注册、心跳、任务拉取接口 |
| utils | 日志、错误码、CRC、时间工具 |
| provisioning | AP 模式、Web 服务器、配网页面 |

> 新手阅读建议：先从 `docs/使用指南/ESP32代码导览.md` 顺着 `app_main()` 阅读，再进入各模块细节。

## 8. 代码规范

### 8.1 命名约定

| 类型 | 风格 | 示例 |
|------|------|------|
| 函数 | snake_case | `network_fetch_task()` |
| 变量 | snake_case | `uint32_t fetch_count;` |
| 宏常量 | MACRO_CASE | `MAX_RETRY_COUNT` |
| 类型名 | snake_case_t | `network_ctx_t` |
| 枚举值 | SCREAMING_SNAKE | `STATE_INIT` |

### 8.2 变量前缀

| 前缀 | 含义 | 示例 |
|------|------|------|
| `s_` | 静态变量 | `static bool s_inited;` |
| `g_` | 全局变量 | `extern uint32_t g_version;` |

### 8.3 头文件规范

- 公开接口：`xxx.h`
- 私有实现：`xxx_impl.h` 或在 .c 顶部 static
- 每个 .c 对应一个 .h

### 8.4 错误处理

- 统一错误码：定义在 `ea_err.h`
- 日志宏：`EA_LOGI()`, `EA_LOGW()`, `EA_LOGE()`
- 错误传播：函数返回 `ea_err_t`

### 8.5 注释规范

#### 8.5.1 函数注释（doxygen风格）

```c
/**
 * @brief 函数的简要说明
 *
 * @param param1 参数1的说明
 * @param param2 参数2的说明
 *
 * @return 返回值说明
 *
 * @note 重要提示（可选）
 */
```

#### 8.5.2 函数内部注释

- 函数内部逻辑转折处需要注释说明
- 复杂算法需要注释解释思路
- 条件判断需要注释说明条件含义
- 循环体内需要注释说明循环目的
- 注释放在代码上方或右方

```c
// 注释格式：描述为什么，不是做什么
if (ctx->state != new_state) {  // 状态变化才需要通知
    ctx->state = new_state;
    if (ctx->callback) {
        ctx->callback(new_state);  // 触发回调通知外部
    }
}
```

#### 8.5.3 注释要求

| 类型 | 要求 |
|------|------|
| 函数注释 | 必须有，包含@brief、@param、@return |
| 结构体注释 | 必须有，注释成员变量含义 |
| 枚举注释 | 必须有，注释每个枚举值含义 |
| 宏常量注释 | 必须有，注释值和用途 |
| 全局变量注释 | 必须有，注释含义和初始化值 |
| 函数内部注释 | 关键逻辑处需要，说明实现思路 |
| 注释语言 | **必须使用中文** |

## 9. 配网组件实现

### 9.1 功能状态

| 功能 | 状态 | 说明 |
|------|------|------|
| AP 模式 + Web 服务器 | ✅ 已完成 | SSID: ESP32_ALBUM_CONFIG |
| WiFi 连接 | ✅ 已完成 | STA 模式，指数退避重试 3 次 |
| NVS 配置持久化 | ✅ 已完成 | 保存 SSID/Password |
| 配网页面 | ✅ 已完成 | 中文界面，/api/scan, /api/config |
| WiFi 连接崩溃修复 | ✅ 已完成 | 正确初始化 esp_netif/事件循环 |
| 密码解析修复 | ✅ 已完成 | offset 11→12 |
| 按钮长按重新配网 | ✅ 已完成 | GPIO0 长按 3 秒 |
| WiFi 断线自动重连 | ✅ 已完成 | 指数退避自动重连 |

### 9.2 技术要点

- `esp_netif_init()` 和 `esp_event_loop_create_default()` 在 `prov_init()` 中调用，确保只执行一次
- WiFi 重试时不调用 `esp_wifi_deinit()`，避免破坏 lwIP 状态
- `prov_connect_task()` 在独立任务中执行 WiFi 连接，避免阻塞 HTTP handler
- 密码解析偏移量：`"password":"` 长度 12 字符

### 9.3 API 接口

| 接口 | 方法 | 说明 |
|------|------|------|
| `/` | GET | 返回配网页面 |
| `/api/scan` | GET | 扫描可用 WiFi |
| `/api/config` | POST | 提交 WiFi 配置 |
| `/api/status` | GET | 获取配网状态 |

### 9.4 配网状态机

| 状态 | 说明 |
|------|------|
| PROV_STATE_IDLE | 空闲 |
| PROV_STATE_STARTING | 启动中 |
| PROV_STATE_WAITING | 等待配网（AP 模式） |
| PROV_STATE_CONFIG_RECEIVED | 配置已接收 |
| PROV_STATE_CONNECTING | WiFi 连接中 |
| PROV_STATE_SUCCESS | 连接成功 |
| PROV_STATE_FAILED | 连接失败 |

### 9.5 已解决问题

- [x] 密码解析错误 - 已修复
- [x] WiFi 连接后崩溃 - 已修复
- [x] 按钮长按重新配网 - 已实现

## 10. 功能实现状态

### 10.1 已完成功能

| 功能 | 状态 | 实现位置 |
|------|------|----------|
| 显示驱动 (GDEP040E01) | ✅ 完成 | `components/display/` |
| 6 色墨水屏支持 | ✅ 完成 | `epd_gdep040e01.c` |
| 图像旋转 (0/90/180/270°) | ✅ 完成 | `epd_gdep040e01.c:75-114` |
| 帧缓冲管理 | ✅ 完成 | `display.c` |
| 文本绘制 | ✅ 完成 | `display.c:454-549` |
| 配网功能 (AP + Web) | ✅ 完成 | `components/provisioning/` |
| WiFi 断线自动重连 | ✅ 完成 | `prov_web.c:902-943` |
| 设备注册接口 | ✅ 完成 | `device_client.c:429-469` |
| 验证码显示 | ✅ 完成 | `main/album_ui.c` |
| deviceCode 持久化 | ✅ 完成 | `device_client.c:529-572` |
| 心跳机制 (20秒轮询) | ✅ 完成 | `main/album_online.c` |
| displayTask 检测 | ✅ 完成 | `main/album_online.c` |
| 分块下载 + CRC32 校验 | ✅ 完成 | `main/album_display_task.c` |
| 显示任务元数据校验 | ✅ 完成 | 下载前校验宽高、总像素数、分块范围，异常时保持最后一帧 |
| 横竖图旋转策略 | ✅ 完成 | `main/album_display_task.c` |
| 任务完成确认 | ✅ 完成 | `main/album_display_task.c` |
| 短按按钮强制拉取新图 (GPIO0) | ✅ 完成 | `album_button` 产生事件，`album_online` 唤醒心跳并重新拉取 |
| 按钮长按重新配网 (GPIO0) | ✅ 完成 | `main.c` 处理按键事件并重启配网 |
| GPIO4 白刷按钮 | ✅ 完成 | `album_button` 产生事件，`album_ui` 执行白刷 |
| 防烧屏策略 (4小时) | ✅ 完成 | `main/album_ui.c` |
| 主任务启动错误检查 | ✅ 完成 | 按键、在线、离线、主业务任务创建均检查返回值并记录日志 |
| TF 卡离线模式 - OFSM 状态机框架 | ✅ 完成 | `components/sd_storage/` |
| TF 卡离线模式 - SD 卡驱动 (轮询式初始化) | ✅ 完成 | `sd_card.c` |
| TF 卡离线模式 - 图片存储 (ELBP 格式+分块读取) | ✅ 完成 | `sd_image_store.c` |
| TF 卡离线模式 - 播放列表管理 (JSON+NVS进度) | ✅ 完成 | `sd_playlist.c` |
| TF 卡离线模式 - 资源保护 (帧缓冲锁+模式切换) | ✅ 完成 | `app_resource.c` |
| TF 卡离线模式 - GPIO41 模式切换检测 | ✅ 完成 | `main/album_offline.c` |
| TF 卡离线模式 - GPIO42 下一张按钮 | ✅ 完成 | `main/album_offline.c` |
| TF 卡离线模式 - 主流程集成 (启动/停止/模式切换) | ✅ 完成 | `main/album_offline.c` |
| TF 卡离线模式 - 画面显示 (状态机驱动+帧缓冲) | ✅ 完成 | `ofsm_states.c` handle_display_state |
| TF 卡离线模式 - 错误提示界面 | ✅ 完成 | `ofsm_states.c` display_error_screen |
| TF 卡离线模式 - PSRAM 帧缓冲分配 | ✅ 完成 | `app_resource.c` MALLOC_CAP_SPIRAM |
| TF 卡离线模式 - 像素编码转换 (服务端→设备端) | ✅ 完成 | `ofsm_states.c` handle_loading_state |
| TF 卡离线模式 - 旋转角度映射 (0-3编码→度数) | ✅ 完成 | `ofsm_states.c` handle_loading_state |
| ELBP 格式 CRC32 校验修复 | ✅ 完成 | `sd_image_store.c` 查找表20个错误条目已修正 |
| SD 卡初始化时序优化 | ✅ 完成 | `sd_card.c` 上电稳定延迟+80空CLK+SPI独立初始化 |
| OTA 固件更新 | ✅ 完成 | `components/ota/` 启动检查+进度显示+自动回滚 |

### 10.2 待实现功能

| 功能 | 状态 | 说明 |
|------|------|------|
| 运行时在线↔离线热切换 | ⚠️ 需验证 | 框架已搭建，实际切换流程待测试 |

### 10.3 不支持功能

| 功能 | 状态 | 说明 |
|------|------|------|
| 局部刷新 | ❌ 不支持 | 硬件限制 |

### 10.4 OTA 固件更新

| 项目 | 说明 |
|------|------|
| 分区表 | `partitions_16m_ota.csv`：ota_0(4MB) + ota_1(4MB) + coredump(64KB) |
| 检查时机 | WiFi 连接成功后自动检查一次 |
| 检查接口 | `POST /v1/album/devices/client/firmware/check` |
| 进度显示 | 电子纸显示下载百分比和状态 |
| 回滚策略 | 自动回滚：新固件启动后自检确认，失败则回滚到旧版本 |
| 离线模式 | 不支持 OTA，仅在线模式 |
| 组件位置 | `components/ota/` |
| 服务端接口 | 独立于心跳，由 `album_ota` 模块管理 |

## 11. 服务端接口定义

### 11.1 已确认接口

| 接口 | 方法 | 说明 | 状态 |
|------|------|------|------|
| `/v1/album/devices/client/register` | POST | 设备注册 | ✅ 已实现 |
| `/v1/album/devices/client/heartbeat` | POST | 心跳（含 displayTask） | ✅ 已实现 |
| `/v1/album/devices/client/display/{displayCode}/info` | GET | 获取分块列表 | ✅ 已实现 |
| `/v1/album/devices/client/display/{displayCode}/block/{index}` | GET | 下载分块数据 | ✅ 已实现 |
| `/v1/album/devices/client/display/{displayCode}/complete` | POST | 确认任务完成 | ✅ 已实现 |
| `/v1/album/devices/client/firmware/check` | POST | 固件版本检查 | ✅ 已实现 |
| `/v1/album/devices/client/firmware/download/{model}/{version}` | GET | 下载固件二进制 | ✅ 已实现 |

### 11.2 设备端流程

1. 心跳返回 `displayTask != null` 时触发下载
2. 调用 `/display/{code}/info` 获取分块列表
3. 遍历 blocks 逐块下载并 CRC32 校验
4. 全部完成后刷新墨水屏
5. 调用 `/display/{code}/complete` 确认

### 11.3 横竖显示策略

- `width > height`：横图，驱动层旋转 90° 显示
- `height >= width`：竖图，直接显示
- 后续阶段：服务端下发 `rotation` 字段，驱动层按指定角度旋转

### 11.4 心跳已配对设备流程

- NVS 有 deviceCode：静默进入心跳轮询，不刷 Success 页
- 心跳检测到 displayTask：下载并显示
- 心跳无 displayTask：仅日志，等待下次轮询
- GPIO0 短按：唤醒心跳任务立即请求服务端；若返回当前已完成 displayTask，也强制重新下载刷新

## 12. 项目架构概览

```
已完成组件:
├── main/                    ✅ 启动编排 + 业务模块
│   ├── main.c               ✅ 入口、任务创建、配网回调、按键事件分发、OTA自检
│   ├── album_button.*       ✅ 按键扫描
│   ├── album_online.*       ✅ 在线注册、心跳、强制拉取调度
│   ├── album_display_task.* ✅ 分块下载、校验、显示刷新
│   ├── album_ui.*           ✅ 屏幕提示界面、防烧屏、OTA进度显示
│   └── album_offline.*      ✅ 离线模式编排
├── components/
│   ├── display/             ✅ 显示驱动 + 帧缓冲
│   ├── device_client/       ✅ 设备注册 + 心跳 + 下载
│   ├── ota/                 ✅ OTA 固件更新（版本检查+下载+回滚确认）
│   ├── provisioning/        ✅ 配网服务
│   ├── sd_storage/          ✅ TF 卡离线模式 (OFSM+SD驱动+播放列表+资源保护)
│   └── utils/               ✅ 公共工具
└── managed_components/
    └── espressif__cjson/    ✅ JSON 解析库
```

**项目实现度：约 99%，核心功能全部完成，离线模式框架已接入主流程，运行时在线↔离线热切换仍需实机验证。**
