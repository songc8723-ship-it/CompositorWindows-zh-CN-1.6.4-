#ifndef COMP_L10N_QT_BRIDGE_H
#define COMP_L10N_QT_BRIDGE_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

void qt_bridge_install_iat_hooks(HMODULE exeModule);

#ifdef __cplusplus
}
#endif

#endif /* COMP_L10N_QT_BRIDGE_H */
