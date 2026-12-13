#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "qt_bridge.h"

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        HMODULE exeModule = GetModuleHandleW(NULL);
        if (exeModule != NULL) {
            qt_bridge_install_iat_hooks(exeModule);
        }
    }
    return TRUE;
}
