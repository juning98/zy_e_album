# 知言家电子相册 - 第一阶段交接说明（问题定位版）

## 1. 文档目的

本文件用于第一阶段收尾交接，重点是帮助后续同事“能继续开发、能定位问题”。
配套开发操作见 `DEVELOPMENT_MANUAL.md`。

---

## 2. 第一阶段范围与验收结论

### 2.1 已完成能力（线上主链路）

1. 配网与网络
   - AP + Web 配网流程可用，WiFi 配置持久化到 NVS
   - WiFi 断线可自动重连

2. 设备注册与心跳
   - 注册与心跳客户端完整可用
   - 心跳请求体包含 `mac/sn/ip/deviceCode(可选)`
   - 能区分网络错误与服务端错误（`EA_ERR_NET_CONNECT` / `EA_ERR_NET_SERVER`）

3. 显示任务全链路
   - heartbeat 返回 `displayTask` 时拉取显示任务
   - `/display/{code}/info` 解析分块
   - `/display/{code}/block/{index}` 下载分块
   - `/display/{code}/block/{index}/complete` 分块完成上报
   - `/display/{code}/complete` 任务完成上报
   - 分块长度与 CRC32 校验已接入

4. 显示驱动与方向
   - 屏幕逻辑坐标固定 `400x600`
   - 横图自动旋转 90° 显示
   - 服务端调色板字节流已映射为设备调色板

5. 防烧屏与按钮
   - 每 4 小时白刷一次（在显示任务触发时检查）
   - GPIO4 按下立即白刷
   - GPIO0 长按 3 秒进入配网

6. 启动策略
   - 已配对设备启动后优先 heartbeat 拉最新任务
   - 首轮 heartbeat 失败会 fallback 最近一次显示任务
   - 重启后首轮允许强制重绘一次（避免白屏/调试屏残留）

### 2.2 未包含范围（第二阶段）

- 离线模式完整闭环（TF 卡）
- 断点续传
- 服务端任务一致性策略
- 性能指标上报/可观测性

---

## 3. 关键模块与实现入口

### 3.1 主流程（在线模式）

文件：`main/main.c`

- `app_main()`：初始化 NVS + 启动任务
- `album_app_task()`：等待 WiFi 成功
- `device_register_task()`：心跳主循环 + 显示任务触发
- `device_client_process_display_task()`：下载/校验/刷屏/上报

### 3.2 设备客户端

文件：`components/device_client/src/device_client.c`

- `device_client_heartbeat()`
- `device_client_fetch_display_info()`
- `device_client_download_block()`
- `device_client_complete_block()`
- `device_client_complete_display()`

### 3.3 显示层

文件：`components/display/src/display.c`

- `display_refresh_sync()`
- `display_fill_screen()`
- `display_update()`

---

## 4. 协议与数据流（实装口径）

### 4.1 心跳

请求体：

```
{"mac":"...","sn":"...","ip":"...","deviceCode":"..."}
```

响应关键字段：

- `data.registered`
- `data.deviceCode`
- `data.displayTask`

### 4.2 显示任务链路

1. heartbeat 返回 `displayTask`
2. GET `/display/{displayCode}/info`
3. 循环 GET `/display/{displayCode}/block/{index}`
4. 每块 CRC 校验成功后 POST `/block/{index}/complete`
5. 全部完成后刷屏，POST `/complete`

### 4.3 数据格式

- 图片像素流：1 字节/像素，行优先
- 颜色码：服务端 6 色调色板，设备侧转换
- `total_size` 必须等于 `400 * 600`（240000）

---

## 5. 关键策略与坑点结论

### 5.1 NVS key 长度

- NVS key 最长 15 字符
- 当前使用 `last_disp_code`，不要再改长

### 5.2 分块读取方式

- 必须使用 `open + fetch_headers + read` 流式读取
- 直接 `read_response` 容易读空

### 5.3 CRC 不匹配

- 设备端 CRC32 实现已修正为标准口径
- 如果仍失败，优先核对服务端 CRC 口径

### 5.4 重启后不重绘

- 根因是“去重逻辑过早生效”
- 已引入 `startup_force_redraw_pending` 首轮强制重绘

### 5.5 重复任务

- 服务端可能重复返回同一 `displayCode`
- 设备侧做本地去重（`last_disp_code`）

---

## 6. 常见问题快速定位

### 6.1 任务重复拉取

日志关键字：

- `Display task already completed locally, skip redraw`

检查：

1. 服务端是否重复返回同一 `displayCode`
2. 本地是否写入 `last_disp_code`

### 6.2 重启后不重新拉图

日志关键字：

- `Startup first pull: force redraw from latest server task`

检查：

1. 首轮 heartbeat 是否成功
2. 是否误命中去重

### 6.3 分块下载失败

日志关键字：

- `Block read failed`
- `Block X length mismatch`
- `Block X CRC mismatch`

检查：

1. `/info` 与 `/block` 是否一致
2. 服务端是否分块有遗漏或乱序

---

## 7. 第二阶段建议任务

1. 服务端任务一致性闭环
2. 断点续传
3. 可观测性（耗时与成功率统计）
4. 离线模式完整闭环
