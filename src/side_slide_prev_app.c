/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 KonAyame774
 *
 * HyperOS Side Slide Prev App — native Zygisk Next HyOS Runtime module.
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */
#define _GNU_SOURCE
#include <android/dlext.h>
#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include "zn_hyos_abi.h"

#define LOG_TAG "SideSlidePrevApp"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

#define TARGET_PROCESS "com.miui.home"
#define HOME_PKG "com.miui.home"
#define ENTITY_TYPE_PREV_APP "QuickSwitchLastApp"
#define SECURITY_CENTER_PKG "com.miui.securitycenter"
#define SECURITY_CENTER_DOCK_ENTITY "SecurityCenterGlobalDock"
#define META_KEY_SUPPORT_SIDE_SLIDE "support_slide_side_hold"
#define META_KEY_WAKEUP_VERSION "ShortcutKeyWakeUpVersion"
#define MIN_SIDE_SLIDE_WAKEUP_VERSION 5
#define SETTINGS_KEY_HOLD_DELAY "side_slide_prev_app_delay_ms"
#define SETTINGS_KEY_SHOW_ICON "side_slide_prev_app_show_icon"
#define DEFAULT_HOLD_DELAY_MS 250
#define MIN_HOLD_DELAY_MS 50
#define MAX_HOLD_DELAY_MS 2000
#define HOLD_FALLBACK_EXTRA_MS 400
#define DELAY_POLL_INTERVAL_MS 250LL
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

/* Icon preview constants */
#define ICON_OUT_SIZE 96
#define ICON_CACHE_CAP 8
#define ICON_MAX_SRC_DIM 2048
#define ICON_MAX_FILE_BYTES (2u * 1024u * 1024u)
#define BITMAP_CONFIG_ARGB_8888 5
#define BITMAP_DEFAULT_DENSITY 160
#define PAINT_STYLE_FILL 0
#define PAINT_STYLE_STROKE 1
#define MIUI_MOD_ICONS_DIR "/product/media/theme/miui_mod_icons"

/* Worker thread task flags */
#define WORKER_FLAG_PRELOAD (1u << 0)
#define WORKER_FLAG_SWITCH  (1u << 1)

/* ---------------- Verified ABI Structs ---------------- */

/* Rust &str / byte slice returned in (x0, x1) or referenced via pointer */
struct StrSlice {
    const char *ptr;
    size_t len;
};

struct ByteSlice {
    const uint8_t *ptr;
    size_t len;
};

/* Return struct of hyper_foundation::resources_util::get_resources */
struct GetResourcesRet {
    uint64_t is_err;
    void *val;
};

/* GestureBackArrowView::calculate_positions output (16 bytes) */
struct ArrowPositions {
    float bg_left;
    float bg_right;
    float arrow_left;
    float arrow_right;
};
_Static_assert(sizeof(struct ArrowPositions) == 16, "ArrowPositions size mismatch");

/* ArrowProxy::draw animation parameter (reads +0x08, +0x0C, +0x10) */
struct ArrowAnimArg {
    uint8_t opaque[8];
    float center_y;
    float arrow_scale;
    int32_t alpha;
};
_Static_assert(offsetof(struct ArrowAnimArg, center_y) == 0x08, "center_y offset mismatch");
_Static_assert(offsetof(struct ArrowAnimArg, arrow_scale) == 0x0C, "arrow_scale offset mismatch");
_Static_assert(offsetof(struct ArrowAnimArg, alpha) == 0x10, "alpha offset mismatch");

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

/* abi_stable::RResult<(), RString> (40 bytes) */
struct RResEmpty {
    uint8_t tag;
    uint8_t pad[7];
    struct RString err;
};
_Static_assert(sizeof(struct RResEmpty) == 40, "RResEmpty size mismatch");
_Static_assert(offsetof(struct RResEmpty, err) == 8, "RResEmpty err offset mismatch");

/* abi_stable::RResult<*mut T, RString> (40 bytes) */
struct RResPtr {
    uint8_t tag;
    uint8_t pad[7];
    union {
        void *ptr;
        struct RString err;
    } u;
};
_Static_assert(sizeof(struct RResPtr) == 40, "RResPtr size mismatch");
_Static_assert(offsetof(struct RResPtr, u) == 8, "RResPtr union offset mismatch");

/* abi_stable::RResult<*mut ApplicationInfo, HyperError> (48 bytes) */
struct RResPmAppInfo {
    uint8_t tag;
    uint8_t pad[7];
    union {
        void *ptr;
        struct {
            int64_t code;
            struct RString msg;
        } err;
    } u;
};
_Static_assert(sizeof(struct RResPmAppInfo) == 48, "RResPmAppInfo size mismatch");
_Static_assert(offsetof(struct RResPmAppInfo, u) == 8, "RResPmAppInfo union offset mismatch");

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

/* abi_stable::ROption<RString> (40 bytes) */
struct ROptRStr {
    uint8_t tag; /* 0 = RSome, 1 = RNone */
    uint8_t pad[7];
    struct RString str;
};
_Static_assert(sizeof(struct ROptRStr) == 40, "ROptRStr size mismatch");
_Static_assert(offsetof(struct ROptRStr, str) == 8, "ROptRStr str offset mismatch");

/* abi_stable::std_types::RVec<RString> (32 bytes) */
struct RVecRStr {
    struct RString *data;
    size_t len;
    size_t cap;
    const void *vtable;
};
_Static_assert(sizeof(struct RVecRStr) == 32, "RVecRStr size mismatch");

/* abi_stable::ROption<RVec<RString>> (40 bytes) */
struct ROptRVecRStr {
    uint8_t tag; /* 0 = RSome, 1 = RNone */
    uint8_t pad[7];
    struct RVecRStr vec;
};
_Static_assert(sizeof(struct ROptRVecRStr) == 40, "ROptRVecRStr size mismatch");
_Static_assert(offsetof(struct ROptRVecRStr, vec) == 8, "ROptRVecRStr vec offset mismatch");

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
typedef uint64_t (*fn_Bundle_get_i32_t)(void *bundle, const char *key_ptr, size_t key_len);
typedef uint8_t (*fn_Bundle_contains_key_t)(void *bundle, const char *key_ptr, size_t key_len);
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

/* Graphics C-ABIs */
typedef void *(*fn_RustPaint_init_t)(void);
typedef void (*fn_RustPaint_drop_t)(void *paint);
typedef void (*fn_RustPaint_set_alpha_t)(void *paint, int32_t alpha);
typedef void (*fn_RustPaint_set_color_t)(void *paint, uint32_t argb);
typedef struct RResEmpty (*fn_RustPaint_set_style_t)(void *paint, uint8_t style);
typedef void (*fn_RustPaint_set_stroke_width_t)(void *paint, float width);
typedef void (*fn_RustPaint_set_bool_t)(void *paint, uint8_t val);

typedef void *(*fn_Path_new_t)(void);
typedef void (*fn_Path_drop_t)(void *path);
typedef void (*fn_Path_reset_t)(void *path);
typedef void (*fn_Path_xy_t)(void *path, float x, float y);
typedef void (*fn_Path_quad_to_t)(void *path, float x1, float y1, float x2, float y2);
typedef void (*fn_Path_cubic_to_t)(void *path,
                                   float x1,
                                   float y1,
                                   float x2,
                                   float y2,
                                   float x3,
                                   float y3);
typedef void (*fn_Path_close_t)(void *path);

typedef void *(*fn_RustCanvas_init_raster_t)(void *mutable_bmp);
typedef void (*fn_RustCanvas_drop_t)(void *canvas);
typedef void (*fn_RustCanvas_draw_path_t)(void *canvas, void *path, void *paint);
typedef void (*fn_RustCanvas_draw_round_rect_t)(void *canvas,
                                                void *paint,
                                                float left,
                                                float top,
                                                float right,
                                                float bottom,
                                                float rx,
                                                float ry);
typedef void (*fn_RustCanvas_draw_bitmap_rect_t)(void *canvas,
                                                 void *bitmap,
                                                 void *paint,
                                                 float src_l,
                                                 float src_t,
                                                 float src_r,
                                                 float src_b,
                                                 float dst_l,
                                                 float dst_t,
                                                 float dst_r,
                                                 float dst_b);

typedef void *(*fn_BitmapFactory_Options_new_t)(void);
typedef void (*fn_BitmapFactory_Options_destruct_t)(void *opts);
typedef void (*fn_BitmapFactory_Options_set_i32_t)(void *opts, int32_t val);
typedef void (*fn_BitmapFactory_Options_set_bool_t)(void *opts, uint8_t val);
typedef void *(*fn_bitmap_factory_decode_byte_array_reuse_t)(const uint8_t *data,
                                                             size_t len,
                                                             void *opts,
                                                             void *reuse);
typedef void *(*fn_BitmapFactory_Result_get_bitmap_t)(void *res);
typedef void (*fn_BitmapFactory_Result_destruct_t)(void *res);

typedef struct RResPtr (*fn_RustBitmap_create_t)(int32_t w,
                                                 int32_t h,
                                                 int32_t config,
                                                 int32_t density,
                                                 uint8_t has_alpha);
typedef struct RResPtr (*fn_RustBitmap_copy_t)(const void *bmp, int32_t config, uint8_t is_mutable);
typedef int32_t (*fn_RustBitmap_get_i32_t)(const void *bmp);
typedef uint8_t (*fn_RustBitmap_get_bool_t)(const void *bmp);
typedef void (*fn_RustBitmap_set_bool_t)(void *bmp, uint8_t val);
typedef void (*fn_RustBitmap_copyPixelsToBuffer_t)(const void *bmp, void *dst);
typedef void (*fn_RustBitmap_copyPixelsFromBuffer_t)(void *bmp, const void *src);
typedef void (*fn_RustBitmap_destruct_t)(void *bmp);

/* Schema / Bundle / Resources / TaskInfo C-ABIs */
typedef struct StrSlice (*fn_ComponentName_get_str_t)(const void *cn);
typedef uint32_t (*fn_Info_get_u32_t)(const void *info);
typedef void (*fn_Ptr_drop_t)(void *ptr);

typedef struct RResPmAppInfo (*fn_PackageManager_get_application_info_t)(const char *pkg,
                                                                         size_t pkg_len,
                                                                         uint64_t flags);
typedef struct ROptRStr (*fn_ApplicationInfo_get_sourceDir_t)(const void *ai);
typedef struct ROptRVecRStr (*fn_ApplicationInfo_get_splitSourceDirs_t)(const void *ai);
typedef struct RResPtr (*fn_Resources_load_drawable_t)(void *res, uint32_t res_id);
typedef struct RResPtr (*fn_Resources_get_drawable_for_density_t)(void *res,
                                                                  uint32_t res_id,
                                                                  uint32_t density);
typedef struct RResU32 (*fn_Resources_get_color_t)(void *res, uint32_t res_id, void *theme);
typedef struct RResPtr (*fn_Resources_get_csl_t)(void *res, uint32_t res_id, void *theme);
typedef uint32_t (*fn_ColorStateList_get_default_color_t)(const void *csl);
typedef void *(*fn_Resources_get_config_t)(void *res);
typedef struct RResPtr (*fn_Resources_get_metrics_t)(void *res);
typedef struct RResPtr (*fn_Resources_with_config_t)(void *am, void *cfg, void *metrics);
typedef void *(*fn_SafeOwnedAssetManager_new_t)(void);
typedef uint8_t (*fn_SafeOwnedAssetManager_add_asset_path_t)(void *am,
                                                             const char *path,
                                                             size_t len);
typedef void (*fn_SafeOwnedAssetManager_delete_t)(void *am);
typedef const struct ByteSlice *(*fn_Drawable_get_data_t)(const void *d);
typedef uint8_t (*fn_Drawable_get_bool_t)(const void *d);
typedef uint64_t (*fn_Drawable_color_value_t)(const void *d);

/* Internal libapp_launcher.so hook & helper typedefs */
typedef void (*fn_on_swipe_start_t)(void *self, const float *xy, uint8_t side);
typedef void (*fn_on_swipe_process_t)(void *self,
                                      uint8_t is_ready,
                                      uint8_t side,
                                      float offset_x,
                                      float raw_x,
                                      float raw_y);
typedef void (*fn_calculate_positions_t)(struct ArrowPositions *out,
                                         const void *arrow_view,
                                         const void *anim_state,
                                         float bg_width,
                                         float arrow_width);
typedef void (*fn_arrow_proxy_draw_t)(void *self,
                                      void *arrow_view,
                                      void *canvas,
                                      const struct ArrowPositions *pos,
                                      const struct ArrowAnimArg *anim);
typedef struct GetResourcesRet (*fn_get_resources_t)(const char *pkg, size_t pkg_len);

/* ---------------- Global State ---------------- */

static const struct ZygiskNextAPI *g_api = NULL;
static pthread_mutex_t g_hook_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_launcher_hooked = false;
static bool g_resfrb_hooked = false;

/* Inline hook protection (mlock + self-heal against MADV_DONTNEED) */
#define MAX_INLINE_HOOK_RECORDS 12

struct InlineHookRecord {
    const char *name;
    void *target;
    uint8_t orig_bytes[16];
    uint8_t patched_bytes[16];
    size_t patch_len;
};

static struct InlineHookRecord g_inline_records[MAX_INLINE_HOOK_RECORDS];
static _Atomic(size_t) g_inline_record_count = 0;
static _Atomic(int64_t) g_last_heal_check_ms = 0;
static uintptr_t g_locked_pages[MAX_INLINE_HOOK_RECORDS * 2];
static size_t g_locked_page_count = 0;

static _Atomic(void *) g_runtime_arc = NULL;
static _Atomic(bool) g_quick_switch_mode = false;
static _Atomic(bool) g_pending_switch = false;
static _Atomic(int64_t) g_pause_ts_ms = 0;
static _Atomic(bool) g_cap_bypassed_sc = false;
static _Atomic(bool) g_cap_bypassed_xiaoai = false;
static _Atomic(bool) g_logged_bypass_sc = false;
static _Atomic(bool) g_logged_bypass_xiaoai = false;
static _Atomic(int32_t) g_hold_delay_ms = DEFAULT_HOLD_DELAY_MS;
static _Atomic(bool) g_show_app_icon = true;
static _Atomic(int64_t) g_last_delay_poll_ms = 0;
static _Atomic(int32_t) g_pause_off_cache = -1;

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
static fn_Bundle_get_i32_t orig_Bundle_get_i32 = NULL;
static fn_Bundle_contains_key_t orig_Bundle_contains_key = NULL;
static fn_read_from_settings_t orig_read_from_settings = NULL;
static fn_start_voice_service_t orig_start_voice_service = NULL;
static fn_pause_reset_t orig_pause_reset = NULL;
static fn_on_swipe_start_t orig_on_swipe_start = NULL;
static fn_on_swipe_process_t orig_on_swipe_process = NULL;
static fn_calculate_positions_t orig_calculate_positions = NULL;
static fn_arrow_proxy_draw_t orig_path_arrow_draw = NULL;
static fn_arrow_proxy_draw_t orig_bitmap_arrow_draw = NULL;
static fn_get_resources_t g_get_resources_fn = NULL;

/* Smooth morph & pull-back cancel state */
static pthread_mutex_t g_morph_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_morph_target = false;
static float g_morph_from = 0.0f;
static int64_t g_morph_start_ms = 0;
static float g_peak_offset_x = 0.0f;

/* Worker thread state */
static pthread_mutex_t g_worker_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_worker_cond = PTHREAD_COND_INITIALIZER;
static bool g_worker_started = false;
static uint32_t g_worker_flags = 0;

/* Icon LRU cache state (never hold g_icon_lock during I/O or IPC) */
struct IconCacheEntry {
    char pkg[128];
    void *bmp;
    uint32_t fallback_color;
    uint64_t lru_tick;
    bool valid;
};

static pthread_mutex_t g_icon_lock = PTHREAD_MUTEX_INITIALIZER;
static struct IconCacheEntry g_icon_cache[ICON_CACHE_CAP];
static uint64_t g_icon_lru_clock = 0;
static void *g_active_icon_bmp = NULL;
static uint32_t g_active_fallback_color = 0;
static char g_active_pkg[128];
static bool g_active_icon_ready = false;

/* Render-thread cached paints */
static void *g_bmp_paint = NULL;
static void *g_vec_paint = NULL;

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

struct IconApis {
    bool initialized;
    bool render_ready;
    bool decode_ready;
    bool tier3_ready;
    bool canvas_raster_ready;
    bool split_res_ready;
    /* Graphics */
    fn_RustPaint_init_t paint_init;
    fn_RustPaint_drop_t paint_drop;
    fn_RustPaint_set_alpha_t paint_set_alpha;
    fn_RustPaint_set_color_t paint_set_color;
    fn_RustPaint_set_style_t paint_set_style;
    fn_RustPaint_set_stroke_width_t paint_set_stroke_width;
    fn_RustPaint_set_bool_t paint_set_anti_alias;
    fn_RustPaint_set_bool_t paint_set_filter_bitmap;
    fn_RustPaint_set_bool_t paint_set_dither;
    fn_Path_new_t path_new;
    fn_Path_drop_t path_drop;
    fn_Path_reset_t path_reset;
    fn_Path_xy_t path_move_to;
    fn_Path_xy_t path_line_to;
    fn_Path_quad_to_t path_quad_to;
    fn_Path_cubic_to_t path_cubic_to;
    fn_Path_close_t path_close;
    fn_RustCanvas_init_raster_t canvas_init_raster;
    fn_RustCanvas_drop_t canvas_drop;
    fn_RustCanvas_draw_path_t canvas_draw_path;
    fn_RustCanvas_draw_round_rect_t canvas_draw_round_rect;
    fn_RustCanvas_draw_bitmap_rect_t canvas_draw_bitmap_rect;
    fn_BitmapFactory_Options_new_t bf_opts_new;
    fn_BitmapFactory_Options_destruct_t bf_opts_destruct;
    fn_BitmapFactory_Options_set_i32_t bf_opts_set_cfg;
    fn_BitmapFactory_Options_set_bool_t bf_opts_set_premul;
    fn_bitmap_factory_decode_byte_array_reuse_t bf_decode_bytes;
    fn_BitmapFactory_Result_get_bitmap_t bf_res_get_bmp;
    fn_BitmapFactory_Result_destruct_t bf_res_destruct;
    fn_RustBitmap_create_t bmp_create;
    fn_RustBitmap_copy_t bmp_copy;
    fn_RustBitmap_get_i32_t bmp_get_w;
    fn_RustBitmap_get_i32_t bmp_get_h;
    fn_RustBitmap_get_i32_t bmp_get_row_bytes;
    fn_RustBitmap_get_i32_t bmp_config;
    fn_RustBitmap_get_bool_t bmp_is_recycled;
    fn_RustBitmap_get_bool_t bmp_is_premul;
    fn_RustBitmap_set_bool_t bmp_set_premul;
    fn_RustBitmap_set_bool_t bmp_set_has_alpha;
    fn_RustBitmap_copyPixelsToBuffer_t bmp_copy_to_buf;
    fn_RustBitmap_copyPixelsFromBuffer_t bmp_copy_from_buf;
    /* Schema */
    fn_RustBitmap_destruct_t bmp_destruct;
    fn_ComponentName_get_str_t cn_get_pkg;
    fn_ComponentName_get_str_t cn_get_cls;
    fn_TaskInfo_get_ptr_t intent_get_component;
    fn_Info_get_u32_t act_get_icon_res;
    fn_Info_get_u32_t app_get_icon_res;
    fn_Info_get_u32_t app_get_round_icon_res;
    fn_ApplicationInfo_get_sourceDir_t app_get_source_dir;
    fn_ApplicationInfo_get_splitSourceDirs_t app_get_split_source_dirs;
    fn_Ptr_drop_t app_drop;
    /* UI */
    fn_TaskInfo_get_ptr_t recent_get_base_activity;
    fn_TaskInfo_get_ptr_t recent_get_top_activity;
    fn_TaskInfo_get_ptr_t recent_get_base_intent;
    fn_TaskInfo_get_ptr_t recent_get_top_activity_info;
    fn_TaskInfo_get_ptr_t recent_get_task_desc;
    fn_TaskInfo_get_ptr_t td_get_in_memory_icon;
    /* Bundle */
    fn_PackageManager_get_application_info_t pm_get_app_info;
    /* Foundation (direct unhooked exports) */
    fn_SafeOwnedAssetManager_new_t am_new;
    fn_SafeOwnedAssetManager_add_asset_path_t am_add_path;
    fn_SafeOwnedAssetManager_delete_t am_delete;
    /* Resources (direct unhooked exports) */
    fn_Resources_load_drawable_t res_load_drawable;
    fn_Resources_get_drawable_for_density_t res_get_drawable_for_density;
    fn_Resources_get_color_t res_get_color;
    fn_Resources_get_csl_t res_get_csl;
    fn_ColorStateList_get_default_color_t csl_get_default_color;
    fn_Ptr_drop_t csl_drop;
    fn_Resources_get_config_t res_get_config;
    fn_Resources_get_metrics_t res_get_metrics;
    fn_Resources_with_config_t res_with_config;
    fn_Ptr_drop_t res_drop;
    fn_Ptr_drop_t drawable_drop;
    fn_Drawable_get_data_t drawable_get_data;
    fn_Drawable_get_bool_t drawable_is_color;
    fn_Drawable_color_value_t drawable_color_value;
    fn_Drawable_get_bool_t drawable_is_empty;
};

static pthread_mutex_t g_api_lock = PTHREAD_MUTEX_INITIALIZER;
static struct TaskApis g_task_apis = {0};
static struct IconApis g_icon_apis = {0};

/* ---------------- Helpers ---------------- */

static inline float my_fabsf(float x) {
    return x < 0.0f ? -x : x;
}

static inline float my_clampf(float v, float lo, float hi) {
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

static inline float my_sqrtf(float x) {
    if (x <= 0.0f) {
        return 0.0f;
    }
    float g = x;
    if (g < 1.0f) {
        g = 1.0f;
    }
    for (int i = 0; i < 6; i++) {
        g = 0.5f * (g + x / g);
    }
    return g;
}

#define MY_PI 3.14159265358979323846
#define MY_HALF_PI 1.57079632679489661923
#define MY_TWO_PI 6.28318530717958647692

static float my_sinf(float x) {
    double xd = (double)x;
    if (xd > MY_PI || xd < -MY_PI) {
        double turns = xd / MY_TWO_PI;
        long long k = (long long)(turns >= 0.0 ? turns + 0.5 : turns - 0.5);
        xd -= (double)k * MY_TWO_PI;
    }
    if (xd > MY_HALF_PI) {
        xd = MY_PI - xd;
    } else if (xd < -MY_HALF_PI) {
        xd = -MY_PI - xd;
    }
    float s = (float)xd;
    float s2 = s * s;
    return s * (1.0f + s2 * (-1.0f / 6.0f +
                            s2 * (1.0f / 120.0f +
                                  s2 * (-1.0f / 5040.0f +
                                        s2 * (1.0f / 362880.0f)))));
}

static float my_cosf(float x) {
    return my_sinf((float)((double)x + MY_HALF_PI));
}

static float my_atan_unit(float z) {
    float z2 = z * z;
    return z * (0.9998660f +
                z2 * (-0.3302995f +
                      z2 * (0.1801410f +
                            z2 * (-0.0851330f +
                                  z2 * 0.0208351f))));
}

static float my_atan2f(float y, float x) {
    float ax = my_fabsf(x);
    float ay = my_fabsf(y);
    if (ax == 0.0f && ay == 0.0f) {
        return 0.0f;
    }
    float a;
    if (ax >= ay) {
        a = my_atan_unit(ay / ax);
    } else {
        a = (float)MY_HALF_PI - my_atan_unit(ax / ay);
    }
    if (x < 0.0f) {
        a = (float)MY_PI - a;
    }
    if (y < 0.0f) {
        a = -a;
    }
    return a;
}

static float my_acosf(float x) {
    x = my_clampf(x, -1.0f, 1.0f);
    return my_atan2f(my_sqrtf(1.0f - x * x), x);
}

static inline float my_ease_out_cubic(float p) {
    float inv = 1.0f - my_clampf(p, 0.0f, 1.0f);
    return 1.0f - inv * inv * inv;
}

static float eval_morph_locked(int64_t now_ms) {
    float dur = g_morph_target ? 160.0f : 110.0f;
    float p = my_clampf((float)(now_ms - g_morph_start_ms) / dur, 0.0f, 1.0f);
    float e = my_ease_out_cubic(p);
    float to = g_morph_target ? 1.0f : 0.0f;
    return g_morph_from + (to - g_morph_from) * e;
}

static int64_t now_monotonic_ms(void);

static float get_morph_progress(void) {
    int64_t now = now_monotonic_ms();
    pthread_mutex_lock(&g_morph_lock);
    float val = eval_morph_locked(now);
    pthread_mutex_unlock(&g_morph_lock);
    return val;
}

static void set_morph_target(bool target) {
    int64_t now = now_monotonic_ms();
    pthread_mutex_lock(&g_morph_lock);
    if (g_morph_target == target && g_morph_start_ms > 0) {
        pthread_mutex_unlock(&g_morph_lock);
        return;
    }
    g_morph_from = g_morph_start_ms > 0 ? eval_morph_locked(now) : (g_morph_target ? 1.0f : 0.0f);
    g_morph_target = target;
    g_morph_start_ms = now;
    pthread_mutex_unlock(&g_morph_lock);
}

static void reset_morph_immediate(void) {
    pthread_mutex_lock(&g_morph_lock);
    g_morph_target = false;
    g_morph_from = 0.0f;
    g_morph_start_ms = 0;
    g_peak_offset_x = 0.0f;
    pthread_mutex_unlock(&g_morph_lock);
}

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

static void *resolve_direct_lib_sym(const char *lib_path, const char *sym_name) {
    if (g_api != NULL && g_api->newSymbolResolver != NULL && lib_path != NULL) {
        struct ZnSymbolResolver *res = g_api->newSymbolResolver(lib_path, NULL);
        if (res != NULL) {
            void *sym = g_api->symbolLookup(res, sym_name, false, NULL);
            g_api->freeSymbolResolver(res);
            if (sym != NULL) {
                return sym;
            }
        }
    }
    return dlsym(RTLD_DEFAULT, sym_name);
}

static void ensure_icon_apis(void) {
    pthread_mutex_lock(&g_api_lock);
    if (g_icon_apis.initialized) {
        pthread_mutex_unlock(&g_api_lock);
        return;
    }
    g_icon_apis.initialized = true;

    const char *gfx_lib = "/system_ext/lib64/libhyper_os_graphics_public.so";
    const char *sch_lib = "/system_ext/lib64/libhyper_os_schema_public.so";
    const char *ui_lib = "/system_ext/lib64/libhyper_os_ui_public.so";
    const char *bun_lib = "/system_ext/lib64/libhyper_os_bundle_public.so";
    const char *fnd_lib = "/system_ext/lib64/libhyper_os_foundation_public.so";
    const char *res_lib = "/system_ext/lib64/libhyper_os_resources_public.so";

    g_icon_apis.paint_init = (fn_RustPaint_init_t)resolve_public_sym(gfx_lib, "RustPaint_init");
    g_icon_apis.paint_drop = (fn_RustPaint_drop_t)resolve_public_sym(gfx_lib, "RustPaint_drop");
    g_icon_apis.paint_set_alpha =
        (fn_RustPaint_set_alpha_t)resolve_public_sym(gfx_lib, "RustPaint_set_alpha");
    g_icon_apis.paint_set_color =
        (fn_RustPaint_set_color_t)resolve_public_sym(gfx_lib, "RustPaint_set_color");
    g_icon_apis.paint_set_style =
        (fn_RustPaint_set_style_t)resolve_public_sym(gfx_lib, "RustPaint_set_style");
    g_icon_apis.paint_set_stroke_width =
        (fn_RustPaint_set_stroke_width_t)resolve_public_sym(gfx_lib, "RustPaint_set_stroke_width");
    g_icon_apis.paint_set_anti_alias =
        (fn_RustPaint_set_bool_t)resolve_public_sym(gfx_lib, "RustPaint_set_anti_alias");
    g_icon_apis.paint_set_filter_bitmap =
        (fn_RustPaint_set_bool_t)resolve_public_sym(gfx_lib, "RustPaint_set_filter_bitmap");
    g_icon_apis.paint_set_dither =
        (fn_RustPaint_set_bool_t)resolve_public_sym(gfx_lib, "RustPaint_set_dither");

    g_icon_apis.path_new = (fn_Path_new_t)resolve_public_sym(gfx_lib, "Path_new");
    g_icon_apis.path_drop = (fn_Path_drop_t)resolve_public_sym(gfx_lib, "Path_drop");
    g_icon_apis.path_reset = (fn_Path_reset_t)resolve_public_sym(gfx_lib, "Path_reset");
    g_icon_apis.path_move_to = (fn_Path_xy_t)resolve_public_sym(gfx_lib, "Path_move_to");
    g_icon_apis.path_line_to = (fn_Path_xy_t)resolve_public_sym(gfx_lib, "Path_line_to");
    g_icon_apis.path_quad_to = (fn_Path_quad_to_t)resolve_public_sym(gfx_lib, "Path_quad_to");
    g_icon_apis.path_cubic_to = (fn_Path_cubic_to_t)resolve_public_sym(gfx_lib, "Path_cubic_to");
    g_icon_apis.path_close = (fn_Path_close_t)resolve_public_sym(gfx_lib, "Path_close");

    g_icon_apis.canvas_init_raster =
        (fn_RustCanvas_init_raster_t)resolve_public_sym(gfx_lib, "RustCanvas_init_raster");
    g_icon_apis.canvas_drop = (fn_RustCanvas_drop_t)resolve_public_sym(gfx_lib, "RustCanvas_drop");
    g_icon_apis.canvas_draw_path =
        (fn_RustCanvas_draw_path_t)resolve_public_sym(gfx_lib, "RustCanvas_draw_path");
    g_icon_apis.canvas_draw_round_rect =
        (fn_RustCanvas_draw_round_rect_t)resolve_public_sym(gfx_lib, "RustCanvas_draw_round_rect");
    g_icon_apis.canvas_draw_bitmap_rect =
        (fn_RustCanvas_draw_bitmap_rect_t)resolve_public_sym(gfx_lib, "RustCanvas_draw_bitmap_rect");

    g_icon_apis.bf_opts_new =
        (fn_BitmapFactory_Options_new_t)resolve_public_sym(gfx_lib, "BitmapFactory_Options_new");
    g_icon_apis.bf_opts_destruct = (fn_BitmapFactory_Options_destruct_t)resolve_public_sym(
        gfx_lib, "BitmapFactory_Options_destruct");
    g_icon_apis.bf_opts_set_cfg = (fn_BitmapFactory_Options_set_i32_t)resolve_public_sym(
        gfx_lib, "BitmapFactory_Options_setInPreferredConfig_i32");
    g_icon_apis.bf_opts_set_premul = (fn_BitmapFactory_Options_set_bool_t)resolve_public_sym(
        gfx_lib, "BitmapFactory_Options_setPremultiplied");
    g_icon_apis.bf_decode_bytes = (fn_bitmap_factory_decode_byte_array_reuse_t)resolve_public_sym(
        gfx_lib, "bitmap_factory_decode_byte_array_reuse");
    g_icon_apis.bf_res_get_bmp = (fn_BitmapFactory_Result_get_bitmap_t)resolve_public_sym(
        gfx_lib, "BitmapFactory_Result_get_bitmap");
    g_icon_apis.bf_res_destruct = (fn_BitmapFactory_Result_destruct_t)resolve_public_sym(
        gfx_lib, "BitmapFactory_Result_destruct");

    g_icon_apis.bmp_create =
        (fn_RustBitmap_create_t)resolve_public_sym(gfx_lib, "RustBitmap_create");
    g_icon_apis.bmp_copy = (fn_RustBitmap_copy_t)resolve_public_sym(gfx_lib, "RustBitmap_copy");
    g_icon_apis.bmp_get_w =
        (fn_RustBitmap_get_i32_t)resolve_public_sym(gfx_lib, "RustBitmap_getWidth");
    g_icon_apis.bmp_get_h =
        (fn_RustBitmap_get_i32_t)resolve_public_sym(gfx_lib, "RustBitmap_getHeight");
    g_icon_apis.bmp_get_row_bytes =
        (fn_RustBitmap_get_i32_t)resolve_public_sym(gfx_lib, "RustBitmap_getRowBytes");
    g_icon_apis.bmp_config =
        (fn_RustBitmap_get_i32_t)resolve_public_sym(gfx_lib, "RustBitmap_config");
    g_icon_apis.bmp_is_recycled =
        (fn_RustBitmap_get_bool_t)resolve_public_sym(gfx_lib, "RustBitmap_isRecycled");
    g_icon_apis.bmp_is_premul =
        (fn_RustBitmap_get_bool_t)resolve_public_sym(gfx_lib, "RustBitmap_isPremultiplied");
    g_icon_apis.bmp_set_premul =
        (fn_RustBitmap_set_bool_t)resolve_public_sym(gfx_lib, "RustBitmap_setPremultiplied");
    g_icon_apis.bmp_set_has_alpha =
        (fn_RustBitmap_set_bool_t)resolve_public_sym(gfx_lib, "RustBitmap_setHasAlpha");
    g_icon_apis.bmp_copy_to_buf = (fn_RustBitmap_copyPixelsToBuffer_t)resolve_public_sym(
        gfx_lib, "RustBitmap_copyPixelsToBuffer");
    g_icon_apis.bmp_copy_from_buf = (fn_RustBitmap_copyPixelsFromBuffer_t)resolve_public_sym(
        gfx_lib, "RustBitmap_copyPixelsFromBuffer");

    /* Schema (note: RustBitmap_destruct lives here) */
    g_icon_apis.bmp_destruct =
        (fn_RustBitmap_destruct_t)resolve_public_sym(sch_lib, "RustBitmap_destruct");
    g_icon_apis.cn_get_pkg =
        (fn_ComponentName_get_str_t)resolve_public_sym(sch_lib, "ComponentName_get_package_name");
    g_icon_apis.cn_get_cls =
        (fn_ComponentName_get_str_t)resolve_public_sym(sch_lib, "ComponentName_get_class_name");
    g_icon_apis.intent_get_component =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(sch_lib, "Intent_get_component");
    g_icon_apis.act_get_icon_res =
        (fn_Info_get_u32_t)resolve_public_sym(sch_lib, "ActivityInfo_get_icon_resource");
    g_icon_apis.app_get_icon_res =
        (fn_Info_get_u32_t)resolve_public_sym(sch_lib, "ApplicationInfo_get_iconRes");
    g_icon_apis.app_get_round_icon_res =
        (fn_Info_get_u32_t)resolve_public_sym(sch_lib, "ApplicationInfo_get_roundIconRes");
    g_icon_apis.app_get_source_dir = (fn_ApplicationInfo_get_sourceDir_t)resolve_public_sym(
        sch_lib, "ApplicationInfo_get_sourceDir");
    g_icon_apis.app_get_split_source_dirs =
        (fn_ApplicationInfo_get_splitSourceDirs_t)resolve_public_sym(
            sch_lib, "ApplicationInfo_get_splitSourceDirs");
    g_icon_apis.app_drop = (fn_Ptr_drop_t)resolve_public_sym(sch_lib, "ApplicationInfo_drop");

    /* UI */
    g_icon_apis.recent_get_base_activity =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_base_activity");
    g_icon_apis.recent_get_top_activity =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_top_activity");
    g_icon_apis.recent_get_base_intent =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_baseIntent");
    g_icon_apis.recent_get_top_activity_info =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_top_activity_info");
    g_icon_apis.recent_get_task_desc =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(ui_lib, "RecentTaskInfo_get_task_description");
    g_icon_apis.td_get_in_memory_icon =
        (fn_TaskInfo_get_ptr_t)resolve_public_sym(ui_lib, "TaskDescription_get_in_memory_icon");

    /* Bundle */
    g_icon_apis.pm_get_app_info = (fn_PackageManager_get_application_info_t)resolve_public_sym(
        bun_lib, "PackageManager_get_application_info");

    /* Foundation (direct unhooked lookups) */
    g_icon_apis.am_new =
        (fn_SafeOwnedAssetManager_new_t)resolve_direct_lib_sym(fnd_lib, "SafeOwnedAssetManager_new");
    g_icon_apis.am_add_path = (fn_SafeOwnedAssetManager_add_asset_path_t)resolve_direct_lib_sym(
        fnd_lib, "SafeOwnedAssetManager_add_asset_path");
    g_icon_apis.am_delete = (fn_SafeOwnedAssetManager_delete_t)resolve_direct_lib_sym(
        fnd_lib, "SafeOwnedAssetManager_delete");

    /* Resources (direct unhooked lookups) */
    g_icon_apis.res_load_drawable =
        (fn_Resources_load_drawable_t)resolve_direct_lib_sym(res_lib, "Resources_load_drawable");
    g_icon_apis.res_get_drawable_for_density =
        (fn_Resources_get_drawable_for_density_t)resolve_direct_lib_sym(
            res_lib, "Resources_get_drawable_for_density");
    g_icon_apis.res_get_color =
        (fn_Resources_get_color_t)resolve_direct_lib_sym(res_lib, "Resources_get_color");
    g_icon_apis.res_get_csl =
        (fn_Resources_get_csl_t)resolve_direct_lib_sym(res_lib, "Resources_get_color_state_list");
    g_icon_apis.csl_get_default_color = (fn_ColorStateList_get_default_color_t)resolve_direct_lib_sym(
        res_lib, "ColorStateList_get_default_color");
    g_icon_apis.csl_drop =
        (fn_Ptr_drop_t)resolve_direct_lib_sym(res_lib, "ColorStateList_drop2");
    g_icon_apis.res_get_config =
        (fn_Resources_get_config_t)resolve_direct_lib_sym(res_lib, "Resources_get_configuration");
    g_icon_apis.res_get_metrics =
        (fn_Resources_get_metrics_t)resolve_direct_lib_sym(res_lib, "Resources_get_display_metrics");
    g_icon_apis.res_with_config =
        (fn_Resources_with_config_t)resolve_direct_lib_sym(res_lib, "Resources_with_configuration");
    g_icon_apis.res_drop = (fn_Ptr_drop_t)resolve_direct_lib_sym(res_lib, "Resources_drop");
    g_icon_apis.drawable_drop = (fn_Ptr_drop_t)resolve_direct_lib_sym(res_lib, "Drawable_drop");
    g_icon_apis.drawable_get_data =
        (fn_Drawable_get_data_t)resolve_direct_lib_sym(res_lib, "Drawable_get_data");
    g_icon_apis.drawable_is_color =
        (fn_Drawable_get_bool_t)resolve_direct_lib_sym(res_lib, "Drawable_is_color_drawable");
    g_icon_apis.drawable_color_value =
        (fn_Drawable_color_value_t)resolve_direct_lib_sym(res_lib, "Drawable_color_value");
    g_icon_apis.drawable_is_empty =
        (fn_Drawable_get_bool_t)resolve_direct_lib_sym(res_lib, "Drawable_is_empty");

    g_icon_apis.render_ready =
        g_icon_apis.paint_init != NULL &&
        g_icon_apis.paint_set_alpha != NULL &&
        g_icon_apis.paint_set_color != NULL &&
        g_icon_apis.paint_set_style != NULL &&
        g_icon_apis.paint_set_stroke_width != NULL &&
        g_icon_apis.paint_set_anti_alias != NULL &&
        g_icon_apis.paint_set_filter_bitmap != NULL &&
        g_icon_apis.paint_set_dither != NULL &&
        g_icon_apis.path_new != NULL &&
        g_icon_apis.path_drop != NULL &&
        g_icon_apis.path_move_to != NULL &&
        g_icon_apis.path_line_to != NULL &&
        g_icon_apis.canvas_draw_path != NULL &&
        g_icon_apis.canvas_draw_round_rect != NULL &&
        g_icon_apis.canvas_draw_bitmap_rect != NULL;

    g_icon_apis.decode_ready =
        g_icon_apis.bf_decode_bytes != NULL &&
        g_icon_apis.bf_res_get_bmp != NULL &&
        g_icon_apis.bf_res_destruct != NULL &&
        g_icon_apis.bmp_create != NULL &&
        g_icon_apis.bmp_get_w != NULL &&
        g_icon_apis.bmp_get_h != NULL &&
        g_icon_apis.bmp_get_row_bytes != NULL &&
        g_icon_apis.bmp_config != NULL &&
        g_icon_apis.bmp_is_recycled != NULL &&
        g_icon_apis.bmp_is_premul != NULL &&
        g_icon_apis.bmp_set_premul != NULL &&
        g_icon_apis.bmp_set_has_alpha != NULL &&
        g_icon_apis.bmp_copy_to_buf != NULL &&
        g_icon_apis.bmp_copy_from_buf != NULL &&
        g_icon_apis.bmp_destruct != NULL;

    g_icon_apis.tier3_ready =
        g_icon_apis.res_load_drawable != NULL &&
        g_icon_apis.res_drop != NULL &&
        g_icon_apis.drawable_drop != NULL &&
        g_icon_apis.drawable_get_data != NULL &&
        g_icon_apis.drawable_is_color != NULL &&
        g_icon_apis.drawable_color_value != NULL &&
        g_icon_apis.drawable_is_empty != NULL;

    g_icon_apis.canvas_raster_ready =
        g_icon_apis.render_ready &&
        g_icon_apis.decode_ready &&
        g_icon_apis.paint_drop != NULL &&
        g_icon_apis.canvas_init_raster != NULL &&
        g_icon_apis.canvas_drop != NULL &&
        g_icon_apis.path_quad_to != NULL &&
        g_icon_apis.path_cubic_to != NULL &&
        g_icon_apis.path_close != NULL;

    g_icon_apis.split_res_ready =
        g_icon_apis.am_new != NULL &&
        g_icon_apis.am_add_path != NULL &&
        g_icon_apis.am_delete != NULL &&
        g_icon_apis.res_get_config != NULL &&
        g_icon_apis.res_get_metrics != NULL &&
        g_icon_apis.res_with_config != NULL &&
        g_icon_apis.app_get_source_dir != NULL &&
        g_icon_apis.app_get_split_source_dirs != NULL;

    LOGI("icon APIs render=%d decode=%d tier3=%d raster=%d split=%d get_res=%p",
         g_icon_apis.render_ready ? 1 : 0,
         g_icon_apis.decode_ready ? 1 : 0,
         g_icon_apis.tier3_ready ? 1 : 0,
         g_icon_apis.canvas_raster_ready ? 1 : 0,
         g_icon_apis.split_res_ready ? 1 : 0,
         (void *)g_get_resources_fn);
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

/* ---------------- Image Processing & Multi-Tier Icon Loader ---------------- */

static void drop_anyhow_error_box(void *err_box) {
    if (err_box == NULL) {
        return;
    }
    void **vtable = *(void ***)err_box;
    if (vtable != NULL && vtable[0] != NULL) {
        ((void (*)(void *))vtable[0])(err_box);
    }
}

static bool is_png_bytes(const uint8_t *p, size_t n) {
    static const uint8_t kPngMagic[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return p != NULL && n >= 8 && memcmp(p, kPngMagic, 8) == 0;
}

static bool is_webp_bytes(const uint8_t *p, size_t n) {
    return p != NULL && n >= 12 && memcmp(p, "RIFF", 4) == 0 && memcmp(p + 8, "WEBP", 4) == 0;
}

static bool is_jpeg_bytes(const uint8_t *p, size_t n) {
    return p != NULL && n >= 3 && p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF;
}

static bool is_raster_bytes(const uint8_t *p, size_t n) {
    return is_png_bytes(p, n) || is_webp_bytes(p, n) || is_jpeg_bytes(p, n);
}

static bool is_binary_xml_bytes(const uint8_t *p, size_t n) {
    return p != NULL && n >= 4 && p[0] == 0x03 && p[1] == 0x00 && p[2] == 0x08 && p[3] == 0x00;
}

static bool is_safe_icon_filename(const char *s) {
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    size_t len = strlen(s);
    if (len >= 120) {
        return false;
    }
    if (strchr(s, '/') != NULL || strchr(s, '\\') != NULL || strstr(s, "..") != NULL) {
        return false;
    }
    return true;
}

static uint8_t *read_file_bytes(const char *path, size_t *out_len) {
    if (path == NULL || out_len == NULL) {
        return NULL;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return NULL;
    }
    size_t cap = 16384;
    size_t len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (buf == NULL) {
        close(fd);
        return NULL;
    }
    for (;;) {
        if (len == cap) {
            if (cap >= ICON_MAX_FILE_BYTES) {
                free(buf);
                close(fd);
                return NULL;
            }
            size_t new_cap = cap * 2;
            if (new_cap > ICON_MAX_FILE_BYTES) {
                new_cap = ICON_MAX_FILE_BYTES;
            }
            uint8_t *grown = (uint8_t *)realloc(buf, new_cap);
            if (grown == NULL) {
                free(buf);
                close(fd);
                return NULL;
            }
            buf = grown;
            cap = new_cap;
        }
        ssize_t n = read(fd, buf + len, cap - len);
        if (n < 0) {
            free(buf);
            close(fd);
            return NULL;
        }
        if (n == 0) {
            break;
        }
        len += (size_t)n;
    }
    close(fd);
    if (len == 0) {
        free(buf);
        return NULL;
    }
    *out_len = len;
    return buf;
}

static bool extract_rgba_from_rust_bitmap(const void *bmp,
                                          uint8_t **out_rgba,
                                          int *out_w,
                                          int *out_h) {
    if (bmp == NULL || out_rgba == NULL || out_w == NULL || out_h == NULL) {
        return false;
    }
    if (!g_icon_apis.decode_ready) {
        return false;
    }
    if (g_icon_apis.bmp_is_recycled(bmp)) {
        return false;
    }

    void *tmp_copy = NULL;
    const void *src = bmp;
    if (g_icon_apis.bmp_config(bmp) != BITMAP_CONFIG_ARGB_8888) {
        if (g_icon_apis.bmp_copy == NULL) {
            return false;
        }
        struct RResPtr cr = g_icon_apis.bmp_copy(bmp, BITMAP_CONFIG_ARGB_8888, 0);
        if (cr.tag != 0) {
            drop_rvec_like(&cr.u.err, cr.u.err.vtable);
            return false;
        }
        tmp_copy = cr.u.ptr;
        if (tmp_copy == NULL) {
            return false;
        }
        src = tmp_copy;
    }

    int w = g_icon_apis.bmp_get_w(src);
    int h = g_icon_apis.bmp_get_h(src);
    int row_bytes = g_icon_apis.bmp_get_row_bytes(src);
    bool ok = false;

    if (w > 0 && h > 0 && w <= ICON_MAX_SRC_DIM && h <= ICON_MAX_SRC_DIM &&
        row_bytes >= w * 4 && (size_t)row_bytes * (size_t)h <= 16u * 1024u * 1024u) {
        size_t raw_sz = (size_t)row_bytes * (size_t)h;
        size_t tight_sz = (size_t)w * (size_t)h * 4u;
        uint8_t *raw = (uint8_t *)malloc(raw_sz);
        uint8_t *tight = (uint8_t *)malloc(tight_sz);
        if (raw != NULL && tight != NULL) {
            g_icon_apis.bmp_copy_to_buf(src, raw);
            bool premul = g_icon_apis.bmp_is_premul(src) != 0;
            for (int y = 0; y < h; y++) {
                const uint8_t *sr = raw + (size_t)y * (size_t)row_bytes;
                uint8_t *dr = tight + (size_t)y * (size_t)w * 4u;
                if (premul) {
                    memcpy(dr, sr, (size_t)w * 4u);
                } else {
                    for (int x = 0; x < w; x++) {
                        uint32_t a = sr[x * 4 + 3];
                        dr[x * 4 + 0] = (uint8_t)((sr[x * 4 + 0] * a + 127u) / 255u);
                        dr[x * 4 + 1] = (uint8_t)((sr[x * 4 + 1] * a + 127u) / 255u);
                        dr[x * 4 + 2] = (uint8_t)((sr[x * 4 + 2] * a + 127u) / 255u);
                        dr[x * 4 + 3] = (uint8_t)a;
                    }
                }
            }
            *out_rgba = tight;
            *out_w = w;
            *out_h = h;
            tight = NULL;
            ok = true;
        }
        free(raw);
        free(tight);
    }

    if (tmp_copy != NULL) {
        g_icon_apis.bmp_destruct(tmp_copy);
    }
    return ok;
}

static bool decode_bytes_to_rgba(const uint8_t *data,
                                 size_t len,
                                 uint8_t **out_rgba,
                                 int *out_w,
                                 int *out_h) {
    if (!g_icon_apis.decode_ready || data == NULL || len == 0) {
        return false;
    }
    void *opts = NULL;
    if (g_icon_apis.bf_opts_new != NULL) {
        opts = g_icon_apis.bf_opts_new();
        if (opts != NULL) {
            if (g_icon_apis.bf_opts_set_cfg != NULL) {
                g_icon_apis.bf_opts_set_cfg(opts, BITMAP_CONFIG_ARGB_8888);
            }
            if (g_icon_apis.bf_opts_set_premul != NULL) {
                g_icon_apis.bf_opts_set_premul(opts, 1);
            }
        }
    }

    void *res = g_icon_apis.bf_decode_bytes(data, len, opts, NULL);
    if (opts != NULL && g_icon_apis.bf_opts_destruct != NULL) {
        g_icon_apis.bf_opts_destruct(opts);
    }
    if (res == NULL) {
        return false;
    }

    bool ok = false;
    const void *bmp = g_icon_apis.bf_res_get_bmp(res);
    if (bmp != NULL) {
        ok = extract_rgba_from_rust_bitmap(bmp, out_rgba, out_w, out_h);
    }
    g_icon_apis.bf_res_destruct(res);
    return ok;
}

static void blit_rgba_into_rect(uint8_t *dst_96,
                                const uint8_t *src,
                                int sw,
                                int sh,
                                float dst_x,
                                float dst_y,
                                float dst_w,
                                float dst_h,
                                bool alpha_blend) {
    if (dst_96 == NULL || src == NULL || sw <= 0 || sh <= 0 ||
        dst_w <= 0.0f || dst_h <= 0.0f) {
        return;
    }

    int x_start = (int)dst_x;
    if (dst_x < 0.0f || x_start < 0) {
        x_start = 0;
    }
    int x_end = (int)(dst_x + dst_w + 0.9999f);
    if (x_end > ICON_OUT_SIZE) {
        x_end = ICON_OUT_SIZE;
    }
    int y_start = (int)dst_y;
    if (dst_y < 0.0f || y_start < 0) {
        y_start = 0;
    }
    int y_end = (int)(dst_y + dst_h + 0.9999f);
    if (y_end > ICON_OUT_SIZE) {
        y_end = ICON_OUT_SIZE;
    }

    for (int dy = y_start; dy < y_end; dy++) {
        float y_lo = (float)dy > dst_y ? (float)dy : dst_y;
        float y_hi = (float)(dy + 1) < dst_y + dst_h ? (float)(dy + 1) : dst_y + dst_h;
        float cov_y = my_clampf(y_hi - y_lo, 0.0f, 1.0f);
        if (cov_y <= 0.0f) {
            continue;
        }
        float sy = (((float)dy + 0.5f - dst_y) / dst_h) * (float)sh - 0.5f;
        sy = my_clampf(sy, 0.0f, (float)(sh - 1));
        int y0 = (int)sy;
        int y1 = y0 + 1 < sh ? y0 + 1 : y0;
        float wy = sy - (float)y0;
        float iwy = 1.0f - wy;

        for (int dx = x_start; dx < x_end; dx++) {
            float x_lo = (float)dx > dst_x ? (float)dx : dst_x;
            float x_hi = (float)(dx + 1) < dst_x + dst_w ? (float)(dx + 1) : dst_x + dst_w;
            float cov = cov_y * my_clampf(x_hi - x_lo, 0.0f, 1.0f);
            if (cov <= 0.0f) {
                continue;
            }
            float sx = (((float)dx + 0.5f - dst_x) / dst_w) * (float)sw - 0.5f;
            sx = my_clampf(sx, 0.0f, (float)(sw - 1));
            int x0 = (int)sx;
            int x1 = x0 + 1 < sw ? x0 + 1 : x0;
            float wx = sx - (float)x0;
            float iwx = 1.0f - wx;

            const uint8_t *p00 = src + ((size_t)y0 * (size_t)sw + (size_t)x0) * 4u;
            const uint8_t *p10 = src + ((size_t)y0 * (size_t)sw + (size_t)x1) * 4u;
            const uint8_t *p01 = src + ((size_t)y1 * (size_t)sw + (size_t)x0) * 4u;
            const uint8_t *p11 = src + ((size_t)y1 * (size_t)sw + (size_t)x1) * 4u;

            float w00 = iwx * iwy;
            float w10 = wx * iwy;
            float w01 = iwx * wy;
            float w11 = wx * wy;

            float sr = (w00 * p00[0] + w10 * p10[0] + w01 * p01[0] + w11 * p11[0]) * cov;
            float sg = (w00 * p00[1] + w10 * p10[1] + w01 * p01[1] + w11 * p11[1]) * cov;
            float sb = (w00 * p00[2] + w10 * p10[2] + w01 * p01[2] + w11 * p11[2]) * cov;
            float sa = (w00 * p00[3] + w10 * p10[3] + w01 * p01[3] + w11 * p11[3]) * cov;

            uint8_t *dp = dst_96 + ((size_t)dy * ICON_OUT_SIZE + (size_t)dx) * 4u;
            if (!alpha_blend) {
                uint8_t a = (uint8_t)my_clampf(sa + 0.5f, 0.0f, 255.0f);
                dp[0] = (uint8_t)my_clampf(sr + 0.5f, 0.0f, (float)a);
                dp[1] = (uint8_t)my_clampf(sg + 0.5f, 0.0f, (float)a);
                dp[2] = (uint8_t)my_clampf(sb + 0.5f, 0.0f, (float)a);
                dp[3] = a;
            } else {
                float inv_a = 1.0f - my_clampf(sa / 255.0f, 0.0f, 1.0f);
                float oa = sa + (float)dp[3] * inv_a;
                uint8_t a = (uint8_t)my_clampf(oa + 0.5f, 0.0f, 255.0f);
                dp[0] = (uint8_t)my_clampf(sr + (float)dp[0] * inv_a + 0.5f, 0.0f, (float)a);
                dp[1] = (uint8_t)my_clampf(sg + (float)dp[1] * inv_a + 0.5f, 0.0f, (float)a);
                dp[2] = (uint8_t)my_clampf(sb + (float)dp[2] * inv_a + 0.5f, 0.0f, (float)a);
                dp[3] = a;
            }
        }
    }
}

static void fill_rect_rgba96(uint8_t *dst_96,
                             float dst_x,
                             float dst_y,
                             float dst_w,
                             float dst_h,
                             uint32_t argb,
                             bool alpha_blend) {
    if (dst_96 == NULL || dst_w <= 0.0f || dst_h <= 0.0f) {
        return;
    }
    uint32_t a8 = (argb >> 24) & 0xFFu;
    uint32_t r8 = (argb >> 16) & 0xFFu;
    uint32_t g8 = (argb >> 8) & 0xFFu;
    uint32_t b8 = argb & 0xFFu;
    float fa = (float)a8;
    float fr = (float)((r8 * a8 + 127u) / 255u);
    float fg = (float)((g8 * a8 + 127u) / 255u);
    float fb = (float)((b8 * a8 + 127u) / 255u);

    int x_start = dst_x < 0.0f ? 0 : (int)dst_x;
    int x_end = (int)(dst_x + dst_w + 0.9999f);
    if (x_end > ICON_OUT_SIZE) {
        x_end = ICON_OUT_SIZE;
    }
    int y_start = dst_y < 0.0f ? 0 : (int)dst_y;
    int y_end = (int)(dst_y + dst_h + 0.9999f);
    if (y_end > ICON_OUT_SIZE) {
        y_end = ICON_OUT_SIZE;
    }

    for (int dy = y_start; dy < y_end; dy++) {
        float y_lo = (float)dy > dst_y ? (float)dy : dst_y;
        float y_hi = (float)(dy + 1) < dst_y + dst_h ? (float)(dy + 1) : dst_y + dst_h;
        float cov_y = my_clampf(y_hi - y_lo, 0.0f, 1.0f);
        if (cov_y <= 0.0f) {
            continue;
        }
        for (int dx = x_start; dx < x_end; dx++) {
            float x_lo = (float)dx > dst_x ? (float)dx : dst_x;
            float x_hi = (float)(dx + 1) < dst_x + dst_w ? (float)(dx + 1) : dst_x + dst_w;
            float cov = cov_y * my_clampf(x_hi - x_lo, 0.0f, 1.0f);
            if (cov <= 0.0f) {
                continue;
            }
            float sa = fa * cov;
            float sr = fr * cov;
            float sg = fg * cov;
            float sb = fb * cov;
            uint8_t *dp = dst_96 + ((size_t)dy * ICON_OUT_SIZE + (size_t)dx) * 4u;
            if (!alpha_blend) {
                uint8_t a = (uint8_t)my_clampf(sa + 0.5f, 0.0f, 255.0f);
                dp[0] = (uint8_t)my_clampf(sr + 0.5f, 0.0f, (float)a);
                dp[1] = (uint8_t)my_clampf(sg + 0.5f, 0.0f, (float)a);
                dp[2] = (uint8_t)my_clampf(sb + 0.5f, 0.0f, (float)a);
                dp[3] = a;
            } else {
                float inv_a = 1.0f - my_clampf(sa / 255.0f, 0.0f, 1.0f);
                uint8_t a = (uint8_t)my_clampf(sa + (float)dp[3] * inv_a + 0.5f, 0.0f, 255.0f);
                dp[0] = (uint8_t)my_clampf(sr + (float)dp[0] * inv_a + 0.5f, 0.0f, (float)a);
                dp[1] = (uint8_t)my_clampf(sg + (float)dp[1] * inv_a + 0.5f, 0.0f, (float)a);
                dp[2] = (uint8_t)my_clampf(sb + (float)dp[2] * inv_a + 0.5f, 0.0f, (float)a);
                dp[3] = a;
            }
        }
    }
}

static void apply_miui_squircle_mask(uint8_t *rgba_96) {
    const float half = (float)ICON_OUT_SIZE * 0.5f;
    const float edge = 0.96f;
    const float aa_w = 0.032f;
    const float edge_hi = edge + aa_w * 0.5f;

    for (int y = 0; y < ICON_OUT_SIZE; y++) {
        float ny = ((float)y + 0.5f) / half - 1.0f;
        float v = my_fabsf(ny);
        float v4 = v * v;
        v4 = v4 * v4;
        for (int x = 0; x < ICON_OUT_SIZE; x++) {
            float nx = ((float)x + 0.5f) / half - 1.0f;
            float u = my_fabsf(nx);
            float u4 = u * u;
            u4 = u4 * u4;
            float r = my_sqrtf(my_sqrtf(u4 + v4));
            float cov = my_clampf((edge_hi - r) / aa_w, 0.0f, 1.0f);
            uint8_t *p = rgba_96 + ((size_t)y * ICON_OUT_SIZE + (size_t)x) * 4u;
            if (cov <= 0.0f) {
                p[0] = p[1] = p[2] = p[3] = 0;
            } else if (cov < 1.0f) {
                uint8_t a = (uint8_t)((float)p[3] * cov + 0.5f);
                p[0] = (uint8_t)my_clampf((float)p[0] * cov + 0.5f, 0.0f, (float)a);
                p[1] = (uint8_t)my_clampf((float)p[1] * cov + 0.5f, 0.0f, (float)a);
                p[2] = (uint8_t)my_clampf((float)p[2] * cov + 0.5f, 0.0f, (float)a);
                p[3] = a;
            }
        }
    }
}

static void *create_rust_bitmap_from_rgba96(const uint8_t *rgba_96) {
    if (!g_icon_apis.decode_ready || rgba_96 == NULL) {
        return NULL;
    }
    struct RResPtr cr = g_icon_apis.bmp_create(ICON_OUT_SIZE,
                                               ICON_OUT_SIZE,
                                               BITMAP_CONFIG_ARGB_8888,
                                               BITMAP_DEFAULT_DENSITY,
                                               1);
    if (cr.tag != 0) {
        drop_rvec_like(&cr.u.err, cr.u.err.vtable);
        return NULL;
    }
    void *bmp = cr.u.ptr;
    if (bmp == NULL) {
        return NULL;
    }
    g_icon_apis.bmp_set_has_alpha(bmp, 1);
    g_icon_apis.bmp_set_premul(bmp, 1);
    g_icon_apis.bmp_copy_from_buf(bmp, rgba_96);
    return bmp;
}

static bool try_load_mod_icon_png(const char *name, uint8_t *canvas_96) {
    if (!is_safe_icon_filename(name)) {
        return false;
    }
    char path[256];
    int n = snprintf(path, sizeof(path), "%s/%s.png", MIUI_MOD_ICONS_DIR, name);
    if (n <= 0 || (size_t)n >= sizeof(path)) {
        return false;
    }
    size_t fsz = 0;
    uint8_t *fbuf = read_file_bytes(path, &fsz);
    if (fbuf == NULL) {
        return false;
    }
    uint8_t *rgba = NULL;
    int sw = 0, sh = 0;
    bool ok = false;
    if (decode_bytes_to_rgba(fbuf, fsz, &rgba, &sw, &sh)) {
        blit_rgba_into_rect(canvas_96, rgba, sw, sh,
                            0.0f, 0.0f, (float)ICON_OUT_SIZE, (float)ICON_OUT_SIZE, false);
        free(rgba);
        ok = true;
    }
    free(fbuf);
    return ok;
}

/* ---------------- Pure-C Raw Binary AXML Reader & Vector/Shape Renderer ---------------- */

#define ICON_MAX_XML_BYTES (512u * 1024u)
#define AXML_CHUNK_STRING_POOL 0x0001u
#define AXML_CHUNK_START_ELEMENT 0x0102u
#define AXML_CHUNK_END_ELEMENT 0x0103u

#define AXML_TYPE_REFERENCE 0x01u
#define AXML_TYPE_STRING 0x03u
#define AXML_TYPE_FLOAT 0x04u
#define AXML_TYPE_DIMENSION 0x05u
#define AXML_TYPE_FRACTION 0x06u
#define AXML_TYPE_INT_DEC 0x10u
#define AXML_TYPE_INT_HEX 0x11u
#define AXML_TYPE_INT_COLOR_ARGB8 0x1cu
#define AXML_TYPE_INT_COLOR_RGB8 0x1du
#define AXML_TYPE_INT_COLOR_ARGB4 0x1eu
#define AXML_TYPE_INT_COLOR_RGB4 0x1fu

static inline uint16_t axml_rd_u16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t axml_rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline int32_t axml_rd_i32(const uint8_t *p) {
    return (int32_t)axml_rd_u32(p);
}

static void my_paint_set_style(void *paint, uint8_t style);

struct AxmlDoc {
    const uint8_t *buf;
    size_t len;
    uint32_t str_cnt;
    bool is_utf8;
    const uint8_t *offsets;
    const uint8_t *str_base;
    const uint8_t *pool_end;
};

struct AxmlAttr {
    int32_t name_idx;
    int32_t raw_idx;
    uint8_t type;
    uint32_t data;
};

static bool axml_init(struct AxmlDoc *doc, const uint8_t *buf, size_t len) {
    memset(doc, 0, sizeof(*doc));
    if (buf == NULL || len < 8) {
        return false;
    }
    if (axml_rd_u16(buf) != 0x0003u || axml_rd_u16(buf + 2) < 8) {
        return false;
    }
    uint32_t total = axml_rd_u32(buf + 4);
    if (total >= 8 && total < len) {
        len = (size_t)total;
    }
    doc->buf = buf;
    doc->len = len;

    size_t pos = axml_rd_u16(buf + 2);
    while (pos + 8 <= len) {
        uint16_t ctype = axml_rd_u16(buf + pos);
        uint16_t chdr = axml_rd_u16(buf + pos + 2);
        uint32_t csz = axml_rd_u32(buf + pos + 4);
        if (csz < 8 || chdr < 8 || chdr > csz || (size_t)csz > len - pos) {
            break;
        }
        if (ctype == AXML_CHUNK_STRING_POOL && chdr >= 28 && csz >= 28) {
            uint32_t scnt = axml_rd_u32(buf + pos + 8);
            uint32_t flags = axml_rd_u32(buf + pos + 16);
            uint32_t soff = axml_rd_u32(buf + pos + 20);
            if ((uint64_t)chdr + (uint64_t)scnt * 4u <= (uint64_t)csz && soff <= csz) {
                doc->str_cnt = scnt;
                doc->is_utf8 = (flags & (1u << 8)) != 0;
                doc->offsets = buf + pos + chdr;
                doc->str_base = buf + pos + soff;
                doc->pool_end = buf + pos + csz;
                break;
            }
        }
        pos += csz;
    }
    return doc->str_cnt > 0 && doc->offsets != NULL;
}

static bool axml_get_str_span(const struct AxmlDoc *doc,
                              int32_t idx,
                              const uint8_t **out_ptr,
                              size_t *out_units,
                              bool *out_utf8) {
    if (doc == NULL || idx < 0 || (uint32_t)idx >= doc->str_cnt ||
        doc->offsets == NULL || doc->str_base == NULL || doc->pool_end == NULL) {
        return false;
    }
    uint32_t off = axml_rd_u32(doc->offsets + (size_t)idx * 4u);
    if ((size_t)off >= (size_t)(doc->pool_end - doc->str_base)) {
        return false;
    }
    const uint8_t *sp = doc->str_base + off;
    if (doc->is_utf8) {
        /* skip UTF-16 length (1 or 2 bytes) */
        if (sp >= doc->pool_end) {
            return false;
        }
        if ((*sp & 0x80u) != 0) {
            sp += 2;
        } else {
            sp += 1;
        }
        if (sp >= doc->pool_end) {
            return false;
        }
        size_t blen = *sp++;
        if ((blen & 0x80u) != 0) {
            if (sp >= doc->pool_end) {
                return false;
            }
            blen = ((blen & 0x7Fu) << 8) | *sp++;
        }
        if (blen > (size_t)(doc->pool_end - sp)) {
            return false;
        }
        *out_ptr = sp;
        *out_units = blen;
        *out_utf8 = true;
        return true;
    } else {
        if ((size_t)(doc->pool_end - sp) < 2) {
            return false;
        }
        size_t ulen = axml_rd_u16(sp);
        sp += 2;
        if ((ulen & 0x8000u) != 0) {
            if ((size_t)(doc->pool_end - sp) < 2) {
                return false;
            }
            ulen = ((ulen & 0x7FFFu) << 16) | axml_rd_u16(sp);
            sp += 2;
        }
        if (ulen > (size_t)(doc->pool_end - sp) / 2u) {
            return false;
        }
        *out_ptr = sp;
        *out_units = ulen;
        *out_utf8 = false;
        return true;
    }
}

static bool axml_str_eq(const struct AxmlDoc *doc, int32_t idx, const char *cstr) {
    const uint8_t *p = NULL;
    size_t units = 0;
    bool utf8 = false;
    if (!axml_get_str_span(doc, idx, &p, &units, &utf8) || cstr == NULL) {
        return false;
    }
    size_t clen = strlen(cstr);
    if (utf8) {
        return units == clen && memcmp(p, cstr, clen) == 0;
    }
    if (units != clen) {
        return false;
    }
    for (size_t i = 0; i < clen; i++) {
        uint16_t ch = axml_rd_u16(p + i * 2u);
        if (ch != (uint8_t)cstr[i]) {
            return false;
        }
    }
    return true;
}

static bool axml_str_ends_with(const struct AxmlDoc *doc, int32_t idx, const char *suffix) {
    const uint8_t *p = NULL;
    size_t units = 0;
    bool utf8 = false;
    if (!axml_get_str_span(doc, idx, &p, &units, &utf8) || suffix == NULL) {
        return false;
    }
    size_t slen = strlen(suffix);
    if (units < slen) {
        return false;
    }
    if (utf8) {
        return memcmp(p + (units - slen), suffix, slen) == 0;
    }
    size_t base = units - slen;
    for (size_t i = 0; i < slen; i++) {
        uint16_t ch = axml_rd_u16(p + (base + i) * 2u);
        if (ch != (uint8_t)suffix[i]) {
            return false;
        }
    }
    return true;
}

static bool axml_copy_str(const struct AxmlDoc *doc,
                          int32_t idx,
                          char **buf_io,
                          size_t *cap_io,
                          size_t *out_len) {
    const uint8_t *p = NULL;
    size_t units = 0;
    bool utf8 = false;
    if (!axml_get_str_span(doc, idx, &p, &units, &utf8) || buf_io == NULL || cap_io == NULL) {
        return false;
    }
    size_t need = (utf8 ? units : units * 3u) + 1u;
    if (need > 256u * 1024u) {
        return false;
    }
    if (*buf_io == NULL || *cap_io < need) {
        size_t new_cap = need < 256u ? 256u : need;
        char *grown = (char *)realloc(*buf_io, new_cap);
        if (grown == NULL) {
            return false;
        }
        *buf_io = grown;
        *cap_io = new_cap;
    }
    char *dst = *buf_io;
    size_t o = 0;
    if (utf8) {
        if (units > 0) {
            memcpy(dst, p, units);
            o = units;
        }
    } else {
        for (size_t i = 0; i < units; i++) {
            uint16_t ch = axml_rd_u16(p + i * 2u);
            if (ch < 0x80u) {
                dst[o++] = (char)ch;
            } else if (ch < 0x800u) {
                dst[o++] = (char)(0xC0u | (ch >> 6));
                dst[o++] = (char)(0x80u | (ch & 0x3Fu));
            } else {
                dst[o++] = (char)(0xE0u | (ch >> 12));
                dst[o++] = (char)(0x80u | ((ch >> 6) & 0x3Fu));
                dst[o++] = (char)(0x80u | (ch & 0x3Fu));
            }
        }
    }
    dst[o] = '\0';
    if (out_len != NULL) {
        *out_len = o;
    }
    return true;
}

static size_t axml_read_elem_attrs(const struct AxmlDoc *doc,
                                   size_t elem_pos,
                                   uint16_t chdr,
                                   uint32_t csz,
                                   struct AxmlAttr *out_attrs,
                                   size_t max_attrs) {
    if (csz < (uint32_t)chdr + 20u || chdr < 16) {
        return 0;
    }
    const uint8_t *base = doc->buf + elem_pos + 16;
    uint16_t attr_start = axml_rd_u16(base + 8);
    uint16_t attr_sz = axml_rd_u16(base + 10);
    uint16_t attr_cnt = axml_rd_u16(base + 12);
    if (attr_sz < 20u) {
        return 0;
    }
    size_t ap = elem_pos + 16 + attr_start;
    size_t end = elem_pos + csz;
    size_t n = 0;
    for (uint16_t i = 0; i < attr_cnt && n < max_attrs; i++) {
        if (ap + attr_sz > end) {
            break;
        }
        const uint8_t *a = doc->buf + ap;
        out_attrs[n].name_idx = axml_rd_i32(a + 4);
        out_attrs[n].raw_idx = axml_rd_i32(a + 8);
        out_attrs[n].type = a[15];
        out_attrs[n].data = axml_rd_u32(a + 16);
        n++;
        ap += attr_sz;
    }
    return n;
}

static size_t axml_find_matching_end(const struct AxmlDoc *doc,
                                     size_t start_elem_pos,
                                     size_t limit_end) {
    size_t pos = start_elem_pos;
    int depth = 0;
    while (pos + 8 <= limit_end) {
        uint16_t ctype = axml_rd_u16(doc->buf + pos);
        uint16_t chdr = axml_rd_u16(doc->buf + pos + 2);
        uint32_t csz = axml_rd_u32(doc->buf + pos + 4);
        if (csz < 8 || chdr < 8 || chdr > csz || (size_t)csz > limit_end - pos) {
            break;
        }
        if (ctype == AXML_CHUNK_START_ELEMENT) {
            depth++;
        } else if (ctype == AXML_CHUNK_END_ELEMENT) {
            depth--;
            if (depth == 0) {
                return pos + csz;
            }
        }
        pos += csz;
    }
    return limit_end;
}

static float axml_decode_complex(uint32_t data) {
    static const float kRadixMult[4] = {
        1.0f / 256.0f,
        1.0f / 32768.0f,
        1.0f / 8388608.0f,
        1.0f / 2147483648.0f,
    };
    int32_t mantissa = (int32_t)(data & ~0xFFu);
    return (float)mantissa * kRadixMult[(data >> 4) & 3u];
}

static float axml_attr_to_float(const struct AxmlDoc *doc,
                                const struct AxmlAttr *a,
                                float default_val) {
    if (a == NULL) {
        return default_val;
    }
    if (a->type == AXML_TYPE_FLOAT) {
        float fv;
        memcpy(&fv, &a->data, sizeof(fv));
        return fv;
    }
    if (a->type == AXML_TYPE_DIMENSION || a->type == AXML_TYPE_FRACTION) {
        return axml_decode_complex(a->data);
    }
    if (a->type == AXML_TYPE_INT_DEC || a->type == AXML_TYPE_INT_HEX) {
        return (float)(int32_t)a->data;
    }
    if (a->type == AXML_TYPE_STRING) {
        char *tmp = NULL;
        size_t cap = 0;
        float fv = default_val;
        if (axml_copy_str(doc, (int32_t)a->data, &tmp, &cap, NULL) && tmp != NULL) {
            char *endp = NULL;
            float parsed = strtof(tmp, &endp);
            if (endp != tmp) {
                fv = parsed;
            }
        }
        free(tmp);
        return fv;
    }
    return default_val;
}

static float axml_attr_to_inset_frac(const struct AxmlDoc *doc, const struct AxmlAttr *a) {
    if (a == NULL) {
        return 0.0f;
    }
    if (a->type == AXML_TYPE_FRACTION) {
        return my_clampf(axml_decode_complex(a->data), 0.0f, 0.45f);
    }
    if (a->type == AXML_TYPE_DIMENSION) {
        return my_clampf(axml_decode_complex(a->data) / 108.0f, 0.0f, 0.45f);
    }
    if (a->type == AXML_TYPE_FLOAT) {
        float fv;
        memcpy(&fv, &a->data, sizeof(fv));
        return my_clampf(fv, 0.0f, 0.45f);
    }
    (void)doc;
    return 0.0f;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    return -1;
}

static bool axml_parse_hex_color(const char *s, uint32_t *out_argb) {
    if (s == NULL || s[0] != '#') {
        return false;
    }
    size_t n = strlen(s + 1);
    uint32_t d[8];
    if (n != 3 && n != 4 && n != 6 && n != 8) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        int v = hex_nibble(s[1 + i]);
        if (v < 0) {
            return false;
        }
        d[i] = (uint32_t)v;
    }
    if (n == 3) {
        *out_argb = 0xFF000000u | (d[0] * 0x11u << 16) | (d[1] * 0x11u << 8) | (d[2] * 0x11u);
        return true;
    }
    if (n == 4) {
        *out_argb = (d[0] * 0x11u << 24) | (d[1] * 0x11u << 16) |
                    (d[2] * 0x11u << 8) | (d[3] * 0x11u);
        return true;
    }
    if (n == 6) {
        *out_argb = 0xFF000000u |
                    (((d[0] << 4) | d[1]) << 16) |
                    (((d[2] << 4) | d[3]) << 8) |
                    ((d[4] << 4) | d[5]);
        return true;
    }
    *out_argb = (((d[0] << 4) | d[1]) << 24) |
                (((d[2] << 4) | d[3]) << 16) |
                (((d[4] << 4) | d[5]) << 8) |
                ((d[6] << 4) | d[7]);
    return true;
}

static bool resolve_color_res_id(void *res, uint32_t res_id, uint32_t *out_argb) {
    if (res_id == 0) {
        return false;
    }
    if (res != NULL && g_icon_apis.res_get_color != NULL) {
        struct RResU32 cr = g_icon_apis.res_get_color(res, res_id, NULL);
        if (cr.tag == 0) {
            *out_argb = cr.val;
            return true;
        }
        struct RString err;
        memcpy(&err, cr.rest, sizeof(err));
        drop_rvec_like(&err, err.vtable);
    }
    if (res != NULL && g_icon_apis.res_get_csl != NULL &&
        g_icon_apis.csl_get_default_color != NULL && g_icon_apis.csl_drop != NULL) {
        struct RResPtr csr = g_icon_apis.res_get_csl(res, res_id, NULL);
        if (csr.tag == 0) {
            if (csr.u.ptr != NULL) {
                *out_argb = g_icon_apis.csl_get_default_color(csr.u.ptr);
                g_icon_apis.csl_drop(csr.u.ptr);
                return true;
            }
        } else {
            drop_rvec_like(&csr.u.err, csr.u.err.vtable);
        }
    }
    if (res != NULL && g_icon_apis.tier3_ready) {
        struct RResPtr dr = g_icon_apis.res_load_drawable(res, res_id);
        if (dr.tag == 0) {
            bool ok = false;
            if (dr.u.ptr != NULL) {
                if (!g_icon_apis.drawable_is_empty(dr.u.ptr) &&
                    g_icon_apis.drawable_is_color(dr.u.ptr)) {
                    uint64_t cv = g_icon_apis.drawable_color_value(dr.u.ptr);
                    if ((cv & 1u) == 0) {
                        *out_argb = (uint32_t)(cv >> 32);
                        ok = true;
                    }
                }
                g_icon_apis.drawable_drop(dr.u.ptr);
            }
            if (ok) {
                return true;
            }
        } else {
            drop_rvec_like(&dr.u.err, dr.u.err.vtable);
        }
    }
    if (res_id == 0x0106000bu) {
        *out_argb = 0xFFFFFFFFu;
        return true;
    }
    if (res_id == 0x0106000cu) {
        *out_argb = 0xFF000000u;
        return true;
    }
    if (res_id == 0x0106000du) {
        *out_argb = 0x00000000u;
        return true;
    }
    return false;
}

static bool axml_resolve_color(void *res,
                               const struct AxmlDoc *doc,
                               const struct AxmlAttr *a,
                               uint32_t *out_argb) {
    if (a == NULL) {
        return false;
    }
    if (a->type == AXML_TYPE_INT_COLOR_ARGB8 || a->type == AXML_TYPE_INT_COLOR_ARGB4) {
        *out_argb = a->data;
        return true;
    }
    if (a->type == AXML_TYPE_INT_COLOR_RGB8 || a->type == AXML_TYPE_INT_COLOR_RGB4) {
        *out_argb = a->data | 0xFF000000u;
        return true;
    }
    if (a->type == AXML_TYPE_REFERENCE && a->data != 0) {
        return resolve_color_res_id(res, a->data, out_argb);
    }
    if (a->type == AXML_TYPE_STRING) {
        char *tmp = NULL;
        size_t cap = 0;
        bool ok = false;
        if (axml_copy_str(doc, (int32_t)a->data, &tmp, &cap, NULL) && tmp != NULL) {
            ok = axml_parse_hex_color(tmp, out_argb);
        }
        free(tmp);
        return ok;
    }
    return false;
}

static uint32_t average_argb_pair(uint32_t c0, uint32_t c1) {
    uint32_t a = (((c0 >> 24) & 0xFFu) + ((c1 >> 24) & 0xFFu)) / 2u;
    uint32_t r = (((c0 >> 16) & 0xFFu) + ((c1 >> 16) & 0xFFu)) / 2u;
    uint32_t g = (((c0 >> 8) & 0xFFu) + ((c1 >> 8) & 0xFFu)) / 2u;
    uint32_t b = ((c0 & 0xFFu) + (c1 & 0xFFu)) / 2u;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

/* 2x3 Affine Matrix: x' = a*x + c*y + e, y' = b*x + d*y + f */
struct Mat2D {
    float a, b, c, d, e, f;
};

static struct Mat2D mat_mul(struct Mat2D m1, struct Mat2D m2) {
    struct Mat2D r;
    r.a = m1.a * m2.a + m1.c * m2.b;
    r.b = m1.b * m2.a + m1.d * m2.b;
    r.c = m1.a * m2.c + m1.c * m2.d;
    r.d = m1.b * m2.c + m1.d * m2.d;
    r.e = m1.a * m2.e + m1.c * m2.f + m1.e;
    r.f = m1.b * m2.e + m1.d * m2.f + m1.f;
    return r;
}

static struct Mat2D mat_translate(float tx, float ty) {
    struct Mat2D m = {1.0f, 0.0f, 0.0f, 1.0f, tx, ty};
    return m;
}

static struct Mat2D mat_scale(float sx, float sy) {
    struct Mat2D m = {sx, 0.0f, 0.0f, sy, 0.0f, 0.0f};
    return m;
}

static struct Mat2D mat_rotate_deg(float deg) {
    float rad = deg * (float)(MY_PI / 180.0);
    float co = my_cosf(rad);
    float si = my_sinf(rad);
    struct Mat2D m = {co, si, -si, co, 0.0f, 0.0f};
    return m;
}

static void mat_apply(struct Mat2D m, float x, float y, float *ox, float *oy) {
    *ox = m.a * x + m.c * y + m.e;
    *oy = m.b * x + m.d * y + m.f;
}

/* ---------------- SVG pathData Parser (Transformed) ---------------- */

static void svg_skip_ws_comma(const char **pp) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') {
        p++;
    }
    *pp = p;
}

static bool svg_is_cmd(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool svg_parse_float(const char **pp, float *out) {
    svg_skip_ws_comma(pp);
    const char *p = *pp;
    if (*p == '\0' || svg_is_cmd(*p)) {
        return false;
    }
    char *endp = NULL;
    float v = strtof(p, &endp);
    if (endp == p) {
        return false;
    }
    *out = v;
    *pp = endp;
    return true;
}

static bool svg_parse_flag(const char **pp, int *out) {
    svg_skip_ws_comma(pp);
    const char *p = *pp;
    if (*p == '0' || *p == '1') {
        *out = *p - '0';
        *pp = p + 1;
        return true;
    }
    return false;
}

static void emit_arc_as_cubics(void *path,
                               struct Mat2D m,
                               float x1,
                               float y1,
                               float rx,
                               float ry,
                               float x_rot_deg,
                               int large_arc,
                               int sweep,
                               float x2,
                               float y2) {
    if (rx == 0.0f || ry == 0.0f || (x1 == x2 && y1 == y2)) {
        float tx, ty;
        mat_apply(m, x2, y2, &tx, &ty);
        g_icon_apis.path_line_to(path, tx, ty);
        return;
    }
    rx = my_fabsf(rx);
    ry = my_fabsf(ry);
    float phi = x_rot_deg * (float)(MY_PI / 180.0);
    float cos_p = my_cosf(phi);
    float sin_p = my_sinf(phi);

    float dx2 = (x1 - x2) * 0.5f;
    float dy2 = (y1 - y2) * 0.5f;
    float x1p = cos_p * dx2 + sin_p * dy2;
    float y1p = -sin_p * dx2 + cos_p * dy2;

    float rx2 = rx * rx;
    float ry2 = ry * ry;
    float x1p2 = x1p * x1p;
    float y1p2 = y1p * y1p;

    float lam = x1p2 / rx2 + y1p2 / ry2;
    if (lam > 1.0f) {
        float s = my_sqrtf(lam);
        rx *= s;
        ry *= s;
        rx2 = rx * rx;
        ry2 = ry * ry;
    }

    float num = rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2;
    float den = rx2 * y1p2 + ry2 * x1p2;
    if (num < 0.0f) {
        num = 0.0f;
    }
    float root = den > 0.0f ? my_sqrtf(num / den) : 0.0f;
    if ((large_arc != 0) == (sweep != 0)) {
        root = -root;
    }
    float cxp = root * (rx * y1p / ry);
    float cyp = root * (-ry * x1p / rx);

    float cx = cos_p * cxp - sin_p * cyp + (x1 + x2) * 0.5f;
    float cy = sin_p * cxp + cos_p * cyp + (y1 + y2) * 0.5f;

    float ux = (x1p - cxp) / rx;
    float uy = (y1p - cyp) / ry;
    float vx = (-x1p - cxp) / rx;
    float vy = (-y1p - cyp) / ry;

    float ulen = my_sqrtf(ux * ux + uy * uy);
    float vlen = my_sqrtf(vx * vx + vy * vy);
    if (ulen <= 1e-6f || vlen <= 1e-6f) {
        float tx, ty;
        mat_apply(m, x2, y2, &tx, &ty);
        g_icon_apis.path_line_to(path, tx, ty);
        return;
    }

    float th1 = my_atan2f(uy, ux);
    float cos_d = my_clampf((ux * vx + uy * vy) / (ulen * vlen), -1.0f, 1.0f);
    float dth = my_acosf(cos_d);
    if ((ux * vy - uy * vx) < 0.0f) {
        dth = -dth;
    }
    if (sweep == 0 && dth > 0.0f) {
        dth -= (float)MY_TWO_PI;
    } else if (sweep != 0 && dth < 0.0f) {
        dth += (float)MY_TWO_PI;
    }

    int segs = (int)(my_fabsf(dth) / (float)MY_HALF_PI) + 1;
    if (segs > 8) {
        segs = 8;
    }
    float step = dth / (float)segs;
    float k_sin = my_sinf(step * 0.5f);
    float k_cos = my_cosf(step * 0.5f);
    float alpha = (k_cos > -0.9999f && (1.0f + k_cos) > 1e-6f)
                      ? (4.0f / 3.0f) * (k_sin / (1.0f + k_cos))
                      : 0.0f;

    float t = th1;
    for (int i = 0; i < segs; i++) {
        float t_next = t + step;
        float ct = my_cosf(t), st = my_sinf(t);
        float cn = my_cosf(t_next), sn = my_sinf(t_next);

        float ep1x = ct - alpha * st;
        float ep1y = st + alpha * ct;
        float ep2x = cn + alpha * sn;
        float ep2y = sn - alpha * cn;

        float p1x = cx + cos_p * (rx * ep1x) - sin_p * (ry * ep1y);
        float p1y = cy + sin_p * (rx * ep1x) + cos_p * (ry * ep1y);
        float p2x = cx + cos_p * (rx * ep2x) - sin_p * (ry * ep2y);
        float p2y = cy + sin_p * (rx * ep2x) + cos_p * (ry * ep2y);
        float p3x = (i == segs - 1) ? x2 : (cx + cos_p * (rx * cn) - sin_p * (ry * sn));
        float p3y = (i == segs - 1) ? y2 : (cy + sin_p * (rx * cn) + cos_p * (ry * sn));

        float tp1x, tp1y, tp2x, tp2y, tp3x, tp3y;
        mat_apply(m, p1x, p1y, &tp1x, &tp1y);
        mat_apply(m, p2x, p2y, &tp2x, &tp2y);
        mat_apply(m, p3x, p3y, &tp3x, &tp3y);
        g_icon_apis.path_cubic_to(path, tp1x, tp1y, tp2x, tp2y, tp3x, tp3y);
        t = t_next;
    }
}

static bool emit_svg_path_transformed(void *path, struct Mat2D m, const char *d) {
    if (path == NULL || d == NULL) {
        return false;
    }
    const char *p = d;
    char cmd = 0;
    char prev_cmd = 0;
    float cx = 0.0f, cy = 0.0f;
    float sx = 0.0f, sy = 0.0f;
    float last_ctrl_x = 0.0f, last_ctrl_y = 0.0f;
    bool emitted = false;
    int guard = 0;

    while (guard++ < 8192) {
        svg_skip_ws_comma(&p);
        if (*p == '\0') {
            break;
        }
        if (svg_is_cmd(*p)) {
            cmd = *p++;
        } else if (cmd == 0) {
            break;
        }
        bool rel = (cmd >= 'a' && cmd <= 'z');
        char ucmd = rel ? (char)(cmd - 'a' + 'A') : cmd;

        if (ucmd == 'Z') {
            g_icon_apis.path_close(path);
            cx = sx;
            cy = sy;
            last_ctrl_x = cx;
            last_ctrl_y = cy;
            prev_cmd = 'Z';
            cmd = 0;
            emitted = true;
            continue;
        }

        if (ucmd == 'M') {
            float x, y;
            if (!svg_parse_float(&p, &x) || !svg_parse_float(&p, &y)) {
                break;
            }
            cx = rel ? cx + x : x;
            cy = rel ? cy + y : y;
            sx = cx;
            sy = cy;
            float tx, ty;
            mat_apply(m, cx, cy, &tx, &ty);
            g_icon_apis.path_move_to(path, tx, ty);
            last_ctrl_x = cx;
            last_ctrl_y = cy;
            prev_cmd = 'M';
            cmd = rel ? 'l' : 'L';
            emitted = true;
        } else if (ucmd == 'L') {
            float x, y;
            if (!svg_parse_float(&p, &x) || !svg_parse_float(&p, &y)) {
                break;
            }
            cx = rel ? cx + x : x;
            cy = rel ? cy + y : y;
            float tx, ty;
            mat_apply(m, cx, cy, &tx, &ty);
            g_icon_apis.path_line_to(path, tx, ty);
            last_ctrl_x = cx;
            last_ctrl_y = cy;
            prev_cmd = 'L';
            emitted = true;
        } else if (ucmd == 'H') {
            float x;
            if (!svg_parse_float(&p, &x)) {
                break;
            }
            cx = rel ? cx + x : x;
            float tx, ty;
            mat_apply(m, cx, cy, &tx, &ty);
            g_icon_apis.path_line_to(path, tx, ty);
            last_ctrl_x = cx;
            last_ctrl_y = cy;
            prev_cmd = 'H';
            emitted = true;
        } else if (ucmd == 'V') {
            float y;
            if (!svg_parse_float(&p, &y)) {
                break;
            }
            cy = rel ? cy + y : y;
            float tx, ty;
            mat_apply(m, cx, cy, &tx, &ty);
            g_icon_apis.path_line_to(path, tx, ty);
            last_ctrl_x = cx;
            last_ctrl_y = cy;
            prev_cmd = 'V';
            emitted = true;
        } else if (ucmd == 'C') {
            float x1, y1, x2, y2, x, y;
            if (!svg_parse_float(&p, &x1) || !svg_parse_float(&p, &y1) ||
                !svg_parse_float(&p, &x2) || !svg_parse_float(&p, &y2) ||
                !svg_parse_float(&p, &x) || !svg_parse_float(&p, &y)) {
                break;
            }
            if (rel) {
                x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy;
            }
            float t1x, t1y, t2x, t2y, tx, ty;
            mat_apply(m, x1, y1, &t1x, &t1y);
            mat_apply(m, x2, y2, &t2x, &t2y);
            mat_apply(m, x, y, &tx, &ty);
            g_icon_apis.path_cubic_to(path, t1x, t1y, t2x, t2y, tx, ty);
            last_ctrl_x = x2;
            last_ctrl_y = y2;
            cx = x;
            cy = y;
            prev_cmd = 'C';
            emitted = true;
        } else if (ucmd == 'S') {
            float x2, y2, x, y;
            if (!svg_parse_float(&p, &x2) || !svg_parse_float(&p, &y2) ||
                !svg_parse_float(&p, &x) || !svg_parse_float(&p, &y)) {
                break;
            }
            float x1 = (prev_cmd == 'C' || prev_cmd == 'S') ? (2.0f * cx - last_ctrl_x) : cx;
            float y1 = (prev_cmd == 'C' || prev_cmd == 'S') ? (2.0f * cy - last_ctrl_y) : cy;
            if (rel) {
                x2 += cx; y2 += cy; x += cx; y += cy;
            }
            float t1x, t1y, t2x, t2y, tx, ty;
            mat_apply(m, x1, y1, &t1x, &t1y);
            mat_apply(m, x2, y2, &t2x, &t2y);
            mat_apply(m, x, y, &tx, &ty);
            g_icon_apis.path_cubic_to(path, t1x, t1y, t2x, t2y, tx, ty);
            last_ctrl_x = x2;
            last_ctrl_y = y2;
            cx = x;
            cy = y;
            prev_cmd = 'S';
            emitted = true;
        } else if (ucmd == 'Q') {
            float x1, y1, x, y;
            if (!svg_parse_float(&p, &x1) || !svg_parse_float(&p, &y1) ||
                !svg_parse_float(&p, &x) || !svg_parse_float(&p, &y)) {
                break;
            }
            if (rel) {
                x1 += cx; y1 += cy; x += cx; y += cy;
            }
            float t1x, t1y, tx, ty;
            mat_apply(m, x1, y1, &t1x, &t1y);
            mat_apply(m, x, y, &tx, &ty);
            g_icon_apis.path_quad_to(path, t1x, t1y, tx, ty);
            last_ctrl_x = x1;
            last_ctrl_y = y1;
            cx = x;
            cy = y;
            prev_cmd = 'Q';
            emitted = true;
        } else if (ucmd == 'T') {
            float x, y;
            if (!svg_parse_float(&p, &x) || !svg_parse_float(&p, &y)) {
                break;
            }
            float x1 = (prev_cmd == 'Q' || prev_cmd == 'T') ? (2.0f * cx - last_ctrl_x) : cx;
            float y1 = (prev_cmd == 'Q' || prev_cmd == 'T') ? (2.0f * cy - last_ctrl_y) : cy;
            if (rel) {
                x += cx; y += cy;
            }
            float t1x, t1y, tx, ty;
            mat_apply(m, x1, y1, &t1x, &t1y);
            mat_apply(m, x, y, &tx, &ty);
            g_icon_apis.path_quad_to(path, t1x, t1y, tx, ty);
            last_ctrl_x = x1;
            last_ctrl_y = y1;
            cx = x;
            cy = y;
            prev_cmd = 'T';
            emitted = true;
        } else if (ucmd == 'A') {
            float rx, ry, x_rot, x, y;
            int large_arc = 0, sweep = 0;
            if (!svg_parse_float(&p, &rx) || !svg_parse_float(&p, &ry) ||
                !svg_parse_float(&p, &x_rot) ||
                !svg_parse_flag(&p, &large_arc) || !svg_parse_flag(&p, &sweep) ||
                !svg_parse_float(&p, &x) || !svg_parse_float(&p, &y)) {
                break;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            emit_arc_as_cubics(path, m, cx, cy, rx, ry, x_rot, large_arc, sweep, x, y);
            cx = x;
            cy = y;
            last_ctrl_x = cx;
            last_ctrl_y = cy;
            prev_cmd = 'A';
            emitted = true;
        } else {
            break;
        }
    }
    return emitted;
}

static bool buffer_has_nonzero_alpha(const uint8_t *rgba_96) {
    for (size_t i = 0; i < (size_t)ICON_OUT_SIZE * ICON_OUT_SIZE; i++) {
        if (rgba_96[i * 4 + 3] != 0) {
            return true;
        }
    }
    return false;
}

static void *create_cleared_raster_bitmap96(void) {
    struct RResPtr cr = g_icon_apis.bmp_create(ICON_OUT_SIZE,
                                               ICON_OUT_SIZE,
                                               BITMAP_CONFIG_ARGB_8888,
                                               BITMAP_DEFAULT_DENSITY,
                                               1);
    if (cr.tag != 0) {
        drop_rvec_like(&cr.u.err, cr.u.err.vtable);
        return NULL;
    }
    void *bmp = cr.u.ptr;
    if (bmp == NULL) {
        return NULL;
    }
    g_icon_apis.bmp_set_has_alpha(bmp, 1);
    g_icon_apis.bmp_set_premul(bmp, 1);
    uint8_t *zeros = (uint8_t *)calloc(1, (size_t)ICON_OUT_SIZE * ICON_OUT_SIZE * 4u);
    if (zeros != NULL) {
        g_icon_apis.bmp_copy_from_buf(bmp, zeros);
        free(zeros);
    }
    return bmp;
}

struct VectorPathState {
    bool active;
    char *path_data;
    size_t path_cap;
    bool has_data;
    bool has_fill;
    uint32_t fill_color;
    float fill_alpha;
    bool has_stroke;
    uint32_t stroke_color;
    float stroke_width;
    float stroke_alpha;
    struct Mat2D mat;
};

static void flush_vector_path(void *canvas,
                              void *paint,
                              struct VectorPathState *ps,
                              float vec_alpha,
                              bool *any_drawn) {
    if (!ps->active) {
        return;
    }
    ps->active = false;
    if (!ps->has_data || ps->path_data == NULL || ps->path_data[0] == '\0') {
        return;
    }
    bool do_fill = ps->has_fill && ((ps->fill_color >> 24) > 0);
    bool do_stroke = ps->has_stroke && ps->stroke_width > 0.0f && ((ps->stroke_color >> 24) > 0);
    if (!do_fill && !do_stroke) {
        return;
    }

    void *path = g_icon_apis.path_new();
    if (path == NULL) {
        return;
    }
    if (emit_svg_path_transformed(path, ps->mat, ps->path_data)) {
        if (do_fill) {
            int32_t a = (int32_t)((float)((ps->fill_color >> 24) & 0xFFu) *
                                  ps->fill_alpha * vec_alpha + 0.5f);
            a = a < 0 ? 0 : (a > 255 ? 255 : a);
            if (a > 0) {
                my_paint_set_style(paint, PAINT_STYLE_FILL);
                g_icon_apis.paint_set_color(paint, ps->fill_color | 0xFF000000u);
                g_icon_apis.paint_set_alpha(paint, a);
                g_icon_apis.canvas_draw_path(canvas, path, paint);
                *any_drawn = true;
            }
        }
        if (do_stroke) {
            int32_t a = (int32_t)((float)((ps->stroke_color >> 24) & 0xFFu) *
                                  ps->stroke_alpha * vec_alpha + 0.5f);
            a = a < 0 ? 0 : (a > 255 ? 255 : a);
            float det = my_fabsf(ps->mat.a * ps->mat.d - ps->mat.b * ps->mat.c);
            float sc = my_sqrtf(det);
            float sw = ps->stroke_width * sc;
            if (a > 0 && sw > 0.0f) {
                my_paint_set_style(paint, PAINT_STYLE_STROKE);
                g_icon_apis.paint_set_stroke_width(paint, sw);
                g_icon_apis.paint_set_color(paint, ps->stroke_color | 0xFF000000u);
                g_icon_apis.paint_set_alpha(paint, a);
                g_icon_apis.canvas_draw_path(canvas, path, paint);
                *any_drawn = true;
            }
        }
    }
    g_icon_apis.path_drop(path);
}

static bool render_vector_xml_range(void *res,
                                    const struct AxmlDoc *doc,
                                    size_t start_pos,
                                    size_t end_pos,
                                    uint8_t *canvas_96,
                                    float dst_x,
                                    float dst_y,
                                    float dst_w,
                                    float dst_h) {
    if (!g_icon_apis.canvas_raster_ready || doc == NULL || start_pos >= end_pos) {
        return false;
    }

    uint16_t root_chdr = axml_rd_u16(doc->buf + start_pos + 2);
    uint32_t root_csz = axml_rd_u32(doc->buf + start_pos + 4);
    struct AxmlAttr rattrs[24];
    size_t rattr_n = axml_read_elem_attrs(doc, start_pos, root_chdr, root_csz, rattrs, 24);
    float vw = 0.0f, vh = 0.0f, vec_alpha = 1.0f;
    for (size_t i = 0; i < rattr_n; i++) {
        if (axml_str_eq(doc, rattrs[i].name_idx, "viewportWidth")) {
            vw = axml_attr_to_float(doc, &rattrs[i], 0.0f);
        } else if (axml_str_eq(doc, rattrs[i].name_idx, "viewportHeight")) {
            vh = axml_attr_to_float(doc, &rattrs[i], 0.0f);
        } else if (axml_str_eq(doc, rattrs[i].name_idx, "width") && vw <= 0.0f) {
            vw = axml_attr_to_float(doc, &rattrs[i], 0.0f);
        } else if (axml_str_eq(doc, rattrs[i].name_idx, "height") && vh <= 0.0f) {
            vh = axml_attr_to_float(doc, &rattrs[i], 0.0f);
        } else if (axml_str_eq(doc, rattrs[i].name_idx, "alpha")) {
            vec_alpha = my_clampf(axml_attr_to_float(doc, &rattrs[i], 1.0f), 0.0f, 1.0f);
        }
    }
    if (vw <= 0.0f || vh <= 0.0f) {
        vw = 108.0f;
        vh = 108.0f;
    }

    void *tmp_bmp = create_cleared_raster_bitmap96();
    if (tmp_bmp == NULL) {
        return false;
    }
    void *canvas = g_icon_apis.canvas_init_raster(tmp_bmp);
    void *paint = g_icon_apis.paint_init();
    if (canvas == NULL || paint == NULL) {
        if (paint != NULL) {
            g_icon_apis.paint_drop(paint);
        }
        if (canvas != NULL) {
            g_icon_apis.canvas_drop(canvas);
        }
        g_icon_apis.bmp_destruct(tmp_bmp);
        return false;
    }
    g_icon_apis.paint_set_anti_alias(paint, 1);

    struct Mat2D mat_stack[18];
    int mat_sp = 0;
    mat_stack[0].a = dst_w / vw;
    mat_stack[0].b = 0.0f;
    mat_stack[0].c = 0.0f;
    mat_stack[0].d = dst_h / vh;
    mat_stack[0].e = dst_x;
    mat_stack[0].f = dst_y;

    struct VectorPathState ps;
    memset(&ps, 0, sizeof(ps));

    int aapt_target = 0; /* 1=fillColor, 2=strokeColor */
    int aapt_depth = 0;
    bool grad_has_start = false, grad_has_center = false, grad_has_end = false;
    uint32_t grad_start = 0, grad_center = 0, grad_end = 0;
    uint32_t item_sum_a = 0, item_sum_r = 0, item_sum_g = 0, item_sum_b = 0, item_cnt = 0;

    bool any_drawn = false;
    int group_overflow = 0;
    size_t pos = start_pos + root_csz;

    while (pos + 8 <= end_pos) {
        uint16_t ctype = axml_rd_u16(doc->buf + pos);
        uint16_t chdr = axml_rd_u16(doc->buf + pos + 2);
        uint32_t csz = axml_rd_u32(doc->buf + pos + 4);
        if (csz < 8 || chdr < 8 || chdr > csz || (size_t)csz > end_pos - pos) {
            break;
        }
        if (ctype == AXML_CHUNK_START_ELEMENT && chdr >= 16 && csz >= 24) {
            int32_t name_idx = axml_rd_i32(doc->buf + pos + 20);
            struct AxmlAttr attrs[24];
            size_t attr_n = axml_read_elem_attrs(doc, pos, chdr, csz, attrs, 24);

            if (aapt_target != 0) {
                aapt_depth++;
                if (axml_str_eq(doc, name_idx, "gradient")) {
                    for (size_t i = 0; i < attr_n; i++) {
                        uint32_t col = 0;
                        if (axml_str_eq(doc, attrs[i].name_idx, "startColor") &&
                            axml_resolve_color(res, doc, &attrs[i], &col)) {
                            grad_start = col; grad_has_start = true;
                        } else if (axml_str_eq(doc, attrs[i].name_idx, "centerColor") &&
                                   axml_resolve_color(res, doc, &attrs[i], &col)) {
                            grad_center = col; grad_has_center = true;
                        } else if (axml_str_eq(doc, attrs[i].name_idx, "endColor") &&
                                   axml_resolve_color(res, doc, &attrs[i], &col)) {
                            grad_end = col; grad_has_end = true;
                        }
                    }
                } else if (axml_str_eq(doc, name_idx, "item")) {
                    for (size_t i = 0; i < attr_n; i++) {
                        uint32_t col = 0;
                        if (axml_str_eq(doc, attrs[i].name_idx, "color") &&
                            axml_resolve_color(res, doc, &attrs[i], &col)) {
                            item_sum_a += (col >> 24) & 0xFFu;
                            item_sum_r += (col >> 16) & 0xFFu;
                            item_sum_g += (col >> 8) & 0xFFu;
                            item_sum_b += col & 0xFFu;
                            item_cnt++;
                        }
                    }
                }
            } else if (axml_str_eq(doc, name_idx, "group")) {
                float px = 0.0f, py = 0.0f, tx = 0.0f, ty = 0.0f;
                float sx = 1.0f, sy = 1.0f, rot = 0.0f;
                for (size_t i = 0; i < attr_n; i++) {
                    if (axml_str_eq(doc, attrs[i].name_idx, "pivotX")) {
                        px = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "pivotY")) {
                        py = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "translateX")) {
                        tx = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "translateY")) {
                        ty = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "scaleX")) {
                        sx = axml_attr_to_float(doc, &attrs[i], 1.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "scaleY")) {
                        sy = axml_attr_to_float(doc, &attrs[i], 1.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "rotation")) {
                        rot = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    }
                }
                if (mat_sp < 16) {
                    struct Mat2D gm = mat_translate(px + tx, py + ty);
                    if (rot != 0.0f) {
                        gm = mat_mul(gm, mat_rotate_deg(rot));
                    }
                    if (sx != 1.0f || sy != 1.0f) {
                        gm = mat_mul(gm, mat_scale(sx, sy));
                    }
                    if (px != 0.0f || py != 0.0f) {
                        gm = mat_mul(gm, mat_translate(-px, -py));
                    }
                    mat_stack[mat_sp + 1] = mat_mul(mat_stack[mat_sp], gm);
                    mat_sp++;
                } else {
                    group_overflow++;
                }
            } else if (axml_str_eq(doc, name_idx, "path")) {
                flush_vector_path(canvas, paint, &ps, vec_alpha, &any_drawn);
                ps.active = true;
                ps.has_data = false;
                ps.has_fill = false;
                ps.fill_color = 0;
                ps.fill_alpha = 1.0f;
                ps.has_stroke = false;
                ps.stroke_color = 0;
                ps.stroke_width = 0.0f;
                ps.stroke_alpha = 1.0f;
                ps.mat = mat_stack[mat_sp];
                for (size_t i = 0; i < attr_n; i++) {
                    uint32_t col = 0;
                    if (axml_str_eq(doc, attrs[i].name_idx, "pathData") &&
                        attrs[i].type == AXML_TYPE_STRING) {
                        ps.has_data = axml_copy_str(doc, (int32_t)attrs[i].data,
                                                    &ps.path_data, &ps.path_cap, NULL);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "fillColor") &&
                               axml_resolve_color(res, doc, &attrs[i], &col)) {
                        ps.has_fill = true;
                        ps.fill_color = col;
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "fillAlpha")) {
                        ps.fill_alpha = my_clampf(axml_attr_to_float(doc, &attrs[i], 1.0f),
                                                  0.0f, 1.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "strokeColor") &&
                               axml_resolve_color(res, doc, &attrs[i], &col)) {
                        ps.has_stroke = true;
                        ps.stroke_color = col;
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "strokeWidth")) {
                        ps.stroke_width = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "strokeAlpha")) {
                        ps.stroke_alpha = my_clampf(axml_attr_to_float(doc, &attrs[i], 1.0f),
                                                    0.0f, 1.0f);
                    }
                }
            } else if (ps.active && axml_str_ends_with(doc, name_idx, "attr")) {
                for (size_t i = 0; i < attr_n; i++) {
                    if (axml_str_eq(doc, attrs[i].name_idx, "name") &&
                        attrs[i].type == AXML_TYPE_STRING) {
                        if (axml_str_ends_with(doc, (int32_t)attrs[i].data, "fillColor")) {
                            aapt_target = 1;
                        } else if (axml_str_ends_with(doc, (int32_t)attrs[i].data, "strokeColor")) {
                            aapt_target = 2;
                        }
                        if (aapt_target != 0) {
                            aapt_depth = 1;
                            grad_has_start = grad_has_center = grad_has_end = false;
                            item_sum_a = item_sum_r = item_sum_g = item_sum_b = item_cnt = 0;
                        }
                        break;
                    }
                }
            }
        } else if (ctype == AXML_CHUNK_END_ELEMENT && csz >= 24) {
            int32_t name_idx = axml_rd_i32(doc->buf + pos + 20);
            if (aapt_target != 0) {
                aapt_depth--;
                if (aapt_depth <= 0) {
                    bool have_col = false;
                    uint32_t col = 0;
                    if (grad_has_center) {
                        col = grad_center;
                        have_col = true;
                    } else if (grad_has_start && grad_has_end) {
                        col = average_argb_pair(grad_start, grad_end);
                        have_col = true;
                    } else if (grad_has_start) {
                        col = grad_start;
                        have_col = true;
                    } else if (grad_has_end) {
                        col = grad_end;
                        have_col = true;
                    } else if (item_cnt > 0) {
                        col = ((item_sum_a / item_cnt) << 24) |
                              ((item_sum_r / item_cnt) << 16) |
                              ((item_sum_g / item_cnt) << 8) |
                              (item_sum_b / item_cnt);
                        have_col = true;
                    }
                    if (have_col) {
                        if (aapt_target == 1) {
                            ps.has_fill = true;
                            ps.fill_color = col;
                        } else if (aapt_target == 2) {
                            ps.has_stroke = true;
                            ps.stroke_color = col;
                        }
                    }
                    aapt_target = 0;
                    aapt_depth = 0;
                }
            } else if (axml_str_eq(doc, name_idx, "path")) {
                flush_vector_path(canvas, paint, &ps, vec_alpha, &any_drawn);
            } else if (axml_str_eq(doc, name_idx, "group")) {
                if (group_overflow > 0) {
                    group_overflow--;
                } else if (mat_sp > 0) {
                    mat_sp--;
                }
            }
        }
        pos += csz;
    }

    flush_vector_path(canvas, paint, &ps, vec_alpha, &any_drawn);
    free(ps.path_data);

    g_icon_apis.paint_drop(paint);
    g_icon_apis.canvas_drop(canvas);

    bool ok = false;
    if (any_drawn) {
        uint8_t *tmp_rgba = NULL;
        int tw = 0, th = 0;
        if (extract_rgba_from_rust_bitmap(tmp_bmp, &tmp_rgba, &tw, &th)) {
            if (buffer_has_nonzero_alpha(tmp_rgba)) {
                blit_rgba_into_rect(canvas_96, tmp_rgba, tw, th,
                                    0.0f, 0.0f, (float)ICON_OUT_SIZE, (float)ICON_OUT_SIZE, true);
                ok = true;
            }
            free(tmp_rgba);
        }
    }
    g_icon_apis.bmp_destruct(tmp_bmp);
    return ok;
}

static bool render_shape_xml_range(void *res,
                                   const struct AxmlDoc *doc,
                                   size_t start_pos,
                                   size_t end_pos,
                                   uint8_t *canvas_96,
                                   float dst_x,
                                   float dst_y,
                                   float dst_w,
                                   float dst_h,
                                   uint32_t *out_fallback_color,
                                   bool is_fg) {
    if (!g_icon_apis.canvas_raster_ready || doc == NULL || start_pos >= end_pos) {
        return false;
    }

    uint16_t root_chdr = axml_rd_u16(doc->buf + start_pos + 2);
    uint32_t root_csz = axml_rd_u32(doc->buf + start_pos + 4);
    struct AxmlAttr rattrs[16];
    size_t rattr_n = axml_read_elem_attrs(doc, start_pos, root_chdr, root_csz, rattrs, 16);
    int shape_type = 0; /* 0=rectangle, 1=oval */
    for (size_t i = 0; i < rattr_n; i++) {
        if (axml_str_eq(doc, rattrs[i].name_idx, "shape")) {
            shape_type = (int)rattrs[i].data;
        }
    }

    bool has_fill = false, has_stroke = false;
    uint32_t fill_col = 0, stroke_col = 0;
    float corner_r = 0.0f, stroke_w = 0.0f;
    bool grad_has_start = false, grad_has_center = false, grad_has_end = false;
    uint32_t grad_start = 0, grad_center = 0, grad_end = 0;

    size_t pos = start_pos + root_csz;
    while (pos + 8 <= end_pos) {
        uint16_t ctype = axml_rd_u16(doc->buf + pos);
        uint16_t chdr = axml_rd_u16(doc->buf + pos + 2);
        uint32_t csz = axml_rd_u32(doc->buf + pos + 4);
        if (csz < 8 || chdr < 8 || chdr > csz || (size_t)csz > end_pos - pos) {
            break;
        }
        if (ctype == AXML_CHUNK_START_ELEMENT && chdr >= 16 && csz >= 24) {
            int32_t name_idx = axml_rd_i32(doc->buf + pos + 20);
            struct AxmlAttr attrs[16];
            size_t attr_n = axml_read_elem_attrs(doc, pos, chdr, csz, attrs, 16);
            if (axml_str_eq(doc, name_idx, "solid")) {
                for (size_t i = 0; i < attr_n; i++) {
                    if (axml_str_eq(doc, attrs[i].name_idx, "color") &&
                        axml_resolve_color(res, doc, &attrs[i], &fill_col)) {
                        has_fill = true;
                    }
                }
            } else if (axml_str_eq(doc, name_idx, "gradient")) {
                for (size_t i = 0; i < attr_n; i++) {
                    uint32_t col = 0;
                    if (axml_str_eq(doc, attrs[i].name_idx, "startColor") &&
                        axml_resolve_color(res, doc, &attrs[i], &col)) {
                        grad_start = col; grad_has_start = true;
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "centerColor") &&
                               axml_resolve_color(res, doc, &attrs[i], &col)) {
                        grad_center = col; grad_has_center = true;
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "endColor") &&
                               axml_resolve_color(res, doc, &attrs[i], &col)) {
                        grad_end = col; grad_has_end = true;
                    }
                }
            } else if (axml_str_eq(doc, name_idx, "corners")) {
                for (size_t i = 0; i < attr_n; i++) {
                    if (axml_str_eq(doc, attrs[i].name_idx, "radius")) {
                        corner_r = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    }
                }
            } else if (axml_str_eq(doc, name_idx, "stroke")) {
                for (size_t i = 0; i < attr_n; i++) {
                    if (axml_str_eq(doc, attrs[i].name_idx, "color") &&
                        axml_resolve_color(res, doc, &attrs[i], &stroke_col)) {
                        has_stroke = true;
                    } else if (axml_str_eq(doc, attrs[i].name_idx, "width")) {
                        stroke_w = axml_attr_to_float(doc, &attrs[i], 0.0f);
                    }
                }
            }
        }
        pos += csz;
    }

    if (!has_fill) {
        if (grad_has_center) {
            fill_col = grad_center;
            has_fill = true;
        } else if (grad_has_start && grad_has_end) {
            fill_col = average_argb_pair(grad_start, grad_end);
            has_fill = true;
        } else if (grad_has_start) {
            fill_col = grad_start;
            has_fill = true;
        } else if (grad_has_end) {
            fill_col = grad_end;
            has_fill = true;
        }
    }
    if ((!has_fill || (fill_col >> 24) == 0) &&
        (!has_stroke || stroke_w <= 0.0f || (stroke_col >> 24) == 0)) {
        return false;
    }

    void *tmp_bmp = create_cleared_raster_bitmap96();
    if (tmp_bmp == NULL) {
        return false;
    }
    void *canvas = g_icon_apis.canvas_init_raster(tmp_bmp);
    void *paint = g_icon_apis.paint_init();
    if (canvas == NULL || paint == NULL) {
        if (paint != NULL) {
            g_icon_apis.paint_drop(paint);
        }
        if (canvas != NULL) {
            g_icon_apis.canvas_drop(canvas);
        }
        g_icon_apis.bmp_destruct(tmp_bmp);
        return false;
    }
    g_icon_apis.paint_set_anti_alias(paint, 1);

    float rx = shape_type == 1 ? dst_w * 0.5f : corner_r * (dst_w / 108.0f);
    float ry = shape_type == 1 ? dst_h * 0.5f : corner_r * (dst_h / 108.0f);
    if (has_fill && (fill_col >> 24) > 0) {
        if (!is_fg && out_fallback_color != NULL && *out_fallback_color == 0) {
            *out_fallback_color = fill_col | 0xFF000000u;
        }
        my_paint_set_style(paint, PAINT_STYLE_FILL);
        g_icon_apis.paint_set_color(paint, fill_col | 0xFF000000u);
        g_icon_apis.paint_set_alpha(paint, (int32_t)((fill_col >> 24) & 0xFFu));
        g_icon_apis.canvas_draw_round_rect(canvas, paint,
                                           dst_x, dst_y, dst_x + dst_w, dst_y + dst_h, rx, ry);
    }
    if (has_stroke && stroke_w > 0.0f && (stroke_col >> 24) > 0) {
        my_paint_set_style(paint, PAINT_STYLE_STROKE);
        g_icon_apis.paint_set_stroke_width(paint, stroke_w * (dst_w / 108.0f));
        g_icon_apis.paint_set_color(paint, stroke_col | 0xFF000000u);
        g_icon_apis.paint_set_alpha(paint, (int32_t)((stroke_col >> 24) & 0xFFu));
        g_icon_apis.canvas_draw_round_rect(canvas, paint,
                                           dst_x, dst_y, dst_x + dst_w, dst_y + dst_h, rx, ry);
    }

    g_icon_apis.paint_drop(paint);
    g_icon_apis.canvas_drop(canvas);

    bool ok = false;
    uint8_t *tmp_rgba = NULL;
    int tw = 0, th = 0;
    if (extract_rgba_from_rust_bitmap(tmp_bmp, &tmp_rgba, &tw, &th)) {
        if (buffer_has_nonzero_alpha(tmp_rgba)) {
            blit_rgba_into_rect(canvas_96, tmp_rgba, tw, th,
                                0.0f, 0.0f, (float)ICON_OUT_SIZE, (float)ICON_OUT_SIZE, true);
            ok = true;
        }
        free(tmp_rgba);
    }
    g_icon_apis.bmp_destruct(tmp_bmp);
    return ok;
}

static void apply_inset_box(float x, float y, float w, float h,
                            float il, float it, float ir, float ib,
                            float *ox, float *oy, float *ow, float *oh) {
    float nl = my_clampf(il, 0.0f, 0.45f);
    float nt = my_clampf(it, 0.0f, 0.45f);
    float nr = my_clampf(ir, 0.0f, 0.45f);
    float nb = my_clampf(ib, 0.0f, 0.45f);
    *ox = x + w * nl;
    *oy = y + h * nt;
    *ow = w * (1.0f - nl - nr);
    *oh = h * (1.0f - nt - nb);
}

static void parse_insets_from_attrs(const struct AxmlDoc *doc,
                                    const struct AxmlAttr *attrs,
                                    size_t attr_n,
                                    float *il,
                                    float *it,
                                    float *ir,
                                    float *ib) {
    for (size_t i = 0; i < attr_n; i++) {
        if (axml_str_eq(doc, attrs[i].name_idx, "inset")) {
            float v = axml_attr_to_inset_frac(doc, &attrs[i]);
            *il = *it = *ir = *ib = v;
        } else if (axml_str_eq(doc, attrs[i].name_idx, "insetLeft") ||
                   axml_str_eq(doc, attrs[i].name_idx, "left")) {
            *il = axml_attr_to_inset_frac(doc, &attrs[i]);
        } else if (axml_str_eq(doc, attrs[i].name_idx, "insetTop") ||
                   axml_str_eq(doc, attrs[i].name_idx, "top")) {
            *it = axml_attr_to_inset_frac(doc, &attrs[i]);
        } else if (axml_str_eq(doc, attrs[i].name_idx, "insetRight") ||
                   axml_str_eq(doc, attrs[i].name_idx, "right")) {
            *ir = axml_attr_to_inset_frac(doc, &attrs[i]);
        } else if (axml_str_eq(doc, attrs[i].name_idx, "insetBottom") ||
                   axml_str_eq(doc, attrs[i].name_idx, "bottom")) {
            *ib = axml_attr_to_inset_frac(doc, &attrs[i]);
        }
    }
}

static bool render_drawable_res_to_rgba96(void *res,
                                          uint32_t res_id,
                                          uint8_t *canvas_96,
                                          float dst_x,
                                          float dst_y,
                                          float dst_w,
                                          float dst_h,
                                          bool is_fg,
                                          int depth,
                                          uint32_t *out_fallback_color);

static bool render_xml_node_to_rgba96(void *res,
                                      const struct AxmlDoc *doc,
                                      size_t start_pos,
                                      size_t end_pos,
                                      uint8_t *canvas_96,
                                      float dst_x,
                                      float dst_y,
                                      float dst_w,
                                      float dst_h,
                                      bool is_fg,
                                      int depth,
                                      uint32_t *out_fallback_color) {
    if (doc == NULL || start_pos + 24 > end_pos) {
        return false;
    }
    uint16_t chdr = axml_rd_u16(doc->buf + start_pos + 2);
    uint32_t csz = axml_rd_u32(doc->buf + start_pos + 4);
    if (csz < 24 || chdr < 16 || (size_t)csz > end_pos - start_pos) {
        return false;
    }
    int32_t tag_idx = axml_rd_i32(doc->buf + start_pos + 20);
    struct AxmlAttr attrs[20];
    size_t attr_n = axml_read_elem_attrs(doc, start_pos, chdr, csz, attrs, 20);

    if (axml_str_eq(doc, tag_idx, "vector")) {
        return render_vector_xml_range(res, doc, start_pos, end_pos, canvas_96,
                                       dst_x, dst_y, dst_w, dst_h);
    }
    if (axml_str_eq(doc, tag_idx, "shape")) {
        return render_shape_xml_range(res, doc, start_pos, end_pos, canvas_96,
                                      dst_x, dst_y, dst_w, dst_h, out_fallback_color, is_fg);
    }
    if (axml_str_eq(doc, tag_idx, "color")) {
        for (size_t i = 0; i < attr_n; i++) {
            uint32_t col = 0;
            if (axml_str_eq(doc, attrs[i].name_idx, "color") &&
                axml_resolve_color(res, doc, &attrs[i], &col) && (col >> 24) > 0) {
                if (!is_fg && out_fallback_color != NULL && *out_fallback_color == 0) {
                    *out_fallback_color = col | 0xFF000000u;
                }
                fill_rect_rgba96(canvas_96, dst_x, dst_y, dst_w, dst_h, col, is_fg);
                return true;
            }
        }
        return false;
    }
    if (axml_str_eq(doc, tag_idx, "bitmap")) {
        for (size_t i = 0; i < attr_n; i++) {
            if (axml_str_eq(doc, attrs[i].name_idx, "src") &&
                attrs[i].type == AXML_TYPE_REFERENCE && attrs[i].data != 0) {
                return render_drawable_res_to_rgba96(res, attrs[i].data, canvas_96,
                                                     dst_x, dst_y, dst_w, dst_h,
                                                     is_fg, depth + 1, out_fallback_color);
            }
        }
        return false;
    }
    if (axml_str_eq(doc, tag_idx, "inset") || axml_str_eq(doc, tag_idx, "scale")) {
        float il = 0.0f, it = 0.0f, ir = 0.0f, ib = 0.0f;
        parse_insets_from_attrs(doc, attrs, attr_n, &il, &it, &ir, &ib);
        float nx, ny, nw, nh;
        apply_inset_box(dst_x, dst_y, dst_w, dst_h, il, it, ir, ib, &nx, &ny, &nw, &nh);
        for (size_t i = 0; i < attr_n; i++) {
            if (axml_str_eq(doc, attrs[i].name_idx, "drawable")) {
                if (attrs[i].type == AXML_TYPE_REFERENCE && attrs[i].data != 0) {
                    return render_drawable_res_to_rgba96(res, attrs[i].data, canvas_96,
                                                         nx, ny, nw, nh,
                                                         is_fg, depth + 1, out_fallback_color);
                }
                uint32_t col = 0;
                if (axml_resolve_color(res, doc, &attrs[i], &col) && (col >> 24) > 0) {
                    if (!is_fg && out_fallback_color != NULL && *out_fallback_color == 0) {
                        *out_fallback_color = col | 0xFF000000u;
                    }
                    fill_rect_rgba96(canvas_96, nx, ny, nw, nh, col, is_fg);
                    return true;
                }
            }
        }
        /* Inline child drawable */
        size_t pos = start_pos + csz;
        while (pos + 8 <= end_pos) {
            uint16_t ct = axml_rd_u16(doc->buf + pos);
            uint32_t cs = axml_rd_u32(doc->buf + pos + 4);
            if (cs < 8 || (size_t)cs > end_pos - pos) {
                break;
            }
            if (ct == AXML_CHUNK_START_ELEMENT) {
                size_t child_end = axml_find_matching_end(doc, pos, end_pos);
                return render_xml_node_to_rgba96(res, doc, pos, child_end, canvas_96,
                                                 nx, ny, nw, nh, is_fg, depth + 1,
                                                 out_fallback_color);
            }
            pos += cs;
        }
        return false;
    }
    if (axml_str_eq(doc, tag_idx, "layer-list")) {
        bool any = false;
        int idx = 0;
        size_t pos = start_pos + csz;
        while (pos + 8 <= end_pos && idx < 8) {
            uint16_t ct = axml_rd_u16(doc->buf + pos);
            uint16_t cc_hdr = axml_rd_u16(doc->buf + pos + 2);
            uint32_t cs = axml_rd_u32(doc->buf + pos + 4);
            if (cs < 8 || cc_hdr < 8 || cc_hdr > cs || (size_t)cs > end_pos - pos) {
                break;
            }
            if (ct == AXML_CHUNK_START_ELEMENT && cs >= 24) {
                size_t item_end = axml_find_matching_end(doc, pos, end_pos);
                int32_t iname = axml_rd_i32(doc->buf + pos + 20);
                if (axml_str_eq(doc, iname, "item")) {
                    struct AxmlAttr iattrs[16];
                    size_t ian = axml_read_elem_attrs(doc, pos, cc_hdr, cs, iattrs, 16);
                    float il = 0.0f, it = 0.0f, ir = 0.0f, ib = 0.0f;
                    parse_insets_from_attrs(doc, iattrs, ian, &il, &it, &ir, &ib);
                    float nx, ny, nw, nh;
                    apply_inset_box(dst_x, dst_y, dst_w, dst_h, il, it, ir, ib,
                                    &nx, &ny, &nw, &nh);
                    bool item_blend = (any || is_fg);
                    bool drew = false;
                    for (size_t i = 0; i < ian; i++) {
                        if (axml_str_eq(doc, iattrs[i].name_idx, "drawable")) {
                            if (iattrs[i].type == AXML_TYPE_REFERENCE && iattrs[i].data != 0) {
                                drew = render_drawable_res_to_rgba96(
                                    res, iattrs[i].data, canvas_96, nx, ny, nw, nh,
                                    item_blend, depth + 1, out_fallback_color);
                            } else {
                                uint32_t col = 0;
                                if (axml_resolve_color(res, doc, &iattrs[i], &col) &&
                                    (col >> 24) > 0) {
                                    fill_rect_rgba96(canvas_96, nx, ny, nw, nh, col, item_blend);
                                    drew = true;
                                }
                            }
                            break;
                        }
                    }
                    if (!drew) {
                        size_t ip = pos + cs;
                        while (ip + 8 <= item_end) {
                            uint16_t sct = axml_rd_u16(doc->buf + ip);
                            uint32_t scs = axml_rd_u32(doc->buf + ip + 4);
                            if (scs < 8 || (size_t)scs > item_end - ip) {
                                break;
                            }
                            if (sct == AXML_CHUNK_START_ELEMENT) {
                                size_t ce = axml_find_matching_end(doc, ip, item_end);
                                drew = render_xml_node_to_rgba96(
                                    res, doc, ip, ce, canvas_96, nx, ny, nw, nh,
                                    item_blend, depth + 1, out_fallback_color);
                                break;
                            }
                            ip += scs;
                        }
                    }
                    if (drew) {
                        any = true;
                    }
                    idx++;
                }
                pos = item_end;
                continue;
            }
            pos += cs;
        }
        return any;
    }
    if (axml_str_eq(doc, tag_idx, "selector")) {
        size_t pos = start_pos + csz;
        while (pos + 8 <= end_pos) {
            uint16_t ct = axml_rd_u16(doc->buf + pos);
            uint16_t cc_hdr = axml_rd_u16(doc->buf + pos + 2);
            uint32_t cs = axml_rd_u32(doc->buf + pos + 4);
            if (cs < 8 || cc_hdr < 8 || cc_hdr > cs || (size_t)cs > end_pos - pos) {
                break;
            }
            if (ct == AXML_CHUNK_START_ELEMENT && cs >= 24) {
                size_t item_end = axml_find_matching_end(doc, pos, end_pos);
                int32_t iname = axml_rd_i32(doc->buf + pos + 20);
                if (axml_str_eq(doc, iname, "item")) {
                    struct AxmlAttr iattrs[12];
                    size_t ian = axml_read_elem_attrs(doc, pos, cc_hdr, cs, iattrs, 12);
                    for (size_t i = 0; i < ian; i++) {
                        if (axml_str_eq(doc, iattrs[i].name_idx, "drawable") &&
                            iattrs[i].type == AXML_TYPE_REFERENCE && iattrs[i].data != 0) {
                            return render_drawable_res_to_rgba96(
                                res, iattrs[i].data, canvas_96, dst_x, dst_y, dst_w, dst_h,
                                is_fg, depth + 1, out_fallback_color);
                        }
                        if (axml_str_eq(doc, iattrs[i].name_idx, "color")) {
                            uint32_t col = 0;
                            if (axml_resolve_color(res, doc, &iattrs[i], &col) && (col >> 24) > 0) {
                                if (!is_fg && out_fallback_color != NULL &&
                                    *out_fallback_color == 0) {
                                    *out_fallback_color = col | 0xFF000000u;
                                }
                                fill_rect_rgba96(canvas_96, dst_x, dst_y, dst_w, dst_h, col, is_fg);
                                return true;
                            }
                        }
                    }
                }
                pos = item_end;
                continue;
            }
            pos += cs;
        }
        return false;
    }
    if (axml_str_eq(doc, tag_idx, "adaptive-icon")) {
        /* Map 108dp adaptive-icon canvas onto dst box so central 72dp fills dst */
        float lx = dst_x - dst_w * 0.25f;
        float ly = dst_y - dst_h * 0.25f;
        float lw = dst_w * 1.5f;
        float lh = dst_h * 1.5f;

        size_t bg_start = 0, bg_end = 0, fg_start = 0, fg_end = 0;
        size_t pos = start_pos + csz;
        while (pos + 8 <= end_pos) {
            uint16_t ct = axml_rd_u16(doc->buf + pos);
            uint32_t cs = axml_rd_u32(doc->buf + pos + 4);
            if (cs < 8 || (size_t)cs > end_pos - pos) {
                break;
            }
            if (ct == AXML_CHUNK_START_ELEMENT && cs >= 24) {
                size_t child_end = axml_find_matching_end(doc, pos, end_pos);
                int32_t cname = axml_rd_i32(doc->buf + pos + 20);
                if (axml_str_eq(doc, cname, "background") && bg_start == 0) {
                    bg_start = pos;
                    bg_end = child_end;
                } else if (axml_str_eq(doc, cname, "foreground") && fg_start == 0) {
                    fg_start = pos;
                    fg_end = child_end;
                }
                pos = child_end;
                continue;
            }
            pos += cs;
        }

        bool bg_rendered = false;
        bool fg_rendered = false;
        for (int pass = 0; pass < 2; pass++) {
            size_t ls = (pass == 0) ? bg_start : fg_start;
            size_t le = (pass == 0) ? bg_end : fg_end;
            bool layer_fg = (pass == 1);
            if (ls == 0 || ls + 24 > le) {
                continue;
            }
            uint16_t lhdr = axml_rd_u16(doc->buf + ls + 2);
            uint32_t lsz = axml_rd_u32(doc->buf + ls + 4);
            struct AxmlAttr lattrs[16];
            size_t lan = axml_read_elem_attrs(doc, ls, lhdr, lsz, lattrs, 16);
            float il = 0.0f, it = 0.0f, ir = 0.0f, ib = 0.0f;
            parse_insets_from_attrs(doc, lattrs, lan, &il, &it, &ir, &ib);
            float nx, ny, nw, nh;
            apply_inset_box(lx, ly, lw, lh, il, it, ir, ib, &nx, &ny, &nw, &nh);

            bool drew = false;
            for (size_t i = 0; i < lan; i++) {
                if (axml_str_eq(doc, lattrs[i].name_idx, "drawable")) {
                    if (lattrs[i].type == AXML_TYPE_REFERENCE && lattrs[i].data != 0) {
                        drew = render_drawable_res_to_rgba96(res, lattrs[i].data, canvas_96,
                                                             nx, ny, nw, nh,
                                                             layer_fg, depth + 1,
                                                             out_fallback_color);
                    } else {
                        uint32_t col = 0;
                        if (axml_resolve_color(res, doc, &lattrs[i], &col) && (col >> 24) > 0) {
                            if (!layer_fg && out_fallback_color != NULL) {
                                *out_fallback_color = col | 0xFF000000u;
                            }
                            fill_rect_rgba96(canvas_96, nx, ny, nw, nh, col, layer_fg);
                            drew = true;
                        }
                    }
                    break;
                }
            }
            if (!drew) {
                size_t ip = ls + lsz;
                while (ip + 8 <= le) {
                    uint16_t sct = axml_rd_u16(doc->buf + ip);
                    uint32_t scs = axml_rd_u32(doc->buf + ip + 4);
                    if (scs < 8 || (size_t)scs > le - ip) {
                        break;
                    }
                    if (sct == AXML_CHUNK_START_ELEMENT) {
                        size_t ce = axml_find_matching_end(doc, ip, le);
                        drew = render_xml_node_to_rgba96(res, doc, ip, ce, canvas_96,
                                                         nx, ny, nw, nh, layer_fg, depth + 1,
                                                         out_fallback_color);
                        break;
                    }
                    ip += scs;
                }
            }
            if (pass == 0) {
                bg_rendered = drew;
            } else {
                fg_rendered = drew;
            }
        }
        /* If <foreground> was specified but failed (e.g. lives in a split APK), return false so caller retries with split Resources! */
        return fg_rendered || (fg_start == 0 && bg_rendered);
    }

    return false;
}

static bool render_drawable_res_to_rgba96(void *res,
                                          uint32_t res_id,
                                          uint8_t *canvas_96,
                                          float dst_x,
                                          float dst_y,
                                          float dst_w,
                                          float dst_h,
                                          bool is_fg,
                                          int depth,
                                          uint32_t *out_fallback_color) {
    if (res == NULL || res_id == 0 || depth > 4 || !g_icon_apis.tier3_ready) {
        return false;
    }

    void *d = NULL;
    struct RResPtr dr = g_icon_apis.res_load_drawable(res, res_id);
    if (dr.tag == 0) {
        d = dr.u.ptr;
    } else {
        drop_rvec_like(&dr.u.err, dr.u.err.vtable);
    }

    if ((d == NULL || g_icon_apis.drawable_is_empty(d)) &&
        g_icon_apis.res_get_drawable_for_density != NULL) {
        if (d != NULL) {
            g_icon_apis.drawable_drop(d);
            d = NULL;
        }
        struct RResPtr dr2 = g_icon_apis.res_get_drawable_for_density(res, res_id, 480u);
        if (dr2.tag == 0) {
            d = dr2.u.ptr;
        } else {
            drop_rvec_like(&dr2.u.err, dr2.u.err.vtable);
        }
    }

    if (d == NULL || g_icon_apis.drawable_is_empty(d)) {
        if (d != NULL) {
            g_icon_apis.drawable_drop(d);
        }
        uint32_t argb = 0;
        if (resolve_color_res_id(res, res_id, &argb) && (argb >> 24) > 0) {
            if (!is_fg && out_fallback_color != NULL) {
                *out_fallback_color = argb | 0xFF000000u;
            }
            fill_rect_rgba96(canvas_96, dst_x, dst_y, dst_w, dst_h, argb, is_fg);
            return true;
        }
        return false;
    }

    if (g_icon_apis.drawable_is_color(d)) {
        bool ok = false;
        uint64_t cv = g_icon_apis.drawable_color_value(d);
        if ((cv & 1u) == 0) {
            uint32_t argb = (uint32_t)(cv >> 32);
            if ((argb >> 24) > 0) {
                if (!is_fg && out_fallback_color != NULL) {
                    *out_fallback_color = argb | 0xFF000000u;
                }
                fill_rect_rgba96(canvas_96, dst_x, dst_y, dst_w, dst_h, argb, is_fg);
                ok = true;
            }
        }
        g_icon_apis.drawable_drop(d);
        return ok;
    }

    const struct ByteSlice *bs = g_icon_apis.drawable_get_data(d);
    if (bs == NULL || bs->ptr == NULL || bs->len == 0) {
        g_icon_apis.drawable_drop(d);
        return false;
    }

    if (is_raster_bytes(bs->ptr, bs->len)) {
        uint8_t *rgba = NULL;
        int sw = 0, sh = 0;
        bool ok = false;
        if (decode_bytes_to_rgba(bs->ptr, bs->len, &rgba, &sw, &sh)) {
            blit_rgba_into_rect(canvas_96, rgba, sw, sh, dst_x, dst_y, dst_w, dst_h, is_fg);
            free(rgba);
            ok = true;
        }
        g_icon_apis.drawable_drop(d);
        return ok;
    }

    if (is_binary_xml_bytes(bs->ptr, bs->len) && bs->len <= ICON_MAX_XML_BYTES) {
        size_t xlen = bs->len;
        uint8_t *xbuf = (uint8_t *)malloc(xlen);
        if (xbuf == NULL) {
            g_icon_apis.drawable_drop(d);
            return false;
        }
        memcpy(xbuf, bs->ptr, xlen);
        /* Drop Rust Drawable immediately before recursing into child resources */
        g_icon_apis.drawable_drop(d);

        bool ok = false;
        struct AxmlDoc doc;
        if (axml_init(&doc, xbuf, xlen)) {
            size_t pos = axml_rd_u16(doc.buf + 2);
            while (pos + 8 <= doc.len) {
                uint16_t ct = axml_rd_u16(doc.buf + pos);
                uint32_t cs = axml_rd_u32(doc.buf + pos + 4);
                if (cs < 8 || (size_t)cs > doc.len - pos) {
                    break;
                }
                if (ct == AXML_CHUNK_START_ELEMENT) {
                    size_t root_end = axml_find_matching_end(&doc, pos, doc.len);
                    ok = render_xml_node_to_rgba96(res, &doc, pos, root_end, canvas_96,
                                                   dst_x, dst_y, dst_w, dst_h, is_fg, depth,
                                                   out_fallback_color);
                    break;
                }
                pos += cs;
            }
        }
        free(xbuf);
        return ok;
    }

    g_icon_apis.drawable_drop(d);
    return false;
}

static void *create_split_resources(void *base_res, const void *app_info) {
    if (!g_icon_apis.split_res_ready || base_res == NULL || app_info == NULL) {
        return NULL;
    }
    struct ROptRVecRStr splits = g_icon_apis.app_get_split_source_dirs(app_info);
    if (splits.tag != 0 || splits.vec.len == 0 || splits.vec.data == NULL) {
        if (splits.tag == 0) {
            drop_rvec_like(&splits.vec, splits.vec.vtable);
        }
        return NULL;
    }

    void *am = g_icon_apis.am_new();
    if (am == NULL) {
        drop_rvec_like(&splits.vec, splits.vec.vtable);
        return NULL;
    }

    size_t added = 0;
    struct ROptRStr src_dir = g_icon_apis.app_get_source_dir(app_info);
    if (src_dir.tag == 0) {
        if (src_dir.str.data != NULL && src_dir.str.len > 0) {
            if (g_icon_apis.am_add_path(am, (const char *)src_dir.str.data, src_dir.str.len) != 0) {
                added++;
            }
        }
        drop_rvec_like(&src_dir.str, src_dir.str.vtable);
    }

    for (size_t i = 0; i < splits.vec.len; i++) {
        const struct RString *sp = &splits.vec.data[i];
        if (sp->data != NULL && sp->len > 0) {
            if (g_icon_apis.am_add_path(am, (const char *)sp->data, sp->len) != 0) {
                added++;
            }
        }
    }
    drop_rvec_like(&splits.vec, splits.vec.vtable);

    if (added == 0) {
        g_icon_apis.am_delete(am);
        return NULL;
    }

    /* Fetch metrics first so failure doesn't leak cfg */
    struct RResPtr mr = g_icon_apis.res_get_metrics(base_res);
    if (mr.tag != 0 || mr.u.ptr == NULL) {
        if (mr.tag != 0) {
            drop_rvec_like(&mr.u.err, mr.u.err.vtable);
        }
        g_icon_apis.am_delete(am);
        return NULL;
    }

    void *cfg = g_icon_apis.res_get_config(base_res);
    if (cfg == NULL) {
        g_icon_apis.am_delete(am);
        return NULL;
    }

    /* Resources_with_configuration consumes am, cfg, and mr.u.ptr */
    struct RResPtr rr = g_icon_apis.res_with_config(am, cfg, mr.u.ptr);
    if (rr.tag != 0) {
        drop_rvec_like(&rr.u.err, rr.u.err.vtable);
        return NULL;
    }
    return rr.u.ptr;
}

static bool try_render_icon_candidates(void *res,
                                       const uint32_t *cands,
                                       size_t cand_count,
                                       uint8_t *canvas_96,
                                       uint32_t *out_fallback_color) {
    if (res == NULL || cands == NULL || cand_count == 0) {
        return false;
    }
    for (size_t i = 0; i < cand_count; i++) {
        memset(canvas_96, 0, (size_t)ICON_OUT_SIZE * ICON_OUT_SIZE * 4u);
        if (render_drawable_res_to_rgba96(res,
                                          cands[i],
                                          canvas_96,
                                          0.0f,
                                          0.0f,
                                          (float)ICON_OUT_SIZE,
                                          (float)ICON_OUT_SIZE,
                                          false,
                                          0,
                                          out_fallback_color)) {
            if (buffer_has_nonzero_alpha(canvas_96)) {
                return true;
            }
        }
    }
    return false;
}

static void *load_icon_for_task(const char *pkg,
                                const char *cls,
                                uint32_t act_icon_res,
                                const uint8_t *mem_rgba,
                                int mem_w,
                                int mem_h,
                                uint32_t *out_fallback_color,
                                const char **out_tier) {
    *out_fallback_color = 0;
    *out_tier = "fallback";
    if (!g_icon_apis.decode_ready || pkg == NULL || pkg[0] == '\0') {
        return NULL;
    }

    uint8_t *canvas_96 = (uint8_t *)calloc(1, (size_t)ICON_OUT_SIZE * ICON_OUT_SIZE * 4u);
    if (canvas_96 == NULL) {
        return NULL;
    }

    void *result_bmp = NULL;

    /* Tier 1: /product/media/theme/miui_mod_icons/<pkg>.png or <cls>.png */
    if (try_load_mod_icon_png(pkg, canvas_96) ||
        (cls != NULL && cls[0] != '\0' && try_load_mod_icon_png(cls, canvas_96))) {
        apply_miui_squircle_mask(canvas_96);
        result_bmp = create_rust_bitmap_from_rgba96(canvas_96);
        if (result_bmp != NULL) {
            *out_tier = "mod_png";
            free(canvas_96);
            return result_bmp;
        }
    }

    /* Tier 2: TaskDescription in-memory icon */
    if (mem_rgba != NULL && mem_w > 0 && mem_h > 0) {
        memset(canvas_96, 0, (size_t)ICON_OUT_SIZE * ICON_OUT_SIZE * 4u);
        blit_rgba_into_rect(canvas_96, mem_rgba, mem_w, mem_h,
                            0.0f, 0.0f, (float)ICON_OUT_SIZE, (float)ICON_OUT_SIZE, false);
        apply_miui_squircle_mask(canvas_96);
        result_bmp = create_rust_bitmap_from_rgba96(canvas_96);
        if (result_bmp != NULL) {
            *out_tier = "task_mem";
            free(canvas_96);
            return result_bmp;
        }
    }

    /* Tier 3: Package Resources + Drawable (raster, adaptive-icon, inset, vector, shape, split APKs) */
    if (g_icon_apis.tier3_ready && g_get_resources_fn != NULL) {
        void *app_info = NULL;
        uint32_t app_icon_res = 0;
        uint32_t round_icon_res = 0;
        if (g_icon_apis.pm_get_app_info != NULL && g_icon_apis.app_drop != NULL) {
            struct RResPmAppInfo pr = g_icon_apis.pm_get_app_info(pkg, strlen(pkg), 0);
            if (pr.tag == 0) {
                app_info = pr.u.ptr;
                if (app_info != NULL) {
                    if (g_icon_apis.app_get_icon_res != NULL) {
                        app_icon_res = g_icon_apis.app_get_icon_res(app_info);
                    }
                    if (g_icon_apis.app_get_round_icon_res != NULL) {
                        round_icon_res = g_icon_apis.app_get_round_icon_res(app_info);
                    }
                }
            } else {
                drop_rvec_like(&pr.u.err.msg, pr.u.err.msg.vtable);
            }
        }

        uint32_t cands[3];
        size_t cand_count = 0;
        uint32_t raw_ids[3] = {act_icon_res, app_icon_res, round_icon_res};
        for (int i = 0; i < 3; i++) {
            uint32_t id = raw_ids[i];
            if (id == 0) {
                continue;
            }
            bool dup = false;
            for (size_t j = 0; j < cand_count; j++) {
                if (cands[j] == id) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                cands[cand_count++] = id;
            }
        }

        if (cand_count > 0) {
            struct GetResourcesRet rr = g_get_resources_fn(pkg, strlen(pkg));
            if (rr.is_err == 0 && rr.val != NULL) {
                void *res = rr.val;
                bool rendered = try_render_icon_candidates(res, cands, cand_count,
                                                           canvas_96, out_fallback_color);
                if (rendered) {
                    *out_tier = "res_drawable";
                } else if (app_info != NULL) {
                    void *split_res = create_split_resources(res, app_info);
                    if (split_res != NULL) {
                        if (try_render_icon_candidates(split_res, cands, cand_count,
                                                       canvas_96, out_fallback_color)) {
                            rendered = true;
                            *out_tier = "res_split";
                        }
                        g_icon_apis.res_drop(split_res);
                    }
                }
                if (rendered) {
                    apply_miui_squircle_mask(canvas_96);
                    result_bmp = create_rust_bitmap_from_rgba96(canvas_96);
                }
                g_icon_apis.res_drop(res);
            } else if (rr.is_err != 0 && rr.val != NULL) {
                drop_anyhow_error_box(rr.val);
            }
        }

        if (app_info != NULL && g_icon_apis.app_drop != NULL) {
            g_icon_apis.app_drop(app_info);
        }
    }

    free(canvas_96);
    return result_bmp;
}

static bool icon_cache_touch_and_activate(const char *pkg) {
    if (pkg == NULL || pkg[0] == '\0') {
        return false;
    }
    pthread_mutex_lock(&g_icon_lock);
    for (int i = 0; i < ICON_CACHE_CAP; i++) {
        if (g_icon_cache[i].valid && strcmp(g_icon_cache[i].pkg, pkg) == 0) {
            g_icon_cache[i].lru_tick = ++g_icon_lru_clock;
            g_active_icon_bmp = g_icon_cache[i].bmp;
            g_active_fallback_color = g_icon_cache[i].fallback_color;
            strncpy(g_active_pkg, pkg, sizeof(g_active_pkg) - 1);
            g_active_pkg[sizeof(g_active_pkg) - 1] = '\0';
            g_active_icon_ready = true;
            pthread_mutex_unlock(&g_icon_lock);
            return true;
        }
    }
    pthread_mutex_unlock(&g_icon_lock);
    return false;
}

static void icon_cache_insert_and_activate(const char *pkg, void *bmp, uint32_t fallback_color) {
    void *evicted_bmp = NULL;
    pthread_mutex_lock(&g_icon_lock);

    int target = -1;
    for (int i = 0; i < ICON_CACHE_CAP; i++) {
        if (g_icon_cache[i].valid && strcmp(g_icon_cache[i].pkg, pkg) == 0) {
            target = i;
            break;
        }
    }
    if (target < 0) {
        for (int i = 0; i < ICON_CACHE_CAP; i++) {
            if (!g_icon_cache[i].valid) {
                target = i;
                break;
            }
        }
    }
    if (target < 0) {
        uint64_t oldest = UINT64_MAX;
        target = 0;
        for (int i = 0; i < ICON_CACHE_CAP; i++) {
            if (g_icon_cache[i].lru_tick < oldest) {
                oldest = g_icon_cache[i].lru_tick;
                target = i;
            }
        }
    }

    evicted_bmp = g_icon_cache[target].bmp;
    if (g_active_icon_bmp == evicted_bmp && evicted_bmp != NULL) {
        g_active_icon_bmp = NULL;
    }

    strncpy(g_icon_cache[target].pkg, pkg, sizeof(g_icon_cache[target].pkg) - 1);
    g_icon_cache[target].pkg[sizeof(g_icon_cache[target].pkg) - 1] = '\0';
    g_icon_cache[target].bmp = bmp;
    g_icon_cache[target].fallback_color = fallback_color;
    g_icon_cache[target].lru_tick = ++g_icon_lru_clock;
    g_icon_cache[target].valid = true;

    g_active_icon_bmp = bmp;
    g_active_fallback_color = fallback_color;
    strncpy(g_active_pkg, pkg, sizeof(g_active_pkg) - 1);
    g_active_pkg[sizeof(g_active_pkg) - 1] = '\0';
    g_active_icon_ready = true;

    pthread_mutex_unlock(&g_icon_lock);

    if (evicted_bmp != NULL && g_icon_apis.bmp_destruct != NULL) {
        g_icon_apis.bmp_destruct(evicted_bmp);
    }
}

/* ---------------- Previous-App Switching & Preloading ---------------- */

struct PrevTaskMeta {
    int32_t task_id;
    char pkg[128];
    char cls[128];
    uint32_t act_icon_res;
    uint8_t *mem_rgba;
    int mem_w;
    int mem_h;
};

static void copy_str_slice_cstr(char *dst, size_t dst_cap, struct StrSlice s) {
    if (dst == NULL || dst_cap == 0) {
        return;
    }
    dst[0] = '\0';
    if (s.ptr == NULL || s.len == 0) {
        return;
    }
    size_t n = s.len < dst_cap - 1 ? s.len : dst_cap - 1;
    memcpy(dst, s.ptr, n);
    dst[n] = '\0';
}

static int32_t find_previous_task_info(int32_t cur_tid,
                                       int32_t cur_display,
                                       int32_t flags,
                                       struct PrevTaskMeta *out_meta) {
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
    void *primary_info = NULL;
    void *fallback_info = NULL;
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
                fallback_info = info;
            }
            if (primary_tid < 0 && wmode != WINDOWING_MODE_PINNED && wmode != WINDOWING_MODE_FREEFORM) {
                primary_tid = tid;
                primary_info = info;
            }
        }
    }

    int32_t chosen_tid = primary_tid > 0 ? primary_tid : fallback_tid;
    void *chosen_info = primary_tid > 0 ? primary_info : fallback_info;

    if (out_meta != NULL && chosen_tid > 0 && chosen_info != NULL) {
        memset(out_meta, 0, sizeof(*out_meta));
        out_meta->task_id = chosen_tid;

        const void *cn = NULL;
        if (g_icon_apis.recent_get_base_activity != NULL) {
            cn = g_icon_apis.recent_get_base_activity(chosen_info);
        }
        if (cn == NULL && g_icon_apis.recent_get_top_activity != NULL) {
            cn = g_icon_apis.recent_get_top_activity(chosen_info);
        }
        if (cn == NULL && g_icon_apis.recent_get_base_intent != NULL &&
            g_icon_apis.intent_get_component != NULL) {
            const void *intent = g_icon_apis.recent_get_base_intent(chosen_info);
            if (intent != NULL) {
                cn = g_icon_apis.intent_get_component(intent);
            }
        }
        if (cn != NULL && g_icon_apis.cn_get_pkg != NULL) {
            copy_str_slice_cstr(out_meta->pkg, sizeof(out_meta->pkg), g_icon_apis.cn_get_pkg(cn));
            if (g_icon_apis.cn_get_cls != NULL) {
                copy_str_slice_cstr(out_meta->cls, sizeof(out_meta->cls),
                                    g_icon_apis.cn_get_cls(cn));
            }
        }
        if (g_icon_apis.recent_get_top_activity_info != NULL &&
            g_icon_apis.act_get_icon_res != NULL) {
            const void *ai = g_icon_apis.recent_get_top_activity_info(chosen_info);
            if (ai != NULL) {
                out_meta->act_icon_res = g_icon_apis.act_get_icon_res(ai);
            }
        }
        /* Extract in_memory_icon pixels only if pkg is not already in cache, and BEFORE drop_rvec_like */
        bool cached = false;
        if (out_meta->pkg[0] != '\0') {
            pthread_mutex_lock(&g_icon_lock);
            for (int i = 0; i < ICON_CACHE_CAP; i++) {
                if (g_icon_cache[i].valid && strcmp(g_icon_cache[i].pkg, out_meta->pkg) == 0) {
                    cached = true;
                    break;
                }
            }
            pthread_mutex_unlock(&g_icon_lock);
        }
        if (!cached && g_icon_apis.recent_get_task_desc != NULL &&
            g_icon_apis.td_get_in_memory_icon != NULL) {
            const void *td = g_icon_apis.recent_get_task_desc(chosen_info);
            if (td != NULL) {
                const void *mem_bmp = g_icon_apis.td_get_in_memory_icon(td);
                if (mem_bmp != NULL) {
                    extract_rgba_from_rust_bitmap(mem_bmp,
                                                  &out_meta->mem_rgba,
                                                  &out_meta->mem_w,
                                                  &out_meta->mem_h);
                }
            }
        }
    }

    drop_rvec_like(&rec_res.u.vec, rec_res.u.vec.vtable);
    return chosen_tid;
}

static int32_t get_current_task_info(int32_t *out_display) {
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
    if (out_display != NULL) {
        *out_display = cur_display;
    }
    return cur_tid;
}

static void preload_previous_app_icon(void) {
    ensure_task_apis();
    ensure_icon_apis();
    if (!g_task_apis.ready) {
        return;
    }

    int32_t cur_display = 0;
    int32_t cur_tid = get_current_task_info(&cur_display);

    struct PrevTaskMeta meta;
    memset(&meta, 0, sizeof(meta));
    int32_t target_tid =
        find_previous_task_info(cur_tid, cur_display, RECENT_IGNORE_UNAVAILABLE, &meta);
    if (target_tid <= 0) {
        free(meta.mem_rgba);
        memset(&meta, 0, sizeof(meta));
        target_tid = find_previous_task_info(cur_tid, cur_display, 0, &meta);
    }

    if (target_tid <= 0 || meta.pkg[0] == '\0') {
        free(meta.mem_rgba);
        pthread_mutex_lock(&g_icon_lock);
        g_active_icon_bmp = NULL;
        g_active_fallback_color = 0;
        g_active_pkg[0] = '\0';
        g_active_icon_ready = true;
        pthread_mutex_unlock(&g_icon_lock);
        return;
    }

    if (icon_cache_touch_and_activate(meta.pkg)) {
        free(meta.mem_rgba);
        return;
    }

    uint32_t fb_color = 0;
    const char *tier = "fallback";
    void *bmp = load_icon_for_task(meta.pkg, meta.cls, meta.act_icon_res,
                                   meta.mem_rgba, meta.mem_w, meta.mem_h,
                                   &fb_color, &tier);
    free(meta.mem_rgba);
    icon_cache_insert_and_activate(meta.pkg, bmp, fb_color);
    LOGI("preloaded icon pkg='%s' tid=%d tier=%s bmp=%p fb=0x%08x",
         meta.pkg, target_tid, tier, bmp, fb_color);
}

static void switch_to_previous_app(void) {
    ensure_task_apis();
    if (!g_task_apis.ready) {
        LOGW("cannot switch: Task/Scene APIs unavailable");
        return;
    }

    int32_t cur_display = 0;
    int32_t cur_tid = get_current_task_info(&cur_display);

    int32_t target_tid =
        find_previous_task_info(cur_tid, cur_display, RECENT_IGNORE_UNAVAILABLE, NULL);
    if (target_tid <= 0) {
        target_tid = find_previous_task_info(cur_tid, cur_display, 0, NULL);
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
        while (g_worker_flags == 0) {
            pthread_cond_wait(&g_worker_cond, &g_worker_lock);
        }
        uint32_t flags = g_worker_flags;
        g_worker_flags = 0;
        pthread_mutex_unlock(&g_worker_lock);

        if ((flags & WORKER_FLAG_SWITCH) != 0) {
            /* Let handle_back_gesture release IntentBallHelper's mutex and run on_back_cancelled() */
            struct timespec delay = {.tv_sec = 0, .tv_nsec = 25000000L};
            nanosleep(&delay, NULL);
            switch_to_previous_app();
        }
        if ((flags & WORKER_FLAG_PRELOAD) != 0) {
            preload_previous_app_icon();
        }
    }
    return NULL;
}

static void request_worker_flags(uint32_t flags) {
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
    g_worker_flags |= flags;
    pthread_cond_signal(&g_worker_cond);
    pthread_mutex_unlock(&g_worker_lock);
}

/* ---------------- Inline Hook Protection (mlock + Self-Heal) ---------------- */

static size_t get_page_size(void) {
    long ps = sysconf(_SC_PAGESIZE);
    return ps > 0 ? (size_t)ps : 4096u;
}

static void lock_code_range_locked(void *addr, size_t len) {
    size_t ps = get_page_size();
    uintptr_t start = (uintptr_t)addr & ~(ps - 1u);
    uintptr_t end = ((uintptr_t)addr + len + ps - 1u) & ~(ps - 1u);

    for (uintptr_t p = start; p < end; p += ps) {
        bool already = false;
        for (size_t i = 0; i < g_locked_page_count; i++) {
            if (g_locked_pages[i] == p) {
                already = true;
                break;
            }
        }
        if (already) {
            continue;
        }
        if (mlock((const void *)p, ps) == 0) {
            if (g_locked_page_count < sizeof(g_locked_pages) / sizeof(g_locked_pages[0])) {
                g_locked_pages[g_locked_page_count++] = p;
            }
        } else {
            LOGW("mlock(%p, %zu) failed errno=%d", (void *)p, ps, errno);
        }
    }
}

static int install_protected_inline_hook(const char *name,
                                         void *target,
                                         void *hook,
                                         void **orig_out) {
    if (target == NULL) {
        return ZN_FAILED;
    }

    uint8_t orig_b[16];
    memcpy(orig_b, target, sizeof(orig_b));

    int rc = g_api->inlineHook(target, hook, orig_out);
    if (rc != ZN_SUCCESS) {
        return rc;
    }

    uint8_t patched_b[16];
    memcpy(patched_b, target, sizeof(patched_b));

    size_t patch_len = 0;
    for (size_t i = 0; i < sizeof(orig_b); i++) {
        if (orig_b[i] != patched_b[i]) {
            patch_len = i + 1;
        }
    }
    if (patch_len > 0) {
        patch_len = (patch_len + 3u) & ~3u;
        if (patch_len > sizeof(orig_b)) {
            patch_len = sizeof(orig_b);
        }
    }

    pthread_mutex_lock(&g_hook_lock);
    lock_code_range_locked(target, patch_len > 0 ? patch_len : sizeof(orig_b));
    size_t idx = atomic_load_explicit(&g_inline_record_count, memory_order_relaxed);
    if (patch_len > 0 && idx < MAX_INLINE_HOOK_RECORDS) {
        g_inline_records[idx].name = name;
        g_inline_records[idx].target = target;
        memcpy(g_inline_records[idx].orig_bytes, orig_b, sizeof(orig_b));
        memcpy(g_inline_records[idx].patched_bytes, patched_b, sizeof(patched_b));
        g_inline_records[idx].patch_len = patch_len;
        atomic_store_explicit(&g_inline_record_count, idx + 1, memory_order_release);
    }
    pthread_mutex_unlock(&g_hook_lock);
    return rc;
}

static void verify_and_heal_inline_hooks(void) {
    size_t n = atomic_load_explicit(&g_inline_record_count, memory_order_acquire);
    if (n == 0) {
        return;
    }
    int64_t now = now_monotonic_ms();
    int64_t prev = atomic_load_explicit(&g_last_heal_check_ms, memory_order_relaxed);
    if (now - prev < 2000LL) {
        return;
    }
    if (!atomic_compare_exchange_strong(&g_last_heal_check_ms, &prev, now)) {
        return;
    }

    bool any_wiped = false;
    for (size_t i = 0; i < n; i++) {
        if (memcmp(g_inline_records[i].target,
                   g_inline_records[i].orig_bytes,
                   g_inline_records[i].patch_len) == 0) {
            any_wiped = true;
            break;
        }
    }
    if (!any_wiped) {
        return;
    }

    size_t ps = get_page_size();
    pthread_mutex_lock(&g_hook_lock);
    n = atomic_load_explicit(&g_inline_record_count, memory_order_relaxed);
    for (size_t i = 0; i < n; i++) {
        struct InlineHookRecord *rec = &g_inline_records[i];
        if (memcmp(rec->target, rec->orig_bytes, rec->patch_len) != 0) {
            continue;
        }
        uintptr_t start = (uintptr_t)rec->target & ~(ps - 1u);
        uintptr_t end = ((uintptr_t)rec->target + rec->patch_len + ps - 1u) & ~(ps - 1u);
        if (mprotect((void *)start, end - start, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
            memcpy(rec->target, rec->patched_bytes, rec->patch_len);
            __builtin___clear_cache((char *)rec->target, (char *)rec->target + rec->patch_len);
            mprotect((void *)start, end - start, PROT_READ | PROT_EXEC);
            int mrc = mlock((const void *)start, end - start);
            LOGW("healed wiped inline hook '%s' at %p (%zu bytes, mlock=%d errno=%d)",
                 rec->name, rec->target, rec->patch_len, mrc, mrc == 0 ? 0 : errno);
        } else {
            LOGW("mprotect(RWX) failed while healing '%s' at %p errno=%d",
                 rec->name, rec->target, errno);
        }
    }
    pthread_mutex_unlock(&g_hook_lock);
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
        verify_and_heal_inline_hooks();                                                        \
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
        verify_and_heal_inline_hooks();                                                        \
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
    verify_and_heal_inline_hooks();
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

            if (t_axml_state == AXML_STATE_PASSTHROUGH && sret != NULL) {
                const struct RustString *out_vec = (const struct RustString *)sret;
                if (out_vec->cap == 0 && out_vec->len == 0) {
                    size_t fp_len = strlen(HOME_PKG);
                    size_t ft_len = strlen(ENTITY_TYPE_PREV_APP);
                    uint8_t *fp_buf = (uint8_t *)malloc(fp_len);
                    uint8_t *ft_buf = (uint8_t *)malloc(ft_len);
                    if (fp_buf != NULL && ft_buf != NULL) {
                        memcpy(fp_buf, HOME_PKG, fp_len);
                        memcpy(ft_buf, ENTITY_TYPE_PREV_APP, ft_len);
                        struct RustString fb_pkg = {
                            .cap = fp_len,
                            .ptr = fp_buf,
                            .len = fp_len,
                        };
                        struct RustString fb_target = {
                            .cap = ft_len,
                            .ptr = ft_buf,
                            .len = ft_len,
                        };
                        t_axml_inject_enabled = true;
                        t_axml_state = AXML_STATE_PASSTHROUGH;
                        t_axml_parser = NULL;
                        LOGI("%s entity_config unavailable; fallback injecting %s via %s",
                             SECURITY_CENTER_PKG, ENTITY_TYPE_PREV_APP, HOME_PKG);
                        orig_load_app_config(sret, &fb_pkg, &fb_target);
                        LOGI("fallback injection finished (final axml_state=%d)", t_axml_state);
                    } else {
                        free(fp_buf);
                        free(ft_buf);
                        LOGW("malloc failed for fallback load_app_config");
                    }
                }
            }

            t_axml_inject_enabled = prev_enabled;
            t_axml_state = prev_state;
            t_axml_parser = prev_parser;
            return;
        }
        LOGW("malloc failed for widened target_entities");
    }

    orig_load_app_config(sret, pkg, target_entities);
}

/* ---------------- SideSlideHold Capability Gate Bypass Hooks ---------------- */

static uint64_t my_Bundle_get_i32(void *bundle, const char *key_ptr, size_t key_len) {
    uint64_t res = orig_Bundle_get_i32(bundle, key_ptr, key_len);
    if (key_ptr == NULL) {
        return res;
    }
    if (key_len == (sizeof(META_KEY_SUPPORT_SIDE_SLIDE) - 1) &&
        memcmp(key_ptr, META_KEY_SUPPORT_SIDE_SLIDE, sizeof(META_KEY_SUPPORT_SIDE_SLIDE) - 1) == 0) {
        bool is_some = ((res & 1u) == 0u);
        int32_t val = (int32_t)(res >> 32);
        if (!is_some || val != 1) {
            atomic_store(&g_cap_bypassed_sc, true);
            if (!atomic_exchange(&g_logged_bypass_sc, true)) {
                LOGI("capability bypass: %s native(some=%d,val=%d) -> 1",
                     META_KEY_SUPPORT_SIDE_SLIDE, is_some ? 1 : 0, val);
            }
            return ((uint64_t)1u << 32);
        }
        atomic_store(&g_cap_bypassed_sc, false);
    } else if (key_len == (sizeof(META_KEY_WAKEUP_VERSION) - 1) &&
               memcmp(key_ptr, META_KEY_WAKEUP_VERSION, sizeof(META_KEY_WAKEUP_VERSION) - 1) == 0) {
        bool is_some = ((res & 1u) == 0u);
        int32_t val = (int32_t)(res >> 32);
        if (!is_some || val < MIN_SIDE_SLIDE_WAKEUP_VERSION) {
            atomic_store(&g_cap_bypassed_xiaoai, true);
            if (!atomic_exchange(&g_logged_bypass_xiaoai, true)) {
                LOGI("capability bypass: %s native(some=%d,val=%d) -> %d",
                     META_KEY_WAKEUP_VERSION, is_some ? 1 : 0, val, MIN_SIDE_SLIDE_WAKEUP_VERSION);
            }
            return ((uint64_t)(uint32_t)MIN_SIDE_SLIDE_WAKEUP_VERSION << 32);
        }
        atomic_store(&g_cap_bypassed_xiaoai, false);
    }
    return res;
}

static uint8_t my_Bundle_contains_key(void *bundle, const char *key_ptr, size_t key_len) {
    uint8_t ret = orig_Bundle_contains_key(bundle, key_ptr, key_len);
    if (ret == 0 && key_ptr != NULL) {
        if ((key_len == (sizeof(META_KEY_SUPPORT_SIDE_SLIDE) - 1) &&
             memcmp(key_ptr, META_KEY_SUPPORT_SIDE_SLIDE, sizeof(META_KEY_SUPPORT_SIDE_SLIDE) - 1) == 0) ||
            (key_len == (sizeof(META_KEY_WAKEUP_VERSION) - 1) &&
             memcmp(key_ptr, META_KEY_WAKEUP_VERSION, sizeof(META_KEY_WAKEUP_VERSION) - 1) == 0)) {
            return 1;
        }
    }
    return ret;
}

/* ---------------- Gesture & Settings Interception Hooks ---------------- */

static void *my_content_resolver_new(void *runtime_ctx) {
    verify_and_heal_inline_hooks();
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

static bool parse_hold_delay_ms(const uint8_t *data, size_t len, int32_t *out_ms) {
    if (data == NULL || len == 0 || out_ms == NULL) {
        return false;
    }
    size_t i = 0;
    while (i < len && (data[i] == ' ' || data[i] == '\t' || data[i] == '\r' || data[i] == '\n')) {
        i++;
    }
    if (i >= len || data[i] < '0' || data[i] > '9') {
        return false;
    }
    uint64_t val = 0;
    while (i < len && data[i] >= '0' && data[i] <= '9') {
        val = val * 10u + (uint64_t)(data[i] - '0');
        if (val > (uint64_t)MAX_HOLD_DELAY_MS) {
            val = (uint64_t)MAX_HOLD_DELAY_MS;
        }
        i++;
    }
    while (i < len && (data[i] == ' ' || data[i] == '\t' || data[i] == '\r' || data[i] == '\n')) {
        i++;
    }
    if (i != len) {
        return false;
    }
    if (val < (uint64_t)MIN_HOLD_DELAY_MS) {
        val = (uint64_t)MIN_HOLD_DELAY_MS;
    }
    *out_ms = (int32_t)val;
    return true;
}

static bool parse_bool_setting(const uint8_t *data, size_t len, bool default_val) {
    if (data == NULL || len == 0) {
        return default_val;
    }
    size_t start = 0;
    size_t end = len;
    while (start < end && (data[start] == ' ' || data[start] == '\t' ||
                           data[start] == '\r' || data[start] == '\n')) {
        start++;
    }
    while (end > start && (data[end - 1] == ' ' || data[end - 1] == '\t' ||
                           data[end - 1] == '\r' || data[end - 1] == '\n')) {
        end--;
    }
    size_t n = end - start;
    if (n == 0) {
        return default_val;
    }
    if ((n == 1 && data[start] == '0') ||
        bytes_eq_cstr(data + start, n, "false")) {
        return false;
    }
    if ((n == 1 && data[start] == '1') ||
        bytes_eq_cstr(data + start, n, "true")) {
        return true;
    }
    return default_val;
}

static void maybe_refresh_hold_delay_with_cr(void *cr) {
    if (cr == NULL || orig_settings_global_get_string == NULL) {
        return;
    }
    int64_t now = now_monotonic_ms();
    int64_t last = atomic_load_explicit(&g_last_delay_poll_ms, memory_order_relaxed);
    if (last != 0 && (now - last) < DELAY_POLL_INTERVAL_MS) {
        return;
    }
    if (!atomic_compare_exchange_strong(&g_last_delay_poll_ms, &last, now)) {
        return;
    }
    struct RResRStr dres = orig_settings_global_get_string(
        cr, SETTINGS_KEY_HOLD_DELAY, sizeof(SETTINGS_KEY_HOLD_DELAY) - 1);
    int32_t next_ms = DEFAULT_HOLD_DELAY_MS;
    if (dres.tag == 0) {
        int32_t parsed = DEFAULT_HOLD_DELAY_MS;
        if (parse_hold_delay_ms(dres.str.data, dres.str.len, &parsed)) {
            next_ms = parsed;
        }
    }
    drop_rvec_like(&dres.str, dres.str.vtable);
    int32_t prev = atomic_exchange(&g_hold_delay_ms, next_ms);
    if (prev != next_ms) {
        LOGI("hold delay updated: %dms -> %dms (fallback=%dms)",
             prev, next_ms, next_ms + HOLD_FALLBACK_EXTRA_MS);
    }

    struct RResRStr ires = orig_settings_global_get_string(
        cr, SETTINGS_KEY_SHOW_ICON, sizeof(SETTINGS_KEY_SHOW_ICON) - 1);
    bool next_show_icon = true;
    if (ires.tag == 0) {
        next_show_icon = parse_bool_setting(ires.str.data, ires.str.len, true);
    }
    drop_rvec_like(&ires.str, ires.str.vtable);
    bool prev_show_icon = atomic_exchange(&g_show_app_icon, next_show_icon);
    if (prev_show_icon != next_show_icon) {
        if (!next_show_icon) {
            reset_morph_immediate();
        }
        LOGI("show app icon updated: %d -> %d",
             prev_show_icon ? 1 : 0, next_show_icon ? 1 : 0);
    }
}

static struct RResRStr my_settings_global_get_string(void *cr, const char *key, size_t key_len) {
    verify_and_heal_inline_hooks();
    struct RResRStr res = orig_settings_global_get_string(cr, key, key_len);
    if (t_in_read_side_slide &&
        bytes_eq_cstr((const uint8_t *)key, key_len, "SideSlideHold")) {
        maybe_refresh_hold_delay_with_cr(cr);
        if (res.tag == 0 &&
            bytes_eq_cstr(res.str.data, res.str.len, ENTITY_TYPE_PREV_APP)) {
            t_saw_quick_switch = true;
        }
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
    if ((ret == HOLD_ACTION_SIDEBAR && atomic_load(&g_cap_bypassed_sc)) ||
        (ret == HOLD_ACTION_INTENT_BALL && atomic_load(&g_cap_bypassed_xiaoai))) {
        return HOLD_ACTION_NONE;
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
        bool show_icon = atomic_load(&g_show_app_icon);
        if (show_icon) {
            set_morph_target(true);
        } else {
            reset_morph_immediate();
        }
        perform_haptic_feedback();
        if (show_icon) {
            pthread_mutex_lock(&g_icon_lock);
            bool need_preload = !g_active_icon_ready;
            pthread_mutex_unlock(&g_icon_lock);
            if (need_preload) {
                request_worker_flags(WORKER_FLAG_PRELOAD);
            }
        }
        LOGI("hold start intercepted (func='%.*s' icon=%d)",
             (int)func_len, func_ptr ? func_ptr : "", show_icon ? 1 : 0);
        return 1;
    }

    if (bytes_eq_cstr((const uint8_t *)action_ptr, action_len, "up") ||
        bytes_eq_cstr((const uint8_t *)action_ptr, action_len, "cancel")) {
        set_morph_target(false);
        if (atomic_exchange(&g_pending_switch, false)) {
            int64_t age = now_monotonic_ms() - atomic_load(&g_pause_ts_ms);
            if (age >= 0 && age < PENDING_SWITCH_MAX_AGE_MS) {
                LOGI("hold release intercepted (action='%.*s' age=%lldms) -> switching",
                     (int)action_len, action_ptr ? action_ptr : "", (long long)age);
                request_worker_flags(WORKER_FLAG_SWITCH);
            } else {
                LOGI("hold release expired (age=%lldms), ignoring", (long long)age);
            }
        }
        return 1;
    }

    return 1;
}

static void apply_custom_hold_delay(void *self) {
    if (self == NULL || !atomic_load(&g_quick_switch_mode)) {
        return;
    }
    int32_t delay_ms = atomic_load(&g_hold_delay_ms);
    if (delay_ms < MIN_HOLD_DELAY_MS) {
        delay_ms = MIN_HOLD_DELAY_MS;
    } else if (delay_ms > MAX_HOLD_DELAY_MS) {
        delay_ms = MAX_HOLD_DELAY_MS;
    }
    uint64_t pause_ms = (uint64_t)delay_ms;
    uint64_t fallback_ms = pause_ms + (uint64_t)HOLD_FALLBACK_EXTRA_MS;

    uint8_t *base = (uint8_t *)self;
    int32_t off = atomic_load_explicit(&g_pause_off_cache, memory_order_relaxed);
    if (off >= 0) {
        uint64_t *pair = (uint64_t *)(base + off);
        if (pair[0] == 50u && (pair[1] == 450u || pair[1] == 600u)) {
            pair[0] = pause_ms;
            pair[1] = fallback_ms;
            return;
        }
    }

    static const int32_t kProbeOffsets[] = {
        0x38, 0x30, 0x40, 0x28, 0x48, 0x20, 0x50, 0x58, 0x60
    };
    for (size_t i = 0; i < sizeof(kProbeOffsets) / sizeof(kProbeOffsets[0]); i++) {
        int32_t cand = kProbeOffsets[i];
        uint64_t *pair = (uint64_t *)(base + cand);
        if (pair[0] == 50u && (pair[1] == 450u || pair[1] == 600u)) {
            atomic_store_explicit(&g_pause_off_cache, cand, memory_order_relaxed);
            pair[0] = pause_ms;
            pair[1] = fallback_ms;
            LOGI("calibrated IntentBallPauseDetector offset=+0x%x (pause=%llums fallback=%llums)",
                 cand, (unsigned long long)pause_ms, (unsigned long long)fallback_ms);
            return;
        }
    }
    LOGW("IntentBallPauseDetector duration pair (50, 450/600) not found at self=%p", self);
}

static void my_pause_reset(void *self) {
    set_morph_target(false);
    if (atomic_load(&g_pending_switch)) {
        atomic_store(&g_pending_switch, false);
        LOGI("pause detector reset -> cleared pending switch");
    }
    orig_pause_reset(self);
    apply_custom_hold_delay(self);
}

/* ---------------- Gesture & Teardrop Bubble Render Hooks ---------------- */

static void my_paint_set_style(void *paint, uint8_t style) {
    struct RResEmpty r = g_icon_apis.paint_set_style(paint, style);
    if (r.tag != 0) {
        drop_rvec_like(&r.err, r.err.vtable);
    }
}

static void ensure_render_paints(void) {
    if (g_bmp_paint == NULL) {
        g_bmp_paint = g_icon_apis.paint_init();
        if (g_bmp_paint != NULL) {
            g_icon_apis.paint_set_anti_alias(g_bmp_paint, 1);
            g_icon_apis.paint_set_filter_bitmap(g_bmp_paint, 1);
            g_icon_apis.paint_set_dither(g_bmp_paint, 1);
        }
    }
    if (g_vec_paint == NULL) {
        g_vec_paint = g_icon_apis.paint_init();
        if (g_vec_paint != NULL) {
            g_icon_apis.paint_set_anti_alias(g_vec_paint, 1);
        }
    }
}

static void my_on_swipe_start(void *self, const float *xy, uint8_t side) {
    if (atomic_load(&g_quick_switch_mode)) {
        reset_morph_immediate();
        if (atomic_load(&g_show_app_icon)) {
            request_worker_flags(WORKER_FLAG_PRELOAD);
        }
    }
    orig_on_swipe_start(self, xy, side);
}

static void my_on_swipe_process(void *self,
                                uint8_t is_ready,
                                uint8_t side,
                                float offset_x,
                                float raw_x,
                                float raw_y) {
    if (atomic_load(&g_quick_switch_mode)) {
        float peak_log = 0.0f;
        pthread_mutex_lock(&g_morph_lock);
        if (offset_x > g_peak_offset_x) {
            g_peak_offset_x = offset_x;
        }
        peak_log = g_peak_offset_x;
        pthread_mutex_unlock(&g_morph_lock);

        if (atomic_load(&g_pending_switch)) {
            if (offset_x < 45.0f || (peak_log > 110.0f && offset_x < peak_log * 0.35f)) {
                if (atomic_exchange(&g_pending_switch, false)) {
                    set_morph_target(false);
                    LOGI("pull-back cancel (offset=%.1f peak=%.1f) -> disarmed",
                         offset_x, peak_log);
                }
            }
        }
    }
    orig_on_swipe_process(self, is_ready, side, offset_x, raw_x, raw_y);
}

static void my_calculate_positions(struct ArrowPositions *out,
                                   const void *arrow_view,
                                   const void *anim_state,
                                   float bg_width,
                                   float arrow_width) {
    if (atomic_load(&g_quick_switch_mode) && atomic_load(&g_show_app_icon)) {
        float t = get_morph_progress();
        if (t > 0.005f) {
            bg_width *= (1.0f + 0.30f * t);
        }
    }
    orig_calculate_positions(out, arrow_view, anim_state, bg_width, arrow_width);
}

static void draw_swap_glyph(void *canvas, float cx, float cy, float half, int32_t alpha) {
    void *path = g_icon_apis.path_new();
    if (path == NULL) {
        return;
    }
    if (g_icon_apis.path_reset != NULL) {
        g_icon_apis.path_reset(path);
    }
    float w = half * 0.62f;
    float yt = cy - w * 0.42f;
    float yb = cy + w * 0.42f;
    /* Top arrow: -> */
    g_icon_apis.path_move_to(path, cx - w * 0.75f, yt);
    g_icon_apis.path_line_to(path, cx + w * 0.70f, yt);
    g_icon_apis.path_move_to(path, cx + w * 0.32f, yt - w * 0.36f);
    g_icon_apis.path_line_to(path, cx + w * 0.72f, yt);
    g_icon_apis.path_line_to(path, cx + w * 0.32f, yt + w * 0.36f);
    /* Bottom arrow: <- */
    g_icon_apis.path_move_to(path, cx + w * 0.75f, yb);
    g_icon_apis.path_line_to(path, cx - w * 0.70f, yb);
    g_icon_apis.path_move_to(path, cx - w * 0.32f, yb - w * 0.36f);
    g_icon_apis.path_line_to(path, cx - w * 0.72f, yb);
    g_icon_apis.path_line_to(path, cx - w * 0.32f, yb + w * 0.36f);

    my_paint_set_style(g_vec_paint, PAINT_STYLE_STROKE);
    float sw = half * 0.17f;
    if (sw < 2.0f) {
        sw = 2.0f;
    }
    g_icon_apis.paint_set_stroke_width(g_vec_paint, sw);
    g_icon_apis.paint_set_color(g_vec_paint, 0xFFFFFFFFu);
    g_icon_apis.paint_set_alpha(g_vec_paint, alpha);
    g_icon_apis.canvas_draw_path(canvas, path, g_vec_paint);
    g_icon_apis.path_drop(path);
}

static void draw_prev_app_icon_or_fallback(void *self,
                                           void *arrow_view,
                                           void *canvas,
                                           const struct ArrowPositions *pos,
                                           const struct ArrowAnimArg *anim,
                                           fn_arrow_proxy_draw_t orig_draw) {
    if (!atomic_load(&g_quick_switch_mode) || !atomic_load(&g_show_app_icon) ||
        arrow_view == NULL || canvas == NULL || pos == NULL || anim == NULL) {
        orig_draw(self, arrow_view, canvas, pos, anim);
        return;
    }

    float t = get_morph_progress();
    if (t <= 0.005f) {
        orig_draw(self, arrow_view, canvas, pos, anim);
        return;
    }

    ensure_icon_apis();
    if (!g_icon_apis.render_ready) {
        orig_draw(self, arrow_view, canvas, pos, anim);
        return;
    }

    if (t < 0.45f) {
        float fade = 1.0f - t / 0.45f;
        struct ArrowAnimArg anim_copy = *anim;
        anim_copy.alpha = (int32_t)((float)anim->alpha * fade);
        anim_copy.arrow_scale *= (1.0f - 0.30f * (t / 0.45f));
        if (anim_copy.alpha > 0) {
            orig_draw(self, arrow_view, canvas, pos, &anim_copy);
        }
    }

    if (t <= 0.12f) {
        return;
    }

    float u = my_clampf((t - 0.12f) / 0.88f, 0.0f, 1.0f);
    int32_t icon_alpha = (int32_t)((float)anim->alpha * u);
    if (icon_alpha < 0) {
        icon_alpha = 0;
    } else if (icon_alpha > 255) {
        icon_alpha = 255;
    }
    if (icon_alpha == 0) {
        return;
    }

    float pop = 0.72f + 0.28f * my_ease_out_cubic(u);
    float bubble_w = my_fabsf(pos->bg_right - pos->bg_left);
    float bg_h = *(const float *)((const uint8_t *)arrow_view + 0x278);
    uint8_t side = *(const uint8_t *)((const uint8_t *)arrow_view + 0x286);

    float cx = (pos->arrow_left + pos->arrow_right) * 0.5f +
               (side == 0 ? -0.04f : 0.04f) * bubble_w;
    float cy = anim->center_y;

    float max_sz = bubble_w * 0.74f;
    if (bg_h > 0.0f && bg_h * 0.38f < max_sz) {
        max_sz = bg_h * 0.38f;
    }
    if (max_sz <= 1.0f) {
        return;
    }
    float min_sz = max_sz < 24.0f ? max_sz : 24.0f;
    float base_sz = my_clampf(bubble_w * 0.62f, min_sz, max_sz);
    float half = base_sz * pop * 0.5f;

    ensure_render_paints();

    pthread_mutex_lock(&g_icon_lock);
    if (g_active_icon_bmp != NULL && g_bmp_paint != NULL) {
        g_icon_apis.paint_set_alpha(g_bmp_paint, icon_alpha);
        g_icon_apis.canvas_draw_bitmap_rect(canvas,
                                            g_active_icon_bmp,
                                            g_bmp_paint,
                                            0.0f,
                                            0.0f,
                                            (float)ICON_OUT_SIZE,
                                            (float)ICON_OUT_SIZE,
                                            cx - half,
                                            cy - half,
                                            cx + half,
                                            cy + half);
        pthread_mutex_unlock(&g_icon_lock);
        return;
    }
    uint32_t fb_col = g_active_fallback_color;
    pthread_mutex_unlock(&g_icon_lock);

    if (g_vec_paint == NULL) {
        return;
    }
    if (fb_col != 0) {
        float r = half * 0.44f;
        my_paint_set_style(g_vec_paint, PAINT_STYLE_FILL);
        g_icon_apis.paint_set_color(g_vec_paint, fb_col);
        g_icon_apis.paint_set_alpha(g_vec_paint, icon_alpha);
        g_icon_apis.canvas_draw_round_rect(canvas,
                                           g_vec_paint,
                                           cx - half,
                                           cy - half,
                                           cx + half,
                                           cy + half,
                                           r,
                                           r);
    }
    draw_swap_glyph(canvas, cx, cy, half, icon_alpha);
}

static void my_path_arrow_draw(void *self,
                               void *arrow_view,
                               void *canvas,
                               const struct ArrowPositions *pos,
                               const struct ArrowAnimArg *anim) {
    draw_prev_app_icon_or_fallback(self, arrow_view, canvas, pos, anim, orig_path_arrow_draw);
}

static void my_bitmap_arrow_draw(void *self,
                                 void *arrow_view,
                                 void *canvas,
                                 const struct ArrowPositions *pos,
                                 const struct ArrowAnimArg *anim) {
    draw_prev_app_icon_or_fallback(self, arrow_view, canvas, pos, anim, orig_bitmap_arrow_draw);
}

/* ---------------- .gnu_debugdata Symbol Resolver ---------------- */

struct TargetSyms {
    void *read_from_settings;
    void *start_voice_service;
    void *pause_reset;
    void *load_app_config;
    void *on_swipe_start;
    void *on_swipe_process;
    void *calculate_positions;
    void *path_arrow_draw;
    void *bitmap_arrow_draw;
    void *get_resources;
};

static bool is_valid_func_sym_name(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    if (strstr(name, "vtable") != NULL ||
        strstr(name, "drop_glue") != NULL ||
        strstr(name, "closure") != NULL ||
        strstr(name, "OnceCell") != NULL) {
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
    if (out->on_swipe_start == NULL &&
        strstr(name, "gesture_input_back_helper") != NULL &&
        strstr(name, "GestureInputBackHelper") != NULL &&
        strstr(name, "14on_swipe_start") != NULL) {
        out->on_swipe_start = addr;
        LOGI("resolved on_swipe_start=%p (%s)", addr, name);
        return;
    }
    if (out->on_swipe_process == NULL &&
        strstr(name, "gesture_input_back_helper") != NULL &&
        strstr(name, "GestureInputBackHelper") != NULL &&
        strstr(name, "16on_swipe_process") != NULL) {
        out->on_swipe_process = addr;
        LOGI("resolved on_swipe_process=%p (%s)", addr, name);
        return;
    }
    if (out->calculate_positions == NULL &&
        strstr(name, "gesture_back_arrow_view") != NULL &&
        strstr(name, "GestureBackArrowView") != NULL &&
        strstr(name, "19calculate_positions") != NULL) {
        out->calculate_positions = addr;
        LOGI("resolved calculate_positions=%p (%s)", addr, name);
        return;
    }
    if (out->path_arrow_draw == NULL &&
        strstr(name, "gesture_back_arrow_view") != NULL &&
        strstr(name, "PathArrowProxy") != NULL &&
        strstr(name, "10ArrowProxy4draw") != NULL) {
        out->path_arrow_draw = addr;
        LOGI("resolved path_arrow_draw=%p (%s)", addr, name);
        return;
    }
    if (out->bitmap_arrow_draw == NULL &&
        strstr(name, "gesture_back_arrow_view") != NULL &&
        strstr(name, "BitmapArrowProxy") != NULL &&
        strstr(name, "10ArrowProxy4draw") != NULL) {
        out->bitmap_arrow_draw = addr;
        LOGI("resolved bitmap_arrow_draw=%p (%s)", addr, name);
        return;
    }
    if (out->get_resources == NULL &&
        strstr(name, "hyper_foundation") != NULL &&
        strstr(name, "resources_util") != NULL &&
        strstr(name, "13get_resources") != NULL) {
        out->get_resources = addr;
        LOGI("resolved get_resources=%p (%s)", addr, name);
        return;
    }
}

static bool target_syms_core_complete(const struct TargetSyms *s) {
    return s->read_from_settings != NULL &&
           s->start_voice_service != NULL &&
           s->load_app_config != NULL;
}

static bool target_syms_all_complete(const struct TargetSyms *s) {
    return target_syms_core_complete(s) &&
           s->pause_reset != NULL &&
           s->on_swipe_start != NULL &&
           s->on_swipe_process != NULL &&
           s->calculate_positions != NULL &&
           s->path_arrow_draw != NULL &&
           s->bitmap_arrow_draw != NULL &&
           s->get_resources != NULL;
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
    if (!target_syms_all_complete(out)) {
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

    /* Always install runtime context capture, capability bypass & settings PLT hooks */
    int rc_cr = g_api->pltHook(base_addr, "content_resolver_new",
                               (void *)my_content_resolver_new,
                               (void **)&orig_content_resolver_new);
    int rc_gs = g_api->pltHook(base_addr, "settings_global_get_string",
                               (void *)my_settings_global_get_string,
                               (void **)&orig_settings_global_get_string);
    int rc_bgi = g_api->pltHook(base_addr, "Bundle_get_i32",
                                (void *)my_Bundle_get_i32,
                                (void **)&orig_Bundle_get_i32);
    int rc_bck = g_api->pltHook(base_addr, "Bundle_contains_key",
                                (void *)my_Bundle_contains_key,
                                (void **)&orig_Bundle_contains_key);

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

    /* Inline hooks on internal Rust functions (core 4 first so mlock budget favors them) */
    int rc_in_load = ZN_FAILED;
    int rc_in_read = ZN_FAILED;
    int rc_in_voice = ZN_FAILED;
    int rc_in_reset = ZN_FAILED;

    if (syms.load_app_config != NULL && rc_ax_et == ZN_SUCCESS && rc_ax_nx == ZN_SUCCESS &&
        rc_ax_nm == ZN_SUCCESS && rc_ax_ac == ZN_SUCCESS && rc_ax_an == ZN_SUCCESS &&
        rc_ax_av == ZN_SUCCESS) {
        rc_in_load = install_protected_inline_hook("load_app_config",
                                                   syms.load_app_config,
                                                   (void *)my_load_app_config,
                                                   (void **)&orig_load_app_config);
    }
    if (syms.read_from_settings != NULL && rc_gs == ZN_SUCCESS) {
        rc_in_read = install_protected_inline_hook("read_from_settings",
                                                   syms.read_from_settings,
                                                   (void *)my_read_from_settings,
                                                   (void **)&orig_read_from_settings);
    }
    if (syms.start_voice_service != NULL) {
        rc_in_voice = install_protected_inline_hook("start_voice_service",
                                                    syms.start_voice_service,
                                                    (void *)my_start_voice_service,
                                                    (void **)&orig_start_voice_service);
    }
    if (syms.pause_reset != NULL) {
        rc_in_reset = install_protected_inline_hook("pause_reset",
                                                    syms.pause_reset,
                                                    (void *)my_pause_reset,
                                                    (void **)&orig_pause_reset);
    }

    /* Icon preview & pull-back cancel hooks (optional; core v1.0 works without them) */
    g_get_resources_fn = (fn_get_resources_t)syms.get_resources;
    int rc_in_sstart = ZN_FAILED;
    int rc_in_sproc = ZN_FAILED;
    int rc_in_calc = ZN_FAILED;
    int rc_in_parrow = ZN_FAILED;
    int rc_in_barrow = ZN_FAILED;

    if (syms.on_swipe_start != NULL) {
        rc_in_sstart = install_protected_inline_hook("on_swipe_start",
                                                     syms.on_swipe_start,
                                                     (void *)my_on_swipe_start,
                                                     (void **)&orig_on_swipe_start);
    }
    if (syms.on_swipe_process != NULL) {
        rc_in_sproc = install_protected_inline_hook("on_swipe_process",
                                                    syms.on_swipe_process,
                                                    (void *)my_on_swipe_process,
                                                    (void **)&orig_on_swipe_process);
    }
    if (syms.calculate_positions != NULL) {
        rc_in_calc = install_protected_inline_hook("calculate_positions",
                                                   syms.calculate_positions,
                                                   (void *)my_calculate_positions,
                                                   (void **)&orig_calculate_positions);
    }
    if (syms.path_arrow_draw != NULL) {
        rc_in_parrow = install_protected_inline_hook("path_arrow_draw",
                                                     syms.path_arrow_draw,
                                                     (void *)my_path_arrow_draw,
                                                     (void **)&orig_path_arrow_draw);
    }
    if (syms.bitmap_arrow_draw != NULL) {
        rc_in_barrow = install_protected_inline_hook("bitmap_arrow_draw",
                                                     syms.bitmap_arrow_draw,
                                                     (void *)my_bitmap_arrow_draw,
                                                     (void **)&orig_bitmap_arrow_draw);
    }

    pthread_mutex_lock(&g_hook_lock);
    size_t locked_pages = g_locked_page_count;
    pthread_mutex_unlock(&g_hook_lock);

    LOGI("hooked libapp_launcher.so base=%p plt(cr=%d gs=%d bgi=%d bck=%d ax=%d,%d,%d,%d,%d,%d res=%d,%d,%d) "
         "inline(load=%d read=%d voice=%d reset=%d sstart=%d sproc=%d calc=%d parrow=%d barrow=%d getres=%p) "
         "locked_pages=%zu",
         base_addr, rc_cr, rc_gs, rc_bgi, rc_bck, rc_ax_et, rc_ax_nx, rc_ax_nm, rc_ax_ac, rc_ax_an, rc_ax_av,
         rc_rid, rc_ridp, rc_rtxt, rc_in_load, rc_in_read, rc_in_voice, rc_in_reset,
         rc_in_sstart, rc_in_sproc, rc_in_calc, rc_in_parrow, rc_in_barrow,
         (void *)g_get_resources_fn, locked_pages);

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
