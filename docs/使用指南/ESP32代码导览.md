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
