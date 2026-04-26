# 项目优化清单

## 项目信息

- **项目名称**: 知言家电子相册 (zy_e_album)
- **芯片平台**: ESP32-S3-N16R8 (16MB Flash + 8MB PSRAM)
- **ESP-IDF版本**: V6.0.0
- **审查日期**: 2026-04-11
- **当前状态**: 配网组件基本完成，待实现显示、图片拉取等核心功能

---

## 🔴 P0 - 严重问题（必须立即修复）

### - [x] 1. 分区表配置错误 ✅ 已完成

**问题描述**: 分区表仅配置1MB app分区，但硬件有16MB Flash，浪费空间且无法OTA

**当前状态**:
- 已删除 `partitions.csv`，使用自动分区表
- `sdkconfig.defaults` 配置为 16MB Flash

**TODO（后续需要）**:
```
需要创建自定义分区表: partitions_16m.csv
分区规划: factory=4M, ota_0=4M, ota_1=4M, storage=4M
```

**预期收益**: 支持OTA，4MB图片存储区，可存储~50张壁纸

---

### - [x] 2. 日志宏实现错误 ✅ 已完成

**问题描述**: `ea_log.h` 的宏定义与ESP-IDF日志系统不兼容，无法编译使用

**修复方案**: 采用简化的日志宏，类似ESP_LOG用法

```c
// 在每个.c文件中定义TAG，然后使用
#define EA_LOGE(format, ...) ESP_LOGE(TAG, format, ##__VA_ARGS__)
#define EA_LOGW(format, ...) ESP_LOGW(TAG, format, ##__VA_ARGS__)
#define EA_LOGI(format, ...) ESP_LOGI(TAG, format, ##__VA_ARGS__)
#define EA_LOGD(format, ...) ESP_LOGD(TAG, format, ##__VA_ARGS__)
#define EA_LOGV(format, ...) ESP_LOGV(TAG, format, ##__VA_ARGS__)

// 可选：带错误码的版本
#define EA_LOGE_ERR(err, format, ...) \
    ESP_LOGE(TAG, format " (err=0x%" PRIX32 ")", ##__VA_ARGS__, (uint32_t)(err))
```

**预期收益**: 日志系统可用，便于调试

---

### 3. WiFi事件处理使用废弃API

**问题描述**: ESP-IDF V6.x应使用新的事件注册API，旧API可能在未来版本移除

**相关文件**:
- `components/provisioning/src/prov_web.c` (第499-500行)

**当前代码**:
```c
esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL);
esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL);
```

**修复方案**:
```c
// 声明事件句柄
static esp_event_handler_instance_t instance_wifi_event;
static esp_event_handler_instance_t instance_ip_event;

// 注册事件
esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, &instance_wifi_event);
esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, &instance_ip_event);

// 注销时使用
esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, instance_wifi_event);
esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, instance_ip_event);
```

**预期收益**: 符合ESP-IDF V6.x最佳实践，避免未来兼容性问题

---

### - [x] 3. WiFi事件处理使用废弃API ✅ 已完成

---

## 🟠 P1 - 重要问题（影响稳定性）

### - [x] 4. WiFi初始化/反初始化管理不当 ✅ 已完成

**问题描述**: 多次调用`esp_wifi_deinit()`可能导致内存泄漏和状态不一致

**相关文件**:
- `components/provisioning/src/prov_web.c` (第575, 661, 715, 880行)

**问题代码位置**:
- `prov_start_sta_connection()` - 第575行
- `prov_recover_to_ap()` - 第661行  
- `prov_connect_task()` - 第715行
- `prov_stop()` - 第880行

**修复方案**: WiFi生命周期管理

```c
// 在模块级别添加标志
static bool s_wifi_inited = false;

// 确保WiFi初始化（只调用一次）
static ea_err_t ensure_wifi_inited(void) {
    if (!s_wifi_inited) {
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        esp_err_t err = esp_wifi_init(&cfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "WiFi init failed: %s", esp_err_to_name(err));
            return EA_ERR_GENERIC;
        }
        s_wifi_inited = true;
    }
    return EA_OK;
}

// 模式切换只使用 stop/set_mode/start
// 不要调用 deinit
esp_wifi_stop();
esp_wifi_set_mode(WIFI_MODE_STA);  // 或 WIFI_MODE_AP
esp_wifi_start();
```

**调用时机**:
- `esp_wifi_init()` → 仅在 `prov_init()` 中调用一次
- `esp_wifi_deinit()` → 仅在 `prov_deinit()` 中调用一次
- 其他情况使用 `esp_wifi_stop()` + `esp_wifi_set_mode()` + `esp_wifi_start()`

**预期收益**: 避免内存泄漏，提高WiFi重连稳定性

---

### - [ ] 5. JSON解析存在安全风险

**问题描述**: 使用字符串解析JSON无法处理转义字符、空格等场景

**相关文件**:
- `components/provisioning/src/prov_web.c` (第288-313行 `config_handler`)
- `components/provisioning/src/prov_web.c` (第253-260行 `scan_handler`)

**当前代码**:
```c
char *ssid_start = strstr(buf, "\"ssid\":\"");
char *pass_start = strstr(buf, "\"password\":\"");
```

**问题场景**:
- ❌ `{"ssid": "test"}` (有空格)
- ❌ `{"ssid": "my\"wifi"}` (转义字符)
- ❌ `{"password": "pass\\word"}` (反斜杠)

**修复方案**: 使用cJSON库（ESP-IDF内置）

1. 在 `components/provisioning/CMakeLists.txt` 中添加依赖:
```cmake
REQUIRES utils cJSON
```

2. 重写解析代码:
```c
#include "cJSON.h"

static esp_err_t config_handler(httpd_req_t *req)
{
    char buf[512];
    prov_ctx_t *ctx = (prov_ctx_t *)req->user_ctx;
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) return send_json(req, "{\"success\":false}"), ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        ESP_LOGE(TAG, "JSON parse failed");
        return send_json(req, "{\"success\":false,\"error\":\"invalid_json\"}"), ESP_FAIL;
    }

    cJSON *ssid_item = cJSON_GetObjectItem(root, "ssid");
    cJSON *pass_item = cJSON_GetObjectItem(root, "password");

    if (!ssid_item || !cJSON_IsString(ssid_item) || strlen(ssid_item->valuestring) == 0) {
        cJSON_Delete(root);
        return send_json(req, "{\"success\":false,\"error\":\"ssid required\"}"), ESP_FAIL;
    }

    // 安全复制
    strncpy(ctx->ssid, ssid_item->valuestring, sizeof(ctx->ssid) - 1);
    ctx->ssid[sizeof(ctx->ssid) - 1] = '\0';

    if (pass_item && cJSON_IsString(pass_item)) {
        strncpy(ctx->password, pass_item->valuestring, sizeof(ctx->password) - 1);
        ctx->password[sizeof(ctx->password) - 1] = '\0';
    }

    cJSON_Delete(root);

    // ... 后续处理逻辑
}
```

**预期收益**: JSON解析100%可靠，支持所有合法JSON格式

---

### - [x] 5. JSON解析存在安全风险 ✅ 已完成

---

### - [x] 6. main.c阻塞等待逻辑 ✅ 已完成

**问题描述**: `app_main()` 中无限阻塞等待，无法启动后续业务任务

**相关文件**:
- `main/main.c` (第77-84行)

**当前代码**:
```c
prov_wait_for_config(prov, 0);  // 无限等待

while (final_state == PROV_STATE_WAITING || final_state == PROV_STATE_CONFIG_RECEIVED || 
       final_state == PROV_STATE_CONNECTING) {
    vTaskDelay(pdMS_TO_TICKS(100));
    final_state = prov_get_state(prov);
}

// 之后没有业务逻辑
```

**问题**:
- app_main阻塞后无法启动其他任务
- WiFi连接成功后没有后续处理
- 不符合FreeRTOS多任务架构

**修复方案**: 任务化架构

```c
// main.c
static void album_app_task(void *pvParameters);

void app_main(void)
{
    ESP_LOGI(TAG, "=== ESP32 Album Starting ===");
    ESP_LOGI(TAG, "ESP-IDF version: %s", esp_get_idf_version());

    ESP_ERROR_CHECK(nvs_flash_init());

    // 初始化配网
    prov_ctx_t *prov = prov_init();
    if (prov == NULL) {
        ESP_LOGE(TAG, "Failed to init provisioning");
        return;
    }

    prov_set_state_callback(prov, prov_state_cb, prov);

    // 创建业务任务（优先级5，运行在Core 1）
    xTaskCreatePinnedToCore(
        album_app_task,      // 任务函数
        "album_app",         // 任务名称
        8192,                // 栈大小
        prov,                // 参数
        5,                   // 优先级
        NULL,                // 任务句柄
        1                    // 运行在Core 1
    );

    // app_main返回，FreeRTOS开始调度
    ESP_LOGI(TAG, "App main finished, tasks started");
}

/**
 * @brief 相册业务主任务
 */
static void album_app_task(void *pvParameters)
{
    prov_ctx_t *prov = (prov_ctx_t *)pvParameters;
    
    ESP_LOGI(TAG, "Starting album application task");

    // 启动配网
    if (prov_start(prov) != EA_OK) {
        ESP_LOGE(TAG, "Failed to start provisioning");
        vTaskDelete(NULL);
        return;
    }

    // 等待WiFi连接
    ESP_LOGI(TAG, "Waiting for WiFi connection...");
    while (1) {
        prov_wait_for_config(prov, portMAX_DELAY);
        
        prov_state_t state = prov_get_state(prov);
        ESP_LOGI(TAG, "Provisioning state: %s", prov_state_to_string(state));
        
        if (state == PROV_STATE_SUCCESS) {
            ESP_LOGI(TAG, "WiFi connected, starting album business...");
            break;
        } else if (state == PROV_STATE_FAILED) {
            ESP_LOGW(TAG, "WiFi connection failed, waiting for reconfig...");
            // 继续循环等待
        }
    }

    // TODO: 启动后续业务
    // 1. 设备注册
    // 2. 图片拉取任务
    // 3. 显示任务
    // 4. 按钮处理
    
    ESP_LOGI(TAG, "Album business started");
    
    // 业务主循环
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_task_wdt_reset();  // 喂狗
    }
}
```

**预期收益**: 支持多任务并发，WiFi连接后可自动启动业务逻辑

---

## 🟡 P2 - 中等问题（影响安全性/可维护性）

### - [ ] 7. HTTP服务器缺少认证

**问题描述**: 配网Web服务器无认证，任何人都可修改WiFi配置

**相关文件**:
- `components/provisioning/src/prov_web.c` (第376-397行)

**风险**: 
- 恶意用户可连接AP修改WiFi配置
- 可能导致设备无法联网

**修复方案**: 添加Basic认证或Token验证

```c
// 方案1：Basic认证（简单）
static esp_err_t auth_check(httpd_req_t *req)
{
    char auth[128];
    ssize_t len = httpd_req_get_hdr_value_len(req, "Authorization") + 1;
    if (len <= 1) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"ESP32 Album\"");
        httpd_resp_send(req, NULL, 0);
        return ESP_FAIL;
    }
    
    httpd_req_get_hdr_value_str(req, "Authorization", auth, len);
    // 验证 auth == "Basic base64(user:pass)"
    // ...
    return ESP_OK;
}

// 在每个handler开头调用
static esp_err_t config_handler(httpd_req_t *req)
{
    if (auth_check(req) != ESP_OK) return ESP_FAIL;
    // ...
}
```

**预期收益**: 防止未授权访问

---

### - [ ] 8. 密码调试日志暴露敏感信息

**问题描述**: 生产环境日志中打印密码信息

**相关文件**:
- `components/provisioning/src/prov_web.c` (第303, 313, 324, 697行)

**问题代码**:
```c
ESP_LOGI(TAG, "Password parse: pass_start=%p, *pass_start='%c', end=%p, *end='%c'", ...);
ESP_LOGI(TAG, "Parsed - ssid=%s, password=%s", ssid, password);
ESP_LOGI(TAG, "Config received - SSID: %s, Password: %s*** (len:%d)", ...);
```

**修复方案**: 使用条件编译控制

```c
// 方法1：仅在DEBUG模式下打印
#ifdef CONFIG_EA_PROV_DEBUG
ESP_LOGI(TAG, "Password parse debug: ...");
#endif

// 方法2：只打印密码长度和掩码
ESP_LOGI(TAG, "Config received - SSID: %s, Password: **** (len:%d)", 
         ssid, (int)strlen(password));

// 方法3：添加Kconfig配置
// 在 Kconfig 中添加
config EA_PROV_LOG_PASSWORD
    bool "Log password in provisioning"
    default n
    help
        Enable this to log WiFi password (INSECURE!)
```

**预期收益**: 生产环境不泄露密码

---

### - [ ] 9. JSON响应缓冲区可能溢出

**问题描述**: 扫描WiFi结果多时，4096字节栈缓冲区可能溢出

**相关文件**:
- `components/provisioning/src/prov_web.c` (第251行)

**当前代码**:
```c
char json_buf[4096];  // 栈分配
```

**修复方案**:

```c
// 方案1：限制扫描结果数量
#define MAX_SCAN_RESULTS 10

static esp_err_t scan_handler(httpd_req_t *req)
{
    uint16_t max_ap_num = MAX_SCAN_RESULTS;
    wifi_ap_record_t *ap_records = malloc(sizeof(wifi_ap_record_t) * max_ap_num);
    // ...
    esp_wifi_scan_get_ap_records(&max_ap_num, ap_records);
    // 最多处理10个AP
}

// 方案2：使用堆分配（推荐）
static esp_err_t scan_handler(httpd_req_t *req)
{
    char *json_buf = malloc(8192);
    if (!json_buf) {
        return send_json(req, "{\"networks\":[],\"error\":\"memory\"}");
    }
    
    // ... 构建JSON ...
    
    esp_err_t ret = send_json(req, json_buf);
    free(json_buf);
    return ret;
}
```

**预期收益**: 避免栈溢出导致崩溃

---

### - [ ] 10. 宏定义重复

**问题描述**: `PROV_WIFI_RETRY_MAX` 在两个文件中重复定义

**相关文件**:
- `components/provisioning/include/prov_impl.h` (第20行)
- `components/provisioning/src/prov_web.c` (第40行)

**修复方案**: 删除 `prov_web.c` 中的定义，统一使用头文件中的

```c
// 删除 prov_web.c 第40行
// #define PROV_WIFI_RETRY_MAX 3  ← 删除这行

// 使用 prov_impl.h 中的定义
```

**预期收益**: 避免维护不一致

---

### - [ ] 11. 魔法数字硬编码

**问题描述**: 代码中多处使用魔法数字，降低可读性

**相关文件**:
- `components/provisioning/src/prov_web.c` 多处

**问题代码**:
```c
config.stack_size = 8192;  // 第381行
vTaskDelay(pdMS_TO_TICKS(100));  // 第239, 960行
xTaskCreatePinnedToCore(..., 8192, ..., 5, ..., 0);  // 第329行
```

**修复方案**: 使用宏定义

```c
// 在 prov_impl.h 或 prov_web.c 顶部添加
#define PROV_WEB_SERVER_STACK_SIZE    (8 * 1024)
#define PROV_CONNECT_TASK_STACK_SIZE  (8 * 1024)
#define PROV_CONNECT_TASK_PRIORITY    5
#define PROV_CONNECT_TASK_CORE        0

#define PROV_POLL_INTERVAL_MS         100
#define PROV_WIFI_CONNECT_TIMEOUT_MS  10000
```

**预期收益**: 提高代码可读性和可维护性

---

### - [ ] 12. 缺少看门狗处理

**问题描述**: 长时间运行的任务未喂狗，可能触发系统复位

**相关文件**:
- `components/provisioning/src/prov_web.c` (WiFi连接、扫描等长时间操作)
- `main/main.c` (业务循环)

**修复方案**:

```c
// 在长时间操作中添加喂狗
static ea_err_t wifi_connect_sta(prov_ctx_t *ctx, bool first_init)
{
    // ...
    
    EventBits_t bits = xEventGroupWaitBits(
        ctx->event_group,
        PROV_EVENT_GROUP_BIT_CONNECTED | PROV_EVENT_GROUP_BIT_DISCONNECTED,
        pdFALSE,
        pdFALSE,
        pdMS_TO_TICKS(PROV_WIFI_CONNECT_TIMEOUT_MS)
    );
    
    esp_task_wdt_reset();  // 喂狗
    
    // ...
}

// 在业务循环中喂狗
static void album_app_task(void *pvParameters)
{
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_task_wdt_reset();
    }
}
```

**预期收益**: 避免看门狗超时复位

---

## 🟢 P3 - 轻微问题（建议优化）

### - [ ] 13. HTTP处理器可提取为独立函数

**建议**: 将Web服务器相关代码提取到独立文件

```
components/provisioning/
├── include/
│   ├── prov.h
│   └── prov_impl.h
├── src/
│   ├── prov_web.c      ← 当前所有代码
│   └── prov_http.c     ← 新建：HTTP handlers
```

**预期收益**: 代码更清晰，便于维护

---

### - [ ] 14. 状态机可增加状态转换日志

**建议**: 在 `prov_set_state()` 中添加状态转换日志

```c
static void prov_set_state(prov_ctx_t *ctx, prov_state_t state)
{
    if (ctx == NULL) return;
    
    if (ctx->state != state) {
        ESP_LOGI(TAG, "State: %s -> %s", 
                 prov_state_to_string(ctx->state),
                 prov_state_to_string(state));
    }
    
    ctx->state = state;
    if (ctx->state_cb) {
        ctx->state_cb(state, ctx->user_data);
    }
}
```

**预期收益**: 便于调试状态转换流程

---

### - [ ] 15. 增加内存使用监控

**建议**: 添加任务栈使用监控

```c
// 定期检查任务栈
void prov_log_task_stack_usage(void)
{
    UBaseType_t stack_high_water = uxTaskGetStackHighWaterMark(NULL);
    ESP_LOGI(TAG, "Task stack high water mark: %d words", stack_high_water);
}
```

**预期收益**: 及时发现栈溢出风险

---

### - [ ] 16. 配网页面可增加连接状态显示

**建议**: 前端轮询状态，显示当前配网状态

```javascript
// 在配网页面添加状态轮询
async function updateStatus() {
    try {
        const resp = await fetch('/api/status');
        const data = await resp.json();
        const statusEl = document.getElementById('status');
        
        switch(data.state) {
            case 'CONNECTING':
                statusEl.className = 'status scanning';
                statusEl.textContent = '正在连接WiFi...';
                break;
            case 'SUCCESS':
                statusEl.className = 'status success';
                statusEl.textContent = '连接成功！';
                break;
            case 'FAILED':
                statusEl.className = 'status error';
                statusEl.textContent = '连接失败，请重试';
                break;
        }
    } catch (e) {
        // 忽略错误
    }
}

// 每2秒轮询一次
setInterval(updateStatus, 2000);
```

**预期收益**: 用户体验更好

---

## 📊 优化优先级总结

| 优先级 | 数量 | 预计工作量 | 建议完成时间 |
|--------|------|-----------|-------------|
| 🔴 P0 | 3项 | 2-3小时 | 立即 |
| 🟠 P1 | 3项 | 4-6小时 | 本周内 |
| 🟡 P2 | 6项 | 3-4小时 | 本周内 |
| 🟢 P3 | 4项 | 2-3小时 | 下周 |

**总计**: 16项优化，预计11-16小时

---

## ✅ 验证清单

每个优化项完成后，需要验证：

- [ ] 代码编译通过（无warning）
- [ ] 烧录到开发板
- [ ] 功能测试通过
- [ ] 内存检查（无泄漏）
- [ ] 日志输出正常
- [ ] 异常场景测试

---

## 📝 备注

1. **ESP-IDF版本**: 确保使用V6.0.0，某些API在高版本可能有变化
2. **开发板测试**: 建议先在ESP32-S3开发板上验证配网功能
3. **Git提交**: 每个优化项单独提交，便于回滚
4. **分支管理**: 创建 `optimization` 分支，合并到 `main` 前需要Code Review
5. **质量检查**: 每个任务完成后自动执行ESP32测试工程师智能体检查（配置见 `.agents/ESP32_Quality_Engineer.md`）

---

**文档版本**: v1.1  
**最后更新**: 2026-04-11  
**维护人**: AI Assistant
