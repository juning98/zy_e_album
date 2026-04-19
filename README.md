# 知言家电子相册

基于 ESP32-S3 + 4寸 E-Ink 墨水屏的智能电子相册设备，通过 WiFi 从服务端自动拉取并展示精美壁纸。

## 硬件规格

| 项目 | 参数 |
|------|------|
| 主控芯片 | ESP32-S3-N16R8 |
| 屏幕 | 4寸 E Ink Spectra 6 (GDEP040E01) |
| 分辨率 | 600 x 400 像素 |
| 存储 | 16MB Flash + 8MB PSRAM |
| 通信 | WiFi (2.4GHz) |
| 按钮 | 1 个 Boot 按钮 (GPIO0) |

## 功能特性

### WiFi 智能配网

- AP 模式 + Web 页面配网，开机自动检测配置
- 配网 SSID: `ESP32_ALBUM_CONFIG`
- 指数退避重连机制，稳定可靠
- NVS 持久化存储配置信息

### 图片管理

- 10 秒自动轮询拉取新壁纸
- 支持指数退避重试 (1s → 2s → 4s → 8s → 最大 60s)
- 自动断线重连，离线保持最后一张图片

### 显示优化

- 约 20 秒屏幕刷新
- 每 4 小时自动白屏防烧屏
- 支持局部刷新提示 (WiFi 状态、任务通知等)

### 按钮控制

| 操作 | 功能 |
|------|------|
| 短按 | 强制拉取新图并显示 |
| 长按 (3秒) | 进入配网模式 |

## 系统状态

```
INIT → 配网 → 连接中 → 运行中 → 离线
                          ↓
                     (自动重连)
```

## 快速开始

### 环境要求

- ESP-IDF v6.0.0
- Python >= 3.8
- Xtensa ESP32-S3 GCC 编译工具链

### 编译烧录

```bash
# 克隆项目
git clone https://gitee.com/juning-code/zy_e_album.git
cd zy_e_album

# 配置项目
idf.py set-target esp32s3
idf.py menuconfig

# 编译并烧录
idf.py build
idf.py flash monitor
```

### 配网流程

1. 设备首次上电，进入配网模式
2. 手机连接 WiFi: `ESP32_ALBUM_CONFIG`
3. 打开浏览器访问 `192.168.4.1`
4. 选择要连接的 WiFi，输入密码
5. 提交配置，设备自动连接

## 项目结构

```
zy_e_album/
├── main/
│   ├── main.c                 # 入口和初始化
│   └── Kconfig.projbuild     # menuconfig 配置
├── components/
│   ├── display/               # 屏幕驱动和显示逻辑
│   ├── network/               # WiFi 和 HTTP 客户端
│   ├── storage/               # NVS 配置管理
│   ├── provisioning/           # 配网页面和服务
│   ├── app_core/              # 业务状态机和事件分发
│   └── utils/                 # 日志、错误码等工具
├── CLAUDE.md                  # 产品需求文档
└── README.md                  # 项目说明文档
```

## 技术栈

- **ESP-IDF v6.0.0** - ESP32 开发框架
- **FreeRTOS** - 实时操作系统
- **esp_netif** - 网络接口抽象
- **NVS** - 非易失性存储

## 开发指南

### 代码规范

- 函数命名: `snake_case`
- 变量命名: `snake_case`
- 宏常量: `MACRO_CASE`
- 类型定义: `snake_case_t`
- 枚举值: `SCREAMING_SNAKE`

### 变量前缀

- `s_` - 静态变量
- `g_` - 全局变量

### 日志级别

- `EA_LOGI()` - 信息日志
- `EA_LOGW()` - 警告日志
- `EA_LOGE()` - 错误日志

## 许可证

本项目仅供学习交流使用。

## 联系方式

- 邮箱: juning98@foxmail.com
- Gitee: https://gitee.com/juning-code/zy_e_album

## 更新日志

### v1.0.0 (2026-04-06)

- 实现 WiFi 配网功能 (AP + Web)
- 实现 STA 模式 WiFi 连接
- 实现 NVS 配置持久化
- 优化 WiFi 连接稳定性

## 项目文档

- `CLAUDE.md`：产品需求与协议说明
- `PHASE1_HANDOVER.md`：第一阶段交接说明（给接手同事）
- `DEVELOPMENT_MANUAL.md`：开发手册（构建、联调、排障）
