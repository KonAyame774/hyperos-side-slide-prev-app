#define _GNU_SOURCE
#include <android/dlext.h>
#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include "zygisk_next_api.h"

#define LOG_TAG "SideSlidePrevApp"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

#define TARGET_PROCESS "com.miui.home"
#define ENTITY_TYPE_PREV_APP "QuickSwitchLastApp"
#define SECURITY_CENTER_PKG "com.miui.securitycenter"
#define SECURITY_CENTER_DOCK_ENTITY "SecurityCenterGlobalDock"
#define SYNTHETIC_TITLE_KEY "navigation_shortcut_side_slide_hold_switch_last_app"
#define SYNTHETIC_RES_ID 0x7f7e9001u

/* SideSlideHoldAction enum values */
#define HOLD_ACTION_SIDEBAR 0
#define HOLD_ACTION_INTENT_BALL 1
#define HOLD_ACTION_NONE 2

/* AXMLParser event types */
#define AXML_END_DOCUMENT 1
#define AXML_START_TAG 2
#define AXML_END_TAG 3

/* Synthetic AXML injection state machine */
#define AXML_STATE_PASSTHROUGH 0
#define AXML_STATE_SYNTH_START 1
#define AXML_STATE_SYNTH_END 2
#define AXML_STATE_SYNTH_END_DOC 3

/* Android task constants */
#define ACTIVITY_TYPE_STANDARD 1
#define WINDOWING_MODE_PINNED 2
#define WINDOWING_MODE_FREEFORM 5
#define RECENT_IGNORE_UNAVAILABLE 2

/* Max age between pause trigger and ACTION_UP */
#define PENDING_SWITCH_MAX_AGE_MS 10000LL

/* ---------------- Verified ABI Structs ---------------- */

/* Internal rustc RawVec/String layout in libapp_launcher.so (24 bytes) */
struct RustString {
    size_t cap;
    uint8_t *ptr;
    size_t len;
};
_Static_assert(sizeof(struct RustString) == 24, "RustString size mismatch");
_Static_assert(offsetof(struct RustString, ptr) == 8, "RustString ptr offset mismatch");
_Static_assert(offsetof(struct RustString, len) == 16, "RustString len offset mismatch");

/* abi_stable::std_types::RString / RVec<u8> (32 bytes) */
struct RString {
    const uint8_t *data;
    size_t len;
    size_t cap;
    const void *vtable;
};
_Static_assert(sizeof(struct RString) == 32, "RString size mismatch");

/* abi_stable::std_types::RVec<*mut T> (32 bytes) */
struct RVecPtr {
    void **data;
    size_t len;
    size_t cap;
    const void *vtable;
};
_Static_assert(sizeof(struct RVecPtr) == 32, "RVecPtr size mismatch");

/* abi_stable::RResult<i32, RString> (40 bytes) */
struct RResI32 {
    uint8_t tag;
    uint8_t pad[3];
    int32_t val;
    uint8_t rest[32];
};
_Static_assert(sizeof(struct RResI32) == 40, "RResI32 size mismatch");
_Static_assert(offsetof(struct RResI32, val) == 4, "RResI32 val offset mismatch");

/* abi_stable::RResult<u32, RString> (40 bytes) */
struct RResU32 {
    uint8_t tag;
    uint8_t pad[3];
    uint32_t val;
    uint8_t rest[32];
};
_Static_assert(sizeof(struct RResU32) == 40, "RResU32 size mismatch");
_Static_assert(offsetof(struct RResU32, val) == 4, "RResU32 val offset mismatch");

/* abi_stable::RResult<RString, RString> (40 bytes) */
struct RResRStr {
    uint8_t tag;
    uint8_t pad[7];
    struct RString str;
};
_Static_assert(sizeof(struct RResRStr) == 40, "RResRStr size mismatch");
_Static_assert(offsetof(struct RResRStr, str) == 8, "RResRStr str offset mismatch");

/* abi_stable::RResult<RVec<*mut T>, RString> (40 bytes) */
struct RResRVecPtr {
    uint8_t tag;
    uint8_t pad[7];
    union {
        struct RVecPtr vec;
        struct RString err;
    } u;
};
_Static_assert(sizeof(struct RResRVecPtr) == 40, "RResRVecPtr size mismatch");
_Static_assert(offsetof(struct RResRVecPtr, u) == 8, "RResRVecPtr union offset mismatch");

/* abi_stable::RResult<ROption<RString>, RString> (48 bytes) */
struct RResOptRStr {
    uint8_t outer_tag; /* 0 = ROk, 1 = RErr */
    uint8_t pad0[7];
    uint8_t opt_tag;   /* 0 = RSome, 1 = RNone */
    uint8_t pad1[7];
    struct RString str;
};
_Static_assert(sizeof(struct RResOptRStr) == 48, "RResOptRStr size mismatch");
_Static_assert(offsetof(struct RResOptRStr, opt_tag) == 8, "RResOptRStr opt_tag offset mismatch");
_Static_assert(offsetof(struct RResOptRStr, str) == 16, "RResOptRStr str offset mismatch");

struct RVecTypeId {
    uint64_t a;
    uint64_t b;
    uint64_t c;
};
_Static_assert(sizeof(struct RVecTypeId) == 24, "RVecTypeId size mismatch");

typedef void (*fn_rvec_drop_t)(void *rvec);

static inline void drop_rvec_like(void *obj, const void *vtable) {
    if (vtable != NULL) {
        const void *const *vt = (const void *const *)vtable;
        if (vt[3] != NULL) {
            ((fn_rvec_drop_t)vt[3])(obj);
        }
    }
}

static struct RVecTypeId synth_rvec_type_id(void) {
    struct RVecTypeId id = {0, 0, 0};
    return id;
}

static void synth_rvec_drop(void *p) {
    (void)p;
}

static const void *const kSynthRVecVTable[8] = {
    NULL,
    NULL,
    (const void *)synth_rvec_type_id,
    (const void *)synth_rvec_drop,
    NULL,
    NULL,
    NULL,
    NULL,
};

static struct RString make_synth_rstring(const char *s) {
    struct RString out;
    out.data = (const uint8_t *)s;
    out.len = strlen(s);
    out.cap = out.len;
    out.vtable = kSynthRVecVTable;
    return out;
}

static struct RResI32 make_rres_i32_ok(int32_t v) {
    struct RResI32 r;
    memset(&r, 0, sizeof(r));
    r.tag = 0;
    r.val = v;
    return r;
}

static struct RResU32 make_rres_u32_ok(uint32_t v) {
    struct RResU32 r;
    memset(&r, 0, sizeof(r));
    r.tag = 0;
    r.val = v;
    return r;
}

static struct RResRStr make_rres_rstr_ok(const char *s) {
    struct RResRStr r;
    memset(&r, 0, sizeof(r));
    r.tag = 0;
    r.str = make_synth_rstring(s);
    return r;
}

static struct RResOptRStr make_rres_opt_rstr_some(const char *s) {
    struct RResOptRStr r;
    memset(&r, 0, sizeof(r));
    r.outer_tag = 0;
    r.opt_tag = 0;
    r.str = make_synth_rstring(s);
    return r;
}

static struct RResOptRStr make_rres_opt_rstr_none(void) {
    struct RResOptRStr r;
    memset(&r, 0, sizeof(r));
    r.outer_tag = 0;
    r.opt_tag = 1;
    return r;
}

/* ---------------- Function Pointer Typedefs ---------------- */

typedef void *(*fn_dlopen_t)(const char *filename, int flags);
typedef void *(*fn_android_dlopen_ext_t)(const char *filename,
                                         int flags,
                                         const android_dlextinfo *extinfo);

typedef void (*fn_load_app_config_t)(void *sret,
                                     struct RustString *pkg,
                                     struct RustString *target_entities);

typedef struct RResI32 (*fn_AXMLParser_i32_t)(void *parser);
typedef struct RResOptRStr (*fn_AXMLParser_get_name_t)(void *parser);
typedef struct RResOptRStr (*fn_AXMLParser_get_attr_str_t)(void *parser, int32_t idx);

typedef struct RResU32 (*fn_Resources_get_identifier_t)(void *res,
                                                        struct RString *name,
                                                        struct RString *def_type);
typedef struct RResU32 (*fn_Resources_get_identifier_with_pkg_t)(void *res,
                                                                 const char *name_ptr,
                                                                 size_t name_len,
                                                                 const char *type_ptr,
                                                                 size_t type_len,
                                                                 const char *pkg_ptr,
                                                                 size_t pkg_len);
typedef struct RResRStr (*fn_Resources_get_text_t)(void *res, uint32_t res_id);

typedef void *(*fn_content_resolver_new_t)(void *runtime_ctx);
typedef struct RResRStr (*fn_settings_global_get_string_t)(void *cr,
                                                           const char *key,
                                                           size_t key_len);
typedef uint8_t (*fn_read_from_settings_t)(void);
typedef uint8_t (*fn_start_voice_service_t)(const char *func_ptr,
                                            size_t func_len,
                                            const char *sess_ptr,
                                            size_t sess_len,
                                            const char *action_ptr,
                                            size_t action_len);
typedef void (*fn_pause_reset_t)(void *self);

typedef void (*fn_haptic_ext_t)(void *runtime_ctx, int32_t effect_id);

/* Task & Scene switching C-ABIs */
typedef struct RResRVecPtr (*fn_Task_get_tasks_t)(int32_t max_num,
                                                   uint8_t filter_only_visible_recents,
                                                   uint8_t keep_intent_extra);
typedef struct RResRVecPtr (*fn_Task_get_recent_tasks_t)(int32_t max_num, int32_t flags);
typedef int32_t (*fn_TaskInfo_get_i32_t)(const void *info);
typedef const void *(*fn_TaskInfo_get_ptr_t)(const void *info);
typedef void *(*fn_Bundle_default_t)(void);
typedef void (*fn_Bundle_drop_t)(void *bundle);
typedef struct RResI32 (*fn_Scene_start_activity_from_recents_t)(int32_t task_id, void *bundle);

/* ---------------- Global State ---------------- */

static const struct ZygiskNextAPI *g_api = NULL;
static pthread_mutex_t g_hook_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_launcher_hooked = false;
static bool g_resfrb_hooked = false;

static _Atomic(void *) g_runtime_arc = NULL;
static _Atomic(bool) g_quick_switch_mode = false;
static _Atomic(bool) g_pending_switch = false;
static _Atomic(int64_t) g_pause_ts_ms = 0;

/* TLS state for Settings UI AXML injection */
static __thread bool t_axml_inject_enabled = false;
static __thread int t_axml_state = AXML_STATE_PASSTHROUGH;
static __thread void *t_axml_parser = NULL;

/* TLS state for SideSlideHoldAction::read_from_settings */
static __thread bool t_in_read_side_slide = false;
static __thread bool t_saw_quick_switch = false;

/* Original function pointers for libapp_launcher.so */
static fn_load_app_config_t orig_load_app_config = NULL;
static fn_AXMLParser_i32_t orig_AXMLParser_get_event_type = NULL;
static fn_AXMLParser_i32_t orig_AXMLParser_next = NULL;
static fn_AXMLParser_get_name_t orig_AXMLParser_get_name = NULL;
static fn_AXMLParser_i32_t orig_AXMLParser_get_attribute_count = NULL;
static fn_AXMLParser_get_attr_str_t orig_AXMLParser_get_attribute_name = NULL;
static fn_AXMLParser_get_attr_str_t orig_AXMLParser_get_attribute_value = NULL;
static fn_content_resolver_new_t orig_content_resolver_new = NULL;
static fn_settings_global_get_string_t orig_settings_global_get_string = NULL;
static fn_read_from_settings_t orig_read_from_settings = NULL;
static fn_start_voice_service_t orig_start_voice_service = NULL;
static fn_pause_reset_t orig_pause_reset = NULL;

/* Worker thread state */
static pthread_mutex_t g_worker_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_worker_cond = PTHREAD_COND_INITIALIZER;
static bool g_worker_started = false;
static bool g_worker_requested = false;

/* Cached HyperOS public C-ABI functions */
struct TaskApis {
    bool initialized;
    bool ready;
    fn_haptic_ext_t haptic_ext;
    fn_Task_get_tasks_t get_tasks;
    fn_Task_get_recent_tasks_t get_recent_tasks;
    fn_TaskInfo_get_i32_t running_get_task_id;
    fn_TaskInfo_get_i32_t running_get_top_activity_type;
    fn_TaskInfo_get_i32_t running_get_display_id;
    fn_TaskInfo_get_i32_t recent_get_task_id;
    fn_TaskInfo_get_i32_t recent_get_top_activity_type;
    fn_TaskInfo_get_i32_t recent_get_display_id;
    fn_TaskInfo_get_ptr_t recent_get_configuration;
    fn_TaskInfo_get_ptr_t cfg_get_window_config;
    fn_TaskInfo_get_i32_t wcfg_get_windowing_mode;
    fn_Bundle_default_t bundle_default;
    fn_Bundle_drop_t bundle_drop;
    fn_Scene_start_activity_from_recents_t start_activity_from_recents;
};

static pthread_mutex_t g_api_lock = PTHREAD_MUTEX_INITIALIZER;
static struct TaskApis g_task_apis = {0};

/* ---------------- Helpers ---------------- */

static int64_t now_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
}

static bool bytes_eq_cstr(const uint8_t *ptr, size_t len, const char *cstr) {
    if (ptr == NULL || cstr == NULL) {
        return false;
    }
    size_t clen = strlen(cstr);
    return len == clen && memcmp(ptr, cstr, clen) == 0;
}

static bool bytes_contains_cstr(const uint8_t *ptr, size_t len, const char *needle) {
    if (ptr == NULL || needle == NULL) {
        return false;
    }
    size_t nlen = strlen(needle);
    if (nlen == 0 || len < nlen) {
        return false;
    }
    return memmem(ptr, len, needle, nlen) != NULL;
}

static const char *get_localized_title(void) {
    char locale[PROP_VALUE_MAX];
    memset(locale, 0, sizeof(locale));
    if (__system_property_get("persist.sys.locale", locale) <= 0 || locale[0] == '\0') {
        __system_property_get("ro.product.locale", locale);
    }
    if (locale[0] != '\0') {
        if (strstr(locale, "Hant") != NULL ||
            strstr(locale, "TW") != NULL ||
            strstr(locale, "HK") != NULL ||
            strstr(locale, "MO") != NULL) {
            return "返回上個應用程式";
        }
        if (strncmp(locale, "zh", 2) == 0) {
            return "返回上一个应用";
        }
    }
    return "Switch to previous app";
}

static void *resolve_public_sym(const char *lib_path, const char *sym_name) {
    void *sym = dlsym(RTLD_DEFAULT, sym_name);
    if (sym != NULL) {
        return sym;
    }
    if (g_api != NULL && g_api->newSymbolResolver != NULL && lib_path != NULL) {
        struct ZnSymbolResolver *res = g_api->newSymbolResolver(lib_path, NULL);
        if (res != NULL) {
            sym = g_api->symbolLookup(res, sym_name, false, NULL);
            g_api->freeSymbolResolver(res);
        }
    }
    return sym;
}

static void ensure_task_apis(void) {
    pthread_mutex_lock(&g_api_lock);
    if (g_task_apis.initialized) {
        pthread_mutex_unlock(&g_api_lock);
        return;
    }
    g_task_apis.initialized = true;

    const char *ui_lib = "/system_ext/lib64/libhyper_os_ui_public.so";
    const char *app_lib = "/system_ext/lib64/libhyper_os_app_public.so";
    const char *schema_lib = "/system_ext/lib64/libhyper_os_schema_public.so";
    const char *bg_lib = "/system_ext/lib64/libhyper_os_background_tasks_public.so";

    g_task_apis.haptic_ext =
        (fn_haptic_ext_t)resolve_public_sym(bg_lib, "HapticFeedback_perform_ext_haptic_feedback");

    g_task_apis.get_tasks = (fn_Task_get_tasks_t)resolve_public_sym(ui_lib, "Task_get_tasks");
    g_task_apis.get_recent_tasks =
        (fn_Task_get_recent_tasks_t)resolve_public_sym(ui_lib, "Task_get_recent_tasks");

    g_task_apis.running_get_task_id =
        (fn_TaskInfo_get_i32_t)resolve_public_sym(ui_lib, "RunningTaskInfo_get_task_id");
    g_task_apis.running_get_top_activity_type =
        (fn_TaskInfo_get_i32_t)resolve_public_sym(ui_lib, "RunningTaskInfo_get_top_activity_type");
    g_task_apis.running_get_display_id =
        (fn_TaskInfo_get_i32_t)resolve_public_sym(ui_lib, "RunningTaskInfo_get_display_id");

    g_task_apis.recent_get_task_id =
        (fn_TaskInfo_get_i32_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_task_id");
    g_task_apis.recent_get_top_activity_type =
        (fn_TaskInfo_get_i32_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_top_activity_type");
    g_task_apis.recent_get_display_id =
        (fn_TaskInfo_get_i32_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_display_id");
    g_task_apis.recent_get_configuration =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_configuration");

    g_task_apis.cfg_get_window_config =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(app_lib, "Configuration_get_window_config");
    g_task_apis.wcfg_get_windowing_mode =
        (fn_TaskInfo_get_i32_t)resolve_public_sym(app_lib, "WindowConfiguration_get_windowing_mode");

    g_task_apis.bundle_default =
        (fn_Bundle_default_t)resolve_public_sym(schema_lib, "Bundle_default");
    g_task_apis.bundle_drop = (fn_Bundle_drop_t)resolve_public_sym(schema_lib, "Bundle_drop");

    g_task_apis.start_activity_from_recents =
        (fn_Scene_start_activity_from_recents_t)resolve_public_sym(
            ui_lib, "Scene_start_activity_from_recents");

    g_task_apis.ready =
        g_task_apis.get_tasks != NULL &&
        g_task_apis.get_recent_tasks != NULL &&
        g_task_apis.running_get_task_id != NULL &&
        g_task_apis.running_get_top_activity_type != NULL &&
        g_task_apis.running_get_display_id != NULL &&
        g_task_apis.recent_get_task_id != NULL &&
        g_task_apis.recent_get_top_activity_type != NULL &&
        g_task_apis.recent_get_display_id != NULL &&
        g_task_apis.recent_get_configuration != NULL &&
        g_task_apis.cfg_get_window_config != NULL &&
        g_task_apis.wcfg_get_windowing_mode != NULL &&
        g_task_apis.bundle_default != NULL &&
        g_task_apis.bundle_drop != NULL &&
        g_task_apis.start_activity_from_recents != NULL;

    LOGI("task APIs ready=%d haptic=%p", g_task_apis.ready ? 1 : 0, (void *)g_task_apis.haptic_ext);
    pthread_mutex_unlock(&g_api_lock);
}

static void perform_haptic_feedback(void) {
    void *arc = atomic_load(&g_runtime_arc);
    if (arc == NULL) {
        return;
    }
    fn_haptic_ext_t fn = g_task_apis.haptic_ext;
    if (fn == NULL) {
        ensure_task_apis();
        fn = g_task_apis.haptic_ext;
    }
    if (fn != NULL) {
        void *shared_slot = arc;
        fn(&shared_slot, 0);
    }
}

/* ---------------- Previous-App Switching ---------------- */

static int32_t find_previous_task_id(int32_t cur_tid, int32_t cur_display, int32_t flags) {
    struct RResRVecPtr rec_res = g_task_apis.get_recent_tasks(20, flags);
    if (rec_res.tag != 0) {
        LOGW("Task_get_recent_tasks(flags=%d) failed: %.*s",
             flags,
             (int)rec_res.u.err.len,
             rec_res.u.err.data ? (const char *)rec_res.u.err.data : "");
        drop_rvec_like(&rec_res.u.err, rec_res.u.err.vtable);
        return -1;
    }

    int32_t primary_tid = -1;
    int32_t fallback_tid = -1;
    size_t len = rec_res.u.vec.len;
    void **items = rec_res.u.vec.data;

    for (size_t i = 0; i < len && items != NULL; i++) {
        void *info = items[i];
        if (info == NULL) {
            continue;
        }
        int32_t tid = g_task_apis.recent_get_task_id(info);
        int32_t atype = g_task_apis.recent_get_top_activity_type(info);
        int32_t did = g_task_apis.recent_get_display_id(info);
        const void *cfg = g_task_apis.recent_get_configuration(info);
        const void *wcfg = cfg ? g_task_apis.cfg_get_window_config(cfg) : NULL;
        int32_t wmode = wcfg ? g_task_apis.wcfg_get_windowing_mode(wcfg) : 0;

        if (tid > 0 && tid != cur_tid && atype == ACTIVITY_TYPE_STANDARD && did == cur_display) {
            if (fallback_tid < 0) {
                fallback_tid = tid;
            }
            if (primary_tid < 0 && wmode != WINDOWING_MODE_PINNED && wmode != WINDOWING_MODE_FREEFORM) {
                primary_tid = tid;
            }
        }
    }

    drop_rvec_like(&rec_res.u.vec, rec_res.u.vec.vtable);
    return primary_tid > 0 ? primary_tid : fallback_tid;
}

static void switch_to_previous_app(void) {
    ensure_task_apis();
    if (!g_task_apis.ready) {
        LOGW("cannot switch: Task/Scene APIs unavailable");
        return;
    }

    int32_t cur_tid = -1;
    int32_t cur_display = 0;

    struct RResRVecPtr run_res = g_task_apis.get_tasks(1, 0, 0);
    if (run_res.tag == 0) {
        size_t len = run_res.u.vec.len;
        void **items = run_res.u.vec.data;
        if (len >= 1 && items != NULL && items[0] != NULL) {
            int32_t tid = g_task_apis.running_get_task_id(items[0]);
            int32_t atype = g_task_apis.running_get_top_activity_type(items[0]);
            cur_display = g_task_apis.running_get_display_id(items[0]);
            if (atype == ACTIVITY_TYPE_STANDARD) {
                cur_tid = tid;
            }
        }
        drop_rvec_like(&run_res.u.vec, run_res.u.vec.vtable);
    } else {
        LOGW("Task_get_tasks failed: %.*s",
             (int)run_res.u.err.len,
             run_res.u.err.data ? (const char *)run_res.u.err.data : "");
        drop_rvec_like(&run_res.u.err, run_res.u.err.vtable);
    }

    int32_t target_tid = find_previous_task_id(cur_tid, cur_display, RECENT_IGNORE_UNAVAILABLE);
    if (target_tid <= 0) {
        target_tid = find_previous_task_id(cur_tid, cur_display, 0);
    }
    if (target_tid <= 0) {
        LOGI("no previous standard task found (cur_tid=%d display=%d)", cur_tid, cur_display);
        return;
    }

    void *bundle = g_task_apis.bundle_default();
    struct RResI32 start_res = g_task_apis.start_activity_from_recents(target_tid, bundle);
    if (start_res.tag == 0) {
        LOGI("switched to prev task %d (from cur_tid=%d display=%d rc=%d)",
             target_tid, cur_tid, cur_display, start_res.val);
    } else {
        struct RString err;
        memcpy(&err, start_res.rest, sizeof(err));
        LOGW("start_activity_from_recents(%d) failed: %.*s",
             target_tid,
             (int)err.len,
             err.data ? (const char *)err.data : "");
        drop_rvec_like(&err, err.vtable);
    }
    if (bundle != NULL) {
        g_task_apis.bundle_drop(bundle);
    }
}

static void *switch_worker_thread(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_worker_lock);
        while (!g_worker_requested) {
            pthread_cond_wait(&g_worker_cond, &g_worker_lock);
        }
        g_worker_requested = false;
        pthread_mutex_unlock(&g_worker_lock);

        /* Let handle_back_gesture release IntentBallHelper's mutex and run on_back_cancelled() */
        struct timespec delay = {.tv_sec = 0, .tv_nsec = 25000000L};
        nanosleep(&delay, NULL);

        switch_to_previous_app();
    }
    return NULL;
}

static void schedule_switch_to_previous_app(void) {
    pthread_mutex_lock(&g_worker_lock);
    if (!g_worker_started) {
        pthread_t tid;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&tid, &attr, switch_worker_thread, NULL) == 0) {
            g_worker_started = true;
        } else {
            LOGW("pthread_create for switch worker failed");
        }
        pthread_attr_destroy(&attr);
    }
    g_worker_requested = true;
    pthread_cond_signal(&g_worker_cond);
    pthread_mutex_unlock(&g_worker_lock);
}

/* ---------------- Resource Hooks (Per-Library) ---------------- */

#define DEFINE_RESOURCE_HOOKS(tag)                                                             \
    static fn_Resources_get_identifier_t orig_res_get_id_##tag = NULL;                         \
    static fn_Resources_get_identifier_with_pkg_t orig_res_get_id_pkg_##tag = NULL;            \
    static fn_Resources_get_text_t orig_res_get_text_##tag = NULL;                             \
    static fn_Resources_get_text_t orig_res_get_text_density_##tag = NULL;                     \
    static struct RResU32 my_res_get_id_##tag(void *res,                                       \
                                              struct RString *name,                            \
                                              struct RString *def_type) {                      \
        if (name != NULL && bytes_eq_cstr(name->data, name->len, SYNTHETIC_TITLE_KEY)) {       \
            drop_rvec_like(name, name->vtable);                                                \
            if (def_type != NULL) {                                                            \
                drop_rvec_like(def_type, def_type->vtable);                                    \
            }                                                                                  \
            return make_rres_u32_ok(SYNTHETIC_RES_ID);                                         \
        }                                                                                      \
        return orig_res_get_id_##tag(res, name, def_type);                                     \
    }                                                                                          \
    static struct RResU32 my_res_get_id_pkg_##tag(void *res,                                   \
                                                  const char *name_ptr,                        \
                                                  size_t name_len,                             \
                                                  const char *type_ptr,                        \
                                                  size_t type_len,                             \
                                                  const char *pkg_ptr,                         \
                                                  size_t pkg_len) {                            \
        if (bytes_eq_cstr((const uint8_t *)name_ptr, name_len, SYNTHETIC_TITLE_KEY)) {         \
            return make_rres_u32_ok(SYNTHETIC_RES_ID);                                         \
        }                                                                                      \
        return orig_res_get_id_pkg_##tag(res, name_ptr, name_len, type_ptr, type_len,          \
                                         pkg_ptr, pkg_len);                                    \
    }                                                                                          \
    static struct RResRStr my_res_get_text_##tag(void *res, uint32_t res_id) {                 \
        if (res_id == SYNTHETIC_RES_ID) {                                                      \
            return make_rres_rstr_ok(get_localized_title());                                   \
        }                                                                                      \
        return orig_res_get_text_##tag(res, res_id);                                           \
    }                                                                                          \
    static __attribute__((unused)) struct RResRStr my_res_get_text_density_##tag(void *res, uint32_t res_id) { \
        if (res_id == SYNTHETIC_RES_ID) {                                                      \
            return make_rres_rstr_ok(get_localized_title());                                   \
        }                                                                                      \
        return orig_res_get_text_density_##tag(res, res_id);                                   \
    }

DEFINE_RESOURCE_HOOKS(launcher)
DEFINE_RESOURCE_HOOKS(resfrb)

static void hook_resources_frb(void *handle, void *base_addr) {
    if (base_addr == NULL && handle != NULL) {
        void *sym = dlsym(handle, "HyperTheme_generate_resources");
        Dl_info info;
        if (sym != NULL && dladdr(sym, &info) != 0 && info.dli_fbase != NULL) {
            base_addr = info.dli_fbase;
        }
    }
    if (base_addr == NULL) {
        return;
    }

    pthread_mutex_lock(&g_hook_lock);
    if (g_resfrb_hooked) {
        pthread_mutex_unlock(&g_hook_lock);
        return;
    }
    g_resfrb_hooked = true;
    pthread_mutex_unlock(&g_hook_lock);

    int rc_id = g_api->pltHook(base_addr, "Resources_get_identifier",
                               (void *)my_res_get_id_resfrb,
                               (void **)&orig_res_get_id_resfrb);
    int rc_id_pkg = g_api->pltHook(base_addr, "Resources_get_identifier_with_package_name",
                                   (void *)my_res_get_id_pkg_resfrb,
                                   (void **)&orig_res_get_id_pkg_resfrb);
    int rc_txt = g_api->pltHook(base_addr, "Resources_get_text",
                                (void *)my_res_get_text_resfrb,
                                (void **)&orig_res_get_text_resfrb);
    int rc_txtd = g_api->pltHook(base_addr, "Resources_get_text_with_density",
                                 (void *)my_res_get_text_density_resfrb,
                                 (void **)&orig_res_get_text_density_resfrb);
    LOGI("hooked libresources_frb.so base=%p id=%d id_pkg=%d txt=%d txtd=%d",
         base_addr, rc_id, rc_id_pkg, rc_txt, rc_txtd);
}

static void ensure_resources_frb_hooked(void) {
    if (g_resfrb_hooked) {
        return;
    }
    void *sym = dlsym(RTLD_DEFAULT, "HyperTheme_generate_resources");
    Dl_info info;
    if (sym != NULL && dladdr(sym, &info) != 0 && info.dli_fbase != NULL) {
        hook_resources_frb(NULL, info.dli_fbase);
    }
}

/* ---------------- AXML Injection Hooks (libapp_launcher.so) ---------------- */

static const char *const kSynthAttrNames[4] = {
    "entityType",
    "triggerType",
    "regionType",
    "title",
};
static const char *const kSynthAttrValues[4] = {
    ENTITY_TYPE_PREV_APP,
    "SideSlideHold",
    "all",
    SYNTHETIC_TITLE_KEY,
};

static struct RResI32 my_AXMLParser_get_event_type(void *parser) {
    if (t_axml_inject_enabled) {
        if (t_axml_state == AXML_STATE_PASSTHROUGH) {
            struct RResI32 res = orig_AXMLParser_get_event_type(parser);
            if (res.tag == 0 && res.val == AXML_END_DOCUMENT) {
                t_axml_parser = parser;
                t_axml_state = AXML_STATE_SYNTH_START;
                return make_rres_i32_ok(AXML_START_TAG);
            }
            return res;
        }
        if (parser == t_axml_parser) {
            if (t_axml_state == AXML_STATE_SYNTH_START) {
                return make_rres_i32_ok(AXML_START_TAG);
            }
            if (t_axml_state == AXML_STATE_SYNTH_END) {
                return make_rres_i32_ok(AXML_END_TAG);
            }
            return make_rres_i32_ok(AXML_END_DOCUMENT);
        }
    }
    return orig_AXMLParser_get_event_type(parser);
}

static struct RResI32 my_AXMLParser_next(void *parser) {
    if (t_axml_inject_enabled) {
        if (t_axml_state == AXML_STATE_PASSTHROUGH) {
            struct RResI32 res = orig_AXMLParser_next(parser);
            if (res.tag == 0 && res.val == AXML_END_DOCUMENT) {
                t_axml_parser = parser;
                t_axml_state = AXML_STATE_SYNTH_START;
                return make_rres_i32_ok(AXML_START_TAG);
            }
            return res;
        }
        if (parser == t_axml_parser) {
            if (t_axml_state == AXML_STATE_SYNTH_START) {
                t_axml_state = AXML_STATE_SYNTH_END;
                return make_rres_i32_ok(AXML_END_TAG);
            }
            if (t_axml_state == AXML_STATE_SYNTH_END) {
                t_axml_state = AXML_STATE_SYNTH_END_DOC;
                return make_rres_i32_ok(AXML_END_DOCUMENT);
            }
            return make_rres_i32_ok(AXML_END_DOCUMENT);
        }
    }
    return orig_AXMLParser_next(parser);
}

static struct RResOptRStr my_AXMLParser_get_name(void *parser) {
    if (t_axml_inject_enabled && parser == t_axml_parser &&
        (t_axml_state == AXML_STATE_SYNTH_START || t_axml_state == AXML_STATE_SYNTH_END)) {
        return make_rres_opt_rstr_some("entity");
    }
    return orig_AXMLParser_get_name(parser);
}

static struct RResI32 my_AXMLParser_get_attribute_count(void *parser) {
    if (t_axml_inject_enabled && parser == t_axml_parser) {
        if (t_axml_state == AXML_STATE_SYNTH_START) {
            return make_rres_i32_ok(4);
        }
        return make_rres_i32_ok(0);
    }
    return orig_AXMLParser_get_attribute_count(parser);
}

static struct RResOptRStr my_AXMLParser_get_attribute_name(void *parser, int32_t idx) {
    if (t_axml_inject_enabled && parser == t_axml_parser && t_axml_state == AXML_STATE_SYNTH_START) {
        if (idx >= 0 && idx < 4) {
            return make_rres_opt_rstr_some(kSynthAttrNames[idx]);
        }
        return make_rres_opt_rstr_none();
    }
    return orig_AXMLParser_get_attribute_name(parser, idx);
}

static struct RResOptRStr my_AXMLParser_get_attribute_value(void *parser, int32_t idx) {
    if (t_axml_inject_enabled && parser == t_axml_parser && t_axml_state == AXML_STATE_SYNTH_START) {
        if (idx >= 0 && idx < 4) {
            return make_rres_opt_rstr_some(kSynthAttrValues[idx]);
        }
        return make_rres_opt_rstr_none();
    }
    return orig_AXMLParser_get_attribute_value(parser, idx);
}

static void my_load_app_config(void *sret,
                               struct RustString *pkg,
                               struct RustString *target_entities) {
    if (pkg != NULL && target_entities != NULL) {
        LOGI("load_app_config pkg='%.*s' target='%.*s'",
             (int)pkg->len, pkg->ptr ? (const char *)pkg->ptr : "",
             (int)target_entities->len, target_entities->ptr ? (const char *)target_entities->ptr : "");
    }

    if (pkg != NULL && target_entities != NULL &&
        bytes_eq_cstr(pkg->ptr, pkg->len, SECURITY_CENTER_PKG) &&
        bytes_contains_cstr(target_entities->ptr, target_entities->len, SECURITY_CENTER_DOCK_ENTITY) &&
        !bytes_contains_cstr(target_entities->ptr, target_entities->len, ENTITY_TYPE_PREV_APP)) {
        ensure_resources_frb_hooked();

        size_t add_len = 1 + strlen(ENTITY_TYPE_PREV_APP);
        size_t new_len = target_entities->len + add_len;
        uint8_t *new_buf = (uint8_t *)malloc(new_len);
        if (new_buf != NULL) {
            if (target_entities->len > 0 && target_entities->ptr != NULL) {
                memcpy(new_buf, target_entities->ptr, target_entities->len);
            }
            new_buf[target_entities->len] = '|';
            memcpy(new_buf + target_entities->len + 1,
                   ENTITY_TYPE_PREV_APP,
                   strlen(ENTITY_TYPE_PREV_APP));

            if (target_entities->cap != 0 && target_entities->ptr != NULL) {
                free(target_entities->ptr);
            }
            struct RustString new_target = {
                .cap = new_len,
                .ptr = new_buf,
                .len = new_len,
            };

            bool prev_enabled = t_axml_inject_enabled;
            int prev_state = t_axml_state;
            void *prev_parser = t_axml_parser;

            t_axml_inject_enabled = true;
            t_axml_state = AXML_STATE_PASSTHROUGH;
            t_axml_parser = NULL;

            LOGI("injecting %s into %s entity_config.xml", ENTITY_TYPE_PREV_APP, SECURITY_CENTER_PKG);
            orig_load_app_config(sret, pkg, &new_target);

            LOGI("injection finished (final axml_state=%d)", t_axml_state);
            t_axml_inject_enabled = prev_enabled;
            t_axml_state = prev_state;
            t_axml_parser = prev_parser;
            return;
        }
        LOGW("malloc failed for widened target_entities");
    }

    orig_load_app_config(sret, pkg, target_entities);
}

/* ---------------- Gesture & Settings Interception Hooks ---------------- */

static void *my_content_resolver_new(void *runtime_ctx) {
    if (runtime_ctx != NULL) {
        void *arc = *(void *const *)runtime_ctx;
        if (arc != NULL) {
            if (t_in_read_side_slide) {
                atomic_store(&g_runtime_arc, arc);
            } else {
                void *expected = NULL;
                atomic_compare_exchange_strong(&g_runtime_arc, &expected, arc);
            }
        }
    }
    return orig_content_resolver_new(runtime_ctx);
}

static struct RResRStr my_settings_global_get_string(void *cr, const char *key, size_t key_len) {
    struct RResRStr res = orig_settings_global_get_string(cr, key, key_len);
    if (t_in_read_side_slide &&
        bytes_eq_cstr((const uint8_t *)key, key_len, "SideSlideHold") &&
        res.tag == 0 &&
        bytes_eq_cstr(res.str.data, res.str.len, ENTITY_TYPE_PREV_APP)) {
        t_saw_quick_switch = true;
    }
    return res;
}

static uint8_t my_read_from_settings(void) {
    bool prev_in = t_in_read_side_slide;
    bool prev_saw = t_saw_quick_switch;

    t_in_read_side_slide = true;
    t_saw_quick_switch = false;

    uint8_t ret = orig_read_from_settings();
    bool is_quick_switch = t_saw_quick_switch;

    t_in_read_side_slide = prev_in;
    t_saw_quick_switch = prev_saw;

    if (is_quick_switch) {
        bool was = atomic_exchange(&g_quick_switch_mode, true);
        if (!was) {
            LOGI("SideSlideHold mode -> QuickSwitchLastApp (emulating IntentBall)");
        }
        return HOLD_ACTION_INTENT_BALL;
    }

    bool was = atomic_exchange(&g_quick_switch_mode, false);
    if (was) {
        atomic_store(&g_pending_switch, false);
        LOGI("SideSlideHold mode -> native action=%u", ret);
    }
    return ret;
}

static uint8_t my_start_voice_service(const char *func_ptr,
                                      size_t func_len,
                                      const char *sess_ptr,
                                      size_t sess_len,
                                      const char *action_ptr,
                                      size_t action_len) {
    if (!atomic_load(&g_quick_switch_mode)) {
        return orig_start_voice_service(func_ptr, func_len, sess_ptr, sess_len,
                                        action_ptr, action_len);
    }

    if (bytes_eq_cstr((const uint8_t *)action_ptr, action_len, "start")) {
        atomic_store(&g_pause_ts_ms, now_monotonic_ms());
        atomic_store(&g_pending_switch, true);
        perform_haptic_feedback();
        LOGI("hold start intercepted (func='%.*s')", (int)func_len, func_ptr ? func_ptr : "");
        return 1;
    }

    if (bytes_eq_cstr((const uint8_t *)action_ptr, action_len, "up") ||
        bytes_eq_cstr((const uint8_t *)action_ptr, action_len, "cancel")) {
        if (atomic_exchange(&g_pending_switch, false)) {
            int64_t age = now_monotonic_ms() - atomic_load(&g_pause_ts_ms);
            if (age >= 0 && age < PENDING_SWITCH_MAX_AGE_MS) {
                LOGI("hold release intercepted (action='%.*s' age=%lldms) -> switching",
                     (int)action_len, action_ptr ? action_ptr : "", (long long)age);
                schedule_switch_to_previous_app();
            } else {
                LOGI("hold release expired (age=%lldms), ignoring", (long long)age);
            }
        }
        return 1;
    }

    return 1;
}

static void my_pause_reset(void *self) {
    if (atomic_load(&g_pending_switch)) {
        atomic_store(&g_pending_switch, false);
        LOGI("pause detector reset -> cleared pending switch");
    }
    orig_pause_reset(self);
}

/* ---------------- .gnu_debugdata Symbol Resolver ---------------- */

struct TargetSyms {
    void *read_from_settings;
    void *start_voice_service;
    void *pause_reset;
    void *load_app_config;
};

static bool is_valid_func_sym_name(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    if (strstr(name, "vtable") != NULL ||
        strstr(name, "drop_glue") != NULL ||
        strstr(name, "closure") != NULL) {
        return false;
    }
    return true;
}

static void match_target_symbol(const char *name, void *addr, struct TargetSyms *out) {
    if (!is_valid_func_sym_name(name) || addr == NULL) {
        return;
    }
    if (out->read_from_settings == NULL &&
        strstr(name, "side_slide_hold_config") != NULL &&
        strstr(name, "SideSlideHoldAction") != NULL &&
        strstr(name, "read_from_settings") != NULL) {
        out->read_from_settings = addr;
        LOGI("resolved read_from_settings=%p (%s)", addr, name);
        return;
    }
    if (out->start_voice_service == NULL &&
        strstr(name, "intent_ball_helper") != NULL &&
        strstr(name, "start_voice_service") != NULL) {
        out->start_voice_service = addr;
        LOGI("resolved start_voice_service=%p (%s)", addr, name);
        return;
    }
    if (out->pause_reset == NULL &&
        strstr(name, "intent_ball_pause_detector") != NULL &&
        strstr(name, "IntentBallPauseDetector") != NULL &&
        strstr(name, "5reset") != NULL) {
        out->pause_reset = addr;
        LOGI("resolved pause_reset=%p (%s)", addr, name);
        return;
    }
    if (out->load_app_config == NULL &&
        strstr(name, "nav_app_config_load_helper") != NULL &&
        strstr(name, "load_app_config") != NULL) {
        out->load_app_config = addr;
        LOGI("resolved load_app_config=%p (%s)", addr, name);
        return;
    }
}

static bool target_syms_core_complete(const struct TargetSyms *s) {
    return s->read_from_settings != NULL &&
           s->start_voice_service != NULL &&
           s->load_app_config != NULL;
}

static bool target_syms_all_complete(const struct TargetSyms *s) {
    return target_syms_core_complete(s) && s->pause_reset != NULL;
}

static bool for_each_sym_cb(const char *name, void *addr, size_t size, void *data) {
    (void)size;
    struct TargetSyms *out = (struct TargetSyms *)data;
    match_target_symbol(name, addr, out);
    return !target_syms_all_complete(out);
}

/* 7-Zip LZMA SDK ABI exported by /system/lib64/liblzma.so */
struct ISzAlloc {
    void *(*Alloc)(const struct ISzAlloc *p, size_t size);
    void (*Free)(const struct ISzAlloc *p, void *address);
};

typedef void (*fn_CrcGenerateTable_t)(void);
typedef void (*fn_Crc64GenerateTable_t)(void);
typedef void (*fn_XzUnpacker_Construct_t)(void *p, const struct ISzAlloc *alloc);
typedef void (*fn_XzUnpacker_Init_t)(void *p);
typedef int (*fn_XzUnpacker_Code_t)(void *p,
                                    uint8_t *dest,
                                    size_t *destLen,
                                    const uint8_t *src,
                                    size_t *srcLen,
                                    int srcWasFinished,
                                    int finishMode,
                                    int *status);
typedef void (*fn_XzUnpacker_Free_t)(void *p);
typedef int (*fn_XzUnpacker_IsStreamWasFinished_t)(const void *p);

static void *sz_alloc_fn(const struct ISzAlloc *p, size_t size) {
    (void)p;
    return size == 0 ? NULL : malloc(size);
}

static void sz_free_fn(const struct ISzAlloc *p, void *address) {
    (void)p;
    free(address);
}

static pthread_once_t g_lzma_crc_once = PTHREAD_ONCE_INIT;
static fn_CrcGenerateTable_t g_crc_gen = NULL;
static fn_Crc64GenerateTable_t g_crc64_gen = NULL;

static void init_lzma_crc_tables(void) {
    if (g_crc_gen != NULL) {
        g_crc_gen();
    }
    if (g_crc64_gen != NULL) {
        g_crc64_gen();
    }
}

static uint8_t *decompress_xz_with_system_liblzma(const uint8_t *in_buf,
                                                  size_t in_len,
                                                  size_t *out_len) {
    const char *lzma_path = "/system/lib64/liblzma.so";
    fn_CrcGenerateTable_t crc_gen =
        (fn_CrcGenerateTable_t)resolve_public_sym(lzma_path, "CrcGenerateTable");
    fn_Crc64GenerateTable_t crc64_gen =
        (fn_Crc64GenerateTable_t)resolve_public_sym(lzma_path, "Crc64GenerateTable");
    fn_XzUnpacker_Construct_t xz_construct =
        (fn_XzUnpacker_Construct_t)resolve_public_sym(lzma_path, "XzUnpacker_Construct");
    fn_XzUnpacker_Init_t xz_init =
        (fn_XzUnpacker_Init_t)resolve_public_sym(lzma_path, "XzUnpacker_Init");
    fn_XzUnpacker_Code_t xz_code =
        (fn_XzUnpacker_Code_t)resolve_public_sym(lzma_path, "XzUnpacker_Code");
    fn_XzUnpacker_Free_t xz_free =
        (fn_XzUnpacker_Free_t)resolve_public_sym(lzma_path, "XzUnpacker_Free");
    fn_XzUnpacker_IsStreamWasFinished_t xz_finished =
        (fn_XzUnpacker_IsStreamWasFinished_t)resolve_public_sym(
            lzma_path, "XzUnpacker_IsStreamWasFinished");

    if (!xz_construct || !xz_init || !xz_code || !xz_free || !xz_finished) {
        LOGW("liblzma.so XzUnpacker symbols missing");
        return NULL;
    }

    g_crc_gen = crc_gen;
    g_crc64_gen = crc64_gen;
    pthread_once(&g_lzma_crc_once, init_lzma_crc_tables);

    uint8_t *unpacker = (uint8_t *)calloc(1, 4096);
    if (unpacker == NULL) {
        return NULL;
    }
    struct ISzAlloc alloc = {sz_alloc_fn, sz_free_fn};
    xz_construct(unpacker, &alloc);
    xz_init(unpacker);

    size_t out_cap = 2u * 1024u * 1024u;
    const size_t max_cap = 32u * 1024u * 1024u;
    uint8_t *out_buf = (uint8_t *)malloc(out_cap);
    if (out_buf == NULL) {
        xz_free(unpacker);
        free(unpacker);
        return NULL;
    }

    size_t in_pos = 0;
    size_t out_pos = 0;
    bool ok = false;

    for (;;) {
        if (out_cap - out_pos < 256u * 1024u) {
            if (out_cap >= max_cap) {
                LOGW("XZ decompression exceeded %zu bytes", max_cap);
                break;
            }
            size_t new_cap = out_cap * 2;
            if (new_cap > max_cap) {
                new_cap = max_cap;
            }
            uint8_t *grown = (uint8_t *)realloc(out_buf, new_cap);
            if (grown == NULL) {
                break;
            }
            out_buf = grown;
            out_cap = new_cap;
        }

        size_t in_chunk = in_len - in_pos;
        size_t out_chunk = out_cap - out_pos;
        int status = 0;
        int rc = xz_code(unpacker,
                         out_buf + out_pos,
                         &out_chunk,
                         in_buf + in_pos,
                         &in_chunk,
                         1 /* srcWasFinished */,
                         0 /* CODER_FINISH_ANY */,
                         &status);
        in_pos += in_chunk;
        out_pos += out_chunk;

        if (rc != 0) {
            LOGW("XzUnpacker_Code failed rc=%d status=%d", rc, status);
            break;
        }
        /* CODER_STATUS_FINISHED_WITH_MARK == 1 */
        if (status == 1 || xz_finished(unpacker)) {
            ok = true;
            break;
        }
        if (in_chunk == 0 && out_chunk == 0) {
            if (in_pos == in_len) {
                ok = out_pos > 0;
            }
            break;
        }
    }

    xz_free(unpacker);
    free(unpacker);

    if (!ok) {
        free(out_buf);
        return NULL;
    }
    *out_len = out_pos;
    return out_buf;
}

static bool pread_all(int fd, void *buf, size_t len, uint64_t offset) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pread(fd, p + done, len - done, (off_t)(offset + done));
        if (n <= 0) {
            return false;
        }
        done += (size_t)n;
    }
    return true;
}

static bool find_mapping_for_base(void *base_addr,
                                  char *path_out,
                                  size_t path_cap,
                                  uint64_t *file_off_out) {
    FILE *fp = fopen("/proc/self/maps", "r");
    if (fp == NULL) {
        return false;
    }
    uintptr_t target = (uintptr_t)base_addr;
    char line[1024];
    bool found = false;
    while (fgets(line, sizeof(line), fp) != NULL) {
        unsigned long long start = 0;
        unsigned long long end = 0;
        unsigned long long off = 0;
        char perms[8] = {0};
        char path[512] = {0};
        int n = sscanf(line, "%llx-%llx %7s %llx %*s %*s %511[^\n]",
                       &start, &end, perms, &off, path);
        if (n >= 5 && start == (unsigned long long)target && path[0] == '/') {
            strncpy(path_out, path, path_cap - 1);
            path_out[path_cap - 1] = '\0';
            *file_off_out = (uint64_t)off;
            found = true;
            break;
        }
    }
    fclose(fp);
    return found;
}

static void resolve_from_elf_debugdata(void *base_addr, struct TargetSyms *out) {
    char map_path[512];
    uint64_t base_off = 0;
    if (!find_mapping_for_base(base_addr, map_path, sizeof(map_path), &base_off)) {
        LOGW("mapping not found for base=%p", base_addr);
        return;
    }

    int fd = open(map_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        LOGW("open(%s) failed", map_path);
        return;
    }

    Elf64_Ehdr ehdr;
    if (!pread_all(fd, &ehdr, sizeof(ehdr), base_off) ||
        memcmp(ehdr.e_ident, ELFMAG, SELFMAG) != 0 ||
        ehdr.e_ident[EI_CLASS] != ELFCLASS64 ||
        ehdr.e_shentsize != sizeof(Elf64_Shdr) ||
        ehdr.e_phentsize != sizeof(Elf64_Phdr) ||
        ehdr.e_shnum == 0 || ehdr.e_shstrndx >= ehdr.e_shnum) {
        LOGW("invalid ELF64 header at %s+0x%llx", map_path, (unsigned long long)base_off);
        close(fd);
        return;
    }

    /* Compute load_bias from lowest PT_LOAD p_vaddr */
    uint64_t min_vaddr = UINT64_MAX;
    for (uint16_t i = 0; i < ehdr.e_phnum; i++) {
        Elf64_Phdr ph;
        if (!pread_all(fd, &ph, sizeof(ph), base_off + ehdr.e_phoff + (uint64_t)i * ehdr.e_phentsize)) {
            close(fd);
            return;
        }
        if (ph.p_type == PT_LOAD && ph.p_vaddr < min_vaddr) {
            min_vaddr = ph.p_vaddr;
        }
    }
    if (min_vaddr == UINT64_MAX) {
        min_vaddr = 0;
    }
    uintptr_t load_bias = (uintptr_t)base_addr - (uintptr_t)min_vaddr;

    size_t sh_bytes = (size_t)ehdr.e_shnum * sizeof(Elf64_Shdr);
    Elf64_Shdr *shdrs = (Elf64_Shdr *)malloc(sh_bytes);
    if (shdrs == NULL || !pread_all(fd, shdrs, sh_bytes, base_off + ehdr.e_shoff)) {
        free(shdrs);
        close(fd);
        return;
    }

    Elf64_Shdr *shstr_hdr = &shdrs[ehdr.e_shstrndx];
    if (shstr_hdr->sh_size == 0 || shstr_hdr->sh_size > 1024u * 1024u) {
        free(shdrs);
        close(fd);
        return;
    }
    char *shstr = (char *)malloc(shstr_hdr->sh_size);
    if (shstr == NULL || !pread_all(fd, shstr, shstr_hdr->sh_size, base_off + shstr_hdr->sh_offset)) {
        free(shstr);
        free(shdrs);
        close(fd);
        return;
    }

    uint64_t dbg_off = 0;
    uint64_t dbg_sz = 0;
    for (uint16_t i = 0; i < ehdr.e_shnum; i++) {
        uint32_t name_off = shdrs[i].sh_name;
        if (name_off < shstr_hdr->sh_size &&
            strcmp(shstr + name_off, ".gnu_debugdata") == 0) {
            dbg_off = shdrs[i].sh_offset;
            dbg_sz = shdrs[i].sh_size;
            break;
        }
    }
    free(shstr);
    free(shdrs);

    if (dbg_sz == 0 || dbg_sz > 16u * 1024u * 1024u) {
        LOGW(".gnu_debugdata missing or too large (sz=%llu) in %s+0x%llx",
             (unsigned long long)dbg_sz, map_path, (unsigned long long)base_off);
        close(fd);
        return;
    }

    uint8_t *xz_buf = (uint8_t *)malloc(dbg_sz);
    if (xz_buf == NULL || !pread_all(fd, xz_buf, dbg_sz, base_off + dbg_off)) {
        free(xz_buf);
        close(fd);
        return;
    }
    close(fd);

    size_t elf_len = 0;
    uint8_t *elf_buf = decompress_xz_with_system_liblzma(xz_buf, dbg_sz, &elf_len);
    free(xz_buf);
    if (elf_buf == NULL || elf_len < sizeof(Elf64_Ehdr)) {
        LOGW("failed to decompress .gnu_debugdata (%llu bytes)", (unsigned long long)dbg_sz);
        free(elf_buf);
        return;
    }

    const Elf64_Ehdr *de = (const Elf64_Ehdr *)elf_buf;
    if (memcmp(de->e_ident, ELFMAG, SELFMAG) != 0 ||
        de->e_ident[EI_CLASS] != ELFCLASS64 ||
        de->e_shentsize != sizeof(Elf64_Shdr) ||
        de->e_shoff + (uint64_t)de->e_shnum * sizeof(Elf64_Shdr) > elf_len) {
        LOGW("decompressed .gnu_debugdata is not valid ELF64");
        free(elf_buf);
        return;
    }

    const Elf64_Shdr *dsh = (const Elf64_Shdr *)(elf_buf + de->e_shoff);
    for (uint16_t i = 0; i < de->e_shnum; i++) {
        if (dsh[i].sh_type != SHT_SYMTAB) {
            continue;
        }
        uint32_t str_idx = dsh[i].sh_link;
        if (str_idx >= de->e_shnum ||
            dsh[i].sh_offset + dsh[i].sh_size > elf_len ||
            dsh[str_idx].sh_offset + dsh[str_idx].sh_size > elf_len) {
            continue;
        }
        size_t count = dsh[i].sh_size / sizeof(Elf64_Sym);
        const Elf64_Sym *syms = (const Elf64_Sym *)(elf_buf + dsh[i].sh_offset);
        const char *strtab = (const char *)(elf_buf + dsh[str_idx].sh_offset);
        size_t str_sz = dsh[str_idx].sh_size;

        for (size_t j = 0; j < count; j++) {
            if (ELF64_ST_TYPE(syms[j].st_info) != STT_FUNC || syms[j].st_value == 0) {
                continue;
            }
            if (syms[j].st_name >= str_sz) {
                continue;
            }
            const char *name = strtab + syms[j].st_name;
            void *addr = (void *)(load_bias + (uintptr_t)syms[j].st_value);
            match_target_symbol(name, addr, out);
            if (target_syms_all_complete(out)) {
                break;
            }
        }
    }

    free(elf_buf);
}

static void resolve_target_symbols(void *base_addr, const char *dli_fname, struct TargetSyms *out) {
    memset(out, 0, sizeof(*out));

    /* Tier 1: Zygisk Next native resolver (works for unpacked .so) */
    if (g_api != NULL && g_api->newSymbolResolver != NULL && g_api->forEachSymbols != NULL) {
        const char *candidates[2] = {dli_fname, "libapp_launcher.so"};
        for (int i = 0; i < 2 && !target_syms_core_complete(out); i++) {
            if (candidates[i] == NULL || candidates[i][0] == '\0') {
                continue;
            }
            struct ZnSymbolResolver *res = g_api->newSymbolResolver(candidates[i], base_addr);
            if (res != NULL) {
                g_api->forEachSymbols(res, for_each_sym_cb, out);
                g_api->freeSymbolResolver(res);
            }
        }
    }

    /* Tier 2: Direct APK-embedded .gnu_debugdata XZ parser */
    if (!target_syms_core_complete(out)) {
        LOGI("falling back to APK .gnu_debugdata resolver for base=%p", base_addr);
        resolve_from_elf_debugdata(base_addr, out);
    }
}

/* ---------------- Hook Installation ---------------- */

static void hook_app_launcher(void *handle, void *base_addr, const char *dli_fname) {
    if (base_addr == NULL) {
        if (handle != NULL) {
            void *sym = dlsym(handle, "app_entry_point");
            Dl_info info;
            if (sym != NULL && dladdr(sym, &info) != 0 && info.dli_fbase != NULL) {
                base_addr = info.dli_fbase;
                if (dli_fname == NULL) {
                    dli_fname = info.dli_fname;
                }
            }
        }
        if (base_addr == NULL && g_api != NULL && g_api->newSymbolResolver != NULL) {
            struct ZnSymbolResolver *res = g_api->newSymbolResolver("libapp_launcher.so", NULL);
            if (res != NULL) {
                base_addr = g_api->getBaseAddress(res);
                g_api->freeSymbolResolver(res);
            }
        }
    }
    if (base_addr == NULL) {
        return;
    }

    pthread_mutex_lock(&g_hook_lock);
    if (g_launcher_hooked) {
        pthread_mutex_unlock(&g_hook_lock);
        return;
    }
    g_launcher_hooked = true;
    pthread_mutex_unlock(&g_hook_lock);

    struct TargetSyms syms;
    resolve_target_symbols(base_addr, dli_fname, &syms);

    /* Always install runtime context capture & settings observation PLT hooks */
    int rc_cr = g_api->pltHook(base_addr, "content_resolver_new",
                               (void *)my_content_resolver_new,
                               (void **)&orig_content_resolver_new);
    int rc_gs = g_api->pltHook(base_addr, "settings_global_get_string",
                               (void *)my_settings_global_get_string,
                               (void **)&orig_settings_global_get_string);

    /* AXMLParser PLT hooks */
    int rc_ax_et = g_api->pltHook(base_addr, "AXMLParser_get_event_type",
                                  (void *)my_AXMLParser_get_event_type,
                                  (void **)&orig_AXMLParser_get_event_type);
    int rc_ax_nx = g_api->pltHook(base_addr, "AXMLParser_next",
                                  (void *)my_AXMLParser_next,
                                  (void **)&orig_AXMLParser_next);
    int rc_ax_nm = g_api->pltHook(base_addr, "AXMLParser_get_name",
                                  (void *)my_AXMLParser_get_name,
                                  (void **)&orig_AXMLParser_get_name);
    int rc_ax_ac = g_api->pltHook(base_addr, "AXMLParser_get_attribute_count",
                                  (void *)my_AXMLParser_get_attribute_count,
                                  (void **)&orig_AXMLParser_get_attribute_count);
    int rc_ax_an = g_api->pltHook(base_addr, "AXMLParser_get_attribute_name",
                                  (void *)my_AXMLParser_get_attribute_name,
                                  (void **)&orig_AXMLParser_get_attribute_name);
    int rc_ax_av = g_api->pltHook(base_addr, "AXMLParser_get_attribute_value",
                                  (void *)my_AXMLParser_get_attribute_value,
                                  (void **)&orig_AXMLParser_get_attribute_value);

    /* Resources PLT hooks on libapp_launcher.so */
    int rc_rid = g_api->pltHook(base_addr, "Resources_get_identifier",
                                (void *)my_res_get_id_launcher,
                                (void **)&orig_res_get_id_launcher);
    int rc_ridp = g_api->pltHook(base_addr, "Resources_get_identifier_with_package_name",
                                 (void *)my_res_get_id_pkg_launcher,
                                 (void **)&orig_res_get_id_pkg_launcher);
    int rc_rtxt = g_api->pltHook(base_addr, "Resources_get_text",
                                 (void *)my_res_get_text_launcher,
                                 (void **)&orig_res_get_text_launcher);

    /* Inline hooks on internal Rust functions */
    int rc_in_load = ZN_FAILED;
    int rc_in_read = ZN_FAILED;
    int rc_in_voice = ZN_FAILED;
    int rc_in_reset = ZN_FAILED;

    if (syms.load_app_config != NULL && rc_ax_et == ZN_SUCCESS && rc_ax_nx == ZN_SUCCESS &&
        rc_ax_nm == ZN_SUCCESS && rc_ax_ac == ZN_SUCCESS && rc_ax_an == ZN_SUCCESS &&
        rc_ax_av == ZN_SUCCESS) {
        rc_in_load = g_api->inlineHook(syms.load_app_config,
                                       (void *)my_load_app_config,
                                       (void **)&orig_load_app_config);
    }
    if (syms.read_from_settings != NULL && rc_gs == ZN_SUCCESS) {
        rc_in_read = g_api->inlineHook(syms.read_from_settings,
                                       (void *)my_read_from_settings,
                                       (void **)&orig_read_from_settings);
    }
    if (syms.start_voice_service != NULL) {
        rc_in_voice = g_api->inlineHook(syms.start_voice_service,
                                        (void *)my_start_voice_service,
                                        (void **)&orig_start_voice_service);
    }
    if (syms.pause_reset != NULL) {
        rc_in_reset = g_api->inlineHook(syms.pause_reset,
                                        (void *)my_pause_reset,
                                        (void **)&orig_pause_reset);
    }

    LOGI("hooked libapp_launcher.so base=%p plt(cr=%d gs=%d ax=%d,%d,%d,%d,%d,%d res=%d,%d,%d) "
         "inline(load=%d read=%d voice=%d reset=%d)",
         base_addr, rc_cr, rc_gs, rc_ax_et, rc_ax_nx, rc_ax_nm, rc_ax_ac, rc_ax_an, rc_ax_av,
         rc_rid, rc_ridp, rc_rtxt, rc_in_load, rc_in_read, rc_in_voice, rc_in_reset);

    ensure_resources_frb_hooked();
}

static void maybe_hook_loaded_library(const char *filename, void *handle) {
    if (handle == NULL) {
        return;
    }
    if (!g_launcher_hooked) {
        if (filename != NULL && strstr(filename, "libapp_launcher.so") != NULL) {
            hook_app_launcher(handle, NULL, filename);
        } else if (filename == NULL || strstr(filename, ".apk") != NULL ||
                   strstr(filename, "launcher") != NULL) {
            void *sym = dlsym(handle, "app_entry_point");
            Dl_info info;
            if (sym != NULL && dladdr(sym, &info) != 0 && info.dli_fbase != NULL) {
                hook_app_launcher(handle, info.dli_fbase, info.dli_fname);
            }
        }
    }
    if (!g_resfrb_hooked) {
        if (filename != NULL && strstr(filename, "libresources_frb.so") != NULL) {
            hook_resources_frb(handle, NULL);
        } else if (filename == NULL || strstr(filename, ".apk") != NULL ||
                   strstr(filename, "resources") != NULL) {
            void *sym = dlsym(handle, "HyperTheme_generate_resources");
            Dl_info info;
            if (sym != NULL && dladdr(sym, &info) != 0 && info.dli_fbase != NULL) {
                hook_resources_frb(handle, info.dli_fbase);
            }
        }
    }
}

#define DEFINE_DLOPEN_HOOK(tag)                                                        \
    static fn_dlopen_t orig_dlopen_##tag = NULL;                                       \
    static fn_android_dlopen_ext_t orig_android_dlopen_ext_##tag = NULL;               \
    static void *my_dlopen_##tag(const char *filename, int flags) {                    \
        void *ret = orig_dlopen_##tag(filename, flags);                                \
        maybe_hook_loaded_library(filename, ret);                                      \
        return ret;                                                                    \
    }                                                                                  \
    static void *my_android_dlopen_ext_##tag(const char *filename, int flags,          \
                                             const android_dlextinfo *extinfo) {       \
        void *ret = orig_android_dlopen_ext_##tag(filename, flags, extinfo);           \
        maybe_hook_loaded_library(filename, ret);                                      \
        return ret;                                                                    \
    }

DEFINE_DLOPEN_HOOK(spawner)
DEFINE_DLOPEN_HOOK(flutter)
DEFINE_DLOPEN_HOOK(sys)

struct DlCallerTarget {
    const char *path;
    fn_dlopen_t dlopen_hook;
    fn_dlopen_t *dlopen_orig;
    fn_android_dlopen_ext_t dlext_hook;
    fn_android_dlopen_ext_t *dlext_orig;
};

static void hook_dlopen_callers(void) {
    static const struct DlCallerTarget targets[] = {
        {
            "/system_ext/bin/hyos_spawner",
            my_dlopen_spawner,
            &orig_dlopen_spawner,
            my_android_dlopen_ext_spawner,
            &orig_android_dlopen_ext_spawner,
        },
        {
            "/system_ext/lib64/libhyper_os_flutter.so",
            my_dlopen_flutter,
            &orig_dlopen_flutter,
            my_android_dlopen_ext_flutter,
            &orig_android_dlopen_ext_flutter,
        },
        {
            "/system_ext/lib64/libhyper_os_sys.dylib.so",
            my_dlopen_sys,
            &orig_dlopen_sys,
            my_android_dlopen_ext_sys,
            &orig_android_dlopen_ext_sys,
        },
    };

    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        struct ZnSymbolResolver *res = g_api->newSymbolResolver(targets[i].path, NULL);
        if (res == NULL) {
            LOGW("newSymbolResolver failed for %s", targets[i].path);
            continue;
        }
        void *base = g_api->getBaseAddress(res);
        g_api->freeSymbolResolver(res);
        if (base == NULL) {
            LOGW("getBaseAddress returned NULL for %s", targets[i].path);
            continue;
        }
        int rc_dl = g_api->pltHook(base, "dlopen",
                                   (void *)targets[i].dlopen_hook,
                                   (void **)targets[i].dlopen_orig);
        int rc_ext = g_api->pltHook(base, "android_dlopen_ext",
                                    (void *)targets[i].dlext_hook,
                                    (void **)targets[i].dlext_orig);
        LOGI("hooked loader %s base=%p dlopen=%d dlext=%d",
             targets[i].path, base, rc_dl, rc_ext);
    }
}

static void on_app_specialized(const struct ZnHyosAppSpecializeArgs *args) {
    if (args == NULL || args->process_name == NULL) {
        return;
    }
    if (strcmp(args->process_name, TARGET_PROCESS) != 0) {
        return;
    }
    LOGI("specialized %s (pkg=%s), installing loader hooks",
         args->process_name, args->package_name ? args->package_name : "");

    hook_app_launcher(NULL, NULL, NULL);
    ensure_resources_frb_hooked();
    if (!g_launcher_hooked || !g_resfrb_hooked) {
        hook_dlopen_callers();
    }
}

static const struct ZygiskNextHyosModule hyos_module = {
    .target_api_version = ZYGISK_NEXT_HYOS_API_VERSION,
    .onAppSpecialized = on_app_specialized,
};

static void on_module_loaded(void *self_handle, const struct ZygiskNextAPI *api) {
    (void)self_handle;
    g_api = api;
    if (api == NULL || api->getRuntime == NULL) {
        return;
    }
    const struct ZygiskNextRuntime *runtime = api->getRuntime();
    if (runtime == NULL || runtime->type != ZN_RUNTIME_HYOS ||
        runtime->api_version < ZYGISK_NEXT_HYOS_API_VERSION) {
        return;
    }
    int rc = runtime->registerModule(&hyos_module);
    LOGI("registered HyOS module rc=%d", rc);
}

__attribute__((visibility("default"), unused)) struct ZygiskNextModule zn_module = {
    .target_api_version = ZYGISK_NEXT_API_VERSION,
    .onModuleLoaded = on_module_loaded,
};
