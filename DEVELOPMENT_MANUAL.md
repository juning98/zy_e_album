# 知言家电子相册 - 开发手册（详细版）

## 1. 目的与读者

本手册面向接手本项目的固件开发同学，目标是“可直接拿来开发和定位问题”。

内容重点：

- 如何搭建与运行
- 关键模块如何工作
- 常见故障怎么快速定位
- 修改代码时应注意什么

---

## 2. 环境与工程准备

## 2.1 必备环境

- ESP-IDF `v6.0.0`
- Python `>= 3.8`
- ESP32-S3 工具链（ESP-IDF 内置）

## 2.2 工程结构（按接手视角）

- `main/main.c`
  - 业务编排主入口（配网后流程、心跳、显示任务下载调度）
- `components/device_client/`
  - 服务端协议客户端（注册、心跳、任务拉取、完成上报）
- `components/display/`
  - 显示驱动与帧刷新
- `components/provisioning/`
  - AP 配网流程
- `components/utils/`
  - 错误码、日志、CRC32

---

## 3. 构建 / 烧录 / 日志

根据项目约定，开发者本地执行。

## 3.1 构建

```bat
cmd /c "cd /d <项目路径> && idf.py build"
```

## 3.2 烧录

```bat
cmd /c "cd /d <项目路径> && idf.py -p COM<X> flash"
```

## 3.3 串口日志

```bat
cmd /c "cd /d <项目路径> && idf.py -p COM<X> monitor"
```

建议 monitor 时保留完整启动日志，排查重启首次行为必须用到。

---

## 4. 运行流程（代码级）

## 4.1 入口流程

1. `app_main()`
   - 初始化 NVS
   - 初始化 provisioning
   - 启动 `button_task`
   - 启动 `album_app_task`

2. `album_app_task()`
   - 启动/等待配网成功
   - WiFi 成功后，`prov_state_cb()` 中创建 `device_reg` 任务

3. `device_register_task()`
   - 已配对设备进入心跳轮询
   - heartbeat 有任务则调用 `device_client_process_display_task()`

## 4.2 显示任务编排

`device_client_process_display_task()` 关键步骤：

1. 拉取 `/info`
2. 准备 framebuffer
3. 分块循环：
   - 下载 block
   - 长度校验
   - CRC32 校验
   - 写入 framebuffer
   - 上报 block complete
4. 全部块完成后做调色板转换
5. 根据宽高决策旋转
6. 刷屏
7. 上报 display complete
8. 保存 `last_disp_code`

---

## 5. 服务端接口清单（当前实装）

1. 注册
   - `POST /v1/album/devices/client/register`

2. 心跳
   - `POST /v1/album/devices/client/heartbeat`
   - payload 支持：`mac/sn/ip/deviceCode`

3. 显示任务详情
   - `GET /v1/album/devices/client/display/{displayCode}/info`

4. 分块下载
   - `GET /v1/album/devices/client/display/{displayCode}/block/{index}`

5. 分块完成上报
   - `POST /v1/album/devices/client/display/{displayCode}/block/{index}/complete`

6. 任务完成上报
   - `POST /v1/album/devices/client/display/{displayCode}/complete`

---

## 6. 配置、开关与关键常量

主要位于 `main/main.c`：

- `DISPLAY_ANTI_BURN_INTERVAL_MS`
  - 4 小时周期白刷
- `BUTTON_GPIO_NUM`
  - GPIO0（长按进配网）
- `BUTTON_WHITE_GPIO_NUM`
  - GPIO4（按下白刷）
- `ENABLE_TEMP_COLOR_BLOCKS_SCREEN`
  - 临时全屏色块调试画面开关

主要位于 `components/device_client/Kconfig`：

- API Base URL
- 设备型号 / 固件版本
- 心跳间隔相关配置（若有）

---

## 7. NVS 约定与注意事项

## 7.1 已使用键值

1. 设备编码
   - namespace: `device`
   - key: `device_code`

2. 最近已完成显示任务
   - namespace: `album`
   - key: `last_disp_code`

## 7.2 注意

- NVS key 最大长度 15 字符
- 超长会报 `ESP_ERR_NVS_KEY_TOO_LONG`

---

## 8. 去重与重启首轮重绘策略

## 8.1 去重

- 若 heartbeat 的 `displayCode` 等于本地 `last_disp_code`，默认跳过重绘

## 8.2 重启首轮例外

- 已配对设备重启后，首轮 heartbeat 若有任务，强制重绘一次
- 目的：避免强制白刷、临时色块后仍被去重拦截

## 8.3 失败回退

- 启动时若首次 heartbeat 失败，可 fallback `last_disp_code` 拉取一次

---

## 9. 防烧屏策略（第一阶段）

1. 周期白刷
   - 每 4 小时检查一次
   - 在进入显示任务前触发白刷

2. 手动白刷
   - GPIO4 按下立即白刷

3. 临时色块画面
   - 用于相框定制对位
   - 建议开发阶段开，发布前关闭

---

## 10. 日志定位手册（高频）

## 10.1 协议相关

- `HTTP POST url=.../heartbeat`
  - 心跳请求已发出
- `heartbeat result: ... hasTask=1`
  - 心跳确认存在显示任务
- `Display info: code=...`
  - `/info` 解析成功

## 10.2 下载与校验

- `Block downloaded: index=...`
  - 分块下载成功
- `Block X length mismatch`
  - 分块长度异常
- `Block X CRC mismatch`
  - CRC 不一致（优先查服务端分块内容）

## 10.3 去重与重启行为

- `Display task already completed locally, skip redraw: ...`
  - 命中去重
- `Startup first pull: force redraw from latest server task`
  - 重启首轮强制重绘生效

## 10.4 防烧屏与按钮

- `Anti-burn cycle triggered...`
  - 周期白刷触发
- `Button: GPIO4 pressed - force white refresh`
  - 手动白刷触发

---

## 11. 常见故障与排查步骤

## 11.1 重复拉取同一任务

排查顺序：

1. 看 heartbeat 是否持续返回同一 `displayCode`
2. 看 `last_disp_code` 是否写入成功
3. 看是否处于“重启首轮强制重绘”阶段

## 11.2 重启后首次不重绘

排查顺序：

1. 看首轮 heartbeat 是否成功且返回 `displayTask`
2. 看是否误命中 `skip redraw`
3. 看 `startup_force_redraw_pending` 是否正确清零

## 11.3 block 下载失败

排查顺序：

1. `/info` 的 blocks 是否与实际下载接口一致
2. `content_length` 与 block length 是否一致
3. 服务端是否 chunked/中途断流

## 11.4 CRC 失败

排查顺序：

1. 服务端 `crc32` 口径（算法、初值、输出）
2. 设备是否按原始 block 数据校验
3. 是否下载内容被代理或编码改变

## 11.5 任务栈问题

排查顺序：

1. 看 `device_reg stack watermark`
2. 检查是否有大数组落在栈上
3. 检查是否引入深层递归或大局部对象

---

## 12. 修改建议与代码守则

1. 协议字段改动必须同步修改：
   - `device_client.h`
   - `device_client.c`
   - `main/main.c` 消费侧

2. 对显示链路改动优先“可观测”
   - 关键节点保留日志：拉取、校验、刷屏、上报

3. 尽量避免把大缓冲放在任务栈

4. 需要新增 NVS key 时先校验长度 <= 15

---

## 13. 接手开发建议流程（首日）

1. 先阅读：
   - `PHASE1_HANDOVER.md`
   - `CLAUDE.md`
   - 本手册

2. 用真实设备跑一遍：
   - 配网
   - 心跳拿任务
   - 分块下载与刷屏
   - 重启后首轮重绘验证

3. 抓一份完整日志归档，作为后续回归基线
