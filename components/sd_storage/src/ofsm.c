/**
 * @file ofsm.c
 * @brief 离线状态机核心引擎实现
 *
 * 本模块实现 TF 卡离线模式的状态机逻辑。
 * 采用事件驱动模型，通过状态转换表定义状态机行为。
 */

#include "ofsm.h"
#include "ea_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/timers.h"

#include <string.h>

/* ==================== 常量定义 ==================== */

/** 模块日志标签 */
static const char *TAG = "OFSM";

/** 默认事件队列大小 */
#define DEFAULT_EVENT_QUEUE_SIZE 10

/** 默认状态机任务栈大小 */
#define OFSM_TASK_STACK_SIZE 4096

/** 默认状态机任务优先级 */
#define OFSM_TASK_PRIORITY 5

/* ==================== 状态超时配置 ==================== */

/** 初始化状态超时时间（毫秒） */
#define INIT_TIMEOUT_MS 5000

/** 加载状态超时时间（毫秒） */
#define LOADING_TIMEOUT_MS 6000

/** 显示状态超时时间（毫秒） */
#define DISPLAY_TIMEOUT_MS 30000

/** 错误状态超时时间（毫秒） */
#define ERROR_TIMEOUT_MS 5000

/* ==================== 静态变量 ==================== */

/** 状态机是否已初始化 */
static bool s_initialized = false;

/** 状态机是否正在运行 */
static bool s_running = false;

/** 当前状态 */
static ofsm_state_t s_current_state = OFSM_STATE_INIT;

/** 事件队列句柄 */
static QueueHandle_t s_event_queue = NULL;

/** 状态机任务句柄 */
static TaskHandle_t s_task_handle = NULL;

/** 状态超时定时器 */
static TimerHandle_t s_state_timer = NULL;

/** 状态转换回调函数 */
static ofsm_transition_callback_t s_transition_callback = NULL;

/** 回调函数用户数据 */
static void *s_user_data = NULL;

/** 状态机配置 */
static ofsm_config_t s_config = {0};

/* ==================== 状态配置数组 ==================== */

/** 各状态的默认配置 */
static const ofsm_state_config_t s_default_state_configs[] = {
    [OFSM_STATE_INIT] = {
        .timeout_ms = 0,  /* 无超时，由 sd_card_init_poll 内部管理重试 */
        .retry_count = 0,
        .retry_delay_ms = 0,
        .allow_interrupt = false
    },
    [OFSM_STATE_INIT_FAILED] = {
        .timeout_ms = 5000,
        .retry_count = 0,
        .retry_delay_ms = 1000,
        .allow_interrupt = false
    },
    [OFSM_STATE_IDLE] = {
        .timeout_ms = 0,  /* 无超时 */
        .retry_count = 0,
        .retry_delay_ms = 0,
        .allow_interrupt = true
    },
    [OFSM_STATE_LOADING] = {
        .timeout_ms = LOADING_TIMEOUT_MS,
        .retry_count = 3,
        .retry_delay_ms = 500,
        .allow_interrupt = false
    },
    [OFSM_STATE_DISPLAY] = {
        .timeout_ms = DISPLAY_TIMEOUT_MS,
        .retry_count = 0,
        .retry_delay_ms = 0,
        .allow_interrupt = false
    },
    [OFSM_STATE_ERROR] = {
        .timeout_ms = ERROR_TIMEOUT_MS,
        .retry_count = 3,
        .retry_delay_ms = 1000,
        .allow_interrupt = true
    },
    [OFSM_STATE_SHUTDOWN] = {
        .timeout_ms = 0,
        .retry_count = 0,
        .retry_delay_ms = 0,
        .allow_interrupt = false
    }
};

/* ==================== 状态转换表 ==================== */

/**
 * @brief 状态转换结果结构体
 */
typedef struct {
    ofsm_state_t next_state;    /**< 目标状态 */
    bool valid;                  /**< 转换是否有效 */
} transition_result_t;

/**
 * @brief 状态转换表
 *
 * 定义每个状态下接收每个事件后的目标状态。
 * 如果 valid 为 false，则忽略该事件。
 */
static const transition_result_t s_transition_table[OFSM_STATE_SHUTDOWN + 1][OFSM_EVENT_RECOVER + 1] = {
    /* OFSM_STATE_INIT */
    [OFSM_STATE_INIT] = {
        [OFSM_EVENT_TIMER]         = {OFSM_STATE_INIT, true},           /* 轮询继续初始化 */
        [OFSM_EVENT_BUTTON_NEXT]   = {OFSM_STATE_INIT, false},         /* 忽略按钮事件 */
        [OFSM_EVENT_SD_INSERTED]   = {OFSM_STATE_INIT, false},         /* 忽略 SD 卡事件 */
        [OFSM_EVENT_SD_REMOVED]    = {OFSM_STATE_INIT, false},         /* 忽略 SD 卡事件 */
        [OFSM_EVENT_LOAD_COMPLETE] = {OFSM_STATE_LOADING, true},        /* 初始化成功 → 加载 */
        [OFSM_EVENT_LOAD_FAILED]   = {OFSM_STATE_INIT_FAILED, true},   /* 初始化失败 */
        [OFSM_EVENT_DISPLAY_DONE]  = {OFSM_STATE_INIT, false},         /* 忽略显示事件 */
        [OFSM_EVENT_MODE_SWITCH]   = {OFSM_STATE_SHUTDOWN, true},      /* 模式切换 → 关闭 */
        [OFSM_EVENT_RECOVER]       = {OFSM_STATE_INIT, true}           /* 恢复 → 触发初始化 */
    },
    /* OFSM_STATE_INIT_FAILED */
    [OFSM_STATE_INIT_FAILED] = {
        [OFSM_EVENT_TIMER]         = {OFSM_STATE_INIT_FAILED, false},  /* 忽略超时 */
        [OFSM_EVENT_BUTTON_NEXT]   = {OFSM_STATE_INIT, true},          /* 按钮触发重新初始化 */
        [OFSM_EVENT_SD_INSERTED]   = {OFSM_STATE_INIT, true},          /* SD 卡插入触发初始化 */
        [OFSM_EVENT_SD_REMOVED]    = {OFSM_STATE_INIT_FAILED, false},  /* 忽略 SD 卡移除 */
        [OFSM_EVENT_LOAD_COMPLETE] = {OFSM_STATE_INIT_FAILED, false},  /* 忽略加载 */
        [OFSM_EVENT_LOAD_FAILED]   = {OFSM_STATE_INIT_FAILED, false},  /* 忽略加载 */
        [OFSM_EVENT_DISPLAY_DONE]  = {OFSM_STATE_INIT_FAILED, false},  /* 忽略显示 */
        [OFSM_EVENT_MODE_SWITCH]   = {OFSM_STATE_SHUTDOWN, true},      /* 模式切换 → 关闭 */
        [OFSM_EVENT_RECOVER]       = {OFSM_STATE_INIT, true}           /* 恢复 → 重新初始化 */
    },
    /* OFSM_STATE_IDLE */
    [OFSM_STATE_IDLE] = {
        [OFSM_EVENT_TIMER]         = {OFSM_STATE_LOADING, true},       /* 定时器 → 加载 */
        [OFSM_EVENT_BUTTON_NEXT]   = {OFSM_STATE_LOADING, true},       /* 按钮 → 加载 */
        [OFSM_EVENT_SD_INSERTED]   = {OFSM_STATE_IDLE, true},          /* SD 卡插入 */
        [OFSM_EVENT_SD_REMOVED]    = {OFSM_STATE_ERROR, true},         /* SD 卡移除 → 错误 */
        [OFSM_EVENT_LOAD_COMPLETE] = {OFSM_STATE_IDLE, false},         /* 忽略加载完成 */
        [OFSM_EVENT_LOAD_FAILED]   = {OFSM_STATE_IDLE, false},         /* 忽略加载失败 */
        [OFSM_EVENT_DISPLAY_DONE]  = {OFSM_STATE_IDLE, false},         /* 忽略显示完成 */
        [OFSM_EVENT_MODE_SWITCH]   = {OFSM_STATE_SHUTDOWN, true},      /* 模式切换 → 关闭 */
        [OFSM_EVENT_RECOVER]       = {OFSM_STATE_IDLE, false}          /* 忽略恢复 */
    },
    /* OFSM_STATE_LOADING */
    [OFSM_STATE_LOADING] = {
        [OFSM_EVENT_TIMER]         = {OFSM_STATE_ERROR, true},         /* 超时 → 错误 */
        [OFSM_EVENT_BUTTON_NEXT]   = {OFSM_STATE_LOADING, false},      /* 忽略按钮 */
        [OFSM_EVENT_SD_INSERTED]   = {OFSM_STATE_LOADING, false},      /* 忽略 SD 卡 */
        [OFSM_EVENT_SD_REMOVED]    = {OFSM_STATE_ERROR, true},         /* SD 卡移除 → 错误 */
        [OFSM_EVENT_LOAD_COMPLETE] = {OFSM_STATE_DISPLAY, true},       /* 加载完成 → 显示 */
        [OFSM_EVENT_LOAD_FAILED]   = {OFSM_STATE_ERROR, true},         /* 加载失败 → 错误 */
        [OFSM_EVENT_DISPLAY_DONE]  = {OFSM_STATE_LOADING, false},      /* 忽略显示 */
        [OFSM_EVENT_MODE_SWITCH]   = {OFSM_STATE_ERROR, true},         /* 模式切换 → 错误（需要清理） */
        [OFSM_EVENT_RECOVER]       = {OFSM_STATE_LOADING, false}       /* 忽略恢复 */
    },
    /* OFSM_STATE_DISPLAY */
    [OFSM_STATE_DISPLAY] = {
        [OFSM_EVENT_TIMER]         = {OFSM_STATE_IDLE, true},          /* 超时 → 空闲 */
        [OFSM_EVENT_BUTTON_NEXT]   = {OFSM_STATE_DISPLAY, false},      /* 忽略按钮 */
        [OFSM_EVENT_SD_INSERTED]   = {OFSM_STATE_DISPLAY, false},      /* 忽略 SD 卡 */
        [OFSM_EVENT_SD_REMOVED]    = {OFSM_STATE_ERROR, true},         /* SD 卡移除 → 错误 */
        [OFSM_EVENT_LOAD_COMPLETE] = {OFSM_STATE_DISPLAY, false},      /* 忽略加载完成 */
        [OFSM_EVENT_LOAD_FAILED]   = {OFSM_STATE_DISPLAY, false},      /* 忽略加载失败 */
        [OFSM_EVENT_DISPLAY_DONE]  = {OFSM_STATE_IDLE, true},          /* 显示完成 → 空闲 */
        [OFSM_EVENT_MODE_SWITCH]   = {OFSM_STATE_SHUTDOWN, true},      /* 模式切换 → 关闭 */
        [OFSM_EVENT_RECOVER]       = {OFSM_STATE_DISPLAY, false}       /* 忽略恢复 */
    },
    /* OFSM_STATE_ERROR */
    [OFSM_STATE_ERROR] = {
        [OFSM_EVENT_TIMER]         = {OFSM_STATE_IDLE, true},          /* 超时 → 空闲（恢复） */
        [OFSM_EVENT_BUTTON_NEXT]   = {OFSM_STATE_LOADING, true},       /* 按钮 → 加载（重试） */
        [OFSM_EVENT_SD_INSERTED]   = {OFSM_STATE_IDLE, true},          /* SD 卡插入 → 空闲 */
        [OFSM_EVENT_SD_REMOVED]    = {OFSM_STATE_ERROR, false},        /* 忽略 SD 卡移除 */
        [OFSM_EVENT_LOAD_COMPLETE] = {OFSM_STATE_ERROR, false},        /* 忽略加载完成 */
        [OFSM_EVENT_LOAD_FAILED]   = {OFSM_STATE_ERROR, false},        /* 忽略加载失败 */
        [OFSM_EVENT_DISPLAY_DONE]  = {OFSM_STATE_ERROR, false},        /* 忽略显示完成 */
        [OFSM_EVENT_MODE_SWITCH]   = {OFSM_STATE_SHUTDOWN, true},      /* 模式切换 → 关闭 */
        [OFSM_EVENT_RECOVER]       = {OFSM_STATE_IDLE, true}           /* 恢复 → 空闲 */
    },
    /* OFSM_STATE_SHUTDOWN */
    [OFSM_STATE_SHUTDOWN] = {
        [OFSM_EVENT_TIMER]         = {OFSM_STATE_SHUTDOWN, false},     /* 忽略所有事件 */
        [OFSM_EVENT_BUTTON_NEXT]   = {OFSM_STATE_SHUTDOWN, false},
        [OFSM_EVENT_SD_INSERTED]   = {OFSM_STATE_SHUTDOWN, false},
        [OFSM_EVENT_SD_REMOVED]    = {OFSM_STATE_SHUTDOWN, false},
        [OFSM_EVENT_LOAD_COMPLETE] = {OFSM_STATE_SHUTDOWN, false},
        [OFSM_EVENT_LOAD_FAILED]   = {OFSM_STATE_SHUTDOWN, false},
        [OFSM_EVENT_DISPLAY_DONE]  = {OFSM_STATE_SHUTDOWN, false},
        [OFSM_EVENT_MODE_SWITCH]   = {OFSM_STATE_SHUTDOWN, false},
        [OFSM_EVENT_RECOVER]       = {OFSM_STATE_INIT, true}           /* 恢复 → 重新初始化 */
    }
};

/* ==================== 内部函数声明 ==================== */

/**
 * @brief 状态机任务函数
 *
 * @param arg 任务参数（未使用）
 */
static void ofsm_task(void *arg);

/**
 * @brief 状态超时定时器回调
 *
 * @param xTimer 定时器句柄
 */
static void state_timer_callback(TimerHandle_t xTimer);

/**
 * @brief 启动状态超时定时器
 *
 * @param timeout_ms 超时时间（毫秒），0 表示不启动定时器
 */
static void start_state_timer(uint32_t timeout_ms);

/**
 * @brief 停止状态超时定时器
 */
static void stop_state_timer(void);

/**
 * @brief 执行状态转换
 *
 * @param new_state 新状态
 * @param event 触发转换的事件
 */
static void do_state_transition(ofsm_state_t new_state, ofsm_event_t event);

/**
 * @brief 获取状态配置
 *
 * @param state 状态
 * @return 状态配置指针
 */
static const ofsm_state_config_t *get_state_config(ofsm_state_t state);

/* ==================== 公开 API 实现 ==================== */

ea_err_t ofsm_init(const ofsm_config_t *config,
                   ofsm_transition_callback_t callback,
                   void *user_data)
{
    // 检查是否已初始化
    if (s_initialized) {
        EA_LOGW(TAG, "State machine already initialized");
        return EA_ERR_STATE;
    }

    // 保存配置
    if (config != NULL) {
        s_config = *config;
    } else {
        // 使用默认配置
        s_config.state_configs = s_default_state_configs;
        s_config.state_config_count = sizeof(s_default_state_configs) / sizeof(s_default_state_configs[0]);
        s_config.default_timeout_ms = 10000;
        s_config.event_queue_size = DEFAULT_EVENT_QUEUE_SIZE;
    }

    // 保存回调
    s_transition_callback = callback;
    s_user_data = user_data;

    // 创建事件队列
    s_event_queue = xQueueCreate(s_config.event_queue_size, sizeof(ofsm_event_t));
    if (s_event_queue == NULL) {
        EA_LOGE(TAG, "Failed to create event queue");
        return EA_ERR_NO_MEM;
    }

    // 创建状态超时定时器
    s_state_timer = xTimerCreate("ofsm_timer",
                                   pdMS_TO_TICKS(1000),  /* 默认周期，后续会修改 */
                                   pdFALSE,              /* 单次触发 */
                                   NULL,
                                   state_timer_callback);
    if (s_state_timer == NULL) {
        EA_LOGE(TAG, "Failed to create state timer");
        vQueueDelete(s_event_queue);
        s_event_queue = NULL;
        return EA_ERR_NO_MEM;
    }

    // 初始化状态
    s_current_state = OFSM_STATE_INIT;
    s_initialized = true;
    s_running = false;

    EA_LOGI(TAG, "State machine initialized");
    return EA_OK;
}

ea_err_t ofsm_start(void)
{
    // 检查初始化状态
    if (!s_initialized) {
        EA_LOGE(TAG, "State machine not initialized");
        return EA_ERR_NOT_INITIALIZED;
    }

    // 检查是否已在运行
    if (s_running) {
        EA_LOGW(TAG, "State machine already running");
        return EA_ERR_STATE;
    }

    // 先设置运行标志，再创建任务（避免竞态条件）
    s_running = true;

    // 创建状态机任务
    BaseType_t ret = xTaskCreate(
        ofsm_task,
        "ofsm_task",
        OFSM_TASK_STACK_SIZE,
        NULL,
        OFSM_TASK_PRIORITY,
        &s_task_handle
    );

    if (ret != pdPASS) {
        EA_LOGE(TAG, "Failed to create state machine task");
        s_running = false;
        return EA_ERR_NO_MEM;
    }

    // 启动初始状态的超时定时器
    const ofsm_state_config_t *cfg = get_state_config(s_current_state);
    if (cfg != NULL && cfg->timeout_ms > 0) {
        start_state_timer(cfg->timeout_ms);
    }

    // 发送初始事件触发 INIT 状态处理
    ofsm_event_t initial_event = OFSM_EVENT_RECOVER;
    xQueueSend(s_event_queue, &initial_event, 0);

    EA_LOGI(TAG, "State machine started, initial state: %s", ofsm_state_to_str(s_current_state));
    return EA_OK;
}

ea_err_t ofsm_stop(void)
{
    // 检查初始化状态
    if (!s_initialized) {
        EA_LOGE(TAG, "State machine not initialized");
        return EA_ERR_NOT_INITIALIZED;
    }

    if (!s_running) {
        EA_LOGW(TAG, "State machine not running");
        return EA_OK;
    }

    // 停止定时器
    stop_state_timer();

    // 设置停止标志，任务会自动退出
    s_running = false;

    // 发送一个事件唤醒任务（如果任务正在等待）
    ofsm_event_t dummy_event = OFSM_EVENT_TIMER;
    xQueueSendToFront(s_event_queue, &dummy_event, 0);

    // 等待任务结束
    if (s_task_handle != NULL) {
        vTaskDelay(pdMS_TO_TICKS(100));
        vTaskDelete(s_task_handle);
        s_task_handle = NULL;
    }

    EA_LOGI(TAG, "State machine stopped");
    return EA_OK;
}

ea_err_t ofsm_send_event(ofsm_event_t event, uint32_t timeout_ms)
{
    // 检查初始化状态
    if (!s_initialized) {
        EA_LOGE(TAG, "State machine not initialized");
        return EA_ERR_NOT_INITIALIZED;
    }

    // 检查是否在运行
    if (!s_running) {
        EA_LOGW(TAG, "State machine not running, event %s ignored", ofsm_event_to_str(event));
        return EA_ERR_INVALID_STATE;
    }

    // 发送事件到队列
    BaseType_t ret = xQueueSend(s_event_queue, &event, pdMS_TO_TICKS(timeout_ms));
    if (ret != pdTRUE) {
        EA_LOGW(TAG, "Failed to send event %s (queue full)", ofsm_event_to_str(event));
        return EA_ERR_TIMEOUT;
    }

    EA_LOGD(TAG, "Event %s sent to queue", ofsm_event_to_str(event));
    return EA_OK;
}

ofsm_state_t ofsm_get_state(void)
{
    return s_current_state;
}

bool ofsm_is_safe_switch_point(void)
{
    // IDLE 和 DISPLAY 状态是安全切换点
    return (s_current_state == OFSM_STATE_IDLE || s_current_state == OFSM_STATE_DISPLAY);
}

const char *ofsm_state_to_str(ofsm_state_t state)
{
    switch (state) {
        case OFSM_STATE_INIT:        return "INIT";
        case OFSM_STATE_INIT_FAILED: return "INIT_FAILED";
        case OFSM_STATE_IDLE:        return "IDLE";
        case OFSM_STATE_LOADING:     return "LOADING";
        case OFSM_STATE_DISPLAY:     return "DISPLAY";
        case OFSM_STATE_ERROR:       return "ERROR";
        case OFSM_STATE_SHUTDOWN:    return "SHUTDOWN";
        default:                     return "UNKNOWN";
    }
}

const char *ofsm_event_to_str(ofsm_event_t event)
{
    switch (event) {
        case OFSM_EVENT_TIMER:       return "TIMER";
        case OFSM_EVENT_BUTTON_NEXT: return "BUTTON_NEXT";
        case OFSM_EVENT_SD_INSERTED: return "SD_INSERTED";
        case OFSM_EVENT_SD_REMOVED:  return "SD_REMOVED";
        case OFSM_EVENT_LOAD_COMPLETE: return "LOAD_COMPLETE";
        case OFSM_EVENT_LOAD_FAILED: return "LOAD_FAILED";
        case OFSM_EVENT_DISPLAY_DONE: return "DISPLAY_DONE";
        case OFSM_EVENT_MODE_SWITCH: return "MODE_SWITCH";
        case OFSM_EVENT_RECOVER:     return "RECOVER";
        default:                     return "UNKNOWN";
    }
}

/* ==================== 内部函数实现 ==================== */

static void ofsm_task(void *arg)
{
    ofsm_event_t event;

    EA_LOGI(TAG, "State machine task started");

    while (s_running) {
        // 从队列等待事件
        BaseType_t ret = xQueueReceive(s_event_queue, &event, portMAX_DELAY);
        if (ret != pdTRUE) {
            continue;
        }

        // SHUTDOWN 状态下忽略所有事件（除了 RECOVER）
        if (s_current_state == OFSM_STATE_SHUTDOWN && event != OFSM_EVENT_RECOVER) {
            EA_LOGD(TAG, "Ignoring event %s in SHUTDOWN state", ofsm_event_to_str(event));
            continue;
        }

        // 查找状态转换表
        const transition_result_t *transition = &s_transition_table[s_current_state][event];

        if (!transition->valid) {
            // 无效转换，记录日志并忽略
            EA_LOGD(TAG, "Ignoring event %s in state %s (invalid transition)",
                    ofsm_event_to_str(event), ofsm_state_to_str(s_current_state));
            continue;
        }

        // 执行状态转换
        EA_LOGI(TAG, "State transition: %s --[%s]--> %s",
                ofsm_state_to_str(s_current_state),
                ofsm_event_to_str(event),
                ofsm_state_to_str(transition->next_state));

        do_state_transition(transition->next_state, event);
    }

    EA_LOGI(TAG, "State machine task exiting");
    vTaskDelete(NULL);
}

static void state_timer_callback(TimerHandle_t xTimer)
{
    // 定时器触发，发送 TIMER 事件
    if (s_running && s_event_queue != NULL) {
        ofsm_event_t event = OFSM_EVENT_TIMER;
        BaseType_t ret = xQueueSendFromISR(s_event_queue, &event, NULL);
        if (ret != pdTRUE) {
            EA_LOGW(TAG, "Failed to send TIMER event from ISR (queue full)");
        }
    }
}

static void start_state_timer(uint32_t timeout_ms)
{
    if (s_state_timer == NULL || timeout_ms == 0) {
        return;
    }

    // 停止现有定时器
    xTimerStop(s_state_timer, 0);

    // 设置新的超时时间
    xTimerChangePeriod(s_state_timer, pdMS_TO_TICKS(timeout_ms), 0);

    // 启动定时器
    xTimerStart(s_state_timer, 0);

    EA_LOGD(TAG, "State timer started: %lu ms", (unsigned long)timeout_ms);
}

static void stop_state_timer(void)
{
    if (s_state_timer != NULL) {
        xTimerStop(s_state_timer, 0);
        EA_LOGD(TAG, "State timer stopped");
    }
}

static void do_state_transition(ofsm_state_t new_state, ofsm_event_t event)
{
    ofsm_state_t old_state = s_current_state;

    // 更新当前状态
    s_current_state = new_state;

    // 停止旧的定时器
    stop_state_timer();

    // 启动新状态的定时器
    const ofsm_state_config_t *cfg = get_state_config(new_state);
    if (cfg != NULL && cfg->timeout_ms > 0) {
        start_state_timer(cfg->timeout_ms);
    }

    // 调用状态转换回调
    if (s_transition_callback != NULL) {
        s_transition_callback(old_state, new_state, event, s_user_data);
    }
}

static const ofsm_state_config_t *get_state_config(ofsm_state_t state)
{
    if (s_config.state_configs != NULL && state < s_config.state_config_count) {
        return &s_config.state_configs[state];
    }

    // 返回默认配置
    if (state < sizeof(s_default_state_configs) / sizeof(s_default_state_configs[0])) {
        return &s_default_state_configs[state];
    }

    return NULL;
}
