# 知言家电子相册 — 配置使用说明

> 更新日期：2026-04-25

## 1. 配置管理原则

本项目采用 **ESP-IDF 推荐的“每个组件独立配置”** 方式：

1. 每个组件维护自己的 `Kconfig`
2. `sdkconfig.defaults` 固化团队默认值
3. 代码中直接使用 `CONFIG_EA_*`，不在 `.c` 文件里再写 `#ifndef` 兜底默认值
4. 所有配置项说明（`prompt/help`）使用中文

这样可以保证：
- 配置入口清晰（按组件划分）
- 默认值来源唯一（Kconfig + sdkconfig.defaults）
- 不会出现“menuconfig 改了，但代码 fallback 仍生效”的问题

---

## 2. 配置入口一览（按组件独立）

| 组件 | 配置文件 | 菜单名 | 作用 |
|---|---|---|---|
| 配网组件 | `components/provisioning/Kconfig` | `配网组件配置` | AP 名称、密码、信道、Web 端口 |
| 显示组件 | `components/display/Kconfig` | `显示组件配置` | 分辨率、队列、任务栈、EPD 引脚与时序 |
| 设备客户端 | `components/device_client/Kconfig` | `设备客户端配置` | 服务端地址、设备型号、版本、心跳/重试 |
| 通用工具 | `components/utils/Kconfig` | `通用工具配置` | 日志级别、Tag、CRC32 硬件加速 |

---

## 3. 配置与代码边界

### 3.1 配置层（可 menuconfig 调整）
- 统一由各组件 `Kconfig` 提供
- 默认值由 `sdkconfig.defaults` 固化

### 3.2 代码层（本地常量）
- `main/main.c` 中的业务编排常量（如任务栈、按钮轮询等）当前保持在代码内定义
- 不再引入集中式 `main/Kconfig.projbuild`，以保持“组件独立配置”结构

### 3.3 已清理规则
- 已移除所有 `CONFIG_EA_*` 的 `#ifndef` fallback 宏
- 防止配置双来源

---

## 4. 当前默认配置来源

### 4.1 Kconfig 默认值（组件内）
每个组件 `Kconfig` 中已有 `default` 值，且注释均为中文。

### 4.2 sdkconfig.defaults（项目级默认）
`sdkconfig.defaults` 中仅保留组件级 `CONFIG_EA_*` 默认项，按模块分组注释：

- 显示组件
- 配网组件
- 设备客户端
- 通用工具

> 说明：`EA_MAIN_*` 相关条目已移除，避免形成非组件化集中配置。

---

## 5. 如何修改配置

### 5.1 通过 menuconfig 修改
```bash
idf.py menuconfig
```

进入路径：
- `Component config -> 配网组件配置`
- `Component config -> 显示组件配置`
- `Component config -> 设备客户端配置`
- `Component config -> 通用工具配置`

### 5.2 固化团队默认值
在确认配置后，把对应项同步到 `sdkconfig.defaults`，并添加中文注释分组。

---

## 6. 新增配置项规范（必须遵守）

1. 在对应组件 `Kconfig` 新增 `config EA_...`
2. 设置合理 `default` 和 `range`
3. `prompt/help` 使用中文说明
4. 在 `sdkconfig.defaults` 补充默认值
5. 代码中直接使用 `CONFIG_EA_*`，不要写 `#ifndef CONFIG_EA_*`

---

## 7. 常见问题

### Q1：为什么不在 `.c` 里保留 fallback 默认值？
因为 fallback 会制造第二配置源，容易导致行为与 menuconfig 不一致。

### Q2：`sdkconfig` 和 `sdkconfig.defaults` 区别是什么？
- `sdkconfig.defaults`：仓库内团队默认模板（应提交）
- `sdkconfig`：本机生成结果（通常不提交）

### Q3：为什么现在不再用 `main/Kconfig.projbuild`？
为了严格遵循“每个组件独立配置”策略，避免再次引入集中式入口。

---

## 8. 本轮改造结果摘要

- 保留并强化：组件级独立 `Kconfig`
- 保留：中文配置注释
- 保留：配置使用文档（本文件）
- 回退：集中式 `main` 配置方案
- 保留：代码中移除 `CONFIG_EA_*` fallback 的统一规则
