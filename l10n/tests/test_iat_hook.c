#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdbool.h>
#include "../src/iat_hook.h"

typedef DWORD (WINAPI *fn_GetCurrentProcessId)(void);

static void* g_orig_GetCurrentProcessId = NULL;
static int g_hook_calls = 0;
static DWORD g_chained_pid = 0;

static DWORD WINAPI hooked_GetCurrentProcessId(void) {
    g_hook_calls++;
    if (g_orig_GetCurrentProcessId != NULL) {
        g_chained_pid = ((fn_GetCurrentProcessId)g_orig_GetCurrentProcessId)();
    }
    return 0x13572468u;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#else
__declspec(noinline)
#endif
static DWORD call_get_pid(void) {
    return GetCurrentProcessId();
}

int main(void) {
    HMODULE self = GetModuleHandleW(NULL);
    if (!self) {
        fprintf(stderr, "FAIL: GetModuleHandleW(NULL) returned NULL\n");
        return 1;
    }

    /* 1. Edge cases: NULL arguments and missing DLL/function */
    if (iat_patch_module(NULL, "kernel32.dll", "GetCurrentProcessId", (void*)&hooked_GetCurrentProcessId, NULL)) {
        fprintf(stderr, "FAIL: expected false for NULL targetModule\n");
        return 1;
    }
    if (iat_patch_module(self, NULL, "GetCurrentProcessId", (void*)&hooked_GetCurrentProcessId, NULL)) {
        fprintf(stderr, "FAIL: expected false for NULL dllName\n");
        return 1;
    }
    if (iat_patch_module(self, "kernel32.dll", NULL, (void*)&hooked_GetCurrentProcessId, NULL)) {
        fprintf(stderr, "FAIL: expected false for NULL funcName\n");
        return 1;
    }
    if (iat_patch_module(self, "kernel32.dll", "GetCurrentProcessId", NULL, NULL)) {
        fprintf(stderr, "FAIL: expected false for NULL newFunc\n");
        return 1;
    }
    if (iat_patch_module(self, "no_such_module_xyz.dll", "GetCurrentProcessId", (void*)&hooked_GetCurrentProcessId, NULL)) {
        fprintf(stderr, "FAIL: expected false for missing DLL\n");
        return 1;
    }
    if (iat_patch_module(self, "kernel32.dll", "NoSuchFunctionXYZ123", (void*)&hooked_GetCurrentProcessId, NULL)) {
        fprintf(stderr, "FAIL: expected false for missing function\n");
        return 1;
    }

    /* 2. Baseline call before IAT patch */
    DWORD realPid = call_get_pid();
    if (realPid == 0 || realPid == 0x13572468u) {
        fprintf(stderr, "FAIL: unexpected baseline PID %lu\n", (unsigned long)realPid);
        return 1;
    }

    /* 3. Patch IAT using lowercase dllName to test case-insensitive DLL match */
    bool ok = iat_patch_module(
        self,
        "kernel32.dll",
        "GetCurrentProcessId",
        (void*)&hooked_GetCurrentProcessId,
        &g_orig_GetCurrentProcessId
    );
    if (!ok) {
        fprintf(stderr, "FAIL: iat_patch_module failed to patch GetCurrentProcessId\n");
        return 1;
    }
    if (g_orig_GetCurrentProcessId == NULL) {
        fprintf(stderr, "FAIL: outOrigFunc was NULL\n");
        return 1;
    }

    DWORD hookedPid = call_get_pid();
    if (hookedPid != 0x13572468u) {
        fprintf(stderr, "FAIL: expected hooked return 0x13572468, got 0x%08lx\n", (unsigned long)hookedPid);
        return 1;
    }
    if (g_hook_calls != 1) {
        fprintf(stderr, "FAIL: expected g_hook_calls == 1, got %d\n", g_hook_calls);
        return 1;
    }
    if (g_chained_pid != realPid) {
        fprintf(stderr, "FAIL: chained original function returned %lu, expected %lu\n",
                (unsigned long)g_chained_pid, (unsigned long)realPid);
        return 1;
    }

    /* 4. Restore original IAT pointer and verify restoration */
    void* prevHook = NULL;
    if (!iat_patch_module(self, "KERNEL32.DLL", "GetCurrentProcessId", g_orig_GetCurrentProcessId, &prevHook)) {
        fprintf(stderr, "FAIL: failed to restore original IAT slot\n");
        return 1;
    }
    if (prevHook != (void*)&hooked_GetCurrentProcessId) {
        fprintf(stderr, "FAIL: prevHook mismatch on restore\n");
        return 1;
    }
    DWORD restoredPid = call_get_pid();
    if (restoredPid != realPid || g_hook_calls != 1) {
        fprintf(stderr, "FAIL: restored call returned %lu (expected %lu), hook_calls=%d\n",
                (unsigned long)restoredPid, (unsigned long)realPid, g_hook_calls);
        return 1;
    }

    printf("PASS: test_iat_hook succeeded (PID=%lu)\n", (unsigned long)realPid);
    return 0;
}
