#define _GNU_SOURCE
#include <android/dlext.h>
#include <android/log.h>
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "zygisk_next_api.h"

#define LOG_TAG "FixPredBack"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

#define BACK_EDGE_LEFT 0
#define BACK_EDGE_RIGHT 1
#define CONFIG_ORIENTATION_PORTRAIT 1
#define CONFIG_ORIENTATION_LANDSCAPE 2

/* AOSP framework-res defaults verified on target ROM */
#define AOSP_LINEAR_DISTANCE_DP 412.0f
#define AOSP_NON_LINEAR_FACTOR 0.2f
/* Matches libapp_launcher arrow trigger distance dp2px(110) * 0.5f */
#define TRIGGER_BACK_THRESHOLD_DP 55.0f

typedef void *(*fn_BackMotionEvent_new_t)(uint8_t trigger_back,
                                          int32_t swipe_edge,
                                          void *unused,
                                          int64_t frame_time_millis,
                                          float touch_x,
                                          float touch_y,
                                          float progress);
typedef void *(*fn_DisplayMetrics_get_metrics_t)(void *cfg);
typedef int32_t (*fn_DisplayMetrics_get_width_pixels_t)(void *dm);
typedef int32_t (*fn_DisplayMetrics_get_height_pixels_t)(void *dm);
typedef float (*fn_DisplayMetrics_get_density_t)(void *dm);
typedef int32_t (*fn_Configuration_get_orientation_t)(void *cfg);

typedef void *(*fn_dlopen_t)(const char *filename, int flags);
typedef void *(*fn_android_dlopen_ext_t)(const char *filename,
                                         int flags,
                                         const android_dlextinfo *extinfo);

struct BackTracker {
    bool active;
    int32_t swipe_edge;
    float init_touch_x;
    float init_touch_y;
    float start_threshold_x;
    bool trigger_back;
    int32_t move_count;
};

static const struct ZygiskNextAPI *g_api = NULL;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_app_hooked = false;

static int32_t g_width_px = 1220;
static int32_t g_height_px = 2712;
static float g_density = 3.0f;
static bool g_metrics_logged = false;
static int32_t g_orientation = CONFIG_ORIENTATION_PORTRAIT;
static struct BackTracker g_tracker = {0};

static fn_BackMotionEvent_new_t orig_BackMotionEvent_new = NULL;
static fn_DisplayMetrics_get_metrics_t orig_DisplayMetrics_get_metrics = NULL;
static fn_DisplayMetrics_get_width_pixels_t orig_DisplayMetrics_get_width_pixels = NULL;
static fn_DisplayMetrics_get_height_pixels_t orig_DisplayMetrics_get_height_pixels = NULL;
static fn_DisplayMetrics_get_density_t orig_DisplayMetrics_get_density = NULL;
static fn_Configuration_get_orientation_t orig_Configuration_get_orientation = NULL;

static int64_t now_uptime_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 10;
    }
    int64_t ms = (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
    return ms > 0 ? ms : 1;
}

static int32_t effective_width_px(int32_t swipe_edge, float touch_x) {
    int32_t w = g_width_px;
    int32_t h = g_height_px;
    int32_t min_dim = (w < h) ? w : h;
    int32_t max_dim = (w > h) ? w : h;

    int32_t cur = w;
    if (g_orientation == CONFIG_ORIENTATION_LANDSCAPE && max_dim > 0) {
        cur = max_dim;
    } else if (g_orientation == CONFIG_ORIENTATION_PORTRAIT && min_dim > 0) {
        cur = min_dim;
    }
    if (swipe_edge == BACK_EDGE_RIGHT && max_dim > cur && touch_x > (float)cur * 1.15f) {
        cur = max_dim;
    }
    return cur > 0 ? cur : 1080;
}

static float compute_aosp_progress(struct BackTracker *t,
                                   float touch_x,
                                   int32_t swipe_edge,
                                   int32_t width_px,
                                   float density) {
    /* Match AOSP BackTouchTracker.update outward-reversal adjustment */
    if ((touch_x < t->start_threshold_x && swipe_edge == BACK_EDGE_LEFT) ||
        (touch_x > t->start_threshold_x && swipe_edge == BACK_EDGE_RIGHT)) {
        t->start_threshold_x = touch_x;
        if ((swipe_edge == BACK_EDGE_LEFT && t->start_threshold_x < t->init_touch_x) ||
            (swipe_edge == BACK_EDGE_RIGHT && t->start_threshold_x > t->init_touch_x)) {
            t->init_touch_x = t->start_threshold_x;
        }
    }

    float dist_from_init = (swipe_edge == BACK_EDGE_LEFT)
                               ? (touch_x - t->init_touch_x)
                               : (t->init_touch_x - touch_x);
    float trigger_px = TRIGGER_BACK_THRESHOLD_DP * density;
    bool new_trigger = dist_from_init >= trigger_px;

    /* Match AOSP BackTouchTracker.setTriggerBack reset on un-trigger */
    if (t->trigger_back != new_trigger && !new_trigger) {
        t->start_threshold_x = touch_x;
    }
    t->trigger_back = new_trigger;

    /* Match AOSP BackTouchTracker.getProgress */
    float start_x = t->trigger_back ? t->init_touch_x : t->start_threshold_x;
    float raw_dist = (swipe_edge == BACK_EDGE_LEFT) ? (touch_x - start_x) : (start_x - touch_x);
    float delta_x = raw_dist > 0.0f ? raw_dist : 0.0f;

    float max_dist = (float)(width_px > 0 ? width_px : 1);
    float linear_dist = AOSP_LINEAR_DISTANCE_DP * density;
    if (linear_dist > max_dist) {
        linear_dist = max_dist;
    }

    float progress;
    if (linear_dist < max_dist) {
        float non_linear_dist = max_dist - linear_dist;
        float initial_target = linear_dist + non_linear_dist * AOSP_NON_LINEAR_FACTOR;
        if (delta_x <= linear_dist) {
            progress = delta_x / initial_target;
        } else {
            float non_linear_delta = delta_x - linear_dist;
            float non_linear_progress = non_linear_delta / non_linear_dist;
            float current_target = initial_target + (max_dist - initial_target) * non_linear_progress;
            progress = delta_x / current_target;
        }
    } else {
        progress = delta_x / max_dist;
    }

    if (progress < 0.0f) {
        progress = 0.0f;
    } else if (progress > 1.0f) {
        progress = 1.0f;
    }
    return progress;
}

static void *my_DisplayMetrics_get_metrics(void *cfg) {
    void *dm = orig_DisplayMetrics_get_metrics(cfg);
    if (dm != NULL) {
        int32_t w = orig_DisplayMetrics_get_width_pixels ? orig_DisplayMetrics_get_width_pixels(dm) : 0;
        int32_t h = orig_DisplayMetrics_get_height_pixels ? orig_DisplayMetrics_get_height_pixels(dm) : 0;
        float d = orig_DisplayMetrics_get_density ? orig_DisplayMetrics_get_density(dm) : 0.0f;
        if (w > 0 && h > 0 && d > 0.1f) {
            bool changed = false;
            pthread_mutex_lock(&g_lock);
            float dd = d - g_density;
            if (dd < 0.0f) {
                dd = -dd;
            }
            if (!g_metrics_logged || w != g_width_px || h != g_height_px || dd > 0.001f) {
                g_width_px = w;
                g_height_px = h;
                g_density = d;
                g_metrics_logged = true;
                changed = true;
            }
            pthread_mutex_unlock(&g_lock);
            if (changed) {
                LOGI("DisplayMetrics updated: %dx%d density=%.2f", w, h, d);
            }
        }
    }
    return dm;
}

static int32_t my_Configuration_get_orientation(void *cfg) {
    int32_t ori = orig_Configuration_get_orientation(cfg);
    if (ori == CONFIG_ORIENTATION_PORTRAIT || ori == CONFIG_ORIENTATION_LANDSCAPE) {
        pthread_mutex_lock(&g_lock);
        g_orientation = ori;
        pthread_mutex_unlock(&g_lock);
    }
    return ori;
}

static void *my_BackMotionEvent_new(uint8_t trigger_back,
                                    int32_t swipe_edge,
                                    void *unused,
                                    int64_t frame_time_millis,
                                    float touch_x,
                                    float touch_y,
                                    float progress) {
    uint8_t out_trigger = trigger_back;
    int64_t out_time = frame_time_millis;
    float out_progress = progress;

    pthread_mutex_lock(&g_lock);
    int32_t width_px = effective_width_px(swipe_edge, touch_x);
    float density = g_density > 0.1f ? g_density : 3.0f;

    if (frame_time_millis == 0 && progress == 0.0f) {
        g_tracker.active = true;
        g_tracker.swipe_edge = swipe_edge;
        g_tracker.init_touch_x = touch_x;
        g_tracker.init_touch_y = touch_y;
        g_tracker.start_threshold_x = touch_x;
        g_tracker.trigger_back = false;
        g_tracker.move_count = 0;
        out_trigger = 0;
        out_time = 0;
        out_progress = 0.0f;
        LOGI("back start: edge=%d x=%.1f y=%.1f width=%d density=%.2f",
             swipe_edge, touch_x, touch_y, width_px, density);
    } else {
        if (!g_tracker.active || g_tracker.swipe_edge != swipe_edge) {
            g_tracker.active = true;
            g_tracker.swipe_edge = swipe_edge;
            g_tracker.init_touch_x = touch_x;
            g_tracker.init_touch_y = touch_y;
            g_tracker.start_threshold_x = touch_x;
            g_tracker.trigger_back = false;
            g_tracker.move_count = 0;
        }
        out_progress = compute_aosp_progress(&g_tracker, touch_x, swipe_edge, width_px, density);
        out_trigger = g_tracker.trigger_back ? 1 : 0;
        out_time = now_uptime_ms();
        g_tracker.move_count++;
        if (g_tracker.move_count <= 3 || (g_tracker.move_count % 10) == 0) {
            LOGI("back move #%d: edge=%d x=%.1f orig_p=%.3f -> new_p=%.3f trig=%u t=%lld",
                 g_tracker.move_count, swipe_edge, touch_x, progress, out_progress,
                 out_trigger, (long long)out_time);
        }
    }
    pthread_mutex_unlock(&g_lock);

    return orig_BackMotionEvent_new(out_trigger, swipe_edge, unused, out_time,
                                    touch_x, touch_y, out_progress);
}

static void *lookup_sym(void *handle, const char *name) {
    void *sym = handle ? dlsym(handle, name) : NULL;
    return sym != NULL ? sym : dlsym(RTLD_DEFAULT, name);
}

static void hook_app_launcher(void *handle, void *base_addr) {
    if (base_addr == NULL) {
        if (handle != NULL) {
            void *sym = dlsym(handle, "app_entry_point");
            Dl_info info;
            if (sym != NULL && dladdr(sym, &info) != 0 && info.dli_fbase != NULL) {
                base_addr = info.dli_fbase;
            }
        }
        if (base_addr == NULL && g_api != NULL) {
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

    pthread_mutex_lock(&g_lock);
    if (g_app_hooked) {
        pthread_mutex_unlock(&g_lock);
        return;
    }

    int rc_back = g_api->pltHook(base_addr, "BackMotionEvent_new",
                                 (void *)my_BackMotionEvent_new,
                                 (void **)&orig_BackMotionEvent_new);
    if (rc_back != ZN_SUCCESS || orig_BackMotionEvent_new == NULL) {
        pthread_mutex_unlock(&g_lock);
        LOGW("pltHook(BackMotionEvent_new) failed on base=%p rc=%d", base_addr, rc_back);
        return;
    }
    g_app_hooked = true;
    pthread_mutex_unlock(&g_lock);

    orig_DisplayMetrics_get_width_pixels =
        (fn_DisplayMetrics_get_width_pixels_t)lookup_sym(handle, "DisplayMetrics_get_width_pixels");
    orig_DisplayMetrics_get_height_pixels =
        (fn_DisplayMetrics_get_height_pixels_t)lookup_sym(handle, "DisplayMetrics_get_height_pixels");
    orig_DisplayMetrics_get_density =
        (fn_DisplayMetrics_get_density_t)lookup_sym(handle, "DisplayMetrics_get_density");

    int rc_dm = g_api->pltHook(base_addr, "DisplayMetrics_get_metrics",
                               (void *)my_DisplayMetrics_get_metrics,
                               (void **)&orig_DisplayMetrics_get_metrics);
    int rc_ori = g_api->pltHook(base_addr, "Configuration_get_orientation",
                                (void *)my_Configuration_get_orientation,
                                (void **)&orig_Configuration_get_orientation);

    LOGI("hooked libapp_launcher.so base=%p back=%d dm=%d ori=%d",
         base_addr, rc_back, rc_dm, rc_ori);
}

static void maybe_hook_loaded_library(const char *filename, void *handle) {
    if (handle == NULL || g_app_hooked) {
        return;
    }
    if (filename != NULL && strstr(filename, "libapp_launcher.so") != NULL) {
        hook_app_launcher(handle, NULL);
        return;
    }
    /* Handle fd-based android_dlopen_ext or APK paths without library basename */
    if (filename == NULL || strstr(filename, ".apk") != NULL || strstr(filename, "launcher") != NULL) {
        void *sym = dlsym(handle, "app_entry_point");
        Dl_info info;
        if (sym != NULL && dladdr(sym, &info) != 0 && info.dli_fbase != NULL) {
            hook_app_launcher(handle, info.dli_fbase);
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
    if (strcmp(args->process_name, "com.miui.home") != 0) {
        return;
    }
    LOGI("specialized com.miui.home (pkg=%s), installing loader hooks",
         args->package_name ? args->package_name : "");

    /* Check if already mapped before dlopen hooks run, else intercept dlopen */
    hook_app_launcher(NULL, NULL);
    if (!g_app_hooked) {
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
