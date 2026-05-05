# OTA 固件更新需求文档

> 创建时间：2026-05-05  
> 版本：v1.0  
> 状态：待实现

---

## 1. 概述

本文档定义 OTA（Over-The-Air）固件更新的完整方案，包括设备端和服务端。

### 1.1 设计原则

| 原则 | 说明 |
|------|------|
| 接口独立 | OTA 版本检查是独立接口，不走心跳 |
| 服务端判断 | 版本比较在服务端完成，设备端只看布尔值 |
| 仅在线模式 | 离线模式不做 OTA |
| 自动回滚 | 新固件启动自检失败，bootloader 自动回滚 |
| 安全可靠 | 4MB OTA 分区，终身不用改分区表 |

### 1.2 流程概览

```
设备启动
  │
  ▼
album_ota_is_pending_confirm() ← 是 → album_ota_confirm() → 正常运行
  │
  │ 否
  ▼
正常启动 → WiFi 连接成功
  │
  ▼
album_ota_start_check()
  │
  ▼
POST /firmware/check (model + currentVersion + mac)
  │
  ├─ needUpdate=false → 正常运行
  │
  └─ needUpdate=true → 下载固件
                         │
                         ▼
                   GET /firmware/download/{model}/{version}
                         │
                         ▼
                   写入备用 OTA 分区
                         │
                         ▼
                   显示进度 → 重启
                         │
                         ▼
                   新固件启动 → 自检 → confirm → 完成
```

---

## 2. 设备端设计

### 2.1 分区表

文件：`partitions_16m_ota.csv`

```csv
# Name,       Type, SubType,  Offset,    Size
nvs,          data, nvs,      0x9000,   0x6000    # 24KB
otadata,      data, ota,      0xF000,   0x2000    # 8KB
phy_init,     data, phy,      0x11000,  0x1000    # 4KB
ota_0,        app,  ota_0,    0x20000,  0x400000  # 4MB
ota_1,        app,  ota_1,    0x420000, 0x400000  # 4MB
coredump,     data, coredump, 0x820000, 0x10000    # 64KB
```

### 2.2 新增组件

```
components/ota/
├── CMakeLists.txt
├── Kconfig.projbuild
├── include/
│   └── album_ota.h
└── src/
    └── album_ota.c
```

### 2.3 API 接口

| API | 说明 |
|-----|------|
| `album_ota_start_check()` | 启动 OTA 检查任务（WiFi 就绪后调用） |
| `album_ota_get_state()` | 获取当前 OTA 状态 |
| `album_ota_get_progress()` | 获取下载进度（0-100） |
| `album_ota_confirm()` | 确认当前固件有效（阻止回滚） |
| `album_ota_is_pending_confirm()` | 是否处于 OTA 待确认状态 |
| `album_ota_register_progress_cb()` | 注册进度回调（用于屏幕显示） |

### 2.4 OTA 状态机

```
IDLE ──→ CHECKING ──→ UPDATING ──→ DOWNLOADING ──→ DOWNLOAD_DONE ──→ 重启
  │          │              │
  │          ↓              ↓
  │       FAILED          FAILED
  │          │              │
  └──────────┴──────────────┘
```

### 2.5 进度回调

```c
typedef void (*album_ota_progress_cb_t)(int progress, album_ota_state_t state, void *user_data);
```

回调在 OTA 任务上下文中执行，用于更新电子纸显示：

| 状态 | 进度 | 屏幕显示 |
|------|------|----------|
| CHECKING | 0 | "Checking..." |
| UPDATING | 5 | "Downloading..." |
| DOWNLOADING | 5-95 | "Downloading... N%" |
| DOWNLOAD_DONE | 100 | "Rebooting..." |
| FAILED | 0 | "Update Failed" |

### 2.6 自动回滚

- `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`：启用回滚机制
- `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y`：防回退保护
- 新固件启动后 `app_main()` 调用 `album_ota_confirm()` 确认
- 未确认则下次 reboot 自动回滚到旧版本

### 2.7 sdkconfig 变更

```ini
# OTA 分区表
CONFIG_PARTITION_TABLE_CUSTOM=y
CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions_16m_ota.csv"

# 回滚与防回退
CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y
CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y

# 允许 HTTP 下载（内网环境）
CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP=y
```

---

## 3. 服务端设计

### 3.1 数据库表

```sql
CREATE TABLE album_firmware (
  id             BIGINT AUTO_INCREMENT PRIMARY KEY,
  model          VARCHAR(64)  NOT NULL COMMENT '设备型号(ESP32-S3等)',
  version        VARCHAR(32)  NOT NULL COMMENT '固件版本号(v1.1.0)',
  file_name      VARCHAR(128) NOT NULL COMMENT '固件文件名(ESP32-S3-v1.1.0.bin)',
  file_size      BIGINT       DEFAULT 0 COMMENT '文件大小(字节)',
  checksum       VARCHAR(64)  DEFAULT NULL COMMENT '文件SHA256校验',
  release_notes  VARCHAR(512) DEFAULT NULL COMMENT '更新说明',
  status         TINYINT      DEFAULT 1 COMMENT '0=禁用 1=发布',
  created_time   DATETIME     DEFAULT CURRENT_TIMESTAMP,
  updated_time   DATETIME     DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  UNIQUE KEY uk_model_version (model, version)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='固件版本管理表';
```

### 3.2 设备端现有分类字段

`album_device` 表已有 `device_type` 和 `firmware` 字段：

| 字段 | 说明 | 设备端对应 |
|------|------|-----------|
| `device_type` | 设备型号 | `CONFIG_EA_DEVICE_MODEL`（"ESP32-S3"） |
| `firmware` | 固件版本 | `CONFIG_EA_FIRMWARE_VERSION`（"v1.0.0"） |

注册时已上报，无需新增字段。

### 3.3 接口定义

#### 3.3.1 版本检查

```
POST /v1/album/devices/client/firmware/check
```

**无需登录**（`@Anonymous`），与 register/heartbeat 一致。

**请求体：**

```json
{
  "model": "ESP32-S3",
  "currentVersion": "v1.0.0",
  "mac": "AA:BB:CC:DD:EE:FF"
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `model` | String | 是 | 设备型号 |
| `currentVersion` | String | 是 | 当前固件版本号 |
| `mac` | String | 否 | 设备 MAC 地址（预留灰度用） |

**响应体（有更新）：**

```json
{
  "code": 200,
  "msg": "success",
  "data": {
    "needUpdate": true,
    "latestVersion": "v1.1.0",
    "url": "http://10.7.1.171:8080/v1/album/devices/client/firmware/download/ESP32-S3/v1.1.0",
    "fileSize": 1150976,
    "checksum": "sha256:abcdef1234567890...",
    "releaseNotes": "修复SD卡挂载问题，新增OTA功能"
  }
}
```

**响应体（无更新）：**

```json
{
  "code": 200,
  "msg": "success",
  "data": {
    "needUpdate": false
  }
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| `needUpdate` | Boolean | 是否需要更新 |
| `latestVersion` | String | 最新版本号（仅 `needUpdate=true` 时返回） |
| `url` | String | 固件下载地址（仅 `needUpdate=true` 时返回） |
| `fileSize` | Long | 固件文件大小（可选，用于进度计算） |
| `checksum` | String | 文件校验值（可选，格式 `sha256:hex`） |
| `releaseNotes` | String | 更新说明（可选） |

#### 3.3.2 固件下载

```
GET /v1/album/devices/client/firmware/download/{model}/{version}
```

**无需登录**（`@Anonymous`），直接返回 `.bin` 文件流。

**服务端逻辑：**

1. 根据 `model` + `version` 查 `album_firmware` 表（`status=1`）
2. 拼接文件路径：`{basePath}/firmware/{model}/{file_name}`
3. 设置 `Content-Type: application/octet-stream`
4. 设置 `Content-Length`
5. 流式输出文件内容

**固件文件存放位置：**

```
{album.basePath}/
  firmware/
    ESP32-S3/
      v1.0.0.bin
      v1.1.0.bin
```

### 3.4 版本比较规则

服务端做语义化版本比较，**不要求客户端理解版本号**：

| 当前版本 | 最新版本 | needUpdate |
|----------|----------|------------|
| v1.0.0 | v1.0.1 | true |
| v1.0.0 | v1.1.0 | true |
| v1.0.0 | v2.0.0 | true |
| v1.1.0 | v1.1.0 | false |
| v1.2.0 | v1.1.0 | false（不回退） |

**比较算法**：去掉 `v` 前缀，按 `.` 分割为数字数组，逐段比较。

### 3.5 新增 Java 文件清单

```
zy-home-kit-album/src/main/java/cn/idreamyou/zy/home/kit/album/
├── domain/Firmware.java                        ← 实体类
├── mapper/FirmwareMapper.java                  ← MyBatis-Plus Mapper
├── repository/FirmwareRepository.java          ← 仓储层
├── dto/request/FirmwareCheckRequest.java        ← 请求 DTO
├── dto/response/FirmwareCheckResponse.java       ← 响应 DTO
├── service/FirmwareService.java                 ← 服务接口
└── service/impl/FirmwareServiceImpl.java        ← 服务实现

修改：
└── controller/DeviceClientController.java       ← 新增2个端点
```

**注意**：无需新增 Controller，在 `DeviceClientController` 中新增两个方法即可。

### 3.6 发布流程

1. 编译 `.bin` 固件文件
2. 将 `.bin` 文件放到服务器 `{basePath}/firmware/ESP32-S3/` 目录
3. 执行 SQL 插入固件记录：

```sql
INSERT INTO album_firmware (model, version, file_name, file_size, checksum, release_notes, status)
VALUES ('ESP32-S3', 'v1.1.0', 'ESP32-S3-v1.1.0.bin', 1150976, 'sha256:xxx', '修复SD卡挂载问题', 1);
```

4. 所有设备下次启动自动检测到更新

### 3.7 回滚流程

1. 如果新固件有问题，更新 SQL：`UPDATE album_firmware SET status=3 WHERE version='v1.1.0'`
2. 已升级的设备启动 `album_ota_is_pending_confirm()` 自检失败 → 自动回滚
3. 尚未升级的设备不会再收到 v1.1.0 的更新通知

---

## 4. 设备端与服务端交互时序

```
设备                                      服务端
 │                                          │
 │  POST /firmware/check                   │
 │  {model, currentVersion, mac}            │
 │ ──────────────────────────────────────→ │
 │                                          │  查 album_firmware WHERE model=? AND status=1
 │                                          │  比较版本号
 │                                          │
 │  {needUpdate: true, url: "..."}         │
 │ ←────────────────────────────────────── │
 │                                          │
 │  GET /firmware/download/ESP32-S3/v1.1.0  │
 │ ──────────────────────────────────────→ │
 │                                          │
 │  [.bin 文件流]                           │
 │ ←────────────────────────────────────── │
 │                                          │
 │  写入 OTA 分区 → 显示进度 → 重启         │
 │                                          │
 │  新固件启动                              │
 │  album_ota_confirm()                     │
 │  ──────────── 正常运行 ──────────────    │
```

---

## 5. Kconfig 配置项

| 配置项 | 默认值 | 说明 |
|--------|--------|------|
| `CONFIG_EA_OTA_CHECK_ON_BOOT` | y | 启动时自动检查固件更新 |
| `CONFIG_EA_OTA_CHECK_INTERVAL_MS` | 0 | 检查间隔（0=仅启动时检查一次） |
| `CONFIG_EA_OTA_DOWNLOAD_TIMEOUT_MS` | 60000 | 固件下载超时（毫秒） |
| `CONFIG_EA_OTA_TASK_STACK_SIZE` | 8192 | OTA 任务栈大小（字节） |
| `CONFIG_EA_OTA_TASK_PRIORITY` | 4 | OTA 任务优先级 |

---

## 6. 修订记录

| 日期 | 版本 | 修改内容 |
|------|------|----------|
| 2026-05-05 | v1.0 | 初版，设备端实现完成，服务端接口定义 |