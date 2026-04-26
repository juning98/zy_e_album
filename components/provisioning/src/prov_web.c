/**
 * @file prov_web.c
 * @brief WiFi 配网组件实现
 *
 * 本模块实现 WiFi 配网功能，包括：
 *   - AP 模式：设备开启热点，用户连接后访问配网页面
 *   - Web 服务器：提供配网页面和 API 接口
 *   - STA 连接：使用用户配置连接目标 WiFi
 *   - NVS 存储：持久化 WiFi 配置
 *   - 状态回调：通知外部配网状态变化
 *
 * 配网流程：
 *   1. 设备启动 AP 模式（SSID: ESP32_ALBUM_CONFIG）
 *   2. 用户连接 AP，访问 http://192.168.4.1
 *   3. 用户选择 WiFi 并输入密码
 *   4. 设备切换到 STA 模式连接目标 WiFi
 *   5. 连接成功后通知外部应用
 *
 * @see prov.h 公共接口
 * @see prov_impl.h 内部接口
 */

#include "prov.h"
#include "prov_impl.h"

#include <string.h>
#include <stdlib.h>

#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <cJSON.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

static const char *TAG = "prov";

/* ==================== 事件组位定义 ==================== */

/** WiFi 连接成功事件位 */
#define PROV_EVENT_GROUP_BIT_CONNECTED (1 << 0)

/** WiFi 断开连接事件位 */
#define PROV_EVENT_GROUP_BIT_DISCONNECTED (1 << 1)

/* ==================== 任务配置 ==================== */

/** Web 服务器任务栈大小 */
#define PROV_WEB_SERVER_STACK_SIZE 8192

/** WiFi 连接任务栈大小 */
#define PROV_CONNECT_TASK_STACK_SIZE 8192

/** WiFi 连接任务优先级 */
#define PROV_CONNECT_TASK_PRIORITY 5

/** WiFi 连接任务绑定核心 */
#define PROV_CONNECT_TASK_CORE 0

/** 配网轮询间隔（毫秒） */
#define PROV_POLL_INTERVAL_MS 100

/** WiFi 连接超时时间（毫秒） */
#define PROV_WIFI_CONNECT_TIMEOUT_MS 10000

/**
 * @brief WiFi 重试状态枚举
 */
typedef enum {
    PROV_WIFI_RETRY_STATE_IDLE = 0,      /**< 空闲 */
    PROV_WIFI_RETRY_STATE_CONNECTING,    /**< 连接中 */
    PROV_WIFI_RETRY_STATE_DONE,          /**< 已完成 */
} prov_wifi_retry_state_t;

/**
 * @brief 配网上下文结构体
 *
 * 保存配网过程中的所有状态信息。
 */
typedef struct prov_ctx_t {
    prov_state_t state;                  /**< 当前状态 */
    prov_state_callback_t state_cb;      /**< 状态变化回调 */
    void *user_data;                     /**< 用户数据 */
    EventGroupHandle_t event_group;      /**< 事件组 */
    httpd_handle_t http_server;          /**< Web 服务器句柄 */
    esp_netif_t *ap_netif;               /**< AP 网络接口 */
    esp_netif_t *sta_netif;              /**< STA 网络接口 */
    char ssid[32];                       /**< WiFi SSID */
    char password[64];                   /**< WiFi 密码 */
    bool config_received;                /**< 是否收到配置 */
    bool has_nvs_config;                 /**< NVS 中是否有配置 */
    int retry_count;                     /**< 重试次数 */
    int retry_interval;                  /**< 重试间隔 */
    prov_wifi_retry_state_t retry_state; /**< 重试状态 */
    bool auto_reconnect_enabled;         /**< 是否启用自动重连 */
    TaskHandle_t reconnect_task_handle;  /**< 重连任务句柄 */
} prov_ctx_t;


static prov_ctx_t *s_prov_ctx = NULL;

static esp_event_handler_instance_t s_instance_wifi_event;
static esp_event_handler_instance_t s_instance_ip_event;
static bool s_wifi_inited = false;

static void prov_connect_task(void *pvParameters);
static void prov_auto_reconnect_task(void *pvParameters);
static esp_err_t ensure_event_loop(void);

static const char s_html_page[] = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>ESP32相册 - WiFi配网</title>
    <style>
        * { box-sizing: border-box; margin: 0; padding: 0; }
        body { font-family: -apple-system, sans-serif; background: linear-gradient(135deg, #667eea, #764ba2); min-height: 100vh; display: flex; justify-content: center; align-items: center; padding: 20px; }
        .container { background: white; border-radius: 16px; box-shadow: 0 20px 60px rgba(0,0,0,0.3); padding: 40px; width: 100%; max-width: 400px; }
        h1 { text-align: center; color: #333; margin-bottom: 30px; font-size: 24px; }
        .status { text-align: center; padding: 15px; border-radius: 8px; margin-bottom: 20px; font-weight: 500; }
        .status.success { background: #d4edda; color: #155724; }
        .status.error { background: #f8d7da; color: #721c24; }
        .status.scanning { background: #fff3cd; color: #856404; }
        .form-group { margin-bottom: 20px; }
        label { display: block; margin-bottom: 8px; color: #555; font-weight: 500; }
        select, input { width: 100%; padding: 12px 16px; border: 2px solid #e0e0e0; border-radius: 8px; font-size: 16px; }
        input:focus, select:focus { outline: none; border-color: #667eea; }
        button { width: 100%; padding: 14px; background: linear-gradient(135deg, #667eea, #764ba2); color: white; border: none; border-radius: 8px; font-size: 16px; font-weight: 600; cursor: pointer; margin-top: 10px; }
        button:hover { transform: translateY(-2px); box-shadow: 0 5px 20px rgba(102,126,234,0.4); }
        button:disabled { opacity: 0.6; cursor: not-allowed; }
        .info { text-align: center; margin-top: 20px; color: #888; font-size: 14px; }
    </style>
</head>
<body>
    <div class="container">
        <h1>WiFi配网</h1>
        <div id="status" class="status scanning">正在扫描网络...</div>
        <form id="configForm">
            <div class="form-group">
                <label for="ssid">选择WiFi</label>
                <select id="ssid" required><option value="">-- 选择网络 --</option></select>
            </div>
            <div class="form-group">
                <label for="password">密码</label>
                <input type="password" id="password" placeholder="请输入WiFi密码" minlength="1">
            </div>
            <button type="submit" id="submitBtn">连接</button>
            <button type="button" onclick="scanNetworks()">刷新网络</button>
        </form>
        <div class="info">ESP32相册</div>
    </div>
    <script>
        let networks = [];
        async function scanNetworks() {
            const statusEl = document.getElementById('status');
            statusEl.className = 'status scanning';
            statusEl.textContent = '正在扫描...';
            try {
                const resp = await fetch('/api/scan');
                const data = await resp.json();
                networks = data.networks || [];
                updateNetworkList();
            } catch (e) {
                statusEl.className = 'status error';
                statusEl.textContent = '扫描失败';
            }
        }
        function updateNetworkList() {
            const select = document.getElementById('ssid');
            const statusEl = document.getElementById('status');
            select.innerHTML = '<option value="">-- 选择网络 --</option>';
            networks.forEach(net => {
                const opt = document.createElement('option');
                opt.value = net.ssid;
                opt.textContent = net.ssid + (net.rssi ? ' (' + net.rssi + ' dBm)' : '');
                select.appendChild(opt);
            });
            statusEl.className = 'status';
            statusEl.textContent = '找到 ' + networks.length + ' 个网络';
        }
        document.getElementById('configForm').addEventListener('submit', async function(e) {
            e.preventDefault();
            const btn = document.getElementById('submitBtn');
            btn.disabled = true;
            const statusEl = document.getElementById('status');
            statusEl.className = 'status scanning';
            statusEl.textContent = '正在连接WiFi...';
            const ssid = document.getElementById('ssid').value;
            const password = document.getElementById('password').value;
            try {
                const resp = await fetch('/api/config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ ssid: ssid, password: password }) });
                const data = await resp.json();
                if (data.success) {
                    statusEl.className = 'status success';
                    statusEl.textContent = '配网成功!';
                    btn.textContent = '成功!';
                } else { throw new Error(data.error || '配网失败'); }
            } catch (e) {
                statusEl.className = 'status error';
                statusEl.textContent = '错误: ' + e.message;
                btn.disabled = false;
            }
        });
        scanNetworks();
    </script>
</body>
</html>
)rawliteral";

/**
 * @brief 设置配网状态并通知回调
 *
 * @param ctx 配网上下文
 * @param state 新状态
 *
 * 更新ctx->state，如果有注册回调则触发。
 * 用于状态转换时通知外部代码。
 */
static void prov_set_state(prov_ctx_t *ctx, prov_state_t state)
{
    if (ctx == NULL) return;
    ctx->state = state;
    if (ctx->state_cb) {
        ctx->state_cb(state, ctx->user_data);
    }
}

/**
 * @brief 发送JSON响应给HTTP客户端
 *
 * @param req HTTP请求句柄
 * @param json_str JSON字符串
 *
 * @return ESP_OK成功, ESP_FAIL失败
 */
static esp_err_t send_json(httpd_req_t *req, const char *json_str)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json_str, strlen(json_str));
}

/**
 * @brief 提供根页面，包含HTML配置表单
 *
 * @param req HTTP请求句柄
 *
 * @return ESP_OK
 */
static esp_err_t root_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, s_html_page, strlen(s_html_page));
    return ESP_OK;
}

/**
 * @brief 处理WiFi扫描请求
 *
 * @param req HTTP请求句柄
 *
 * 扫描可用AP并返回JSON列表。阻塞模式。
 */
static esp_err_t scan_handler(httpd_req_t *req)
{
    wifi_ap_record_t *ap_records = malloc(sizeof(wifi_ap_record_t) * 20);
    if (ap_records == NULL) {
        return send_json(req, "{\"networks\":[],\"error\":\"memory\"}");
    }

    uint16_t ap_num = 20;
    wifi_scan_config_t scan_config = {
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE
    };

    esp_wifi_set_mode(WIFI_MODE_APSTA);
    vTaskDelay(pdMS_TO_TICKS(PROV_POLL_INTERVAL_MS));

    esp_err_t err = esp_wifi_scan_start(&scan_config, true);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Scan failed: %s", esp_err_to_name(err));
        free(ap_records);
        return send_json(req, "{\"networks\":[],\"error\":\"scan_failed\"}");
    }

    esp_wifi_scan_get_ap_records(&ap_num, ap_records);

    char *json_buf = malloc(8192);
    if (json_buf == NULL) {
        ESP_LOGE(TAG, "Failed to allocate JSON buffer");
        free(ap_records);
        return send_json(req, "{\"networks\":[],\"error\":\"memory\"}");
    }

    int offset = 0;
    offset = snprintf(json_buf, 8192, "{\"networks\":[");
    for (int i = 0; i < ap_num && offset < 8000; i++) {
        if (i > 0) offset += snprintf(json_buf + offset, 8192 - offset, ",");
        offset += snprintf(json_buf + offset, 8192 - offset,
                         "{\"ssid\":\"%s\",\"rssi\":%d}",
                         (char *)ap_records[i].ssid, (int)ap_records[i].rssi);
    }
    offset += snprintf(json_buf + offset, 8192 - offset, "]}");

    esp_wifi_set_mode(WIFI_MODE_AP);

    free(ap_records);
    esp_err_t ret = send_json(req, json_buf);
    free(json_buf);
    return ret;
}

/**
 * @brief 处理WiFi配置提交
 *
 * @param req HTTP请求句柄 (POST，JSON body)
 *
 * 使用cJSON解析JSON中的ssid/password，存入上下文，
 * 然后通过prov_handle_config_received()触发连接流程。
 */
static esp_err_t config_handler(httpd_req_t *req)
{
    char buf[512];
    prov_ctx_t *ctx = (prov_ctx_t *)req->user_ctx;
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) return send_json(req, "{\"success\":false}"), ESP_FAIL;
    buf[ret] = '\0';

    ESP_LOGI(TAG, "config_handler received (%d bytes)", ret);

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        ESP_LOGE(TAG, "JSON parse failed");
        return send_json(req, "{\"success\":false,\"error\":\"invalid_json\"}"), ESP_FAIL;
    }

    cJSON *ssid_item = cJSON_GetObjectItem(root, "ssid");
    cJSON *pass_item = cJSON_GetObjectItem(root, "password");

    if (!ssid_item || !cJSON_IsString(ssid_item) || strlen(ssid_item->valuestring) == 0) {
        ESP_LOGE(TAG, "SSID is required");
        cJSON_Delete(root);
        return send_json(req, "{\"success\":false,\"error\":\"ssid required\"}"), ESP_FAIL;
    }

    strncpy(ctx->ssid, ssid_item->valuestring, sizeof(ctx->ssid) - 1);
    ctx->ssid[sizeof(ctx->ssid) - 1] = '\0';

    if (pass_item && cJSON_IsString(pass_item)) {
        strncpy(ctx->password, pass_item->valuestring, sizeof(ctx->password) - 1);
        ctx->password[sizeof(ctx->password) - 1] = '\0';
    } else {
        ctx->password[0] = '\0';
    }

    cJSON_Delete(root);

    ctx->config_received = true;
    ctx->has_nvs_config = true;

    prov_set_state(ctx, PROV_STATE_CONFIG_RECEIVED);

    ESP_LOGI(TAG, "Config received - SSID: %s, Password: **** (len:%d)",
             ctx->ssid, (int)strlen(ctx->password));

    xTaskCreatePinnedToCore(prov_connect_task, "prov_connect",
                            PROV_CONNECT_TASK_STACK_SIZE, ctx,
                            PROV_CONNECT_TASK_PRIORITY, NULL, PROV_CONNECT_TASK_CORE);

    return send_json(req, "{\"success\":true}");
}

/**
 * @brief 返回当前配网状态
 *
 * @param req HTTP请求句柄
 *
 * @return JSON包含"state"字段
 */
static esp_err_t status_handler(httpd_req_t *req)
{
    prov_ctx_t *ctx = (prov_ctx_t *)req->user_ctx;
    char json[128];
    snprintf(json, sizeof(json), "{\"state\":\"%s\"}", prov_state_to_string(ctx->state));
    return send_json(req, json);
}

/**
 * @brief 清除存储的WiFi配置
 *
 * @param req HTTP请求句柄
 *
 * 清除NVS中的配置并重置上下文标志。
 * 用于用户希望重新配置的场景。
 */
static esp_err_t clear_handler(httpd_req_t *req)
{
    prov_ctx_t *ctx = (prov_ctx_t *)req->user_ctx;
    prov_nvs_clear_wifi_config();
    ctx->has_nvs_config = false;
    ctx->config_received = false;
    prov_set_state(ctx, PROV_STATE_IDLE);
    return send_json(req, "{\"success\":true}");
}

/**
 * @brief 启动嵌入式HTTP服务器
 *
 * @param ctx 配网上下文
 *
 * @return HTTP服务器句柄，失败返回NULL
 *
 * 注册处理器：/, /api/scan, /api/config, /api/status, /api/clear
 */
static httpd_handle_t start_web_server(prov_ctx_t *ctx)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = CONFIG_EA_PROV_WEB_PORT;
    config.max_uri_handlers = 8;
    config.stack_size = PROV_WEB_SERVER_STACK_SIZE;

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return NULL;
    }

    httpd_register_uri_handler(server, &(httpd_uri_t){ .uri = "/", .method = HTTP_GET, .handler = root_handler, .user_ctx = ctx });
    httpd_register_uri_handler(server, &(httpd_uri_t){ .uri = "/api/scan", .method = HTTP_GET, .handler = scan_handler, .user_ctx = ctx });
    httpd_register_uri_handler(server, &(httpd_uri_t){ .uri = "/api/config", .method = HTTP_POST, .handler = config_handler, .user_ctx = ctx });
    httpd_register_uri_handler(server, &(httpd_uri_t){ .uri = "/api/status", .method = HTTP_GET, .handler = status_handler, .user_ctx = ctx });
    httpd_register_uri_handler(server, &(httpd_uri_t){ .uri = "/api/clear", .method = HTTP_POST, .handler = clear_handler, .user_ctx = ctx });

    ESP_LOGI(TAG, "Web server started on port %d", CONFIG_EA_PROV_WEB_PORT);
    return server;
}

/**
 * @brief 停止嵌入式HTTP服务器
 *
 * @param server HTTP服务器句柄
 */
static void stop_web_server(httpd_handle_t server);

/**
 * @brief 安全启动Web服务器（带重试）
 *
 * @param ctx 配网上下文
 *
 * @return 成功返回true，失败返回false
 */
static bool prov_start_web_server_safe(prov_ctx_t *ctx)
{
    if (ctx == NULL) {
        return false;
    }

    if (ctx->http_server != NULL) {
        ESP_LOGW(TAG, "HTTP server already exists, restarting...");
        stop_web_server(ctx->http_server);
        ctx->http_server = NULL;
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    for (int i = 0; i < 3; i++) {
        ctx->http_server = start_web_server(ctx);
        if (ctx->http_server != NULL) {
            return true;
        }

        ESP_LOGW(TAG, "Start web server failed, retry %d/3", i + 1);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    return false;
}

static void stop_web_server(httpd_handle_t server)
{
    if (server) {
        httpd_stop(server);
    }
}

/**
 * @brief 确保WiFi仅初始化一次
 *
 * @return ESP_OK成功，ESP_FAIL失败
 *
 * 使用静态标志确保esp_wifi_init只被调用一次。
 * 避免多次deinit/init导致的状态不一致。
 */
static esp_err_t ensure_wifi_inited(void)
{
    if (!s_wifi_inited) {
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        esp_err_t err = esp_wifi_init(&cfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "WiFi init failed: %s", esp_err_to_name(err));
            return err;
        }
        s_wifi_inited = true;
        ESP_LOGI(TAG, "WiFi initialized");
    }
    return ESP_OK;
}

/**
 * @brief WiFi事件处理器，用于STA连接事件
 *
 * @param arg 用户数据（未使用）
 * @param event_base 事件基类（WIFI_EVENT或IP_EVENT）
 * @param event_id 事件ID
 * @param event_data 事件数据
 *
 * 捕获事件：
 * - WIFI_EVENT_STA_DISCONNECTED: 设置DISCONNECTED标志
 * - IP_EVENT_STA_GOT_IP: 设置CONNECTED标志
 *
 * 仅在活动连接尝试期间生效（retry_state == PROV_WIFI_RETRY_STATE_CONNECTING）。
 */
static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    prov_ctx_t *ctx = s_prov_ctx;

    ESP_LOGI(TAG, "WiFi event: base=%s, id=%d", event_base, (int)event_id);

    if (ctx == NULL) return;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *disconn = (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGW(TAG, "WiFi disconnected, reason: %d", disconn->reason);
        
        if (ctx->retry_state == PROV_WIFI_RETRY_STATE_CONNECTING) {
            xEventGroupSetBits(ctx->event_group, PROV_EVENT_GROUP_BIT_DISCONNECTED);
        } else if (ctx->auto_reconnect_enabled) {
            ESP_LOGI(TAG, "WiFi disconnected, starting auto-reconnect...");
            if (ctx->reconnect_task_handle == NULL) {
                xTaskCreatePinnedToCore(
                    prov_auto_reconnect_task,
                    "wifi_reconnect",
                    4096,
                    ctx,
                    5,
                    &ctx->reconnect_task_handle,
                    0
                );
            }
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        if (ctx->retry_state == PROV_WIFI_RETRY_STATE_CONNECTING) {
            xEventGroupSetBits(ctx->event_group, PROV_EVENT_GROUP_BIT_CONNECTED);
        } else if (ctx->state == PROV_STATE_SUCCESS) {
            ESP_LOGI(TAG, "WiFi reconnected successfully!");
            if (ctx->reconnect_task_handle != NULL) {
                vTaskDelete(ctx->reconnect_task_handle);
                ctx->reconnect_task_handle = NULL;
            }
        }
    }
}

/**
 * @brief 连接重试之间的指数退避延迟
 *
 * @param retry_count 当前重试次数（从0开始）
 *
 * 延迟序列：1s -> 2s -> 4s
 */
static void wifi_retry_delay(int retry_count)
{
    int delay_ms;
    switch (retry_count) {
        case 0: delay_ms = 1000; break;
        case 1: delay_ms = 2000; break;
        case 2: delay_ms = 4000; break;
        default: delay_ms = 1000; break;
    }
    ESP_LOGI(TAG, "WiFi retry delay: %d ms", delay_ms);
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
}

/**
 * @brief 尝试单次WiFi STA连接
 *
 * @param ctx 配网上下文
 * @param first_init 是否首次初始化（首次创建netif和注册事件处理器）
 *
 * @return EA_OK成功, EA_ERR_PROV_WIFI失败
 *
 * 确保WiFi初始化只执行一次，注册事件处理器，设置STA配置，
 * 等待CONNECTED或DISCONNECTED事件（10秒超时）。
 *
 * @note 如果first_init=true且ctx->sta_netif已存在，会先销毁再创建。
 *       这用于处理设备启动后通过NVS旧配置连接成功，再次配网时重新创建netif的场景。
 *       避免esp_netif_create_default_wifi_sta()因重复创建而崩溃。
 */
static ea_err_t wifi_connect_sta(prov_ctx_t *ctx, bool first_init)
{
    if (ctx == NULL || strlen(ctx->ssid) == 0) {
        ESP_LOGE(TAG, "wifi_connect_sta: invalid params");
        return EA_ERR_INVALID;
    }

    ESP_LOGI(TAG, "wifi_connect_sta: connecting to SSID=%s, first_init=%d", ctx->ssid, first_init);

    ensure_event_loop();

    if (first_init) {
        /**
         * 处理已存在STA netif的情况
         * 场景：设备启动时使用NVS中的旧配置连接了WiFi（sta_netif已创建），
         *       用户长按按钮重新配网时，esp_netif_create_default_wifi_sta会因
         *       重复key而失败。因此需要先检查是否存在全局STA netif，
         *       存在则直接获取，不重复创建
         */
        esp_netif_t *existing_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (existing_netif != NULL) {
            ESP_LOGW(TAG, "STA netif already exists, using existing one");
            ctx->sta_netif = existing_netif;
        } else {
            esp_err_t err = ensure_wifi_inited();
            if (err != ESP_OK) {
                return EA_ERR_GENERIC;
            }

            ctx->sta_netif = esp_netif_create_default_wifi_sta();
            if (ctx->sta_netif == NULL) {
                ESP_LOGE(TAG, "esp_netif_create_default_wifi_sta failed");
                return EA_ERR_GENERIC;
            }
        }

        esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                            &wifi_event_handler, NULL, &s_instance_wifi_event);
        esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                            &wifi_event_handler, NULL, &s_instance_ip_event);
    }

    esp_wifi_set_mode(WIFI_MODE_STA);

    wifi_config_t sta_cfg = {
        .sta = {
            .threshold.authmode = WIFI_AUTH_WPA_WPA2_PSK,
            .pmf_cfg.capable = true,
            .pmf_cfg.required = false,
        },
    };
    strncpy((char *)sta_cfg.sta.ssid, ctx->ssid, sizeof(sta_cfg.sta.ssid));
    strncpy((char *)sta_cfg.sta.password, ctx->password, sizeof(sta_cfg.sta.password));

    esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);

    wifi_country_t country = {
        .cc = "CN",
        .schan = 1,
        .nchan = 13,
        .policy = WIFI_COUNTRY_POLICY_AUTO,
    };
    esp_wifi_set_country(&country);

    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start failed: %s", esp_err_to_name(err));
        return EA_ERR_GENERIC;
    }

    ESP_LOGI(TAG, "WiFi start success, initiating connection...");

    err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
    }

    ctx->retry_state = PROV_WIFI_RETRY_STATE_CONNECTING;

    EventBits_t bits = xEventGroupWaitBits(
        ctx->event_group,
        PROV_EVENT_GROUP_BIT_CONNECTED | PROV_EVENT_GROUP_BIT_DISCONNECTED,
        pdFALSE,
        pdFALSE,
        pdMS_TO_TICKS(PROV_WIFI_CONNECT_TIMEOUT_MS)
    );

    ctx->retry_state = PROV_WIFI_RETRY_STATE_DONE;

    if (bits & PROV_EVENT_GROUP_BIT_CONNECTED) {
        ESP_LOGI(TAG, "WiFi connected to: %s", ctx->ssid);
        ctx->auto_reconnect_enabled = true;
        return EA_OK;
    }

    ESP_LOGW(TAG, "WiFi connection failed");
    return EA_ERR_PROV_WIFI;
}

/**
 * @brief 使用指数退避重试连接WiFi
 *
 * @param ctx 配网上下文
 *
 * @return EA_OK成功, EA_ERR_PROV_WIFI完全失败
 *
 * 最多尝试PROV_WIFI_RETRY_MAX（3次）连接，
 * 每次间隔使用指数退避。设置最终状态为SUCCESS或FAILED。
 * WiFi初始化只在首次时执行，后续重试只进行stop/start。
 */
static ea_err_t prov_start_sta_connection(prov_ctx_t *ctx)
{
    if (ctx == NULL) return EA_ERR_INVALID;

    ctx->sta_netif = NULL;

    for (int retry = 0; retry < PROV_WIFI_RETRY_MAX; retry++) {
        ctx->retry_count = retry;

        prov_set_state(ctx, PROV_STATE_CONNECTING);

        if (retry > 0) {
            wifi_retry_delay(retry - 1);
            esp_wifi_stop();
        }

        ea_err_t err = wifi_connect_sta(ctx, retry == 0);
        if (err == EA_OK) {
            prov_set_state(ctx, PROV_STATE_SUCCESS);
            return EA_OK;
        }

        ESP_LOGW(TAG, "WiFi connection attempt %d failed", retry + 1);

        if (retry < PROV_WIFI_RETRY_MAX - 1) {
            esp_wifi_set_mode(WIFI_MODE_NULL);
            esp_wifi_stop();
        }
    }

    prov_set_state(ctx, PROV_STATE_FAILED);
    return EA_ERR_PROV_WIFI;
}

/**
 * @brief 启动AP模式用于配网
 *
 * @param ctx 配网上下文
 *
 * @return EA_OK成功，错误码失败
 *
 * 创建AP netif，确保WiFi已初始化，使用配置的SSID/password/channel启动AP。
 */
static ea_err_t prov_start_ap_mode(prov_ctx_t *ctx)
{
    if (ctx == NULL) return EA_ERR_INVALID;

    ensure_event_loop();
    esp_err_t netif_err = esp_netif_init();
    if (netif_err != ESP_OK && netif_err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(netif_err));
        return EA_ERR_GENERIC;
    }

    if (ctx->ap_netif == NULL) {
        esp_netif_t *existing_ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
        if (existing_ap != NULL) {
            ESP_LOGW(TAG, "AP netif already exists, using existing one");
            ctx->ap_netif = existing_ap;
        } else {
            ctx->ap_netif = esp_netif_create_default_wifi_ap();
            if (ctx->ap_netif == NULL) {
                ESP_LOGE(TAG, "esp_netif_create_default_wifi_ap failed");
                return EA_ERR_GENERIC;
            }
        }
    }

    esp_err_t err = ensure_wifi_inited();
    if (err != ESP_OK) {
        return EA_ERR_GENERIC;
    }

    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = CONFIG_EA_PROV_AP_SSID,
            .ssid_len = (uint8_t)strlen(CONFIG_EA_PROV_AP_SSID),
            .password = CONFIG_EA_PROV_AP_PASSWORD,
            .channel = CONFIG_EA_PROV_AP_CHANNEL,
            .max_connection = 4,
            .authmode = WIFI_AUTH_WPA_WPA2_PSK,
        },
    };

    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    esp_wifi_start();

    ESP_LOGI(TAG, "AP started: %s", CONFIG_EA_PROV_AP_SSID);
    return EA_OK;
}

/**
 * @brief STA连接失败后回退到AP模式
 *
 * @param ctx 配网上下文
 *
 * 停止STA，销毁STA netif，注销事件处理器，
 * 然后启动AP模式和Web服务器。状态变为WAITING。
 */
static void prov_recover_to_ap(prov_ctx_t *ctx)
{
    if (ctx == NULL) return;

    ESP_LOGI(TAG, "Recovering to AP mode");

    esp_wifi_stop();

    if (ctx->sta_netif) {
        esp_netif_dhcpc_stop(ctx->sta_netif);
        esp_netif_destroy(ctx->sta_netif);
        ctx->sta_netif = NULL;
    }

    esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_instance_wifi_event);
    esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_instance_ip_event);

    if (prov_start_ap_mode(ctx) == EA_OK) {
        if (prov_start_web_server_safe(ctx)) {
            prov_set_state(ctx, PROV_STATE_WAITING);
        } else {
            prov_set_state(ctx, PROV_STATE_FAILED);
        }
    } else {
        prov_set_state(ctx, PROV_STATE_FAILED);
    }
}

/**
 * @brief 处理新收到的WiFi配置
 *
 * @param ctx 配网上下文
 *
 * 异步任务处理WiFi配置和连接。
 * 在独立任务中执行，停止AP/Web服务器，保存配置到NVS，然后尝试STA连接。
 * STA连接失败时回退到AP模式。
 */
static void prov_connect_task(void *pvParameters)
{
    prov_ctx_t *ctx = (prov_ctx_t *)pvParameters;
    if (ctx == NULL) {
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "prov_connect_task: ssid=%s, password=%s", ctx->ssid, ctx->password);

    if (ctx->http_server) {
        ESP_LOGI(TAG, "Stopping HTTP server...");
        stop_web_server(ctx->http_server);
        ctx->http_server = NULL;
    }

    ESP_LOGI(TAG, "Switching to STA-only mode...");
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_stop();

    if (ctx->ap_netif) {
        ESP_LOGI(TAG, "Destroying AP netif...");
        esp_netif_destroy(ctx->ap_netif);
        ctx->ap_netif = NULL;
    }

    ESP_LOGI(TAG, "Saving config to NVS...");
    if (prov_nvs_save_wifi_config(ctx->ssid, ctx->password) != EA_OK) {
        ESP_LOGE(TAG, "Failed to save WiFi config to NVS");
    }

    ESP_LOGI(TAG, "Starting STA connection...");
    if (prov_start_sta_connection(ctx) != EA_OK) {
        ESP_LOGW(TAG, "STA connection failed, falling back to AP mode");
        prov_recover_to_ap(ctx);
    }

    vTaskDelete(NULL);
}

/**
 * @brief WiFi自动重连任务
 *
 * @param pvParameters 配网上下文
 *
 * 尝试无限次重连WiFi，直到成功
 */
static void prov_auto_reconnect_task(void *pvParameters)
{
    prov_ctx_t *ctx = (prov_ctx_t *)pvParameters;
    if (ctx == NULL) {
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Auto-reconnect task started");

    int reconnect_attempt = 0;
    
    while (1) {
        reconnect_attempt++;
        ESP_LOGI(TAG, "Auto-reconnect attempt %d...", reconnect_attempt);

        // 指数退避延迟
        int delay_ms;
        switch (reconnect_attempt % 4) {
            case 1: delay_ms = 2000; break;
            case 2: delay_ms = 4000; break;
            case 3: delay_ms = 8000; break;
            default: delay_ms = 16000; break;
        }
        ESP_LOGI(TAG, "Waiting %d ms before reconnect...", delay_ms);
        vTaskDelay(pdMS_TO_TICKS(delay_ms));

        // 尝试重新连接
        esp_err_t err = esp_wifi_connect();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Reconnect initiated, waiting for connection...");
        } else {
            ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
            // 如果连接调用失败，可能需要先停止再启动WiFi
            esp_wifi_stop();
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_wifi_start();
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_wifi_connect();
        }
    }
}

/**
 * @brief 根据NVS状态处理配网启动
 *
 * @param ctx 配网上下文
 *
 * 决策树：
 * 1. NVS有配置 -> 加载并尝试STA连接
 *    - STA成功: state = SUCCESS
 *    - STA失败: 回退到AP模式 (state = WAITING)
 * 2. NVS为空 -> 启动AP模式 (state = WAITING)
 */
static void prov_handle_start(prov_ctx_t *ctx)
{
    if (ctx == NULL) return;

    prov_set_state(ctx, PROV_STATE_STARTING);

    if (ctx->has_nvs_config) {
        if (prov_nvs_load_wifi_config(ctx->ssid, sizeof(ctx->ssid), ctx->password, sizeof(ctx->password)) == EA_OK) {
            ESP_LOGI(TAG, "Loaded WiFi config from NVS: %s", ctx->ssid);
            ctx->config_received = true;

            if (prov_start_sta_connection(ctx) != EA_OK) {
                ESP_LOGW(TAG, "NVS WiFi connection failed, falling back to AP mode");
                if (prov_start_ap_mode(ctx) == EA_OK) {
                    if (prov_start_web_server_safe(ctx)) {
                        prov_set_state(ctx, PROV_STATE_WAITING);
                    } else {
                        prov_set_state(ctx, PROV_STATE_FAILED);
                    }
                }
            }
        } else {
            ESP_LOGW(TAG, "Failed to load WiFi config from NVS");
            ctx->has_nvs_config = false;
            if (prov_start_ap_mode(ctx) == EA_OK) {
                if (prov_start_web_server_safe(ctx)) {
                    prov_set_state(ctx, PROV_STATE_WAITING);
                } else {
                    prov_set_state(ctx, PROV_STATE_FAILED);
                }
            }
        }
    } else {
        if (prov_start_ap_mode(ctx) == EA_OK) {
            if (prov_start_web_server_safe(ctx)) {
                prov_set_state(ctx, PROV_STATE_WAITING);
            } else {
                prov_set_state(ctx, PROV_STATE_FAILED);
            }
        }
    }
}

/**
 * @brief 初始化配网上下文
 *
 * @return 配网上下文指针，失败返回NULL
 *
 * 分配上下文内存，初始化事件组，检查NVS是否有WiFi配置。
 */
prov_ctx_t *prov_init(void)
{
    static bool s_netif_inited = false;
    if (!s_netif_inited) {
        ESP_ERROR_CHECK(esp_netif_init());
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        s_netif_inited = true;
    }

    prov_ctx_t *ctx = calloc(1, sizeof(prov_ctx_t));
    if (ctx == NULL) return NULL;

    ctx->state = PROV_STATE_IDLE;
    ctx->event_group = xEventGroupCreate();
    ctx->http_server = NULL;
    ctx->ap_netif = NULL;
    ctx->sta_netif = NULL;
    ctx->retry_state = PROV_WIFI_RETRY_STATE_IDLE;
    ctx->auto_reconnect_enabled = false;
    ctx->reconnect_task_handle = NULL;

    ctx->has_nvs_config = prov_nvs_has_wifi_config();
    ESP_LOGI(TAG, "NVS has WiFi config: %s", ctx->has_nvs_config ? "yes" : "no");

    s_prov_ctx = ctx;
    return ctx;
}

static esp_err_t ensure_event_loop(void)
{
    static bool s_event_loop_created = false;
    if (!s_event_loop_created) {
        esp_err_t err = esp_event_loop_create_default();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "esp_event_loop_create_default failed: %s", esp_err_to_name(err));
            return err;
        }
        if (err == ESP_OK) {
            s_event_loop_created = true;
        }
    }
    return ESP_OK;
}

/**
 * @brief 反初始化配网上下文
 *
 * @param ctx 配网上下文
 *
 * 停止配网，删除事件组，释放内存。
 */
void prov_deinit(prov_ctx_t *ctx)
{
    if (ctx == NULL) return;

    prov_stop(ctx);

    if (ctx->event_group) {
        vEventGroupDelete(ctx->event_group);
    }

    s_prov_ctx = NULL;
    free(ctx);
}

/**
 * @brief 启动配网流程
 *
 * @param ctx 配网上下文
 *
 * @return EA_OK成功，EA_ERR_INVALID参数无效
 *
 * 根据NVS配置状态决定启动AP模式还是直接连接STA。
 */
ea_err_t prov_start(prov_ctx_t *ctx)
{
    if (ctx == NULL) return EA_ERR_INVALID;

    /**
     * 避免重复启动配网导致 AP netif 重复创建。
     * 若已处于配网等待态且 AP/Web 已就绪，直接返回成功。
     */
    if (ctx->state == PROV_STATE_WAITING && ctx->ap_netif != NULL && ctx->http_server != NULL) {
        ESP_LOGI(TAG, "Provisioning already running, skip restart");
        return EA_OK;
    }

    prov_handle_start(ctx);
    return EA_OK;
}

/**
 * @brief 停止配网，释放资源
 *
 * @param ctx 配网上下文
 *
 * 停止Web服务器、WiFi，销毁netif，重置状态。
 * 注意：WiFi保持初始化状态（s_wifi_inited标志不变），
 * 因为WiFi可能在业务代码中继续使用。
 */
void prov_stop(prov_ctx_t *ctx)
{
    if (ctx == NULL) return;

    if (ctx->reconnect_task_handle != NULL) {
        vTaskDelete(ctx->reconnect_task_handle);
        ctx->reconnect_task_handle = NULL;
    }
    ctx->auto_reconnect_enabled = false;

    if (ctx->http_server) {
        stop_web_server(ctx->http_server);
        ctx->http_server = NULL;
    }

    esp_wifi_stop();

    if (ctx->ap_netif) {
        esp_netif_dhcps_stop(ctx->ap_netif);
        esp_netif_destroy(ctx->ap_netif);
        ctx->ap_netif = NULL;
    }

    if (ctx->sta_netif) {
        esp_netif_destroy(ctx->sta_netif);
        ctx->sta_netif = NULL;
    }

    ctx->state = PROV_STATE_IDLE;
    prov_set_state(ctx, PROV_STATE_IDLE);
}

/**
 * @brief 检查是否有WiFi配置
 *
 * @param ctx 配网上下文
 *
 * @return true有配置，false无配置
 *
 * 检查上下文中的config_received标志或NVS中是否有配置。
 */
bool prov_has_wifi_config(prov_ctx_t *ctx)
{
    if (ctx == NULL) return false;
    if (ctx->config_received) return true;
    return prov_nvs_has_wifi_config();
}

/**
 * @brief 获取WiFi配置
 *
 * @param ctx 配网上下文
 * @param config 输出参数，WiFi配置结构体指针
 *
 * @return EA_OK成功，EA_ERR_INVALID参数无效，EA_ERR_STATE无配置
 *
 * 从上下文或NVS获取SSID和密码。
 */
ea_err_t prov_get_wifi_config(prov_ctx_t *ctx, prov_wifi_config_t *config)
{
    if (ctx == NULL || config == NULL) return EA_ERR_INVALID;
    if (!ctx->config_received && !ctx->has_nvs_config) return EA_ERR_STATE;

    memset(config, 0, sizeof(*config));

    if (ctx->config_received) {
        snprintf(config->ssid, sizeof(config->ssid), "%s", ctx->ssid);
        snprintf(config->password, sizeof(config->password), "%s", ctx->password);
    } else if (ctx->has_nvs_config) {
        return prov_nvs_load_wifi_config(config->ssid, sizeof(config->ssid), config->password, sizeof(config->password));
    }

    return EA_OK;
}

/**
 * @brief 等待收到WiFi配置
 *
 * @param ctx 配网上下文
 * @param timeout_ms 超时时间（毫秒），0表示无限等待
 *
 * @return EA_OK配网完成，EA_ERR_INVALID参数无效，EA_ERR_TIMEOUT超时
 *
 * 轮询等待配网状态变为终态（SUCCESS/FAILED/WAITING）。
 * WAITING表示连接失败后回退到AP模式，等待用户重新配置。
 */
ea_err_t prov_wait_for_config(prov_ctx_t *ctx, uint32_t timeout_ms)
{
    if (ctx == NULL) return EA_ERR_INVALID;

    uint32_t start = xTaskGetTickCount();
    while (ctx->state == PROV_STATE_CONFIG_RECEIVED || ctx->state == PROV_STATE_CONNECTING) {
        if (timeout_ms > 0 && (xTaskGetTickCount() - start) > pdMS_TO_TICKS(timeout_ms)) {
            return EA_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return EA_OK;
}

/**
 * @brief 获取当前配网状态
 *
 * @param ctx 配网上下文
 *
 * @return 当前状态，ctx为NULL时返回PROV_STATE_IDLE
 */
prov_state_t prov_get_state(prov_ctx_t *ctx)
{
    return ctx ? ctx->state : PROV_STATE_IDLE;
}

/**
 * @brief 注册状态变化回调
 *
 * @param ctx 配网上下文
 * @param cb 回调函数
 * @param user_data 用户数据
 *
 * 注册的回调会在状态变化时被调用。
 */
void prov_set_state_callback(prov_ctx_t *ctx, prov_state_callback_t cb, void *user_data)
{
    if (ctx) {
        ctx->state_cb = cb;
        ctx->user_data = user_data;
    }
}

/**
 * @brief 将配网状态转换为字符串
 *
 * @param state 配网状态
 *
 * @return 状态对应的字符串表示
 *
 * 用于日志输出和调试。
 */
const char *prov_state_to_string(prov_state_t state)
{
    switch (state) {
        case PROV_STATE_IDLE: return "IDLE";
        case PROV_STATE_STARTING: return "STARTING";
        case PROV_STATE_WAITING: return "WAITING";
        case PROV_STATE_CONFIG_RECEIVED: return "CONFIG_RECEIVED";
        case PROV_STATE_CONNECTING: return "CONNECTING";
        case PROV_STATE_SUCCESS: return "SUCCESS";
        case PROV_STATE_FAILED: return "FAILED";
        default: return "UNKNOWN";
    }
}

/**
 * @brief 清除存储的WiFi配置
 *
 * @return EA_OK成功，错误码失败
 *
 * 清除NVS中的WiFi配置，重置上下文标志。
 */
ea_err_t prov_clear_config(void)
{
    ea_err_t err = prov_nvs_clear_wifi_config();
    if (s_prov_ctx) {
        s_prov_ctx->has_nvs_config = false;
        s_prov_ctx->config_received = false;
    }
    return err;
}

/**
 * @brief 保存WiFi配置到NVS
 *
 * @param ssid WiFi SSID
 * @param password WiFi密码
 *
 * @return EA_OK成功，EA_ERR_STORAGE_WRITE失败
 */
ea_err_t prov_nvs_save_wifi_config(const char *ssid, const char *password)
{
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(PROV_NVS_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return EA_ERR_STORAGE_WRITE;
    }

    err = nvs_set_str(nvs_handle, PROV_NVS_KEY_SSID, ssid);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_set_str ssid failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_WRITE;
    }

    err = nvs_set_str(nvs_handle, PROV_NVS_KEY_PASS, password);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_set_str password failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_WRITE;
    }

    err = nvs_commit(nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_WRITE;
    }

    nvs_close(nvs_handle);
    ESP_LOGI(TAG, "WiFi config saved to NVS");
    return EA_OK;
}

/**
 * @brief 从NVS加载WiFi配置
 *
 * @param ssid 输出参数，SSID缓冲区
 * @param ssid_len SSID缓冲区长度
 * @param password 输出参数，密码缓冲区
 * @param pass_len 密码缓冲区长度
 *
 * @return EA_OK成功，EA_ERR_STORAGE_READ失败
 */
ea_err_t prov_nvs_load_wifi_config(char *ssid, size_t ssid_len, char *password, size_t pass_len)
{
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(PROV_NVS_NAMESPACE, NVS_READONLY, &nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return EA_ERR_STORAGE_READ;
    }

    size_t required_len = ssid_len;
    err = nvs_get_str(nvs_handle, PROV_NVS_KEY_SSID, ssid, &required_len);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_get_str ssid failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_READ;
    }

    required_len = pass_len;
    err = nvs_get_str(nvs_handle, PROV_NVS_KEY_PASS, password, &required_len);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "nvs_get_str password failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_READ;
    }

    nvs_close(nvs_handle);
    ESP_LOGI(TAG, "WiFi config loaded from NVS: ssid=%s", ssid);
    return EA_OK;
}

/**
 * @brief 清除NVS中的WiFi配置
 *
 * @return EA_OK成功，EA_ERR_STORAGE_WRITE失败
 */
ea_err_t prov_nvs_clear_wifi_config(void)
{
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(PROV_NVS_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return EA_ERR_STORAGE_WRITE;
    }

    err = nvs_erase_key(nvs_handle, PROV_NVS_KEY_SSID);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "nvs_erase_key ssid failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_WRITE;
    }

    err = nvs_erase_key(nvs_handle, PROV_NVS_KEY_PASS);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "nvs_erase_key password failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_WRITE;
    }

    err = nvs_commit(nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
        nvs_close(nvs_handle);
        return EA_ERR_STORAGE_WRITE;
    }

    nvs_close(nvs_handle);
    ESP_LOGI(TAG, "WiFi config cleared from NVS");
    return EA_OK;
}

/**
 * @brief 检查NVS中是否有WiFi配置
 *
 * @return true有配置，false无配置
 */
bool prov_nvs_has_wifi_config(void)
{
    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(PROV_NVS_NAMESPACE, NVS_READONLY, &nvs_handle);
    if (err != ESP_OK) {
        return false;
    }

    size_t required_len = 0;
    err = nvs_get_str(nvs_handle, PROV_NVS_KEY_SSID, NULL, &required_len);
    nvs_close(nvs_handle);

    if (err == ESP_ERR_NVS_NOT_FOUND || required_len == 0) {
        return false;
    }

    return (err == ESP_OK);
}
