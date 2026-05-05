# ESP32 代码导览

这份文档面向 ESP32 新手，帮助你按运行流程阅读当前项目代码。建议先读 `main/` 下的业务编排，再深入 `components/` 里的驱动和底层组件。

## 1. 从哪里开始读

入口在 `main/main.c` 的 `app_main()`。

ESP-IDF 程序不像普通桌面程序从 `main()` 开始，而是由框架启动后调用 `app_main()`。本项目的 `app_main()` 只做四件事：

1. 初始化 NVS：用于保存 WiFi、deviceCode、最后显示任务等持久化数据。
2. 初始化配网组件：创建 AP/Web 配网能力。
3. 启动基础任务：按键扫描、离线模式监控、业务主任务。
4. 注册配网状态回调：WiFi 成功后启动在线心跳任务。

## 2. main/ 模块职责

| 文件 | 适合学习的主题 | 职责 |
|------|----------------|------|
| `main.c` | ESP-IDF 入口、任务创建、回调编排 | 只做启动和模块连接 |
| `album_button.c` | GPIO 输入、轮询、消抖、短按/长按 | 把硬件按键转换成业务事件 |
| `album_online.c` | FreeRTOS 任务、任务通知、HTTP 业务轮询 | 注册、心跳、强制拉取调度 |
| `album_display_task.c` | 下载分块、CRC32、帧缓冲、旋转显示 | 把服务端 displayTask 变成屏幕画面 |
| `album_ui.c` | 电子纸绘图、提示界面、防烧屏 | 所有非图片任务的屏幕提示 |
| `album_offline.c` | 模式切换、OFSM、SD 卡离线播放 | 离线模式任务和按钮 |

## 3. 在线模式主流程

```text
app_main()
  -> prov_init()
  -> prov_set_state_callback()
  -> album_app_task()
       -> prov_start()
       -> 等待 PROV_STATE_SUCCESS

prov_state_cb(PROV_STATE_SUCCESS)
  -> album_online_start_task()
       -> device_register_task()
            -> device_client_heartbeat()
            -> 未绑定：device_client_register() + 显示验证码
            -> 已绑定且有 displayTask：album_display_task_process()
```

重点学习点：

- `prov_state_cb()` 是回调函数，配网组件在状态变化时调用它。
- `device_register_task()` 是一个 FreeRTOS 任务，里面的 `while (1)` 是常驻业务循环。
- `vTaskDelay()` 会让出 CPU，不是阻塞整个芯片。

## 4. 短按强制拉取是怎么工作的

```text
album_button.c
  -> 检测 GPIO0 短按
  -> 缓存 ALBUM_BUTTON_EVENT_SHORT_PRESS

main.c
  -> handle_button_event()
  -> album_online_request_force_pull()

album_online.c
  -> xTaskNotifyGive() 唤醒心跳任务
  -> 跳过本地已完成任务判断
  -> 重新拉取并刷新当前服务端任务
```

这里用到了 FreeRTOS 的任务通知。它比队列更轻量，适合“叫醒某个任务去做事”这种场景。

## 5. 显示任务为什么单独拆出来

`album_display_task.c` 负责一条完整链路：

1. 获取 displayTask 详情。
2. 校验图片宽高、总像素数、分块数量。
3. 逐块下载。
4. 校验每块 CRC32。
5. 写入帧缓冲。
6. 根据横竖图设置旋转。
7. 刷新电子纸。
8. 上报任务完成。

这段逻辑比较长，但它有一个清晰边界：输入是 `display_task_info_t`，输出是屏幕刷新和完成确认。把它从在线心跳中拆出来后，心跳逻辑就不会被下载细节淹没。

## 6. 新增功能时放哪里

| 想做的功能 | 优先放置位置 |
|------------|--------------|
| 新按键、新短按/双击逻辑 | `album_button.c` 负责检测，`main.c` 负责分发 |
| 新服务端接口 | `components/device_client/` |
| 新在线业务决策 | `album_online.c` |
| 新图片显示策略 | `album_display_task.c` |
| 新提示界面 | `album_ui.c` |
| 新离线模式行为 | `album_offline.c` 或 `components/sd_storage/` |

## 7. 调试建议

- 先看日志 TAG：`main`、`album_online`、`album_display_task`、`album_button`。
- 任务没有启动时，先查 `xTaskCreatePinnedToCore()` 的返回日志。
- 显示异常时，先查 `album_display_task.c` 的元数据、分块、CRC 日志。
- WiFi 或接口异常时，先查 `device_client` 和 `provisioning` 日志。

## 8. 学习顺序

1. `main/main.c`：理解 ESP-IDF 程序入口和任务创建。
2. `main/album_button.c`：理解 GPIO 输入和轮询式按键检测。
3. `main/album_online.c`：理解任务循环、心跳和任务通知。
4. `main/album_display_task.c`：理解下载、校验、帧缓冲和显示刷新。
5. `components/provisioning/`：理解 AP 配网和 Web 接口。
6. `components/display/`：理解电子纸驱动和旋转映射。
7. `components/sd_storage/`：理解离线状态机和 SD 卡播放。

## 9. 离线模式关键代码路径

### 9.1 OFSM 状态机

离线模式由事件驱动状态机（OFSM）驱动，核心在 `components/sd_storage/src/ofsm.c`。

```text
app_main()
  -> album_offline_start()        // album_offline.c
       -> ofsm_start()            // 发送 RECOVER 事件触发 INIT
       -> ofsm_run()              // 状态机主循环
            INIT --[TIMER]--> INIT    // SD卡轮询式挂载
            INIT --[LOAD_COMPLETE]--> LOADING
            LOADING --[LOAD_COMPLETE]--> DISPLAY
            DISPLAY --[DISPLAY_DONE]--> IDLE
```

### 9.2 SD 卡初始化时序

`sd_card.c` 采用轮询式非阻塞初始化，关键时序：

1. `SPI_INIT` 状态：初始化 SPI 总线 + 发送 80 个空时钟（SD 规范要求 ≥74 个 CLK）
2. 500ms 上电稳定延迟
3. `CARD_DETECT` 状态：调用 `esp_vfs_fat_sdspi_mount()` 挂载
4. 失败时释放 SPI 总线，重试（最多 5 次，间隔 1 秒）

### 9.3 ELBP 图片加载流程

`ofsm_states.c` 的 `handle_loading_state()` 处理图片加载：

1. 从播放列表获取下一张图片路径
2. `sd_image_load_chunk_init()` 读取 ELBP 文件头（32 字节）
3. 校验 magic、宽高、像素格式、rotation 编码
4. 循环调用 `sd_image_load_chunk_poll()` 分块读取到帧缓冲
5. **像素编码转换**：服务端编码 → 设备端编码（0xFF→0x11, 0xFC→0x22, 等）
6. **旋转角度映射**：ELBP 编码 0-3 → 度数 0/90/180/270
7. 释放帧缓冲，发送 `LOAD_COMPLETE` 事件

### 9.4 重要数据格式

ELBP 文件头（32 字节，小端序）：

| 偏移 | 类型 | 字段 | 说明 |
|------|------|------|------|
| 0x00 | uint32 | magic | 0x454C4250 ("ELBP") |
| 0x04 | uint16 | version | 格式版本 (1) |
| 0x06 | uint16 | width | 图片宽度 |
| 0x08 | uint16 | height | 图片高度 |
| 0x0A | uint8 | pixel_format | 4=6色墨水屏 |
| 0x0B | uint8 | rotation | 0-3 编码 |
| 0x0C | uint32 | data_size | 像素数据长度 |
| 0x10 | uint32 | data_crc32 | 数据 CRC32 (ISO 3309) |
| 0x14 | uint8[8] | reserved | 保留 |
| 0x1C | uint32 | header_crc32 | 头 CRC32 (ISO 3309) |

### 9.5 离线模式日志标签

| TAG | 模块 |
|-----|------|
| `OFSM` | 状态机引擎（状态转换、事件分发） |
| `OFSM_STATES` | 状态处理（INIT/LOADING/DISPLAY/IDLE） |
| `SD_CARD` | SD 卡驱动（挂载/卸载/重试） |
| `SD_IMAGE` | 图片存储（ELBP 读取/CRC 校验） |
| `SD_PLAYLIST` | 播放列表（JSON 解析/进度持久化） |
| `APP_RESOURCE` | 资源管理（帧缓冲锁/模式切换） |
