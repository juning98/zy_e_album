# 知言家电子相册 - 第一阶段交接说明（详细版）

## 1. 交接目标

本文档用于第一阶段收尾交接，面向后续继续开发、联调、排障的同事。重点覆盖：

- 第一阶段已实现范围与边界
- 关键模块现状、调用链与数据流
- 已知问题、绕坑结论、排障路径
- 第二阶段建议拆分任务

配套开发操作见 `DEVELOPMENT_MANUAL.md`。

---

## 2. 第一阶段范围定义与验收结果

## 2.1 目标范围（已完成）

1. WiFi 配网链路
   - AP + Web 配网
   - NVS 保存 WiFi 配置
   - 上电自动读取配置并 STA 连接

2. 设备侧注册与心跳
   - 注册接口调用
   - 心跳接口调用
   - 已配对设备静默进入心跳轮询

3. 显示任务基础链路
   - heartbeat 拿 `displayTask`
   - `/display/{code}/info` 获取分块
   - `/display/{code}/block/{index}` 下载
   - `/display/{code}/block/{index}/complete` 分块上报
   - `/display/{code}/complete` 任务完成上报

4. 显示能力
   - 400x600 竖屏逻辑坐标稳定
   - 服务端 6 色调色板映射到设备调色板
   - 横图旋转 90° 显示

5. 稳定性基线
   - 任务栈溢出修复
   - 二进制分块流式读取修复
   - CRC 校验链路接入
   - 重启后首轮强制重绘（避免白屏/调试屏后不重绘）

## 2.2 非目标（第二阶段处理）

- 任务断点续传
- 服务端任务状态清理一致性机制
- 完整的离线缓存策略与回放策略
- 更细粒度监控（性能指标上报）

---

## 3. 当前系统架构（第一阶段实装）

## 3.1 主任务与组件关系

- 主入口：`main/main.c`
- 配网：`components/provisioning`
- 设备协议客户端：`components/device_client`
- 显示驱动与绘制：`components/display`
- 工具：`components/utils`

主流程（简化）：

1. `app_main()` 初始化 NVS、配网、按钮任务、业务任务
2. `album_app_task()` 等待 WiFi 成功
3. `device_register_task()` 进入心跳循环
4. 心跳有 `displayTask` 则调用 `device_client_process_display_task()`

## 3.2 关键函数索引

- `main/main.c`
  - `device_register_task()`：注册/心跳/任务调度主循环
  - `device_client_process_display_task()`：显示任务下载与刷屏编排
  - `display_run_anti_burn_cycle_if_needed()`：4小时白刷
  - `display_force_white_refresh()`：GPIO4 强制白刷
  - `save_last_display_code()` / `load_last_display_code()`：去重与启动重绘辅助

- `components/device_client/src/device_client.c`
  - `device_client_heartbeat()`
  - `device_client_fetch_display_info()`
  - `device_client_download_block()`
  - `device_client_complete_block()`
  - `device_client_complete_display()`

---

## 4. 协议与数据流（按实装口径）

## 4.1 心跳

- 请求体（实装）：`mac`, `sn`, `ip`, `deviceCode(可带)`
- 响应体关注字段：
  - `data.registered`
  - `data.deviceCode`
  - `data.displayTask`

## 4.2 显示任务

1. heartbeat 返回 `displayTask`
2. 请求 `/display/{displayCode}/info`
3. 按 blocks 循环下载 `/display/{displayCode}/block/{index}`
4. 每块校验通过后上报 `/display/{displayCode}/block/{index}/complete`
5. 全部完成后刷屏，再上报 `/display/{displayCode}/complete`

## 4.3 本地去重逻辑

- NVS 记录最近成功显示的 `displayCode`
  - namespace: `album`
  - key: `last_disp_code`
- 心跳返回任务若与 `last_disp_code` 相同，则默认跳过重绘
- 例外：重启后首轮 `startup_force_redraw_pending=true` 时，强制重绘一次

---

## 5. 第一阶段重要实现细节

## 5.1 显示尺寸与方向

- 屏幕逻辑固定 `400x600`
- 显示任务图片若 `width > height`，按 90° 旋转
- 旋转执行在显示层，业务层仅提供元数据

## 5.2 调色板映射

- 服务端字节流颜色码与设备颜色码不同
- 通过 `convert_stream_to_framebuffer()` 执行逐像素转换

## 5.3 分块下载策略

- 使用 `esp_http_client_open + fetch_headers + read` 流式读取
- 避免 `read_response` 一次读空导致误判失败

## 5.4 校验与保护

- 每块校验：
  - 长度必须等于期望长度
  - CRC32 必须匹配
- 边界保护：offset + length 不得越界 framebuffer

## 5.5 任务栈与内存

- `device_reg` 栈提升到 16KB
- 大 JSON 缓冲（display info）改为堆分配

## 5.6 防烧屏

- 周期白刷：4小时（在显示任务触发时检查执行）
- 手动白刷：GPIO4 按下立即执行

---

## 6. 第一阶段排障纪要（踩坑与结论）

## 6.1 编译期典型问题

1. `cJSON_Delete` 等“函数外语句”报错
   - 原因：花括号错位导致函数提前闭合
   - 结论：先检查语法结构，再看后续连锁报错

2. `ESP_ERR_NVS_KEY_TOO_LONG`
   - 原因：NVS key 超过 15 字符
   - 结论：`last_display_code` 改为 `last_disp_code`

## 6.2 运行期典型问题

1. `device_reg` 任务栈溢出
   - 根因：大缓冲放在栈上
   - 修复：缓冲迁移到堆 + 任务栈扩容

2. 分块读取失败 `Block read failed`
   - 根因：读取方式对二进制接口不稳
   - 修复：流式读取并循环直到 complete

3. CRC 连续不匹配
   - 根因：本地 CRC32 实现不正确
   - 修复：替换为标准 CRC32 算法实现

4. 重启后首次不重绘
   - 根因：去重逻辑过早生效
   - 修复：新增 `startup_force_redraw_pending` 首轮例外

5. 任务重复拉取
   - 根因：服务端重复下发同一 `displayCode`
   - 修复：本地去重（按 `last_disp_code`）

---

## 7. 当前风险与边界条件

1. 服务端一致性风险
   - 服务端若长时间不更新任务状态，会持续下发旧任务
   - 设备端目前靠本地去重抑制重复刷新

2. 去重策略风险
   - 以 `displayCode` 作为主键；若服务端同编码复用新内容，会被误判跳过
   - 建议二阶段补充版本号或内容摘要校验

3. 临时调试开关
   - `ENABLE_TEMP_COLOR_BLOCKS_SCREEN` 是临时定制相框调试入口
   - 发布前需确认开关状态（建议默认关闭）

---

## 8. 第二阶段建议任务拆分

1. 协议收敛
   - 明确服务端任务完成态时效
   - 明确 block complete / display complete 幂等与重复上报处理

2. 可靠性增强
   - 增加断点续传（按已完成块跳过）
   - 引入下载超时分级与重试退避

3. 观测能力
   - 增加统一错误码到日志映射表
   - 增加分段耗时统计：拉取、校验、刷屏、上报

4. 产品化清理
   - 清理临时测试路径
   - 完善按钮短按业务定义

---

## 9. 代码阅读建议（接手首日）

建议按以下顺序阅读并打断点：

1. `main/main.c`
   - `device_register_task()`
   - `device_client_process_display_task()`

2. `components/device_client/src/device_client.c`
   - `device_client_heartbeat()`
   - `device_client_fetch_display_info()`
   - `device_client_download_block()`
   - `device_client_complete_block()`

3. `components/display/src/epd_gdep040e01.c`
   - 刷新路径与旋转映射

4. `components/utils/src/ea_crc32.c`
   - 校验口径

---

## 10. 交接结论

第一阶段已实现“联网 -> 心跳 -> 任务下载 -> 校验 -> 刷屏 -> 完成上报”主链路并具备基础稳定性。

后续开发建议在此基础上优先补齐协议一致性和可靠性增强，避免在量产场景出现重复任务、弱网抖动和状态不一致问题。
