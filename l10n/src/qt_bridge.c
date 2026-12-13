#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "qt_bridge.h"
#include "iat_hook.h"
#include "dict.h"

/* =========================================================================
 * MSVC x64 Qt 6.8.3 Raw Value / Container Layouts
 * =========================================================================
 * Verified against Qt 6.8.3 PE exports and x64 machine code prologues:
 * - Static functions returning C++ non-aggregate classes by value pass the
 *   hidden return buffer pointer in RCX (arg 1).
 * - Non-static member functions returning C++ non-aggregate classes by value
 *   pass `this` in RCX (arg 1) and the hidden return buffer pointer in RDX (arg 2).
 * - QObject::children() returns `const QList<QObject*>&` by const reference
 *   directly in RAX (`this` in RCX) with no allocation or destructor.
 */

typedef struct {
    void*   d;
    void*   ptr;
    int64_t size;
} RawQString;

typedef struct {
    void*   d;
    void*   ptr;
    int64_t size;
} RawQByteArray;

typedef struct {
    void*   d;
    void**  ptr;
    int64_t size;
} RawQList;

typedef struct {
    uint64_t opaque[8];
} RawQPixmap;

typedef struct {
    uint64_t opaque[8];
} RawQVariant;

typedef struct {
    int x1;
    int y1;
    int x2;
    int y2;
} RawQRect;

typedef struct {
    double xp;
    double yp;
    double w;
    double h;
} RawQRectF;

typedef struct {
    int xp;
    int yp;
} RawQPoint;

/* =========================================================================
 * Qt 6.8.3 Function Pointer Typedefs
 * ========================================================================= */

typedef RawQString*    (*fn_QString_fromUtf8)(RawQString* outRet, const char* utf8, int64_t size);
typedef RawQByteArray* (*fn_QString_toUtf8)(const RawQString* thisPtr, RawQByteArray* outRet);
typedef void           (*fn_QString_dtor)(RawQString* thisPtr);

typedef const char*    (*fn_QByteArray_constData)(const RawQByteArray* thisPtr);
typedef int64_t        (*fn_QByteArray_size)(const RawQByteArray* thisPtr);
typedef void           (*fn_QByteArray_dtor)(RawQByteArray* thisPtr);

typedef void           (*fn_QArrayData_deallocate)(void* data, int64_t objectSize, int64_t alignment);

typedef bool           (*fn_QObject_inherits)(const void* thisPtr, const char* className);
typedef const RawQList*(*fn_QObject_children)(const void* thisPtr);
typedef void*          (*fn_QObject_parent)(const void* thisPtr);
typedef bool           (*fn_QObject_blockSignals)(void* thisPtr, bool block);
typedef RawQString*    (*fn_QObject_getQString)(const void* thisPtr, RawQString* outRet);
typedef void           (*fn_QObject_setQString)(void* thisPtr, const RawQString* str);
typedef RawQVariant*   (*fn_QObject_property)(const void* thisPtr, RawQVariant* outRet, const char* name);

typedef void           (*fn_QVariant_dtor)(RawQVariant* thisPtr);
typedef bool           (*fn_QVariant_toBool)(const RawQVariant* thisPtr);

typedef void           (*fn_QCoreApp_exit)(int retcode);
typedef void           (*fn_QCoreApp_processEvents)(int flags);

typedef RawQList*      (*fn_QApp_topLevelWidgets)(RawQList* outRet);

typedef RawQList*      (*fn_QWidget_actions)(const void* thisPtr, RawQList* outRet);
typedef int            (*fn_QWidget_metric)(const void* thisPtr);
typedef void           (*fn_QWidget_setMetric)(void* thisPtr, int val);
typedef bool           (*fn_QWidget_boolGetter)(const void* thisPtr);
typedef bool           (*fn_QWidget_boolCall)(void* thisPtr);
typedef void           (*fn_QWidget_voidCall)(void* thisPtr);
typedef void*          (*fn_QWidget_addAction)(void* thisPtr, const RawQString* text);
typedef void           (*fn_QWidget_removeAction)(void* thisPtr, void* action);
typedef RawQPixmap*    (*fn_QWidget_grab)(void* thisPtr, RawQPixmap* outRet, const RawQRect* rect);

typedef bool           (*fn_QPixmap_isNull)(const RawQPixmap* thisPtr);
typedef bool           (*fn_QPixmap_save)(const RawQPixmap* thisPtr, const RawQString* fileName, const char* format, int quality);
typedef void           (*fn_QPixmap_dtor)(RawQPixmap* thisPtr);

typedef void*          (*fn_QAction_menuObject)(const void* thisPtr);
typedef bool           (*fn_QAction_boolGetter)(const void* thisPtr);
typedef void           (*fn_QAction_boolSetter)(void* thisPtr, bool val);

typedef void*          (*fn_QMainWindow_menuBar)(const void* thisPtr);
typedef void*          (*fn_QMenu_addMenu)(void* thisPtr, const RawQString* title);
typedef void*          (*fn_QMenu_addSeparator)(void* thisPtr);
typedef void*          (*fn_QMenu_menuAction)(const void* thisPtr);
typedef void           (*fn_QMenu_popup)(void* thisPtr, const RawQPoint* pos, void* atAction);

typedef void*          (*fn_QButton_menu)(const void* thisPtr);
typedef void*          (*fn_QToolButton_defaultAction)(const void* thisPtr);

typedef int            (*fn_QIndexed_count)(const void* thisPtr);
typedef RawQString*    (*fn_QIndexed_getText)(const void* thisPtr, RawQString* outRet, int index);
typedef void           (*fn_QIndexed_setText)(void* thisPtr, int index, const RawQString* str);
typedef void*          (*fn_QComboBox_lineEdit)(const void* thisPtr);
typedef void           (*fn_QComboBox_setSizeAdjustPolicy)(void* thisPtr, int policy);

/* IAT Hook target function pointer typedefs */
typedef void* (*fn_QApplication_ctor)(void* thisPtr, int* argc, char** argv, int internalVer);
typedef int   (*fn_QApplication_exec)(void);
typedef int   (*fn_QDialog_exec)(void* thisPtr);
typedef void  (*fn_QDialog_open)(void* thisPtr);
typedef void  (*fn_QDialog_showEvent)(void* thisPtr, void* showEvent);
typedef void* (*fn_QMenu_exec)(void* thisPtr, const void* pos, void* atAction);
typedef void  (*fn_QPainter_drawText_Rect)(void* thisPtr, const RawQRect* rect, int flags, const RawQString* text, RawQRect* br);
typedef void  (*fn_QPainter_drawText_RectF)(void* thisPtr, const RawQRectF* rect, int flags, const RawQString* text, RawQRectF* br);
typedef LPWSTR (WINAPI *fn_GetCommandLineW)(void);

/* =========================================================================
 * Resolved Qt6 Symbol Table
 * ========================================================================= */

static struct {
    bool ready;

    /* Qt6Core.dll */
    fn_QString_fromUtf8      qstr_fromUtf8;
    fn_QString_toUtf8        qstr_toUtf8;
    fn_QString_dtor          qstr_dtor;
    fn_QByteArray_constData  qba_constData;
    fn_QByteArray_size       qba_size;
    fn_QByteArray_dtor       qba_dtor;
    fn_QArrayData_deallocate qarray_deallocate;
    fn_QObject_inherits      qobj_inherits;
    fn_QObject_children      qobj_children;
    fn_QObject_parent        qobj_parent;
    fn_QObject_blockSignals  qobj_blockSignals;
    fn_QObject_getQString    qobj_objectName;
    fn_QObject_setQString    qobj_setObjectName;
    fn_QObject_property      qobj_property;
    fn_QVariant_dtor         qvar_dtor;
    fn_QVariant_toBool       qvar_toBool;
    fn_QCoreApp_exit         qcore_exit;
    fn_QCoreApp_processEvents qcore_processEvents;

    /* Qt6Gui.dll */
    fn_QObject_getQString    qact_text;
    fn_QObject_setQString    qact_setText;
    fn_QObject_getQString    qact_toolTip;
    fn_QObject_setQString    qact_setToolTip;
    fn_QAction_menuObject    qact_menuObject;
    fn_QAction_boolGetter    qact_isSeparator;
    fn_QAction_boolSetter    qact_setCheckable;
    fn_QAction_boolGetter    qact_isChecked;
    fn_QAction_boolSetter    qact_setChecked;
    fn_QWidget_voidCall      qact_trigger;
    fn_QPixmap_isNull        qpix_isNull;
    fn_QPixmap_save          qpix_save;
    fn_QPixmap_dtor          qpix_dtor;

    /* Qt6Widgets.dll */
    fn_QApp_topLevelWidgets  qapp_topLevelWidgets;
    fn_QWidget_actions       qwid_actions;
    fn_QObject_getQString    qwid_windowTitle;
    fn_QObject_setQString    qwid_setWindowTitle;
    fn_QObject_getQString    qwid_toolTip;
    fn_QObject_setQString    qwid_setToolTip;
    fn_QWidget_metric        qwid_width;
    fn_QWidget_metric        qwid_height;
    fn_QWidget_metric        qwid_minimumWidth;
    fn_QWidget_setMetric     qwid_setMinimumWidth;
    fn_QWidget_boolGetter    qwid_isVisible;
    fn_QWidget_voidCall      qwid_hide;
    fn_QWidget_boolCall      qwid_close;
    fn_QWidget_voidCall      qwid_update;
    fn_QWidget_voidCall      qwid_adjustSize;
    fn_QWidget_voidCall      qwid_updateGeometry;
    fn_QObject_setQString    qwid_setStyleSheet;
    fn_QWidget_addAction     qwid_addAction;
    fn_QWidget_removeAction  qwid_removeAction;
    fn_QWidget_grab          qwid_grab;
    fn_QMainWindow_menuBar   qmw_menuBar;
    fn_QObject_getQString    qmenu_title;
    fn_QObject_setQString    qmenu_setTitle;
    fn_QMenu_addMenu         qmenu_addMenu;
    fn_QMenu_addSeparator    qmenu_addSeparator;
    fn_QMenu_menuAction      qmenu_menuAction;
    fn_QMenu_popup           qmenu_popup;
    fn_QObject_getQString    qlabel_text;
    fn_QObject_setQString    qlabel_setText;
    fn_QObject_getQString    qbtn_text;
    fn_QObject_setQString    qbtn_setText;
    fn_QButton_menu          qtbtn_menu;
    fn_QToolButton_defaultAction qtbtn_defaultAction;
    fn_QButton_menu          qpbtn_menu;
    fn_QIndexed_count        qcombo_count;
    fn_QIndexed_getText      qcombo_itemText;
    fn_QIndexed_setText      qcombo_setItemText;
    fn_QComboBox_lineEdit    qcombo_lineEdit;
    fn_QComboBox_setSizeAdjustPolicy qcombo_setSizeAdjustPolicy;
    fn_QIndexed_count        qtabw_count;
    fn_QIndexed_getText      qtabw_tabText;
    fn_QIndexed_setText      qtabw_setTabText;
    fn_QIndexed_count        qtabb_count;
    fn_QIndexed_getText      qtabb_tabText;
    fn_QIndexed_setText      qtabb_setTabText;
    fn_QObject_getQString    qgrp_title;
    fn_QObject_setQString    qgrp_setTitle;
    fn_QObject_getQString    qedit_placeholderText;
    fn_QObject_setQString    qedit_setPlaceholderText;
    fn_QObject_setQString    qedit_setText;
    fn_QWidget_voidCall      qdlg_reject;
} g_qt;

/* Original IAT function pointers */
static fn_QApplication_ctor       g_orig_QApplication_ctor       = NULL;
static fn_QApplication_exec       g_orig_QApplication_exec       = NULL;
static fn_QDialog_exec            g_orig_QDialog_exec            = NULL;
static fn_QDialog_open            g_orig_QDialog_open            = NULL;
static fn_QDialog_showEvent       g_orig_QDialog_showEvent       = NULL;
static fn_QMenu_exec              g_orig_QMenu_exec              = NULL;
static fn_QMenu_popup             g_orig_QMenu_popup             = NULL;
static fn_QPainter_drawText_Rect  g_orig_QPainter_drawText_Rect  = NULL;
static fn_QPainter_drawText_RectF g_orig_QPainter_drawText_RectF = NULL;
static fn_GetCommandLineW         g_orig_GetCommandLineW         = NULL;

/* =========================================================================
 * Plugin Runtime State
 * ========================================================================= */

static HMODULE   g_exeModule          = NULL;
static bool      g_initialized        = false;
static bool      g_dictLoaded         = false;
static L10nMode  g_initialMode        = L10N_MODE_BILINGUAL;
static size_t    g_translatedCount    = 0;
static UINT_PTR  g_pollTimerId        = 0;
static UINT_PTR  g_evidenceTimerId    = 0;

static wchar_t   g_exeDirW[MAX_PATH * 2];
static wchar_t   g_dictPathW[MAX_PATH * 2];
static wchar_t   g_settingsPathW[MAX_PATH * 2];
static wchar_t   g_fallbackSettingsDirW[MAX_PATH * 2];
static wchar_t   g_fallbackSettingsPathW[MAX_PATH * 2];

static bool      g_hasEvidenceDir     = false;
static wchar_t   g_evidenceDirW[MAX_PATH * 2];
static wchar_t   g_cleanCmdLineW[8192];

/* Pointers to key menus & injected language menu items */
static void*     g_mainWindow         = NULL;
static void*     g_helpMenu           = NULL;
static void*     g_layerMenu          = NULL;
static void*     g_filtersMenu        = NULL;
static void*     g_langMenu           = NULL;
static void*     g_langMenuAction     = NULL;
static void*     g_actBilingual       = NULL;
static void*     g_actZhOnly          = NULL;
static void*     g_actEnOnly          = NULL;

/* UTF-8 UI constants for injected Language menu */
#define STR_LANG_MENU_TITLE   "\xE7\x95\x8C\xE9\x9D\xA2\xE8\xAF\xAD\xE8\xA8\x80 (Language)"
#define STR_MODE_BILINGUAL    "\xE4\xB8\xAD\xE8\x8B\xB1\xE5\x8F\x8C\xE8\xAF\xAD\xE5\xAF\xB9\xE7\x85\xA7"
#define STR_MODE_ZH_ONLY      "\xE7\xBA\xAF\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87"
#define STR_MODE_EN_ONLY      "\xE5\x8E\x9F\xE7\x89\x88\xE8\x8B\xB1\xE6\x96\x87 (English)"

/* =========================================================================
 * Command-Line Sanitizer for `--l10n-evidence <dir>`
 * ========================================================================= */

static bool is_wspace_ch(wchar_t c) {
    return c == L' ' || c == L'\t';
}

static void unquote_copy_w(const wchar_t* start, size_t len, wchar_t* out, size_t outCap) {
    if (outCap == 0) return;
    size_t pos = 0;
    for (size_t i = 0; i < len && pos + 1 < outCap; i++) {
        if (start[i] == L'"') continue;
        out[pos++] = start[i];
    }
    out[pos] = L'\0';
}

static const wchar_t* next_cmd_token_w(const wchar_t* p, const wchar_t** outTokStart, size_t* outTokLen) {
    while (*p && is_wspace_ch(*p)) p++;
    if (*p == L'\0') {
        *outTokStart = p;
        *outTokLen = 0;
        return p;
    }
    const wchar_t* start = p;
    bool inQuotes = false;
    while (*p) {
        if (*p == L'"') {
            inQuotes = !inQuotes;
            p++;
            continue;
        }
        if (!inQuotes && is_wspace_ch(*p)) {
            break;
        }
        p++;
    }
    *outTokStart = start;
    *outTokLen = (size_t)(p - start);
    return p;
}

static void parse_and_strip_evidence_cmdline(void) {
    const wchar_t* raw = GetCommandLineW();
    if (!raw || raw[0] == L'\0') return;

    const wchar_t* flagEq = L"--l10n-evidence=";
    const size_t flagEqLen = 16;
    const wchar_t* flagExact = L"--l10n-evidence";

    size_t cleanPos = 0;
    g_cleanCmdLineW[0] = L'\0';

    const wchar_t* cur = raw;
    bool first = true;
    while (*cur) {
        const wchar_t* tokStart = NULL;
        size_t tokLen = 0;
        const wchar_t* after = next_cmd_token_w(cur, &tokStart, &tokLen);
        if (tokLen == 0) break;

        wchar_t unquoted[MAX_PATH * 2];
        unquote_copy_w(tokStart, tokLen, unquoted, sizeof(unquoted) / sizeof(unquoted[0]));

        if (!first && wcscmp(unquoted, flagExact) == 0) {
            const wchar_t* valStart = NULL;
            size_t valLen = 0;
            after = next_cmd_token_w(after, &valStart, &valLen);
            if (valLen > 0) {
                unquote_copy_w(valStart, valLen, g_evidenceDirW, sizeof(g_evidenceDirW) / sizeof(g_evidenceDirW[0]));
                if (g_evidenceDirW[0] != L'\0') {
                    g_hasEvidenceDir = true;
                }
            }
            cur = after;
            continue;
        }

        if (!first && wcsncmp(unquoted, flagEq, flagEqLen) == 0) {
            wcsncpy(g_evidenceDirW, unquoted + flagEqLen, (sizeof(g_evidenceDirW) / sizeof(g_evidenceDirW[0])) - 1);
            g_evidenceDirW[(sizeof(g_evidenceDirW) / sizeof(g_evidenceDirW[0])) - 1] = L'\0';
            if (g_evidenceDirW[0] != L'\0') {
                g_hasEvidenceDir = true;
            }
            cur = after;
            continue;
        }

        if (cleanPos > 0 && cleanPos + 1 < (sizeof(g_cleanCmdLineW) / sizeof(g_cleanCmdLineW[0]))) {
            g_cleanCmdLineW[cleanPos++] = L' ';
        }
        for (size_t i = 0; i < tokLen && cleanPos + 1 < (sizeof(g_cleanCmdLineW) / sizeof(g_cleanCmdLineW[0])); i++) {
            g_cleanCmdLineW[cleanPos++] = tokStart[i];
        }
        g_cleanCmdLineW[cleanPos] = L'\0';
        first = false;
        cur = after;
    }
}

static LPWSTR WINAPI Hook_GetCommandLineW(void) {
    if (g_hasEvidenceDir && g_cleanCmdLineW[0] != L'\0') {
        return g_cleanCmdLineW;
    }
    return g_orig_GetCommandLineW ? g_orig_GetCommandLineW() : GetCommandLineW();
}

static void patch_cmdline_on_module(HMODULE mod) {
    if (!mod || !g_hasEvidenceDir) return;
    void* orig = NULL;
    if (iat_patch_module(mod, "KERNEL32.dll", "GetCommandLineW", (void*)(uintptr_t)Hook_GetCommandLineW, &orig)) {
        if (!g_orig_GetCommandLineW) g_orig_GetCommandLineW = (fn_GetCommandLineW)orig;
    }
    if (iat_patch_module(mod, "api-ms-win-core-processenvironment-l1-1-0.dll", "GetCommandLineW", (void*)(uintptr_t)Hook_GetCommandLineW, &orig)) {
        if (!g_orig_GetCommandLineW) g_orig_GetCommandLineW = (fn_GetCommandLineW)orig;
    }
}

/* =========================================================================
 * Symbol Resolution & QString / QList Helpers
 * ========================================================================= */

static void* get_sym(HMODULE mod, const char* sym) {
    return mod ? (void*)(uintptr_t)GetProcAddress(mod, sym) : NULL;
}

#define LOAD_SYM(dst, mod, name) \
    do { \
        void* _p = get_sym((mod), (name)); \
        if (!_p) return false; \
        memcpy(&(dst), &_p, sizeof(dst)); \
    } while (0)

#define LOAD_OPT_SYM(dst, mod, name) \
    do { \
        void* _p = get_sym((mod), (name)); \
        if (_p) memcpy(&(dst), &_p, sizeof(dst)); \
    } while (0)

static bool resolve_qt_symbols(void) {
    if (g_qt.ready) return true;

    HMODULE hCore    = GetModuleHandleW(L"Qt6Core.dll");
    HMODULE hGui     = GetModuleHandleW(L"Qt6Gui.dll");
    HMODULE hWidgets = GetModuleHandleW(L"Qt6Widgets.dll");
    if (!hCore || !hGui || !hWidgets) {
        return false;
    }

    /* Qt6Core.dll */
    LOAD_SYM(g_qt.qstr_fromUtf8,       hCore, "?fromUtf8@QString@@SA?AV1@PEBD_J@Z");
    LOAD_SYM(g_qt.qstr_toUtf8,         hCore, "?toUtf8@QString@@QEGBA?AVQByteArray@@XZ");
    LOAD_SYM(g_qt.qstr_dtor,           hCore, "??1QString@@QEAA@XZ");
    LOAD_SYM(g_qt.qba_constData,       hCore, "?constData@QByteArray@@QEBAPEBDXZ");
    LOAD_SYM(g_qt.qba_size,            hCore, "?size@QByteArray@@QEBA_JXZ");
    LOAD_SYM(g_qt.qba_dtor,            hCore, "??1QByteArray@@QEAA@XZ");
    LOAD_SYM(g_qt.qarray_deallocate,   hCore, "?deallocate@QArrayData@@SAXPEAU1@_J1@Z");
    LOAD_SYM(g_qt.qobj_inherits,       hCore, "?inherits@QObject@@QEBA_NPEBD@Z");
    LOAD_SYM(g_qt.qobj_children,       hCore, "?children@QObject@@QEBAAEBV?$QList@PEAVQObject@@@@XZ");
    LOAD_SYM(g_qt.qobj_parent,         hCore, "?parent@QObject@@QEBAPEAV1@XZ");
    LOAD_SYM(g_qt.qobj_blockSignals,   hCore, "?blockSignals@QObject@@QEAA_N_N@Z");
    LOAD_SYM(g_qt.qobj_objectName,     hCore, "?objectName@QObject@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qobj_setObjectName,  hCore, "?setObjectName@QObject@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qobj_property,       hCore, "?property@QObject@@QEBA?AVQVariant@@PEBD@Z");
    LOAD_SYM(g_qt.qvar_dtor,           hCore, "??1QVariant@@QEAA@XZ");
    LOAD_SYM(g_qt.qvar_toBool,         hCore, "?toBool@QVariant@@QEBA_NXZ");
    LOAD_SYM(g_qt.qcore_exit,          hCore, "?exit@QCoreApplication@@SAXH@Z");
    LOAD_SYM(g_qt.qcore_processEvents, hCore, "?processEvents@QCoreApplication@@SAXV?$QFlags@W4ProcessEventsFlag@QEventLoop@@@@@Z");

    /* Qt6Gui.dll */
    LOAD_SYM(g_qt.qact_text,           hGui, "?text@QAction@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qact_setText,        hGui, "?setText@QAction@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qact_toolTip,        hGui, "?toolTip@QAction@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qact_setToolTip,     hGui, "?setToolTip@QAction@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qact_menuObject,     hGui, "?menuObject@QAction@@AEBAPEAVQObject@@XZ");
    LOAD_SYM(g_qt.qact_isSeparator,    hGui, "?isSeparator@QAction@@QEBA_NXZ");
    LOAD_SYM(g_qt.qact_setCheckable,   hGui, "?setCheckable@QAction@@QEAAX_N@Z");
    LOAD_SYM(g_qt.qact_isChecked,      hGui, "?isChecked@QAction@@QEBA_NXZ");
    LOAD_SYM(g_qt.qact_setChecked,     hGui, "?setChecked@QAction@@QEAAX_N@Z");
    LOAD_OPT_SYM(g_qt.qact_trigger,    hGui, "?trigger@QAction@@QEAAXXZ");
    LOAD_SYM(g_qt.qpix_isNull,         hGui, "?isNull@QPixmap@@QEBA_NXZ");
    LOAD_SYM(g_qt.qpix_save,           hGui, "?save@QPixmap@@QEBA_NAEBVQString@@PEBDH@Z");
    LOAD_SYM(g_qt.qpix_dtor,           hGui, "??1QPixmap@@UEAA@XZ");

    /* Qt6Widgets.dll */
    LOAD_SYM(g_qt.qapp_topLevelWidgets,    hWidgets, "?topLevelWidgets@QApplication@@SA?AV?$QList@PEAVQWidget@@@@XZ");
    LOAD_SYM(g_qt.qwid_actions,            hWidgets, "?actions@QWidget@@QEBA?AV?$QList@PEAVQAction@@@@XZ");
    LOAD_SYM(g_qt.qwid_windowTitle,        hWidgets, "?windowTitle@QWidget@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qwid_setWindowTitle,     hWidgets, "?setWindowTitle@QWidget@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qwid_toolTip,            hWidgets, "?toolTip@QWidget@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qwid_setToolTip,         hWidgets, "?setToolTip@QWidget@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qwid_width,              hWidgets, "?width@QWidget@@QEBAHXZ");
    LOAD_SYM(g_qt.qwid_height,             hWidgets, "?height@QWidget@@QEBAHXZ");
    LOAD_OPT_SYM(g_qt.qwid_minimumWidth,   hWidgets, "?minimumWidth@QWidget@@QEBAHXZ");
    LOAD_OPT_SYM(g_qt.qwid_setMinimumWidth,hWidgets, "?setMinimumWidth@QWidget@@QEAAXH@Z");
    LOAD_SYM(g_qt.qwid_isVisible,          hWidgets, "?isVisible@QWidget@@QEBA_NXZ");
    LOAD_SYM(g_qt.qwid_hide,               hWidgets, "?hide@QWidget@@QEAAXXZ");
    LOAD_OPT_SYM(g_qt.qwid_close,          hWidgets, "?close@QWidget@@QEAA_NXZ");
    LOAD_SYM(g_qt.qwid_update,             hWidgets, "?update@QWidget@@QEAAXXZ");
    LOAD_OPT_SYM(g_qt.qwid_adjustSize,     hWidgets, "?adjustSize@QWidget@@QEAAXXZ");
    LOAD_OPT_SYM(g_qt.qwid_updateGeometry, hWidgets, "?updateGeometry@QWidget@@QEAAXXZ");
    LOAD_OPT_SYM(g_qt.qwid_setStyleSheet,  hWidgets, "?setStyleSheet@QWidget@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qwid_addAction,          hWidgets, "?addAction@QWidget@@QEAAPEAVQAction@@AEBVQString@@@Z");
    LOAD_OPT_SYM(g_qt.qwid_removeAction,   hWidgets, "?removeAction@QWidget@@QEAAXPEAVQAction@@@Z");
    LOAD_SYM(g_qt.qwid_grab,               hWidgets, "?grab@QWidget@@QEAA?AVQPixmap@@AEBVQRect@@@Z");
    LOAD_SYM(g_qt.qmw_menuBar,             hWidgets, "?menuBar@QMainWindow@@QEBAPEAVQMenuBar@@XZ");
    LOAD_SYM(g_qt.qmenu_title,             hWidgets, "?title@QMenu@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qmenu_setTitle,          hWidgets, "?setTitle@QMenu@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qmenu_addMenu,           hWidgets, "?addMenu@QMenu@@QEAAPEAV1@AEBVQString@@@Z");
    LOAD_SYM(g_qt.qmenu_addSeparator,      hWidgets, "?addSeparator@QMenu@@QEAAPEAVQAction@@XZ");
    LOAD_SYM(g_qt.qmenu_menuAction,        hWidgets, "?menuAction@QMenu@@QEBAPEAVQAction@@XZ");
    LOAD_SYM(g_qt.qmenu_popup,             hWidgets, "?popup@QMenu@@QEAAXAEBVQPoint@@PEAVQAction@@@Z");
    LOAD_SYM(g_qt.qlabel_text,             hWidgets, "?text@QLabel@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qlabel_setText,          hWidgets, "?setText@QLabel@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qbtn_text,               hWidgets, "?text@QAbstractButton@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qbtn_setText,            hWidgets, "?setText@QAbstractButton@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qtbtn_menu,              hWidgets, "?menu@QToolButton@@QEBAPEAVQMenu@@XZ");
    LOAD_OPT_SYM(g_qt.qtbtn_defaultAction, hWidgets, "?defaultAction@QToolButton@@QEBAPEAVQAction@@XZ");
    LOAD_SYM(g_qt.qpbtn_menu,              hWidgets, "?menu@QPushButton@@QEBAPEAVQMenu@@XZ");
    LOAD_SYM(g_qt.qcombo_count,            hWidgets, "?count@QComboBox@@QEBAHXZ");
    LOAD_SYM(g_qt.qcombo_itemText,         hWidgets, "?itemText@QComboBox@@QEBA?AVQString@@H@Z");
    LOAD_SYM(g_qt.qcombo_setItemText,      hWidgets, "?setItemText@QComboBox@@QEAAXHAEBVQString@@@Z");
    LOAD_SYM(g_qt.qcombo_lineEdit,         hWidgets, "?lineEdit@QComboBox@@QEBAPEAVQLineEdit@@XZ");
    LOAD_OPT_SYM(g_qt.qcombo_setSizeAdjustPolicy, hWidgets, "?setSizeAdjustPolicy@QComboBox@@QEAAXW4SizeAdjustPolicy@1@@Z");
    LOAD_SYM(g_qt.qtabw_count,             hWidgets, "?count@QTabWidget@@QEBAHXZ");
    LOAD_SYM(g_qt.qtabw_tabText,           hWidgets, "?tabText@QTabWidget@@QEBA?AVQString@@H@Z");
    LOAD_SYM(g_qt.qtabw_setTabText,        hWidgets, "?setTabText@QTabWidget@@QEAAXHAEBVQString@@@Z");
    LOAD_SYM(g_qt.qtabb_count,             hWidgets, "?count@QTabBar@@QEBAHXZ");
    LOAD_SYM(g_qt.qtabb_tabText,           hWidgets, "?tabText@QTabBar@@QEBA?AVQString@@H@Z");
    LOAD_SYM(g_qt.qtabb_setTabText,        hWidgets, "?setTabText@QTabBar@@QEAAXHAEBVQString@@@Z");
    LOAD_SYM(g_qt.qgrp_title,              hWidgets, "?title@QGroupBox@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qgrp_setTitle,           hWidgets, "?setTitle@QGroupBox@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qedit_placeholderText,   hWidgets, "?placeholderText@QLineEdit@@QEBA?AVQString@@XZ");
    LOAD_SYM(g_qt.qedit_setPlaceholderText,hWidgets, "?setPlaceholderText@QLineEdit@@QEAAXAEBVQString@@@Z");
    LOAD_OPT_SYM(g_qt.qedit_setText,       hWidgets, "?setText@QLineEdit@@QEAAXAEBVQString@@@Z");
    LOAD_SYM(g_qt.qdlg_reject,             hWidgets, "?reject@QDialog@@UEAAXXZ");

    g_qt.ready = true;
    return true;
}

static void raw_qlist_ptr_free(RawQList* list) {
    if (!list || !list->d) return;
    if (InterlockedDecrement((volatile LONG*)list->d) == 0) {
        g_qt.qarray_deallocate(list->d, (int64_t)sizeof(void*), (int64_t)_Alignof(void*));
    }
    list->d = NULL;
    list->ptr = NULL;
    list->size = 0;
}

static void qstring_make_utf8(RawQString* out, const char* utf8) {
    memset(out, 0, sizeof(*out));
    const char* s = utf8 ? utf8 : "";
    g_qt.qstr_fromUtf8(out, s, (int64_t)strlen(s));
}

static bool qstring_extract_utf8(const RawQString* qstr, char* outBuf, size_t outCap) {
    if (!outBuf || outCap == 0) return false;
    outBuf[0] = '\0';
    if (!qstr || qstr->size <= 0) return false;

    RawQByteArray ba = { NULL, NULL, 0 };
    g_qt.qstr_toUtf8(qstr, &ba);
    const char* data = g_qt.qba_constData(&ba);
    int64_t sz = g_qt.qba_size(&ba);
    bool ok = false;
    if (data && sz > 0) {
        size_t copyLen = (size_t)sz < (outCap - 1) ? (size_t)sz : (outCap - 1);
        memcpy(outBuf, data, copyLen);
        outBuf[copyLen] = '\0';
        ok = true;
    }
    g_qt.qba_dtor(&ba);
    return ok;
}

static bool qobj_get_str(const void* obj, fn_QObject_getQString getter, char* outBuf, size_t outCap) {
    RawQString qs = { NULL, NULL, 0 };
    getter(obj, &qs);
    bool nonEmpty = qstring_extract_utf8(&qs, outBuf, outCap);
    g_qt.qstr_dtor(&qs);
    return nonEmpty;
}

static void qobj_set_str(void* obj, fn_QObject_setQString setter, const char* utf8) {
    RawQString qs = { NULL, NULL, 0 };
    qstring_make_utf8(&qs, utf8);
    setter(obj, &qs);
    g_qt.qstr_dtor(&qs);
}

static bool qobj_get_indexed_str(const void* obj, fn_QIndexed_getText getter, int idx, char* outBuf, size_t outCap) {
    RawQString qs = { NULL, NULL, 0 };
    getter(obj, &qs, idx);
    bool nonEmpty = qstring_extract_utf8(&qs, outBuf, outCap);
    g_qt.qstr_dtor(&qs);
    return nonEmpty;
}

static void qobj_set_indexed_str(void* obj, fn_QIndexed_setText setter, int idx, const char* utf8) {
    RawQString qs = { NULL, NULL, 0 };
    qstring_make_utf8(&qs, utf8);
    setter(obj, idx, &qs);
    g_qt.qstr_dtor(&qs);
}

static bool qobj_has_bool_prop(const void* obj, const char* propName) {
    RawQVariant var;
    memset(&var, 0, sizeof(var));
    g_qt.qobj_property(obj, &var, propName);
    bool val = g_qt.qvar_toBool(&var);
    g_qt.qvar_dtor(&var);
    return val;
}

static bool qobj_has_ancestor_class(const void* obj, const char* className) {
    const void* cur = g_qt.qobj_parent(obj);
    int depth = 0;
    while (cur && depth < 16) {
        if (g_qt.qobj_inherits(cur, className)) {
            return true;
        }
        cur = g_qt.qobj_parent(cur);
        depth++;
    }
    return false;
}

static bool qobj_has_ancestor_name(const void* obj, const char* wantedName) {
    const void* cur = g_qt.qobj_parent(obj);
    int depth = 0;
    char nameBuf[128];
    while (cur && depth < 16) {
        if (qobj_get_str(cur, g_qt.qobj_objectName, nameBuf, sizeof(nameBuf)) &&
            strcmp(nameBuf, wantedName) == 0) {
            return true;
        }
        cur = g_qt.qobj_parent(cur);
        depth++;
    }
    return false;
}

/* =========================================================================
 * Settings File Load & Save (`<exeDir>\zh_CN.settings.json` with
 * `%APPDATA%\Compositor Windows\zh_CN.settings.json` fallback per Spec §5.3)
 * ========================================================================= */

static void ensure_dir_recursive_w(const wchar_t* dirPath) {
    if (!dirPath || dirPath[0] == L'\0') return;
    wchar_t tmp[MAX_PATH * 2];
    wcsncpy(tmp, dirPath, (sizeof(tmp) / sizeof(tmp[0])) - 1);
    tmp[(sizeof(tmp) / sizeof(tmp[0])) - 1] = L'\0';

    for (size_t i = 0; tmp[i] != L'\0'; i++) {
        if (tmp[i] == L'/' || tmp[i] == L'\\') {
            if (i == 0) continue;
            if (i == 2 && tmp[1] == L':') continue;
            wchar_t saved = tmp[i];
            tmp[i] = L'\0';
            CreateDirectoryW(tmp, NULL);
            tmp[i] = saved;
        }
    }
    CreateDirectoryW(tmp, NULL);
}

static const char* mode_to_name(L10nMode mode) {
    switch (mode) {
        case L10N_MODE_ZH_ONLY: return "zh_only";
        case L10N_MODE_EN_ONLY: return "en_only";
        default:                return "bilingual";
    }
}

static bool try_read_persisted_mode_file(const wchar_t* path, L10nMode* outMode) {
    if (!path || path[0] == L'\0' || !outMode) return false;
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }
    char buf[1024];
    DWORD got = 0;
    BOOL ok = ReadFile(hFile, buf, sizeof(buf) - 1, &got, NULL);
    CloseHandle(hFile);
    if (!ok || got == 0) {
        return false;
    }
    buf[got] = '\0';
    if (strstr(buf, "\"zh_only\"") != NULL) {
        *outMode = L10N_MODE_ZH_ONLY;
    } else if (strstr(buf, "\"en_only\"") != NULL) {
        *outMode = L10N_MODE_EN_ONLY;
    } else {
        *outMode = L10N_MODE_BILINGUAL;
    }
    return true;
}

static L10nMode load_persisted_mode(const wchar_t* primaryPath, const wchar_t* fallbackPath) {
    L10nMode mode = L10N_MODE_BILINGUAL;
    if (try_read_persisted_mode_file(primaryPath, &mode)) {
        return mode;
    }
    if (try_read_persisted_mode_file(fallbackPath, &mode)) {
        return mode;
    }
    return L10N_MODE_BILINGUAL;
}

static bool try_write_persisted_mode_file(const wchar_t* path, L10nMode mode) {
    if (!path || path[0] == L'\0') return false;
    HANDLE hFile = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    char json[128];
    int len = snprintf(json, sizeof(json), "{\n  \"mode\": \"%s\"\n}\n", mode_to_name(mode));
    BOOL ok = FALSE;
    if (len > 0) {
        DWORD written = 0;
        ok = WriteFile(hFile, json, (DWORD)len, &written, NULL) && (written == (DWORD)len);
    }
    CloseHandle(hFile);
    return ok != FALSE;
}

static void save_persisted_mode(
    const wchar_t* primaryPath,
    const wchar_t* fallbackDir,
    const wchar_t* fallbackPath,
    L10nMode mode
) {
    if (try_write_persisted_mode_file(primaryPath, mode)) {
        return;
    }
    if (fallbackDir && fallbackDir[0] != L'\0') {
        ensure_dir_recursive_w(fallbackDir);
    }
    try_write_persisted_mode_file(fallbackPath, mode);
}

/* =========================================================================
 * Original-Text Cache (`ObjTextRecord` Hash Map)
 * ========================================================================= */

typedef enum {
    SLOT_WIDGET_WINDOW_TITLE  = 1,
    SLOT_WIDGET_TOOLTIP       = 2,
    SLOT_ACTION_TEXT          = 3,
    SLOT_ACTION_TOOLTIP       = 4,
    SLOT_MENU_TITLE           = 5,
    SLOT_LABEL_TEXT           = 6,
    SLOT_BUTTON_TEXT          = 7,
    SLOT_COMBO_ITEM_TEXT      = 8,
    SLOT_TABWIDGET_TAB_TEXT   = 9,
    SLOT_TABBAR_TAB_TEXT      = 10,
    SLOT_GROUPBOX_TITLE       = 11,
    SLOT_LINEEDIT_PLACEHOLDER = 12,
    SLOT_WIDGET_GEOM          = 13
} SlotKind;

typedef struct {
    const void* ptr;
    int         sub_index;
    int         slot_kind;
    char*       orig_en;
    char*       last_rendered;
    char*       last_compact_tip;
    L10nMode    last_mode;
    bool        has_last_mode;
    bool        counted;
    bool        synthesized_tip;
    int         orig_min_width;
    bool        has_orig_min_width;
} ObjTextRecord;

static ObjTextRecord* g_cacheSlots = NULL;
static size_t         g_cacheCap   = 0;
static size_t         g_cacheCount = 0;

static char* bridge_strdup(const char* s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char* p = (char*)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

static void bridge_replace_str(char** dst, const char* src) {
    char* copy = bridge_strdup(src ? src : "");
    if (!copy) return;
    free(*dst);
    *dst = copy;
}

static uint64_t hash_record_key(const void* ptr, int subIndex, int slotKind) {
    uint64_t h = 14695981039346656037ULL;
    uintptr_t v = (uintptr_t)ptr;
    for (size_t i = 0; i < sizeof(v); i++) {
        h ^= (uint64_t)((v >> (i * 8)) & 0xFFu);
        h *= 1099511628211ULL;
    }
    uint32_t s = (uint32_t)subIndex;
    for (size_t i = 0; i < 4; i++) {
        h ^= (uint64_t)((s >> (i * 8)) & 0xFFu);
        h *= 1099511628211ULL;
    }
    h ^= (uint64_t)(uint32_t)slotKind;
    h *= 1099511628211ULL;
    return h;
}

static bool cache_grow(size_t newCap) {
    ObjTextRecord* next = (ObjTextRecord*)calloc(newCap, sizeof(ObjTextRecord));
    if (!next) return false;
    size_t mask = newCap - 1;
    for (size_t i = 0; i < g_cacheCap; i++) {
        if (g_cacheSlots[i].ptr != NULL) {
            uint64_t h = hash_record_key(g_cacheSlots[i].ptr, g_cacheSlots[i].sub_index, g_cacheSlots[i].slot_kind);
            size_t idx = (size_t)(h & mask);
            while (next[idx].ptr != NULL) {
                idx = (idx + 1) & mask;
            }
            next[idx] = g_cacheSlots[i];
        }
    }
    free(g_cacheSlots);
    g_cacheSlots = next;
    g_cacheCap = newCap;
    return true;
}

static ObjTextRecord* cache_find_or_create(const void* ptr, int subIndex, int slotKind, const char* initialText) {
    if (!ptr || !initialText) return NULL;
    if (g_cacheCap == 0) {
        if (!cache_grow(4096)) return NULL;
    } else if ((g_cacheCount + 1) * 2 > g_cacheCap) {
        if (!cache_grow(g_cacheCap * 2)) return NULL;
    }

    uint64_t h = hash_record_key(ptr, subIndex, slotKind);
    size_t mask = g_cacheCap - 1;
    size_t idx = (size_t)(h & mask);
    while (g_cacheSlots[idx].ptr != NULL) {
        ObjTextRecord* r = &g_cacheSlots[idx];
        if (r->ptr == ptr && r->sub_index == subIndex && r->slot_kind == slotKind) {
            return r;
        }
        idx = (idx + 1) & mask;
    }

    char* dupOrig = bridge_strdup(initialText);
    if (!dupOrig) return NULL;

    ObjTextRecord* slot = &g_cacheSlots[idx];
    slot->ptr = ptr;
    slot->sub_index = subIndex;
    slot->slot_kind = slotKind;
    slot->orig_en = dupOrig;
    slot->last_rendered = NULL;
    slot->last_compact_tip = NULL;
    slot->last_mode = L10N_MODE_BILINGUAL;
    slot->has_last_mode = false;
    slot->counted = false;
    slot->synthesized_tip = false;
    slot->orig_min_width = 0;
    slot->has_orig_min_width = false;
    g_cacheCount++;
    return slot;
}

/* =========================================================================
 * Mnemonic Ampersand Escaping & Auto-Tooltip Stripping Helpers
 * ========================================================================= */

static bool is_alnum_ascii(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

static void escape_paren_ampersands(const char* src, char* dst, size_t dstCap) {
    if (!dst || dstCap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t outPos = 0;
    int parenDepth = 0;
    for (size_t i = 0; src[i] != '\0' && outPos + 1 < dstCap; i++) {
        char c = src[i];
        if (c == '(') {
            /* Check if this is an exact 4-char mnemonic group "(&X)" */
            if (src[i + 1] == '&' && is_alnum_ascii(src[i + 2]) && src[i + 3] == ')') {
                if (outPos + 4 < dstCap) {
                    memcpy(dst + outPos, src + i, 4);
                    outPos += 4;
                    i += 3;
                    continue;
                }
            }
            parenDepth++;
            dst[outPos++] = c;
        } else if (c == ')') {
            if (parenDepth > 0) parenDepth--;
            dst[outPos++] = c;
        } else if (c == '&' && parenDepth > 0) {
            if (src[i + 1] == '&') {
                if (outPos + 2 < dstCap) {
                    dst[outPos++] = '&';
                    dst[outPos++] = '&';
                    i++;
                }
            } else {
                if (outPos + 2 < dstCap) {
                    dst[outPos++] = '&';
                    dst[outPos++] = '&';
                }
            }
        } else {
            dst[outPos++] = c;
        }
    }
    dst[outPos] = '\0';
}

static void trim_autotip_tail_and_ws(char* buf) {
    if (!buf) return;
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == ' ' || buf[len - 1] == '\t' || buf[len - 1] == '\r' || buf[len - 1] == '\n')) {
        buf[--len] = '\0';
    }
    if (len >= 3 && memcmp(buf + len - 3, "...", 3) == 0) {
        len -= 3;
        buf[len] = '\0';
    } else if (len >= 3 && memcmp(buf + len - 3, "\xE2\x80\xA6", 3) == 0) {
        len -= 3;
        buf[len] = '\0';
    }
    while (len > 0 && (buf[len - 1] == ' ' || buf[len - 1] == '\t')) {
        buf[--len] = '\0';
    }
    size_t lead = 0;
    while (buf[lead] == ' ' || buf[lead] == '\t') {
        lead++;
    }
    if (lead > 0) {
        memmove(buf, buf + lead, len - lead + 1);
    }
}

/* Normalizes QAction::text() in the exact same way Qt's qt_strippedText() derives an
 * implicit tooltip: strips '\t...' shortcut, unescapes '&&' -> '&' while removing single '&',
 * and trims trailing ellipsis + outer whitespace. */
static void normalize_text_for_autotip_compare(const char* src, char* dst, size_t dstCap) {
    if (!dst || dstCap == 0) return;
    dst[0] = '\0';
    if (!src) return;

    const char* tab = strchr(src, '\t');
    size_t len = tab ? (size_t)(tab - src) : strlen(src);

    size_t pos = 0;
    for (size_t i = 0; i < len && pos + 1 < dstCap; i++) {
        if (src[i] == '&') {
            if (i + 1 < len && src[i + 1] == '&') {
                dst[pos++] = '&';
                i++;
            }
            continue;
        }
        dst[pos++] = src[i];
    }
    dst[pos] = '\0';
    trim_autotip_tail_and_ws(dst);
}

/* Normalizes QAction::toolTip() WITHOUT stripping '&', because Qt has ALREADY unescaped
 * '&&' -> '&' and stripped single '&' mnemonics when returning an auto-derived toolTip(). */
static void normalize_tip_for_autotip_compare(const char* src, char* dst, size_t dstCap) {
    if (!dst || dstCap == 0) return;
    dst[0] = '\0';
    if (!src) return;

    const char* tab = strchr(src, '\t');
    size_t len = tab ? (size_t)(tab - src) : strlen(src);
    size_t copyLen = len < (dstCap - 1) ? len : (dstCap - 1);
    if (copyLen > 0) {
        memcpy(dst, src, copyLen);
    }
    dst[copyLen] = '\0';
    trim_autotip_tail_and_ws(dst);
}

static bool is_our_language_object(const void* ptr) {
    return ptr != NULL && (
        ptr == g_langMenu ||
        ptr == g_langMenuAction ||
        ptr == g_actBilingual ||
        ptr == g_actZhOnly ||
        ptr == g_actEnOnly
    );
}

/* Returns true if translated/matched; writes final rendered text AND compact tooltip hint */
static bool compute_slot_translation(
    const void* ptr,
    int subIndex,
    SlotKind slotKind,
    const char* curText,
    L10nStyle forceMaxStyle,
    bool escapeMnemonics,
    bool forceReapply,
    char* outNewText,
    size_t outCap,
    char* outCompactTip,
    size_t tipCap,
    bool* outShouldSet
) {
    *outShouldSet = false;
    if (outCompactTip && tipCap > 0) {
        outCompactTip[0] = '\0';
    }
    if (!curText || curText[0] == '\0' || is_our_language_object(ptr)) {
        return false;
    }

    L10nMode curMode = l10n_get_mode();
    ObjTextRecord* rec = cache_find_or_create(ptr, subIndex, (int)slotKind, curText);
    if (!rec) return false;

    if (!forceReapply &&
        rec->has_last_mode &&
        rec->last_mode == curMode &&
        rec->last_rendered != NULL &&
        strcmp(curText, rec->last_rendered) == 0) {
        strncpy(outNewText, rec->last_rendered, outCap - 1);
        outNewText[outCap - 1] = '\0';
        if (outCompactTip && tipCap > 0 && rec->last_compact_tip) {
            strncpy(outCompactTip, rec->last_compact_tip, tipCap - 1);
            outCompactTip[tipCap - 1] = '\0';
        }
        return true;
    }

    /* Detect dynamic host updates or recycled widget pointers */
    if ((rec->last_rendered == NULL || strcmp(curText, rec->last_rendered) != 0) &&
        strcmp(curText, rec->orig_en) != 0) {
        bridge_replace_str(&rec->orig_en, curText);
    }

    char translated[1024];
    char compactTip[512];
    compactTip[0] = '\0';
    bool matched = l10n_translate(
        rec->orig_en,
        forceMaxStyle,
        translated,
        sizeof(translated),
        compactTip,
        sizeof(compactTip)
    );

    if (!matched) {
        bridge_replace_str(&rec->last_rendered, curText);
        bridge_replace_str(&rec->last_compact_tip, "");
        rec->last_mode = curMode;
        rec->has_last_mode = true;
        return false;
    }

    if (escapeMnemonics && curMode != L10N_MODE_EN_ONLY) {
        escape_paren_ampersands(translated, outNewText, outCap);
    } else {
        strncpy(outNewText, translated, outCap - 1);
        outNewText[outCap - 1] = '\0';
    }

    if (outCompactTip && tipCap > 0 && compactTip[0] != '\0') {
        strncpy(outCompactTip, compactTip, tipCap - 1);
        outCompactTip[tipCap - 1] = '\0';
    }

    bridge_replace_str(&rec->last_rendered, outNewText);
    bridge_replace_str(&rec->last_compact_tip, compactTip);
    rec->last_mode = curMode;
    rec->has_last_mode = true;

    if (!rec->counted) {
        rec->counted = true;
        g_translatedCount++;
    }

    if (strcmp(outNewText, curText) != 0) {
        *outShouldSet = true;
    }
    return true;
}

static void translate_obj_slot_with_tip(
    void* obj,
    SlotKind slotKind,
    fn_QObject_getQString getter,
    fn_QObject_setQString setter,
    L10nStyle forceMaxStyle,
    bool escapeMnemonics,
    bool forceReapply,
    char* outCompactTip,
    size_t tipCap
) {
    if (outCompactTip && tipCap > 0) {
        outCompactTip[0] = '\0';
    }
    char cur[1024];
    if (!qobj_get_str(obj, getter, cur, sizeof(cur))) {
        return;
    }
    char next[1024];
    bool shouldSet = false;
    compute_slot_translation(
        obj, 0, slotKind, cur, forceMaxStyle, escapeMnemonics, forceReapply,
        next, sizeof(next), outCompactTip, tipCap, &shouldSet
    );
    if (shouldSet) {
        qobj_set_str(obj, setter, next);
    }
}

/* Synchronizes QWidget::toolTip(), applying compactTip ("中文 — English") in BILINGUAL mode
 * when no distinct explicit tooltip exists (or when the explicit tooltip itself is compact),
 * and clearing synthesized tooltips cleanly in ZH_ONLY / EN_ONLY modes. */
static void sync_widget_tooltip(void* obj, const char* primaryCompactTip, bool forceReapply) {
    if (!obj || is_our_language_object(obj)) return;

    char curTip[1024];
    curTip[0] = '\0';
    qobj_get_str(obj, g_qt.qwid_toolTip, curTip, sizeof(curTip));

    L10nMode curMode = l10n_get_mode();
    ObjTextRecord* tipRec = cache_find_or_create(obj, 0, (int)SLOT_WIDGET_TOOLTIP, curTip);
    if (!tipRec) return;

    const char* expectedLast = tipRec->last_rendered ? tipRec->last_rendered : "";

    /* Detect dynamic host tooltip updates (e.g. refreshLayerFooterTooltips) */
    if (tipRec->has_last_mode &&
        strcmp(curTip, expectedLast) != 0 &&
        strcmp(curTip, tipRec->orig_en) != 0) {
        bridge_replace_str(&tipRec->orig_en, curTip);
        tipRec->synthesized_tip = false;
    }

    if (!forceReapply &&
        tipRec->has_last_mode &&
        tipRec->last_mode == curMode &&
        tipRec->last_rendered != NULL &&
        strcmp(curTip, tipRec->last_rendered) == 0) {
        /* If no explicit host tooltip exists, double-check if primaryCompactTip appeared */
        if (tipRec->orig_en[0] != '\0') {
            return;
        }
        const char* wantedSynth = (curMode == L10N_MODE_BILINGUAL && primaryCompactTip && primaryCompactTip[0] != '\0')
            ? primaryCompactTip
            : "";
        if (strcmp(curTip, wantedSynth) == 0) {
            return;
        }
    }

    char desiredTip[1024];
    desiredTip[0] = '\0';

    if (tipRec->orig_en[0] == '\0') {
        if (curMode == L10N_MODE_BILINGUAL && primaryCompactTip && primaryCompactTip[0] != '\0') {
            strncpy(desiredTip, primaryCompactTip, sizeof(desiredTip) - 1);
            desiredTip[sizeof(desiredTip) - 1] = '\0';
            tipRec->synthesized_tip = true;
        } else {
            desiredTip[0] = '\0';
            tipRec->synthesized_tip = false;
        }
    } else {
        char transTip[1024];
        char ownCompactTip[512];
        ownCompactTip[0] = '\0';
        bool matched = l10n_translate(
            tipRec->orig_en,
            L10N_STYLE_FULL,
            transTip,
            sizeof(transTip),
            ownCompactTip,
            sizeof(ownCompactTip)
        );
        if (!matched) {
            strncpy(desiredTip, tipRec->orig_en, sizeof(desiredTip) - 1);
            desiredTip[sizeof(desiredTip) - 1] = '\0';
        } else {
            if (!tipRec->counted) {
                tipRec->counted = true;
                g_translatedCount++;
            }
            if (curMode == L10N_MODE_BILINGUAL && ownCompactTip[0] != '\0') {
                strncpy(desiredTip, ownCompactTip, sizeof(desiredTip) - 1);
                desiredTip[sizeof(desiredTip) - 1] = '\0';
            } else {
                strncpy(desiredTip, transTip, sizeof(desiredTip) - 1);
                desiredTip[sizeof(desiredTip) - 1] = '\0';
            }
        }
        tipRec->synthesized_tip = false;
    }

    bridge_replace_str(&tipRec->last_rendered, desiredTip);
    tipRec->last_mode = curMode;
    tipRec->has_last_mode = true;

    if (strcmp(curTip, desiredTip) != 0) {
        qobj_set_str(obj, g_qt.qwid_setToolTip, desiredTip);
    }
}

/* =========================================================================
 * Per-Pass Visited Pointer Set (Prevents Duplicate Visits & Menu Cycles)
 * ========================================================================= */

#define VISITED_CAP 8192u

typedef struct {
    const void* slots[VISITED_CAP];
} VisitedSet;

static void visited_clear(VisitedSet* v) {
    memset(v->slots, 0, sizeof(v->slots));
}

static bool visited_mark(VisitedSet* v, const void* ptr) {
    if (!ptr) return false;
    uintptr_t x = (uintptr_t)ptr;
    size_t idx = (size_t)(((x >> 3) * 2654435761ULL) & (VISITED_CAP - 1));
    for (size_t step = 0; step < VISITED_CAP; step++) {
        if (v->slots[idx] == ptr) {
            return false; /* already visited */
        }
        if (v->slots[idx] == NULL) {
            v->slots[idx] = ptr;
            return true;
        }
        idx = (idx + 1) & (VISITED_CAP - 1);
    }
    return false;
}

/* =========================================================================
 * Menu Bar Ownership Detection & Canonical Action/Menu Translation
 * ========================================================================= */

static bool is_action_in_main_menubar(const void* action) {
    if (!action || !g_mainWindow) return false;
    void* menuBar = g_qt.qmw_menuBar(g_mainWindow);
    if (!menuBar) return false;

    RawQList acts = { NULL, NULL, 0 };
    g_qt.qwid_actions(menuBar, &acts);
    bool found = false;
    for (int64_t i = 0; i < acts.size; i++) {
        if (acts.ptr[i] == action) {
            found = true;
            break;
        }
    }
    raw_qlist_ptr_free(&acts);
    return found;
}

/* Canonical single-pass QAction translator:
 * Reads QAction::toolTip() BEFORE QAction::setText() so Qt's auto-derived tooltip
 * is never mistaken for an explicit host tooltip or polluted by Chinese text. */
static bool translate_action_fields(void* action, bool isCompactContext, bool forceReapply) {
    if (!action || is_our_language_object(action)) return false;
    if (g_qt.qact_isSeparator(action)) return false;

    char curText[1024];
    if (!qobj_get_str(action, g_qt.qact_text, curText, sizeof(curText))) {
        return false;
    }

    /* Preserve ProjectToolState lookup for "Pixel Grid" action when objectName is initially empty */
    char objName[128];
    if (!qobj_get_str(action, g_qt.qobj_objectName, objName, sizeof(objName)) &&
        strcmp(curText, "Pixel Grid") == 0) {
        qobj_set_str(action, g_qt.qobj_setObjectName, "pixelGrid");
    }

    /* Inspect toolTip() BEFORE mutating text() */
    char curTip[1024];
    curTip[0] = '\0';
    qobj_get_str(action, g_qt.qact_toolTip, curTip, sizeof(curTip));

    char normText[1024];
    char normTip[1024];
    normalize_text_for_autotip_compare(curText, normText, sizeof(normText));
    normalize_tip_for_autotip_compare(curTip, normTip, sizeof(normTip));
    bool tipAutoDerivedNow = (curTip[0] == '\0') || (strcmp(normTip, normText) == 0);

    const char* initOrigTip = tipAutoDerivedNow ? "" : curTip;
    ObjTextRecord* tipRec = cache_find_or_create(action, 0, (int)SLOT_ACTION_TOOLTIP, initOrigTip);
    if (tipRec) {
        if (tipAutoDerivedNow) {
            if (tipRec->orig_en && tipRec->orig_en[0] != '\0') {
                tipRec->orig_en[0] = '\0';
            }
            tipRec->synthesized_tip = false;
        } else if (tipRec->has_last_mode) {
            const char* expectedLastTip = tipRec->last_rendered ? tipRec->last_rendered : "";
            if (strcmp(curTip, expectedLastTip) != 0 && strcmp(curTip, tipRec->orig_en) != 0) {
                bridge_replace_str(&tipRec->orig_en, curTip);
                tipRec->synthesized_tip = false;
            }
        }
    }

    L10nStyle textStyle = isCompactContext ? L10N_STYLE_COMPACT : L10N_STYLE_FULL;
    char newText[1024];
    char actionCompactTip[512];
    bool shouldSetText = false;
    compute_slot_translation(
        action, 0, SLOT_ACTION_TEXT, curText, textStyle, true, forceReapply,
        newText, sizeof(newText), actionCompactTip, sizeof(actionCompactTip), &shouldSetText
    );
    if (shouldSetText) {
        qobj_set_str(action, g_qt.qact_setText, newText);
    }

    if (tipRec) {
        L10nMode curMode = l10n_get_mode();
        if (tipRec->orig_en[0] == '\0') {
            /* Action has no distinct descriptive tooltip */
            if (curMode == L10N_MODE_BILINGUAL && actionCompactTip[0] != '\0') {
                if (strcmp(curTip, actionCompactTip) != 0 || shouldSetText || forceReapply) {
                    qobj_set_str(action, g_qt.qact_setToolTip, actionCompactTip);
                }
                tipRec->synthesized_tip = true;
                bridge_replace_str(&tipRec->last_rendered, actionCompactTip);
            } else if (tipRec->synthesized_tip) {
                /* Clear explicit tooltip back to empty QString() so Qt restores auto-derived tooltip */
                qobj_set_str(action, g_qt.qact_setToolTip, "");
                tipRec->synthesized_tip = false;
                bridge_replace_str(&tipRec->last_rendered, "");
            }
            tipRec->last_mode = curMode;
            tipRec->has_last_mode = true;
        } else {
            /* Action has a distinct descriptive tooltip (e.g. "Align Left Edges", "Mac-style title bar") */
            char transTip[1024];
            char ownCompactTip[512];
            ownCompactTip[0] = '\0';
            bool matched = l10n_translate(
                tipRec->orig_en,
                L10N_STYLE_FULL,
                transTip,
                sizeof(transTip),
                ownCompactTip,
                sizeof(ownCompactTip)
            );
            const char* desiredTip = tipRec->orig_en;
            if (matched) {
                if (!tipRec->counted) {
                    tipRec->counted = true;
                    g_translatedCount++;
                }
                desiredTip = (curMode == L10N_MODE_BILINGUAL && ownCompactTip[0] != '\0')
                    ? ownCompactTip
                    : transTip;
            }
            if (strcmp(curTip, desiredTip) != 0 || forceReapply) {
                qobj_set_str(action, g_qt.qact_setToolTip, desiredTip);
            }
            tipRec->synthesized_tip = false;
            bridge_replace_str(&tipRec->last_rendered, desiredTip);
            tipRec->last_mode = curMode;
            tipRec->has_last_mode = true;
        }
    }

    return shouldSetText;
}

static void translate_menu_internal(void* menu, bool forceReapply, VisitedSet* vis);

static bool translate_action_internal(void* action, bool isCompactParentWidget, bool forceReapply, VisitedSet* vis) {
    if (!action || is_our_language_object(action)) return false;

    bool changed = false;
    bool isCompact = isCompactParentWidget || is_action_in_main_menubar(action);
    if (visited_mark(vis, action)) {
        changed = translate_action_fields(action, isCompact, forceReapply);
    }

    void* subObj = g_qt.qact_menuObject(action);
    if (subObj && g_qt.qobj_inherits(subObj, "QMenu")) {
        translate_menu_internal(subObj, forceReapply, vis);
    }
    return changed;
}

static void translate_menu_internal(void* menu, bool forceReapply, VisitedSet* vis) {
    if (!menu || is_our_language_object(menu)) return;
    if (!visited_mark(vis, menu)) return;

    bool anyActionChanged = false;

    /* Single canonical slot for QMenu title: QMenu::title() and menuAction()->text() alias
     * the same QString in Qt 6, so always route through menuAction() when present. */
    void* ownAct = g_qt.qmenu_menuAction(menu);
    bool isTopMenuBarMenu = is_action_in_main_menubar(ownAct);
    if (ownAct && !is_our_language_object(ownAct)) {
        if (visited_mark(vis, ownAct)) {
            if (translate_action_fields(ownAct, isTopMenuBarMenu, forceReapply)) {
                anyActionChanged = true;
            }
        }
    } else if (!ownAct) {
        char unusedTip[64];
        translate_obj_slot_with_tip(
            menu,
            SLOT_MENU_TITLE,
            g_qt.qmenu_title,
            g_qt.qmenu_setTitle,
            isTopMenuBarMenu ? L10N_STYLE_COMPACT : L10N_STYLE_FULL,
            true,
            forceReapply,
            unusedTip,
            sizeof(unusedTip)
        );
    }

    RawQList acts = { NULL, NULL, 0 };
    g_qt.qwid_actions(menu, &acts);
    for (int64_t i = 0; i < acts.size; i++) {
        void* act = acts.ptr[i];
        if (act) {
            if (translate_action_internal(act, false, forceReapply, vis)) {
                anyActionChanged = true;
            }
        }
    }
    raw_qlist_ptr_free(&acts);

    if ((anyActionChanged || forceReapply) && g_qt.qwid_adjustSize) {
        g_qt.qwid_adjustSize(menu);
    }
}

static bool is_string_keyed_combobox(const char* objName) {
    if (!objName || objName[0] == '\0') return false;
    return strcmp(objName, "textStyle") == 0 ||
           strcmp(objName, "cropRatioChoice") == 0 ||
           strcmp(objName, "exportJpegMode") == 0 ||
           strcmp(objName, "lensEffectMode") == 0 ||
           strcmp(objName, "lensBokehShape") == 0 ||
           strcmp(objName, "lensStarPoints") == 0;
}

static int estimate_utf8_combo_px(const char* s) {
    if (!s) return 0;
    int px = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        unsigned char b = (unsigned char)s[i];
        if (b < 0x80u) {
            px += 7;
        } else if ((b & 0xC0u) == 0xC0u) {
            /* Lead byte of multi-byte UTF-8 glyph (CJK / fullwidth punctuation) */
            px += 14;
        }
    }
    return px + 58; /* CapsuleDropdown left/right padding + chevron */
}

static void translate_widget_tree_internal(void* obj, bool forceReapply, VisitedSet* vis) {
    if (!obj || is_our_language_object(obj)) return;

    if (g_qt.qobj_inherits(obj, "QMenu")) {
        translate_menu_internal(obj, forceReapply, vis);
        return;
    }

    if (!visited_mark(vis, obj)) return;

    if (g_qt.qobj_inherits(obj, "QWidget")) {
        char objName[128];
        objName[0] = '\0';
        qobj_get_str(obj, g_qt.qobj_objectName, objName, sizeof(objName));

        char winTitleCompactTip[256];
        translate_obj_slot_with_tip(
            obj,
            SLOT_WIDGET_WINDOW_TITLE,
            g_qt.qwid_windowTitle,
            g_qt.qwid_setWindowTitle,
            L10N_STYLE_FULL,
            false,
            forceReapply,
            winTitleCompactTip,
            sizeof(winTitleCompactTip)
        );

        bool isMenuBar = g_qt.qobj_inherits(obj, "QMenuBar");
        bool isToolBar = g_qt.qobj_inherits(obj, "QToolBar");

        /* Widget's attached QActions */
        RawQList acts = { NULL, NULL, 0 };
        g_qt.qwid_actions(obj, &acts);
        for (int64_t i = 0; i < acts.size; i++) {
            void* act = acts.ptr[i];
            if (act) {
                translate_action_internal(act, isMenuBar || isToolBar, forceReapply, vis);
            }
        }
        raw_qlist_ptr_free(&acts);

        /* Never translate QSpinBox / QDoubleSpinBox numeric values */
        if (g_qt.qobj_inherits(obj, "QAbstractSpinBox")) {
            sync_widget_tooltip(obj, NULL, forceReapply);
            return;
        }

        char primaryCompactTip[512];
        primaryCompactTip[0] = '\0';
        bool skipWidgetTooltip = false;

        if (g_qt.qobj_inherits(obj, "QLabel")) {
            bool isGlassHeading = qobj_has_bool_prop(obj, "glassHeading");
            bool compact =
                strcmp(objName, "sliderLabel") == 0 ||
                qobj_has_ancestor_class(obj, "QToolBar") ||
                qobj_has_ancestor_class(obj, "QStatusBar") ||
                qobj_has_ancestor_name(obj, "transformContent") ||
                (!isGlassHeading && qobj_has_ancestor_class(obj, "QDialog"));
            translate_obj_slot_with_tip(
                obj,
                SLOT_LABEL_TEXT,
                g_qt.qlabel_text,
                g_qt.qlabel_setText,
                compact ? L10N_STYLE_COMPACT : L10N_STYLE_FULL,
                false,
                forceReapply,
                primaryCompactTip,
                sizeof(primaryCompactTip)
            );
        } else if (g_qt.qobj_inherits(obj, "QAbstractButton")) {
            void* defAct = NULL;
            if (g_qt.qobj_inherits(obj, "QToolButton") && g_qt.qtbtn_defaultAction) {
                defAct = g_qt.qtbtn_defaultAction(obj);
            }

            if (defAct != NULL) {
                /* QToolButton synced to a defaultAction gets both text and tooltip from defaultAction */
                bool btnCompact =
                    qobj_has_ancestor_class(obj, "QToolBar") ||
                    qobj_has_bool_prop(obj, "segment");
                translate_action_internal(defAct, btnCompact, forceReapply, vis);
                skipWidgetTooltip = true;
            } else if (strcmp(objName, "textFont") != 0) {
                int w = g_qt.qwid_width(obj);
                bool compact =
                    (w > 0 && w < 150) ||
                    qobj_has_bool_prop(obj, "segment") ||
                    qobj_has_ancestor_class(obj, "QToolBar") ||
                    qobj_has_ancestor_class(obj, "QDialogButtonBox");
                translate_obj_slot_with_tip(
                    obj,
                    SLOT_BUTTON_TEXT,
                    g_qt.qbtn_text,
                    g_qt.qbtn_setText,
                    compact ? L10N_STYLE_COMPACT : L10N_STYLE_FULL,
                    true,
                    forceReapply,
                    primaryCompactTip,
                    sizeof(primaryCompactTip)
                );
            }

            if (g_qt.qobj_inherits(obj, "QToolButton")) {
                void* popupMenu = g_qt.qtbtn_menu(obj);
                if (popupMenu) {
                    translate_menu_internal(popupMenu, forceReapply, vis);
                }
            } else if (g_qt.qobj_inherits(obj, "QPushButton")) {
                void* popupMenu = g_qt.qpbtn_menu(obj);
                if (popupMenu) {
                    translate_menu_internal(popupMenu, forceReapply, vis);
                }
            }
        } else if (g_qt.qobj_inherits(obj, "QComboBox")) {
            if (!is_string_keyed_combobox(objName)) {
                int count = g_qt.qcombo_count(obj);
                if (count > 0 && count < 512) {
                    bool inToolBar = qobj_has_ancestor_class(obj, "QToolBar");
                    L10nStyle itemStyle = inToolBar ? L10N_STYLE_COMPACT : L10N_STYLE_FULL;
                    bool anyComboChanged = false;
                    int maxWantedPx = 0;

                    bool prevBlocked = g_qt.qobj_blockSignals(obj, true);
                    for (int i = 0; i < count; i++) {
                        char cur[512];
                        if (!qobj_get_indexed_str(obj, g_qt.qcombo_itemText, i, cur, sizeof(cur))) {
                            continue;
                        }
                        char next[512];
                        char itemTip[256];
                        bool shouldSet = false;
                        if (compute_slot_translation(
                                obj, i, SLOT_COMBO_ITEM_TEXT, cur, itemStyle, false, forceReapply,
                                next, sizeof(next), itemTip, sizeof(itemTip), &shouldSet)) {
                            int px = estimate_utf8_combo_px(next);
                            if (px > maxWantedPx) maxWantedPx = px;
                        }
                        if (shouldSet) {
                            qobj_set_indexed_str(obj, g_qt.qcombo_setItemText, i, next);
                            anyComboChanged = true;
                        }
                    }
                    g_qt.qobj_blockSignals(obj, prevBlocked);

                    if (inToolBar && g_qt.qwid_minimumWidth && g_qt.qwid_setMinimumWidth) {
                        ObjTextRecord* geomRec = cache_find_or_create(obj, 0, (int)SLOT_WIDGET_GEOM, "");
                        if (geomRec && !geomRec->has_orig_min_width) {
                            geomRec->orig_min_width = g_qt.qwid_minimumWidth(obj);
                            geomRec->has_orig_min_width = true;
                        }
                        if (geomRec && geomRec->has_orig_min_width) {
                            int targetMinW = geomRec->orig_min_width;
                            if (l10n_get_mode() != L10N_MODE_EN_ONLY && maxWantedPx > targetMinW) {
                                targetMinW = maxWantedPx < 160 ? maxWantedPx : 160;
                            }
                            if (g_qt.qwid_minimumWidth(obj) != targetMinW) {
                                g_qt.qwid_setMinimumWidth(obj, targetMinW);
                                anyComboChanged = true;
                            }
                        }
                    }

                    if (anyComboChanged) {
                        if (g_qt.qcombo_setSizeAdjustPolicy) {
                            g_qt.qcombo_setSizeAdjustPolicy(obj, 0); /* QComboBox::AdjustToContents */
                        }
                        if (g_qt.qwid_updateGeometry) {
                            g_qt.qwid_updateGeometry(obj);
                        }
                    }
                }
            }
            void* edit = g_qt.qcombo_lineEdit(obj);
            if (edit) {
                char editTip[256];
                translate_obj_slot_with_tip(
                    edit,
                    SLOT_LINEEDIT_PLACEHOLDER,
                    g_qt.qedit_placeholderText,
                    g_qt.qedit_setPlaceholderText,
                    L10N_STYLE_COMPACT,
                    false,
                    forceReapply,
                    editTip,
                    sizeof(editTip)
                );
            }
        } else if (g_qt.qobj_inherits(obj, "QTabWidget")) {
            bool isProjTabs = qobj_has_bool_prop(obj, "compositorProjectTabs");
            L10nStyle tabStyle = isProjTabs ? L10N_STYLE_COMPACT : L10N_STYLE_FULL;
            int count = g_qt.qtabw_count(obj);
            for (int i = 0; i < count && i < 128; i++) {
                char cur[512];
                if (!qobj_get_indexed_str(obj, g_qt.qtabw_tabText, i, cur, sizeof(cur))) {
                    continue;
                }
                char next[512];
                char tabTip[256];
                bool shouldSet = false;
                compute_slot_translation(
                    obj, i, SLOT_TABWIDGET_TAB_TEXT, cur, tabStyle, true, forceReapply,
                    next, sizeof(next), tabTip, sizeof(tabTip), &shouldSet
                );
                if (shouldSet) {
                    qobj_set_indexed_str(obj, g_qt.qtabw_setTabText, i, next);
                }
            }
        } else if (g_qt.qobj_inherits(obj, "QTabBar")) {
            const void* par = g_qt.qobj_parent(obj);
            if (!par || !g_qt.qobj_inherits(par, "QTabWidget")) {
                int count = g_qt.qtabb_count(obj);
                for (int i = 0; i < count && i < 128; i++) {
                    char cur[512];
                    if (!qobj_get_indexed_str(obj, g_qt.qtabb_tabText, i, cur, sizeof(cur))) {
                        continue;
                    }
                    char next[512];
                    char tabTip[256];
                    bool shouldSet = false;
                    compute_slot_translation(
                        obj, i, SLOT_TABBAR_TAB_TEXT, cur, L10N_STYLE_COMPACT, true, forceReapply,
                        next, sizeof(next), tabTip, sizeof(tabTip), &shouldSet
                    );
                    if (shouldSet) {
                        qobj_set_indexed_str(obj, g_qt.qtabb_setTabText, i, next);
                    }
                }
            }
        } else if (g_qt.qobj_inherits(obj, "QGroupBox")) {
            translate_obj_slot_with_tip(
                obj,
                SLOT_GROUPBOX_TITLE,
                g_qt.qgrp_title,
                g_qt.qgrp_setTitle,
                L10N_STYLE_FULL,
                true,
                forceReapply,
                primaryCompactTip,
                sizeof(primaryCompactTip)
            );
        } else if (g_qt.qobj_inherits(obj, "QLineEdit")) {
            const void* par = g_qt.qobj_parent(obj);
            if (!par || !g_qt.qobj_inherits(par, "QAbstractSpinBox")) {
                translate_obj_slot_with_tip(
                    obj,
                    SLOT_LINEEDIT_PLACEHOLDER,
                    g_qt.qedit_placeholderText,
                    g_qt.qedit_setPlaceholderText,
                    L10N_STYLE_FULL,
                    false,
                    forceReapply,
                    primaryCompactTip,
                    sizeof(primaryCompactTip)
                );
            } else {
                skipWidgetTooltip = true;
            }
        }

        if (!skipWidgetTooltip) {
            sync_widget_tooltip(obj, primaryCompactTip, forceReapply);
        }
    }

    const RawQList* children = g_qt.qobj_children(obj);
    if (children && children->ptr && children->size > 0) {
        /* Copy child pointers locally before mutating sibling properties */
        int64_t n = children->size;
        if (n <= 64) {
            void* stackKids[64];
            memcpy(stackKids, children->ptr, (size_t)n * sizeof(void*));
            for (int64_t i = 0; i < n; i++) {
                translate_widget_tree_internal(stackKids[i], forceReapply, vis);
            }
        } else {
            void** heapKids = (void**)malloc((size_t)n * sizeof(void*));
            if (heapKids) {
                memcpy(heapKids, children->ptr, (size_t)n * sizeof(void*));
                for (int64_t i = 0; i < n; i++) {
                    translate_widget_tree_internal(heapKids[i], forceReapply, vis);
                }
                free(heapKids);
            }
        }
    }
}

static void translate_single_root(void* root, bool forceReapply) {
    if (!g_dictLoaded || !g_qt.ready || !root) return;
    VisitedSet* vis = (VisitedSet*)malloc(sizeof(VisitedSet));
    if (!vis) return;
    visited_clear(vis);
    translate_widget_tree_internal(root, forceReapply, vis);
    free(vis);
}

static void translate_all_top_level_widgets(bool forceReapply) {
    if (!g_dictLoaded || !g_qt.ready) return;
    VisitedSet* vis = (VisitedSet*)malloc(sizeof(VisitedSet));
    if (!vis) return;
    visited_clear(vis);

    /* Always visit QMainWindow first so menuBar ownership & toolbar action styles
     * establish canonical records deterministically regardless of topLevelWidgets() order */
    if (g_mainWindow) {
        translate_widget_tree_internal(g_mainWindow, forceReapply, vis);
        if (forceReapply) {
            g_qt.qwid_update(g_mainWindow);
        }
    }

    RawQList tops = { NULL, NULL, 0 };
    g_qt.qapp_topLevelWidgets(&tops);
    for (int64_t i = 0; i < tops.size; i++) {
        void* w = tops.ptr[i];
        if (w && w != g_mainWindow) {
            translate_widget_tree_internal(w, forceReapply, vis);
            if (forceReapply) {
                g_qt.qwid_update(w);
            }
        }
    }
    raw_qlist_ptr_free(&tops);
    free(vis);
}

/* =========================================================================
 * Language Menu Injection & Mode Switching
 * ========================================================================= */

static void sync_language_menu_checks(L10nMode mode) {
    if (!g_actBilingual || !g_actZhOnly || !g_actEnOnly) return;
    g_qt.qact_setChecked(g_actBilingual, mode == L10N_MODE_BILINGUAL);
    g_qt.qact_setChecked(g_actZhOnly,    mode == L10N_MODE_ZH_ONLY);
    g_qt.qact_setChecked(g_actEnOnly,    mode == L10N_MODE_EN_ONLY);
}

static void apply_mode_and_refresh(L10nMode newMode, bool persistToDisk) {
    l10n_set_mode(newMode);
    sync_language_menu_checks(newMode);
    if (persistToDisk) {
        save_persisted_mode(g_settingsPathW, g_fallbackSettingsDirW, g_fallbackSettingsPathW, newMode);
    }
    translate_all_top_level_widgets(true);
}

static void strip_ampersands(const char* src, char* dst, size_t dstCap) {
    size_t pos = 0;
    for (size_t i = 0; src[i] != '\0' && pos + 1 < dstCap; i++) {
        if (src[i] == '&') continue;
        dst[pos++] = src[i];
    }
    dst[pos] = '\0';
}

static void inject_language_menu(void) {
    if (!g_dictLoaded || !g_qt.ready || g_langMenu != NULL) return;

    RawQList tops = { NULL, NULL, 0 };
    g_qt.qapp_topLevelWidgets(&tops);
    for (int64_t i = 0; i < tops.size; i++) {
        void* w = tops.ptr[i];
        if (w && g_qt.qobj_inherits(w, "QMainWindow")) {
            g_mainWindow = w;
            break;
        }
    }
    raw_qlist_ptr_free(&tops);

    if (!g_mainWindow) return;
    void* menuBar = g_qt.qmw_menuBar(g_mainWindow);
    if (!menuBar) return;

    RawQList barActs = { NULL, NULL, 0 };
    g_qt.qwid_actions(menuBar, &barActs);
    for (int64_t i = 0; i < barActs.size; i++) {
        void* act = barActs.ptr[i];
        if (!act) continue;
        void* sub = g_qt.qact_menuObject(act);
        if (!sub || !g_qt.qobj_inherits(sub, "QMenu")) continue;

        char rawTitle[128];
        if (!qobj_get_str(act, g_qt.qact_text, rawTitle, sizeof(rawTitle))) {
            qobj_get_str(sub, g_qt.qmenu_title, rawTitle, sizeof(rawTitle));
        }
        char clean[128];
        strip_ampersands(rawTitle, clean, sizeof(clean));
        if (strcmp(clean, "Help") == 0) {
            g_helpMenu = sub;
        } else if (strcmp(clean, "Layer") == 0) {
            g_layerMenu = sub;
        } else if (strcmp(clean, "Filters") == 0) {
            g_filtersMenu = sub;
        }
    }
    raw_qlist_ptr_free(&barActs);

    if (!g_helpMenu) return;

    g_qt.qmenu_addSeparator(g_helpMenu);

    RawQString qsMenuTitle = { NULL, NULL, 0 };
    qstring_make_utf8(&qsMenuTitle, STR_LANG_MENU_TITLE);
    g_langMenu = g_qt.qmenu_addMenu(g_helpMenu, &qsMenuTitle);
    g_qt.qstr_dtor(&qsMenuTitle);

    if (!g_langMenu) return;
    g_langMenuAction = g_qt.qmenu_menuAction(g_langMenu);

    if (g_qt.qwid_setStyleSheet) {
        qobj_set_str(
            g_langMenu,
            g_qt.qwid_setStyleSheet,
            "QMenu { background: #27292e; color: #eff0f2; border: 1px solid #3d4149; border-radius: 10px; padding: 6px; }"
            "QMenu::item { padding: 7px 24px 7px 14px; border-radius: 8px; }"
            "QMenu::item:selected { background: #579cf5; color: white; }"
        );
    }

    RawQString qsBi = { NULL, NULL, 0 };
    RawQString qsZh = { NULL, NULL, 0 };
    RawQString qsEn = { NULL, NULL, 0 };
    qstring_make_utf8(&qsBi, STR_MODE_BILINGUAL);
    qstring_make_utf8(&qsZh, STR_MODE_ZH_ONLY);
    qstring_make_utf8(&qsEn, STR_MODE_EN_ONLY);

    g_actBilingual = g_qt.qwid_addAction(g_langMenu, &qsBi);
    g_actZhOnly    = g_qt.qwid_addAction(g_langMenu, &qsZh);
    g_actEnOnly    = g_qt.qwid_addAction(g_langMenu, &qsEn);

    g_qt.qstr_dtor(&qsBi);
    g_qt.qstr_dtor(&qsZh);
    g_qt.qstr_dtor(&qsEn);

    if (g_actBilingual) g_qt.qact_setCheckable(g_actBilingual, true);
    if (g_actZhOnly)    g_qt.qact_setCheckable(g_actZhOnly, true);
    if (g_actEnOnly)    g_qt.qact_setCheckable(g_actEnOnly, true);

    sync_language_menu_checks(l10n_get_mode());
}

static void poll_language_menu_selection(void) {
    if (!g_dictLoaded || !g_actBilingual || !g_actZhOnly || !g_actEnOnly) return;

    L10nMode cur = l10n_get_mode();
    bool biChecked = g_qt.qact_isChecked(g_actBilingual);
    bool zhChecked = g_qt.qact_isChecked(g_actZhOnly);
    bool enChecked = g_qt.qact_isChecked(g_actEnOnly);

    L10nMode next = cur;
    if (cur != L10N_MODE_BILINGUAL && biChecked) {
        next = L10N_MODE_BILINGUAL;
    } else if (cur != L10N_MODE_ZH_ONLY && zhChecked) {
        next = L10N_MODE_ZH_ONLY;
    } else if (cur != L10N_MODE_EN_ONLY && enChecked) {
        next = L10N_MODE_EN_ONLY;
    }

    if (next != cur) {
        apply_mode_and_refresh(next, true);
        return;
    }

    /* Keep active radio item checked if user clicked the already-checked mode */
    if (!biChecked && !zhChecked && !enChecked) {
        sync_language_menu_checks(cur);
    }
}

static VOID CALLBACK GuiTimerProc(HWND hwnd, UINT uMsg, UINT_PTR idEvent, DWORD dwTime) {
    (void)hwnd;
    (void)uMsg;
    (void)idEvent;
    (void)dwTime;

    static bool s_inTimer = false;
    if (s_inTimer || !g_dictLoaded || !g_qt.ready) return;
    s_inTimer = true;

    poll_language_menu_selection();
    translate_all_top_level_widgets(false);

    s_inTimer = false;
}

/* =========================================================================
 * End-to-End Evidence & Screenshot Harness (`--l10n-evidence <dir>`)
 * ========================================================================= */

static bool grab_widget_to_png(void* widget, const wchar_t* dirW, const wchar_t* fileNameW) {
    if (!widget || !g_qt.ready) return false;

    wchar_t fullW[MAX_PATH * 2];
    _snwprintf(fullW, (sizeof(fullW) / sizeof(fullW[0])) - 1, L"%ls\\%ls", dirW, fileNameW);
    fullW[(sizeof(fullW) / sizeof(fullW[0])) - 1] = L'\0';

    char fullUtf8[MAX_PATH * 4];
    int conv = WideCharToMultiByte(CP_UTF8, 0, fullW, -1, fullUtf8, (int)sizeof(fullUtf8), NULL, NULL);
    if (conv <= 0) return false;

    /* Default QRect(QPoint(0, 0), QSize(-1, -1)) grabs the entire widget */
    RawQRect grabRect = { 0, 0, -2, -2 };

    RawQPixmap pix;
    memset(&pix, 0, sizeof(pix));
    g_qt.qwid_grab(widget, &pix, &grabRect);

    bool ok = false;
    if (!g_qt.qpix_isNull(&pix)) {
        RawQString qsPath = { NULL, NULL, 0 };
        qstring_make_utf8(&qsPath, fullUtf8);
        ok = g_qt.qpix_save(&pix, &qsPath, "PNG", -1);
        g_qt.qstr_dtor(&qsPath);
    }
    g_qt.qpix_dtor(&pix);
    return ok;
}

static bool popup_and_grab_menu(void* menu, int x, int y, const wchar_t* dirW, const wchar_t* fileNameW) {
    if (!menu || !g_qt.ready) return false;
    translate_single_root(menu, false);
    if (g_qt.qwid_adjustSize) {
        g_qt.qwid_adjustSize(menu);
    }
    RawQPoint pt = { x, y };
    g_qt.qmenu_popup(menu, &pt, NULL);
    g_qt.qcore_processEvents(0);
    if (g_qt.qwid_adjustSize) {
        g_qt.qwid_adjustSize(menu);
    }
    g_qt.qcore_processEvents(0);
    bool ok = grab_widget_to_png(menu, dirW, fileNameW);
    g_qt.qwid_hide(menu);
    g_qt.qcore_processEvents(0);
    return ok;
}

static int count_non_separator_actions(void* menu) {
    if (!menu || !g_qt.ready) return 0;
    RawQList acts = { NULL, NULL, 0 };
    g_qt.qwid_actions(menu, &acts);
    int count = 0;
    for (int64_t i = 0; i < acts.size; i++) {
        void* a = acts.ptr[i];
        if (a && !g_qt.qact_isSeparator(a)) {
            count++;
        }
    }
    raw_qlist_ptr_free(&acts);
    return count;
}

static void* find_descendant_by_name(void* root, const char* wantedName, int depth) {
    if (!root || !wantedName || depth > 16) return NULL;
    char name[128];
    if (qobj_get_str(root, g_qt.qobj_objectName, name, sizeof(name)) &&
        strcmp(name, wantedName) == 0) {
        return root;
    }
    const RawQList* kids = g_qt.qobj_children(root);
    if (!kids || !kids->ptr || kids->size <= 0) return NULL;
    for (int64_t i = 0; i < kids->size; i++) {
        void* found = find_descendant_by_name(kids->ptr[i], wantedName, depth + 1);
        if (found) return found;
    }
    return NULL;
}

static void json_escape_str(const char* src, char* dst, size_t dstCap) {
    if (!dst || dstCap == 0) return;
    size_t pos = 0;
    if (src) {
        for (size_t i = 0; src[i] != '\0' && pos + 2 < dstCap; i++) {
            char c = src[i];
            if (c == '"' || c == '\\') {
                dst[pos++] = '\\';
                dst[pos++] = c;
            } else if ((unsigned char)c >= 0x20u) {
                dst[pos++] = c;
            }
        }
    }
    dst[pos] = '\0';
}

static void dismiss_visible_dialogs(void) {
    if (!g_qt.ready) return;
    RawQList tops = { NULL, NULL, 0 };
    g_qt.qapp_topLevelWidgets(&tops);
    for (int64_t i = 0; i < tops.size; i++) {
        void* w = tops.ptr[i];
        if (w && w != g_mainWindow && g_qt.qobj_inherits(w, "QDialog") && g_qt.qwid_isVisible(w)) {
            if (g_dictLoaded) {
                translate_single_root(w, false);
                g_qt.qcore_processEvents(0);
                grab_widget_to_png(w, g_evidenceDirW, L"dialog-startup.png");
            }
            g_qt.qdlg_reject(w);
        }
    }
    raw_qlist_ptr_free(&tops);
    g_qt.qcore_processEvents(0);
}

#define UTF8_CHECK_PREFIX     "\xE2\x9C\x93 "
#define UTF8_CHECK_PREFIX_LEN 4u

/* Shared QPainter::drawText translator:
 * - Strips and re-attaches leading "✓ " ("\xE2\x9C\x93 ") prefix used by CommandPalette checked items.
 * - Uses L10N_STYLE_COMPACT for all non-centered draws (CommandPalette rows, LayerRowDelegate,
 *   histogram loading overlay) and narrow rects (< 220px) so custom-painted rows whose column X
 *   coordinates were computed from English fontMetrics never collide, while preserving full
 *   bilingual empty-state centered headers when wide enough. */
static bool translate_painter_text(
    const char* raw,
    int flags,
    double rectW,
    char* outBuf,
    size_t outCap
) {
    if (!raw || raw[0] == '\0' || !outBuf || outCap == 0) return false;

    bool hasCheckPrefix = (strncmp(raw, UTF8_CHECK_PREFIX, UTF8_CHECK_PREFIX_LEN) == 0);
    const char* body = hasCheckPrefix ? (raw + UTF8_CHECK_PREFIX_LEN) : raw;
    if (body[0] == '\0') return false;

    /* Qt::AlignHCenter == 0x0004 */
    bool isHCentered = (flags & 0x0004) != 0;
    L10nStyle maxStyle = (!isHCentered || (rectW > 0.0 && rectW < 220.0))
        ? L10N_STYLE_COMPACT
        : L10N_STYLE_FULL;

    char translatedBody[1024];
    if (!l10n_translate(body, maxStyle, translatedBody, sizeof(translatedBody), NULL, 0)) {
        return false;
    }

    if (hasCheckPrefix) {
        snprintf(outBuf, outCap, "%s%s", UTF8_CHECK_PREFIX, translatedBody);
    } else {
        strncpy(outBuf, translatedBody, outCap - 1);
        outBuf[outCap - 1] = '\0';
    }
    return strcmp(outBuf, raw) != 0;
}

typedef struct {
    char flip_h_tip_bi[256];
    char flip_h_tip_zh[256];
    char flip_h_tip_en[256];
    char auto_sel_tip_bi[256];
    char auto_sel_tip_zh[256];
    char auto_sel_tip_en[256];
    char sampling_tip_bi[256];
    char sampling_tip_zh[256];
    char sampling_tip_en[256];
    char bw_tip_bi[256];
    char bw_tip_zh[256];
    char bw_tip_en[256];
    char undo_bw_tip_bi[256];
    char undo_bw_tip_zh[256];
    char undo_bw_tip_en[256];
    char cmd_new_layer_bi[256];
    char cmd_checked_grid_bi[256];
    char empty_header_bi[256];
    char mask_submenu_bi[256];
    char snap_text_bi[128];
} LiveProbeResults;

static void write_status_json(
    const wchar_t* dirW,
    bool dictLoaded,
    L10nMode initialMode,
    bool langMenuInjected,
    int layerActionCount,
    int helpActionCount,
    size_t translatedCount,
    bool biOk,
    bool zhOk,
    bool enOk,
    const LiveProbeResults* probes
) {
    wchar_t statusW[MAX_PATH * 2];
    _snwprintf(statusW, (sizeof(statusW) / sizeof(statusW[0])) - 1, L"%ls\\l10n-status.json", dirW);
    statusW[(sizeof(statusW) / sizeof(statusW[0])) - 1] = L'\0';

    HANDLE hFile = CreateFileW(statusW, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return;

    LiveProbeResults emptyProbes;
    memset(&emptyProbes, 0, sizeof(emptyProbes));
    const LiveProbeResults* p = probes ? probes : &emptyProbes;

    char eFlipBi[300], eFlipZh[300], eFlipEn[300];
    char eAutoBi[300], eAutoZh[300], eAutoEn[300];
    char eSampBi[300], eSampZh[300], eSampEn[300];
    char eBwBi[300],   eBwZh[300],   eBwEn[300];
    char eUbwBi[300],  eUbwZh[300],  eUbwEn[300];
    char eCmdNew[300], eCmdGrid[300], eEmptyHdr[300];
    char eMaskBi[300], eSnapBi[200];
    json_escape_str(p->flip_h_tip_bi,       eFlipBi,   sizeof(eFlipBi));
    json_escape_str(p->flip_h_tip_zh,       eFlipZh,   sizeof(eFlipZh));
    json_escape_str(p->flip_h_tip_en,       eFlipEn,   sizeof(eFlipEn));
    json_escape_str(p->auto_sel_tip_bi,     eAutoBi,   sizeof(eAutoBi));
    json_escape_str(p->auto_sel_tip_zh,     eAutoZh,   sizeof(eAutoZh));
    json_escape_str(p->auto_sel_tip_en,     eAutoEn,   sizeof(eAutoEn));
    json_escape_str(p->sampling_tip_bi,     eSampBi,   sizeof(eSampBi));
    json_escape_str(p->sampling_tip_zh,     eSampZh,   sizeof(eSampZh));
    json_escape_str(p->sampling_tip_en,     eSampEn,   sizeof(eSampEn));
    json_escape_str(p->bw_tip_bi,           eBwBi,     sizeof(eBwBi));
    json_escape_str(p->bw_tip_zh,           eBwZh,     sizeof(eBwZh));
    json_escape_str(p->bw_tip_en,           eBwEn,     sizeof(eBwEn));
    json_escape_str(p->undo_bw_tip_bi,      eUbwBi,    sizeof(eUbwBi));
    json_escape_str(p->undo_bw_tip_zh,      eUbwZh,    sizeof(eUbwZh));
    json_escape_str(p->undo_bw_tip_en,      eUbwEn,    sizeof(eUbwEn));
    json_escape_str(p->cmd_new_layer_bi,    eCmdNew,   sizeof(eCmdNew));
    json_escape_str(p->cmd_checked_grid_bi, eCmdGrid,  sizeof(eCmdGrid));
    json_escape_str(p->empty_header_bi,     eEmptyHdr, sizeof(eEmptyHdr));
    json_escape_str(p->mask_submenu_bi,     eMaskBi,   sizeof(eMaskBi));
    json_escape_str(p->snap_text_bi,        eSnapBi,   sizeof(eSnapBi));

    char json[6144];
    int len = snprintf(
        json,
        sizeof(json),
        "{\n"
        "  \"dict_loaded\": %s,\n"
        "  \"initial_mode\": \"%s\",\n"
        "  \"language_menu_injected\": %s,\n"
        "  \"layer_menu_action_count\": %d,\n"
        "  \"help_menu_action_count\": %d,\n"
        "  \"translated_count\": %zu,\n"
        "  \"bilingual_ok\": %s,\n"
        "  \"zh_only_ok\": %s,\n"
        "  \"en_only_ok\": %s,\n"
        "  \"flip_h_tip_bilingual\": \"%s\",\n"
        "  \"flip_h_tip_zh_only\": \"%s\",\n"
        "  \"flip_h_tip_en_only\": \"%s\",\n"
        "  \"auto_select_tip_bilingual\": \"%s\",\n"
        "  \"auto_select_tip_zh_only\": \"%s\",\n"
        "  \"auto_select_tip_en_only\": \"%s\",\n"
        "  \"sampling_tip_bilingual\": \"%s\",\n"
        "  \"sampling_tip_zh_only\": \"%s\",\n"
        "  \"sampling_tip_en_only\": \"%s\",\n"
        "  \"bw_tip_bilingual\": \"%s\",\n"
        "  \"bw_tip_zh_only\": \"%s\",\n"
        "  \"bw_tip_en_only\": \"%s\",\n"
        "  \"undo_bw_tip_bilingual\": \"%s\",\n"
        "  \"undo_bw_tip_zh_only\": \"%s\",\n"
        "  \"undo_bw_tip_en_only\": \"%s\",\n"
        "  \"cmd_new_layer_bilingual\": \"%s\",\n"
        "  \"cmd_checked_grid_bilingual\": \"%s\",\n"
        "  \"empty_header_bilingual\": \"%s\",\n"
        "  \"mask_submenu_bilingual\": \"%s\",\n"
        "  \"snap_text_bilingual\": \"%s\"\n"
        "}\n",
        dictLoaded ? "true" : "false",
        mode_to_name(initialMode),
        langMenuInjected ? "true" : "false",
        layerActionCount,
        helpActionCount,
        translatedCount,
        biOk ? "true" : "false",
        zhOk ? "true" : "false",
        enOk ? "true" : "false",
        eFlipBi, eFlipZh, eFlipEn,
        eAutoBi, eAutoZh, eAutoEn,
        eSampBi, eSampZh, eSampEn,
        eBwBi, eBwZh, eBwEn,
        eUbwBi, eUbwZh, eUbwEn,
        eCmdNew, eCmdGrid, eEmptyHdr,
        eMaskBi, eSnapBi
    );
    if (len > 0) {
        DWORD written = 0;
        WriteFile(hFile, json, (DWORD)len, &written, NULL);
    }
    CloseHandle(hFile);
}

static void* find_help_command_palette_action(void) {
    if (!g_helpMenu || !g_qt.ready) return NULL;
    RawQList acts = { NULL, NULL, 0 };
    g_qt.qwid_actions(g_helpMenu, &acts);
    void* found = NULL;
    for (int64_t i = 0; i < acts.size; i++) {
        void* a = acts.ptr[i];
        if (!a || is_our_language_object(a)) continue;
        char txt[256];
        if (qobj_get_str(a, g_qt.qact_text, txt, sizeof(txt)) &&
            strstr(txt, "Command Palette") != NULL) {
            found = a;
            break;
        }
    }
    raw_qlist_ptr_free(&acts);
    return found;
}

static VOID CALLBACK EvidenceTimerProc(HWND hwnd, UINT uMsg, UINT_PTR idEvent, DWORD dwTime) {
    (void)hwnd;
    (void)uMsg;
    (void)dwTime;

    if (g_evidenceTimerId != 0) {
        KillTimer(NULL, g_evidenceTimerId);
        g_evidenceTimerId = 0;
    } else if (idEvent != 0) {
        KillTimer(NULL, idEvent);
    }

    ensure_dir_recursive_w(g_evidenceDirW);

    if (!g_qt.ready) {
        write_status_json(g_evidenceDirW, false, g_initialMode, false, 0, 0, 0, false, false, false, NULL);
        ExitProcess(1);
    }

    dismiss_visible_dialogs();

    if (!g_dictLoaded) {
        write_status_json(g_evidenceDirW, false, g_initialMode, false, 0, 0, g_translatedCount, false, false, false, NULL);
        g_qt.qcore_exit(0);
        return;
    }

    /* Optional persistence-fallback test hook used by test_live_ui.ps1 */
    wchar_t persistEnvW[64];
    DWORD persistEnvLen = GetEnvironmentVariableW(L"COMP_L10N_TEST_PERSIST_MODE", persistEnvW, (DWORD)(sizeof(persistEnvW) / sizeof(persistEnvW[0])));
    if (persistEnvLen > 0 && persistEnvLen < (DWORD)(sizeof(persistEnvW) / sizeof(persistEnvW[0]))) {
        L10nMode targetPersist = L10N_MODE_BILINGUAL;
        if (wcscmp(persistEnvW, L"zh_only") == 0) {
            targetPersist = L10N_MODE_ZH_ONLY;
        } else if (wcscmp(persistEnvW, L"en_only") == 0) {
            targetPersist = L10N_MODE_EN_ONLY;
        }
        apply_mode_and_refresh(targetPersist, true);
    }

    int layerCount = count_non_separator_actions(g_layerMenu);
    int helpCount  = count_non_separator_actions(g_helpMenu);

    void* actFlipH    = find_descendant_by_name(g_mainWindow, "transformFlipH", 0);
    void* chkAutoSel  = find_descendant_by_name(g_mainWindow, "transformAutoSelect", 0);
    void* lblSampling = find_descendant_by_name(g_mainWindow, "transformSamplingCaption", 0);
    void* chkSnap     = find_descendant_by_name(g_mainWindow, "transformSnapping", 0);
    void* menuMask    = find_descendant_by_name(g_mainWindow, "layerMaskMenu", 0);

    /* Create temporary QActions on g_helpMenu (full menu style) to verify:
     * (a) pointer-reuse reset when an explicit tooltip slot is recycled as auto-derived, and
     * (b) "Black && White" and single-'&' "Undo Black & White" tooltips across >= 2 scan passes
     *     in bilingual -> zh_only -> en_only without getting locked to bilingual. */
    void* actBw = NULL;
    void* actUndoBw = NULL;
    if (g_helpMenu) {
        RawQString qsInit = { NULL, NULL, 0 };
        RawQString qsUndo = { NULL, NULL, 0 };
        qstring_make_utf8(&qsInit, "Align Left");
        qstring_make_utf8(&qsUndo, "Undo Black & White");
        actBw     = g_qt.qwid_addAction(g_helpMenu, &qsInit);
        actUndoBw = g_qt.qwid_addAction(g_helpMenu, &qsUndo);
        g_qt.qstr_dtor(&qsInit);
        g_qt.qstr_dtor(&qsUndo);

        if (actBw) {
            /* Seed explicit tooltip first, scan once, then recycle same action pointer as auto-derived "Black && White" */
            qobj_set_str(actBw, g_qt.qact_setToolTip, "Align Left Edges");
            translate_single_root(g_helpMenu, false);
            qobj_set_str(actBw, g_qt.qact_setToolTip, "");
            qobj_set_str(actBw, g_qt.qact_setText, "Black && White");
        }
    }

    LiveProbeResults probes;
    memset(&probes, 0, sizeof(probes));

    /* 1. Bilingual mode: run >= 2 scan passes (forced + steady-state timer passes) & capture probes */
    apply_mode_and_refresh(L10N_MODE_BILINGUAL, false);
    translate_all_top_level_widgets(false);
    translate_all_top_level_widgets(false);
    g_qt.qcore_processEvents(0);

    if (actFlipH)    qobj_get_str(actFlipH,    g_qt.qact_toolTip, probes.flip_h_tip_bi,   sizeof(probes.flip_h_tip_bi));
    if (chkAutoSel)  qobj_get_str(chkAutoSel,  g_qt.qwid_toolTip, probes.auto_sel_tip_bi, sizeof(probes.auto_sel_tip_bi));
    if (lblSampling) qobj_get_str(lblSampling, g_qt.qwid_toolTip, probes.sampling_tip_bi, sizeof(probes.sampling_tip_bi));
    if (actBw)       qobj_get_str(actBw,       g_qt.qact_toolTip, probes.bw_tip_bi,       sizeof(probes.bw_tip_bi));
    if (actUndoBw)   qobj_get_str(actUndoBw,   g_qt.qact_toolTip, probes.undo_bw_tip_bi,  sizeof(probes.undo_bw_tip_bi));
    if (chkSnap)     qobj_get_str(chkSnap,     g_qt.qbtn_text,    probes.snap_text_bi,    sizeof(probes.snap_text_bi));
    if (menuMask)    qobj_get_str(menuMask,    g_qt.qmenu_title,  probes.mask_submenu_bi, sizeof(probes.mask_submenu_bi));

    translate_painter_text("New Layer", 0x0081, 440.0, probes.cmd_new_layer_bi, sizeof(probes.cmd_new_layer_bi));
    translate_painter_text("\xE2\x9C\x93 Pixel Grid", 0x0081, 440.0, probes.cmd_checked_grid_bi, sizeof(probes.cmd_checked_grid_bi));
    translate_painter_text("No layers yet", 0x0084, 260.0, probes.empty_header_bi, sizeof(probes.empty_header_bi));

    /* Capture live CommandPalette screenshots (unfiltered + checked "✓ 像素网格" row) before menu screenshots */
    void* actCmdPal = find_help_command_palette_action();
    if (actCmdPal && g_qt.qact_trigger) {
        void* actPixelGrid = find_descendant_by_name(g_mainWindow, "pixelGrid", 0);
        bool prevGridChecked = false;
        if (actPixelGrid) {
            prevGridChecked = g_qt.qact_isChecked(actPixelGrid);
            if (!prevGridChecked) g_qt.qact_setChecked(actPixelGrid, true);
        }
        g_qt.qact_trigger(actCmdPal);
        g_qt.qcore_processEvents(0);
        void* cmdPal = find_descendant_by_name(g_mainWindow, "commandPalette", 0);
        if (cmdPal) {
            translate_single_root(cmdPal, false);
            g_qt.qwid_update(cmdPal);
            g_qt.qcore_processEvents(0);
            grab_widget_to_png(cmdPal, g_evidenceDirW, L"command-palette-bilingual.png");

            void* cmdSearch = find_descendant_by_name(cmdPal, "commandPaletteSearch", 0);
            if (cmdSearch && g_qt.qedit_setText) {
                qobj_set_str(cmdSearch, g_qt.qedit_setText, "Pixel Grid");
                g_qt.qwid_update(cmdPal);
                g_qt.qcore_processEvents(0);
                grab_widget_to_png(cmdPal, g_evidenceDirW, L"command-palette-checked-bilingual.png");
            }

            if (g_qt.qwid_close) {
                g_qt.qwid_close(cmdPal);
            } else {
                g_qt.qwid_hide(cmdPal);
            }
            g_qt.qcore_processEvents(0);
        }
        if (actPixelGrid && !prevGridChecked) {
            g_qt.qact_setChecked(actPixelGrid, false);
        }
    }

    /* Detach temporary test actions before grabbing Help menu screenshot, then re-attach for zh/en mode checks */
    if (g_helpMenu && g_qt.qwid_removeAction) {
        if (actBw)     g_qt.qwid_removeAction(g_helpMenu, actBw);
        if (actUndoBw) g_qt.qwid_removeAction(g_helpMenu, actUndoBw);
    }

    bool biMainOk = grab_widget_to_png(g_mainWindow, g_evidenceDirW, L"main-bilingual.png");
    bool layerOk  = popup_and_grab_menu(g_layerMenu,   160, 20, g_evidenceDirW, L"menu-layer-bilingual.png");
    bool filterOk = popup_and_grab_menu(g_filtersMenu, 220, 20, g_evidenceDirW, L"menu-filters-bilingual.png");
    popup_and_grab_menu(g_helpMenu, 300, 20, g_evidenceDirW, L"menu-help-bilingual.png");
    bool langOk   = popup_and_grab_menu(g_langMenu,    340, 60, g_evidenceDirW, L"menu-help-language.png");

    /* 2. Pure Simplified Chinese mode screenshot & tooltip probes (after >= 2 scan passes) */
    apply_mode_and_refresh(L10N_MODE_ZH_ONLY, false);
    if (actBw)     translate_action_fields(actBw, false, true);
    if (actUndoBw) translate_action_fields(actUndoBw, false, true);
    translate_all_top_level_widgets(false);
    if (actBw)     translate_action_fields(actBw, false, false);
    if (actUndoBw) translate_action_fields(actUndoBw, false, false);
    g_qt.qcore_processEvents(0);

    if (actFlipH)    qobj_get_str(actFlipH,    g_qt.qact_toolTip, probes.flip_h_tip_zh,   sizeof(probes.flip_h_tip_zh));
    if (chkAutoSel)  qobj_get_str(chkAutoSel,  g_qt.qwid_toolTip, probes.auto_sel_tip_zh, sizeof(probes.auto_sel_tip_zh));
    if (lblSampling) qobj_get_str(lblSampling, g_qt.qwid_toolTip, probes.sampling_tip_zh, sizeof(probes.sampling_tip_zh));
    if (actBw)       qobj_get_str(actBw,       g_qt.qact_toolTip, probes.bw_tip_zh,       sizeof(probes.bw_tip_zh));
    if (actUndoBw)   qobj_get_str(actUndoBw,   g_qt.qact_toolTip, probes.undo_bw_tip_zh,  sizeof(probes.undo_bw_tip_zh));
    bool zhMainOk = grab_widget_to_png(g_mainWindow, g_evidenceDirW, L"main-zh_only.png");

    /* 3. Stock English mode screenshot & tooltip probes (after >= 2 scan passes) */
    apply_mode_and_refresh(L10N_MODE_EN_ONLY, false);
    if (actBw)     translate_action_fields(actBw, false, true);
    if (actUndoBw) translate_action_fields(actUndoBw, false, true);
    translate_all_top_level_widgets(false);
    if (actBw)     translate_action_fields(actBw, false, false);
    if (actUndoBw) translate_action_fields(actUndoBw, false, false);
    g_qt.qcore_processEvents(0);

    if (actFlipH)    qobj_get_str(actFlipH,    g_qt.qact_toolTip, probes.flip_h_tip_en,   sizeof(probes.flip_h_tip_en));
    if (chkAutoSel)  qobj_get_str(chkAutoSel,  g_qt.qwid_toolTip, probes.auto_sel_tip_en, sizeof(probes.auto_sel_tip_en));
    if (lblSampling) qobj_get_str(lblSampling, g_qt.qwid_toolTip, probes.sampling_tip_en, sizeof(probes.sampling_tip_en));
    if (actBw)       qobj_get_str(actBw,       g_qt.qact_toolTip, probes.bw_tip_en,       sizeof(probes.bw_tip_en));
    if (actUndoBw)   qobj_get_str(actUndoBw,   g_qt.qact_toolTip, probes.undo_bw_tip_en,  sizeof(probes.undo_bw_tip_en));
    bool enMainOk = grab_widget_to_png(g_mainWindow, g_evidenceDirW, L"main-en_only.png");

    /* Restore startup mode before exit (unless COMP_L10N_TEST_PERSIST_MODE requested persisted change) */
    if (persistEnvLen == 0) {
        apply_mode_and_refresh(g_initialMode, false);
    }
    g_qt.qcore_processEvents(0);

    write_status_json(
        g_evidenceDirW,
        g_dictLoaded,
        g_initialMode,
        g_langMenu != NULL,
        layerCount,
        helpCount,
        g_translatedCount,
        biMainOk && layerOk && filterOk && langOk,
        zhMainOk,
        enMainOk,
        &probes
    );

    g_qt.qcore_exit(0);
}

/* =========================================================================
 * Runtime Initialization & IAT Hook Callbacks
 * ========================================================================= */

static void compute_app_paths(void) {
    g_fallbackSettingsDirW[0] = L'\0';
    g_fallbackSettingsPathW[0] = L'\0';

    wchar_t appDataW[MAX_PATH * 2];
    DWORD adLen = GetEnvironmentVariableW(L"APPDATA", appDataW, (DWORD)(sizeof(appDataW) / sizeof(appDataW[0])));
    if (adLen > 0 && adLen < (DWORD)(sizeof(appDataW) / sizeof(appDataW[0]))) {
        while (adLen > 0 && (appDataW[adLen - 1] == L'\\' || appDataW[adLen - 1] == L'/')) {
            appDataW[--adLen] = L'\0';
        }
        _snwprintf(
            g_fallbackSettingsDirW,
            (sizeof(g_fallbackSettingsDirW) / sizeof(g_fallbackSettingsDirW[0])) - 1,
            L"%ls\\Compositor Windows",
            appDataW
        );
        g_fallbackSettingsDirW[(sizeof(g_fallbackSettingsDirW) / sizeof(g_fallbackSettingsDirW[0])) - 1] = L'\0';

        _snwprintf(
            g_fallbackSettingsPathW,
            (sizeof(g_fallbackSettingsPathW) / sizeof(g_fallbackSettingsPathW[0])) - 1,
            L"%ls\\zh_CN.settings.json",
            g_fallbackSettingsDirW
        );
        g_fallbackSettingsPathW[(sizeof(g_fallbackSettingsPathW) / sizeof(g_fallbackSettingsPathW[0])) - 1] = L'\0';
    }

    wchar_t exePath[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(NULL, exePath, (DWORD)(sizeof(exePath) / sizeof(exePath[0])));
    if (len == 0 || len >= (sizeof(exePath) / sizeof(exePath[0]))) {
        g_exeDirW[0] = L'\0';
        return;
    }
    wchar_t* lastSlash = wcsrchr(exePath, L'\\');
    if (!lastSlash) lastSlash = wcsrchr(exePath, L'/');
    if (lastSlash) *lastSlash = L'\0';

    wcsncpy(g_exeDirW, exePath, (sizeof(g_exeDirW) / sizeof(g_exeDirW[0])) - 1);
    g_exeDirW[(sizeof(g_exeDirW) / sizeof(g_exeDirW[0])) - 1] = L'\0';

    _snwprintf(g_dictPathW, (sizeof(g_dictPathW) / sizeof(g_dictPathW[0])) - 1, L"%ls\\zh_CN.json", g_exeDirW);
    g_dictPathW[(sizeof(g_dictPathW) / sizeof(g_dictPathW[0])) - 1] = L'\0';

    _snwprintf(g_settingsPathW, (sizeof(g_settingsPathW) / sizeof(g_settingsPathW[0])) - 1, L"%ls\\zh_CN.settings.json", g_exeDirW);
    g_settingsPathW[(sizeof(g_settingsPathW) / sizeof(g_settingsPathW[0])) - 1] = L'\0';
}

static void init_localization_once(void) {
    if (g_initialized) return;
    g_initialized = true;

    compute_app_paths();
    if (!resolve_qt_symbols()) {
        g_dictLoaded = false;
        return;
    }

    g_initialMode = load_persisted_mode(g_settingsPathW, g_fallbackSettingsPathW);
    l10n_set_mode(g_initialMode);

    if (!l10n_dict_load_file(g_dictPathW)) {
        /* Graceful fallback: leave Compositor running in stock English */
        g_dictLoaded = false;
        return;
    }

    g_dictLoaded = true;
    inject_language_menu();
    translate_all_top_level_widgets(false);
    g_pollTimerId = SetTimer(NULL, 0, 200, GuiTimerProc);
}

static void* Hook_QApplication_ctor(void* thisPtr, int* argc, char** argv, int internalVer) {
    if (g_hasEvidenceDir) {
        HMODULE hCore = GetModuleHandleW(L"Qt6Core.dll");
        patch_cmdline_on_module(hCore);

        if (argc && argv && *argc > 1) {
            int writeIdx = 1;
            for (int i = 1; i < *argc; i++) {
                if (argv[i] && strcmp(argv[i], "--l10n-evidence") == 0) {
                    i++; /* skip directory argument too */
                    continue;
                }
                if (argv[i] && strncmp(argv[i], "--l10n-evidence=", 16) == 0) {
                    continue;
                }
                argv[writeIdx++] = argv[i];
            }
            argv[writeIdx] = NULL;
            *argc = writeIdx;
        }
    }
    return g_orig_QApplication_ctor(thisPtr, argc, argv, internalVer);
}

static int Hook_QApplication_exec(void) {
    init_localization_once();
    if (g_hasEvidenceDir) {
        g_evidenceTimerId = SetTimer(NULL, 0, 600, EvidenceTimerProc);
    }
    return g_orig_QApplication_exec();
}

static int Hook_QDialog_exec(void* thisPtr) {
    if (g_dictLoaded && g_qt.ready && thisPtr) {
        translate_single_root(thisPtr, false);
    }
    return g_orig_QDialog_exec(thisPtr);
}

static void Hook_QDialog_open(void* thisPtr) {
    if (g_dictLoaded && g_qt.ready && thisPtr) {
        translate_single_root(thisPtr, false);
    }
    g_orig_QDialog_open(thisPtr);
}

static void Hook_QDialog_showEvent(void* thisPtr, void* showEvent) {
    if (g_dictLoaded && g_qt.ready && thisPtr) {
        translate_single_root(thisPtr, false);
    }
    g_orig_QDialog_showEvent(thisPtr, showEvent);
}

static void* Hook_QMenu_exec(void* thisPtr, const void* pos, void* atAction) {
    if (g_dictLoaded && g_qt.ready && thisPtr) {
        translate_single_root(thisPtr, false);
    }
    return g_orig_QMenu_exec(thisPtr, pos, atAction);
}

static void Hook_QMenu_popup(void* thisPtr, const RawQPoint* pos, void* atAction) {
    if (g_dictLoaded && g_qt.ready && thisPtr) {
        translate_single_root(thisPtr, false);
    }
    g_orig_QMenu_popup(thisPtr, pos, atAction);
}

static void Hook_QPainter_drawText_Rect(
    void* thisPtr,
    const RawQRect* rect,
    int flags,
    const RawQString* text,
    RawQRect* br
) {
    /* Track adjacent left-aligned row columns (CommandPalette RowDelegate draws label then menu
     * on the same QPainter & row rect, advancing x1 by English horizontalAdvance + 12px).
     * Even if a compact Chinese label (e.g. "取消图层编组") is wider than short English ("Ungroup"),
     * clamp the following column's x1 past drawnBr.x2 + 12px so columns can never overlap. */
    static const void* s_lastRowPainter = NULL;
    static int s_lastRowX1 = 0;
    static int s_lastRowY1 = 0;
    static int s_lastRowX2 = 0;
    static int s_lastRowY2 = 0;
    static int s_lastDrawnRight = 0;

    if (g_dictLoaded && g_qt.ready && text && l10n_get_mode() != L10N_MODE_EN_ONLY) {
        const RawQRect* drawRect = rect;
        RawQRect adjRect;
        bool isLeftVCenter = (flags == 0x0081); /* Qt::AlignLeft | Qt::AlignVCenter */
        bool isSecondCol = false;

        if (isLeftVCenter && rect &&
            thisPtr == s_lastRowPainter &&
            rect->y1 == s_lastRowY1 &&
            rect->y2 == s_lastRowY2 &&
            rect->x2 == s_lastRowX2 &&
            rect->x1 > s_lastRowX1) {
            isSecondCol = true;
            int minNextX1 = s_lastDrawnRight + 13; /* 1px past inclusive x2 + kRowGap (12px) */
            if (rect->x1 < minNextX1) {
                if (minNextX1 > rect->x2) {
                    s_lastRowPainter = NULL;
                    return;
                }
                adjRect = *rect;
                adjRect.x1 = minNextX1;
                drawRect = &adjRect;
            }
        }

        char raw[512];
        if (qstring_extract_utf8(text, raw, sizeof(raw))) {
            double rectW = drawRect ? (double)(drawRect->x2 - drawRect->x1 + 1) : 9999.0;
            char translated[1024];
            if (translate_painter_text(raw, flags, rectW, translated, sizeof(translated))) {
                RawQString qs = { NULL, NULL, 0 };
                RawQRect localBr = { 0, 0, 0, 0 };
                RawQRect* outBr = br ? br : (isLeftVCenter ? &localBr : NULL);
                qstring_make_utf8(&qs, translated);
                g_orig_QPainter_drawText_Rect(thisPtr, drawRect, flags, &qs, outBr);
                g_qt.qstr_dtor(&qs);

                if (isLeftVCenter && rect && !isSecondCol && outBr) {
                    s_lastRowPainter = thisPtr;
                    s_lastRowX1 = rect->x1;
                    s_lastRowY1 = rect->y1;
                    s_lastRowX2 = rect->x2;
                    s_lastRowY2 = rect->y2;
                    s_lastDrawnRight = outBr->x2;
                } else if (isSecondCol) {
                    s_lastRowPainter = NULL;
                }
                return;
            }
        }

        if (isLeftVCenter && rect && !isSecondCol) {
            RawQRect localBr = { 0, 0, 0, 0 };
            RawQRect* outBr = br ? br : &localBr;
            g_orig_QPainter_drawText_Rect(thisPtr, drawRect, flags, text, outBr);
            s_lastRowPainter = thisPtr;
            s_lastRowX1 = rect->x1;
            s_lastRowY1 = rect->y1;
            s_lastRowX2 = rect->x2;
            s_lastRowY2 = rect->y2;
            s_lastDrawnRight = outBr->x2;
            return;
        }
        if (isSecondCol) {
            s_lastRowPainter = NULL;
            g_orig_QPainter_drawText_Rect(thisPtr, drawRect, flags, text, br);
            return;
        }
    }
    g_orig_QPainter_drawText_Rect(thisPtr, rect, flags, text, br);
}

static void Hook_QPainter_drawText_RectF(
    void* thisPtr,
    const RawQRectF* rect,
    int flags,
    const RawQString* text,
    RawQRectF* br
) {
    if (g_dictLoaded && g_qt.ready && text && l10n_get_mode() != L10N_MODE_EN_ONLY) {
        char raw[512];
        if (qstring_extract_utf8(text, raw, sizeof(raw))) {
            double rectW = rect ? rect->w : 9999.0;
            char translated[1024];
            if (translate_painter_text(raw, flags, rectW, translated, sizeof(translated))) {
                RawQString qs = { NULL, NULL, 0 };
                qstring_make_utf8(&qs, translated);
                g_orig_QPainter_drawText_RectF(thisPtr, rect, flags, &qs, br);
                g_qt.qstr_dtor(&qs);
                return;
            }
        }
    }
    g_orig_QPainter_drawText_RectF(thisPtr, rect, flags, text, br);
}

/* =========================================================================
 * Public Entry Point Called From DllMain(DLL_PROCESS_ATTACH)
 * ========================================================================= */

#define PATCH_IAT(mod, dll, sym, hookFn, origStorage) \
    do { \
        void* _orig = NULL; \
        if (iat_patch_module((mod), (dll), (sym), (void*)(uintptr_t)(hookFn), &_orig)) { \
            memcpy(&(origStorage), &_orig, sizeof(origStorage)); \
        } \
    } while (0)

void qt_bridge_install_iat_hooks(HMODULE exeModule) {
    if (!exeModule) return;
    g_exeModule = exeModule;

    parse_and_strip_evidence_cmdline();
    if (g_hasEvidenceDir) {
        patch_cmdline_on_module(exeModule);
        patch_cmdline_on_module(GetModuleHandleW(L"Qt6Core.dll"));
    }

    PATCH_IAT(
        exeModule,
        "Qt6Widgets.dll",
        "??0QApplication@@QEAA@AEAHPEAPEADH@Z",
        Hook_QApplication_ctor,
        g_orig_QApplication_ctor
    );
    PATCH_IAT(
        exeModule,
        "Qt6Widgets.dll",
        "?exec@QApplication@@SAHXZ",
        Hook_QApplication_exec,
        g_orig_QApplication_exec
    );
    PATCH_IAT(
        exeModule,
        "Qt6Widgets.dll",
        "?exec@QDialog@@UEAAHXZ",
        Hook_QDialog_exec,
        g_orig_QDialog_exec
    );
    PATCH_IAT(
        exeModule,
        "Qt6Widgets.dll",
        "?open@QDialog@@UEAAXXZ",
        Hook_QDialog_open,
        g_orig_QDialog_open
    );
    PATCH_IAT(
        exeModule,
        "Qt6Widgets.dll",
        "?showEvent@QDialog@@MEAAXPEAVQShowEvent@@@Z",
        Hook_QDialog_showEvent,
        g_orig_QDialog_showEvent
    );
    PATCH_IAT(
        exeModule,
        "Qt6Widgets.dll",
        "?exec@QMenu@@QEAAPEAVQAction@@AEBVQPoint@@PEAV2@@Z",
        Hook_QMenu_exec,
        g_orig_QMenu_exec
    );
    PATCH_IAT(
        exeModule,
        "Qt6Widgets.dll",
        "?popup@QMenu@@QEAAXAEBVQPoint@@PEAVQAction@@@Z",
        Hook_QMenu_popup,
        g_orig_QMenu_popup
    );
    PATCH_IAT(
        exeModule,
        "Qt6Gui.dll",
        "?drawText@QPainter@@QEAAXAEBVQRect@@HAEBVQString@@PEAV2@@Z",
        Hook_QPainter_drawText_Rect,
        g_orig_QPainter_drawText_Rect
    );
    PATCH_IAT(
        exeModule,
        "Qt6Gui.dll",
        "?drawText@QPainter@@QEAAXAEBVQRectF@@HAEBVQString@@PEAV2@@Z",
        Hook_QPainter_drawText_RectF,
        g_orig_QPainter_drawText_RectF
    );
}
