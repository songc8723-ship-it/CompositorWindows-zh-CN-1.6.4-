#ifndef COMP_L10N_IAT_HOOK_H
#define COMP_L10N_IAT_HOOK_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool iat_patch_module(
    HMODULE targetModule,
    const char* dllName,
    const char* funcName,
    void* newFunc,
    void** outOrigFunc
);

#ifdef __cplusplus
}
#endif

#endif /* COMP_L10N_IAT_HOOK_H */
