/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Minimal clean-room C ABI declarations for interoperability with
 * Zygisk Next Native API v4 and HyOS Runtime API v1.
 *
 * Only contains the binary-interface constants, function-pointer table layout,
 * and callback struct definitions required for runtime interoperability.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZYGISK_NEXT_API_VERSION 4
#define ZYGISK_NEXT_HYOS_API_VERSION 1

#define ZN_SUCCESS 0
#define ZN_FAILED 1

struct ZnSymbolResolver;
struct ZygiskNextRuntime;

struct ZygiskNextAPI {
    int (*pltHook)(void *base_addr, const char *symbol, void *hook_handler, void **original);
    int (*inlineHook)(void *target, void *addr, void **original);
    void *reserved_inline_unhook;
    struct ZnSymbolResolver *(*newSymbolResolver)(const char *path, void *base_addr);
    void (*freeSymbolResolver)(struct ZnSymbolResolver *resolver);
    void *(*getBaseAddress)(struct ZnSymbolResolver *resolver);
    void *(*symbolLookup)(struct ZnSymbolResolver *resolver, const char *name, bool prefix,
                          size_t *size);
    void (*forEachSymbols)(struct ZnSymbolResolver *resolver,
                           bool (*callback)(const char *name, void *addr, size_t size, void *data),
                           void *data);
    void *reserved_connect_companion;
    const struct ZygiskNextRuntime *(*getRuntime)(void);
};

struct ZygiskNextModule {
    int target_api_version;
    void (*onModuleLoaded)(void *self_handle, const struct ZygiskNextAPI *api);
};

enum ZygiskNextRuntimeType {
    ZN_RUNTIME_HYOS = 1,
};

struct ZnHyosAppSpecializeArgs {
    const char *process_name;
    const char *package_name;
    const char *se_info;
};

struct ZygiskNextHyosModule {
    int target_api_version;
    void (*onAppSpecialized)(const struct ZnHyosAppSpecializeArgs *args);
};

struct ZygiskNextRuntime {
    enum ZygiskNextRuntimeType type;
    int api_version;
    int (*registerModule)(const void *module);
};

extern __attribute__((visibility("default"), unused)) struct ZygiskNextModule zn_module;

#ifdef __cplusplus
}
#endif
