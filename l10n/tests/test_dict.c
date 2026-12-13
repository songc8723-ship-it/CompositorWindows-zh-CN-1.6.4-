#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <wchar.h>
#include "../src/dict.h"

typedef LPWSTR* (WINAPI *fn_CommandLineToArgvW)(LPCWSTR lpCmdLine, int* pNumArgs);

static int g_failures = 0;

static void expect_true(bool cond, const char* msg, int line) {
    if (!cond) {
        fprintf(stderr, "FAIL [line %d]: %s\n", line, msg);
        g_failures++;
    }
}

static void expect_str_eq(const char* actual, const char* expected, const char* label, int line) {
    if (actual == NULL || expected == NULL || strcmp(actual, expected) != 0) {
        fprintf(stderr, "FAIL [line %d] (%s):\n  expected: \"%s\"\n  actual:   \"%s\"\n",
                line, label, expected ? expected : "(null)", actual ? actual : "(null)");
        g_failures++;
    }
}

#define EXPECT_TRUE(c, msg) expect_true((c), (msg), __LINE__)
#define EXPECT_STR_EQ(act, exp, lbl) expect_str_eq((act), (exp), (lbl), __LINE__)

static const char* kSampleJsonWithBom =
    "\xEF\xBB\xBF"
    "{\n"
    "  // Metadata & pattern blocks should be tolerated\n"
    "  \"meta\": { \"locale\": \"zh_CN\", \"version\": 1 },\n"
    "  \"patterns\": [ \"Layer <N>\", \"Zoom: <N>%\" ],\n"
    "  /* Core entries */\n"
    "  \"Multiply\": { \"zh\": \"\xE6\xAD\xA3\xE7\x89\x87\xE5\x8F\xA0\xE5\xBA\x95\", \"mode\": \"full\" },\n"
    "  \"&Layer\": { \"zh\": \"\\u56fe\\u5c42\", \"mode\": \"compact\" },\n"
    "  \"Gaussian Blur\": { \"zh\": \"\xE9\xAB\x98\xE6\x96\xAF\xE6\xA8\xA1\xE7\xB3\x8A\", \"mode\": \"full\" },\n"
    "  \"New Canvas\": { \"zh\": \"\xE6\x96\xB0\xE5\xBB\xBA\xE7\x94\xBB\xE5\xB8\x83\", \"mode\": \"full\" },\n"
    "  \"Opacity\": { \"zh\": \"\xE4\xB8\x8D\xE9\x80\x8F\xE6\x98\x8E\xE5\xBA\xA6\", \"mode\": \"full\" },\n"
    "  \"Black & White\": { \"zh\": \"\xE9\xBB\x91\xE7\x99\xBD\", \"mode\": \"full\" },\n"
    "  \"Hue/Saturation\": { \"zh\": \"\xE8\x89\xB2\xE7\x9B\xB8/\xE9\xA5\xB1\xE5\x92\x8C\xE5\xBA\xA6\", \"mode\": \"full\", \"en_label\": \"Hue/Sat\", \"notes\": \"extra field\", },\n"
    "}\n";

static void test_bom_and_malformed_json(void) {
    /* Malformed inputs must return false cleanly without crashing */
    EXPECT_TRUE(!l10n_dict_load_buffer(NULL, 0), "NULL buffer rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("", 0), "Empty buffer rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("{bad json", 9), "Unquoted key rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("[1, 2, 3]", 9), "Non-object root rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("{\"A\": {\"zh\": \"x\"}", 17), "Unclosed root brace rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("{\"A\": {\"zh\": \"unterminated}}", 28), "Unterminated string rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("{\"A\": {\"zh\": 123}}", 18), "Non-string zh rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("{\"A\": {\"zh\": \"ok\", \"mode\": \"bogus\"}}", 36), "Invalid mode rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("{\"A\": {\"zh\": \"\\u12G4\"}}", 23), "Invalid unicode escape rejected");
    EXPECT_TRUE(!l10n_dict_load_buffer("{\"A\": {\"zh\": \"ok\"}} trailing", 28), "Trailing garbage rejected");

    /* Valid UTF-8 BOM JSON with comments, \uXXXX, trailing commas, meta & patterns */
    bool ok = l10n_dict_load_buffer(kSampleJsonWithBom, strlen(kSampleJsonWithBom));
    EXPECT_TRUE(ok, "UTF-8 BOM JSON buffer loads cleanly");

    /* Also verify nested "entries" container schema works */
    const char* nestedJson = "{\"meta\":{\"v\":1},\"entries\":{\"Canvas\":{\"zh\":\"\xE7\x94\xBB\xE5\xB8\x83\",\"mode\":\"full\"}}}";
    EXPECT_TRUE(l10n_dict_load_buffer(nestedJson, strlen(nestedJson)), "Nested entries container loads");
    char tmpOut[128];
    l10n_set_mode(L10N_MODE_ZH_ONLY);
    EXPECT_TRUE(l10n_translate("Canvas", L10N_STYLE_FULL, tmpOut, sizeof(tmpOut), NULL, 0), "Nested entry translates");
    EXPECT_STR_EQ(tmpOut, "\xE7\x94\xBB\xE5\xB8\x83", "Nested Canvas ZH_ONLY");

    /* Reload primary test fixture for subsequent tests */
    EXPECT_TRUE(l10n_dict_load_buffer(kSampleJsonWithBom, strlen(kSampleJsonWithBom)), "Reload sample JSON");
}

static void test_three_modes_full_entry(void) {
    char out[256];
    char tip[256];

    /* 1. BILINGUAL */
    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(l10n_get_mode() == L10N_MODE_BILINGUAL, "Mode is BILINGUAL");
    strcpy(tip, "stale");
    EXPECT_TRUE(l10n_translate("Multiply", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Multiply matched in BILINGUAL");
    EXPECT_STR_EQ(out, "\xE6\xAD\xA3\xE7\x89\x87\xE5\x8F\xA0\xE5\xBA\x95 (Multiply)", "Multiply BILINGUAL");
    EXPECT_STR_EQ(tip, "", "FULL entry clears compact tooltip");

    /* Custom en_label override */
    EXPECT_TRUE(l10n_translate("Hue/Saturation", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Hue/Saturation matched");
    EXPECT_STR_EQ(out, "\xE8\x89\xB2\xE7\x9B\xB8/\xE9\xA5\xB1\xE5\x92\x8C\xE5\xBA\xA6 (Hue/Sat)", "en_label override in BILINGUAL");

    /* 2. ZH_ONLY */
    l10n_set_mode(L10N_MODE_ZH_ONLY);
    EXPECT_TRUE(l10n_get_mode() == L10N_MODE_ZH_ONLY, "Mode is ZH_ONLY");
    EXPECT_TRUE(l10n_translate("Multiply", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Multiply matched in ZH_ONLY");
    EXPECT_STR_EQ(out, "\xE6\xAD\xA3\xE7\x89\x87\xE5\x8F\xA0\xE5\xBA\x95", "Multiply ZH_ONLY");

    /* 3. EN_ONLY */
    l10n_set_mode(L10N_MODE_EN_ONLY);
    EXPECT_TRUE(l10n_get_mode() == L10N_MODE_EN_ONLY, "Mode is EN_ONLY");
    EXPECT_TRUE(l10n_translate("Multiply", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Multiply matched in EN_ONLY");
    EXPECT_STR_EQ(out, "Multiply", "Multiply EN_ONLY");

    /* Unmatched string returns false in all modes */
    EXPECT_TRUE(!l10n_translate("UnmatchedWidgetXYZ", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Unknown key returns false in EN_ONLY");
    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(!l10n_translate("UnmatchedWidgetXYZ", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Unknown key returns false in BILINGUAL");
}

static void test_mnemonics_ellipsis_and_shortcuts(void) {
    char out[256];
    char tip[256];

    l10n_set_mode(L10N_MODE_BILINGUAL);

    /* "&Layer" (COMPACT) -> "图层(&L)" and tooltip "图层 — Layer" */
    EXPECT_TRUE(l10n_translate("&Layer", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "&Layer matched");
    EXPECT_STR_EQ(out, "\xE5\x9B\xBE\xE5\xB1\x82(&L)", "&Layer BILINGUAL text");
    EXPECT_STR_EQ(tip, "\xE5\x9B\xBE\xE5\xB1\x82 \xE2\x80\x94 Layer", "&Layer BILINGUAL tooltip");

    /* Unicode ellipsis "Gaussian Blur…" and ASCII "Gaussian Blur..." */
    EXPECT_TRUE(l10n_translate("Gaussian Blur\xE2\x80\xA6", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Gaussian Blur… matched");
    EXPECT_STR_EQ(out, "\xE9\xAB\x98\xE6\x96\xAF\xE6\xA8\xA1\xE7\xB3\x8A (Gaussian Blur)\xE2\x80\xA6",
                  "Gaussian Blur… BILINGUAL");

    EXPECT_TRUE(l10n_translate("Gaussian Blur...", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Gaussian Blur... matched");
    EXPECT_STR_EQ(out, "\xE9\xAB\x98\xE6\x96\xAF\xE6\xA8\xA1\xE7\xB3\x8A (Gaussian Blur)\xE2\x80\xA6",
                  "Gaussian Blur... BILINGUAL");

    l10n_set_mode(L10N_MODE_ZH_ONLY);
    EXPECT_TRUE(l10n_translate("Gaussian Blur...", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Gaussian Blur... matched in ZH_ONLY");
    EXPECT_STR_EQ(out, "\xE9\xAB\x98\xE6\x96\xAF\xE6\xA8\xA1\xE7\xB3\x8A\xE2\x80\xA6",
                  "Gaussian Blur... ZH_ONLY");

    /* Shortcut preservation: "New Canvas…\tCtrl+N" -> "新建画布 (New Canvas)…\tCtrl+N" */
    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(l10n_translate("New Canvas\xE2\x80\xA6\tCtrl+N", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "New Canvas…\\tCtrl+N matched");
    EXPECT_STR_EQ(out, "\xE6\x96\xB0\xE5\xBB\xBA\xE7\x94\xBB\xE5\xB8\x83 (New Canvas)\xE2\x80\xA6\tCtrl+N",
                  "New Canvas…\\tCtrl+N BILINGUAL");

    /* Trailing colon: "Opacity:" -> "不透明度 (Opacity):" */
    EXPECT_TRUE(l10n_translate("Opacity:", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Opacity: matched");
    EXPECT_STR_EQ(out, "\xE4\xB8\x8D\xE9\x80\x8F\xE6\x98\x8E\xE5\xBA\xA6 (Opacity):",
                  "Opacity: BILINGUAL");

    /* Escaped && ampersand: "Black && White" -> matches "Black & White" without mnemonic */
    EXPECT_TRUE(l10n_translate("Black && White", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Black && White matched");
    EXPECT_STR_EQ(out, "\xE9\xBB\x91\xE7\x99\xBD (Black & White)", "Black && White BILINGUAL");
}

static void test_force_compact_style(void) {
    char out[256];
    char tip[256];

    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(l10n_translate("Multiply", L10N_STYLE_COMPACT, out, sizeof(out), tip, sizeof(tip)),
                "Multiply forced COMPACT matched");
    EXPECT_STR_EQ(out, "\xE6\xAD\xA3\xE7\x89\x87\xE5\x8F\xA0\xE5\xBA\x95", "Multiply forced COMPACT text");
    EXPECT_STR_EQ(tip, "\xE6\xAD\xA3\xE7\x89\x87\xE5\x8F\xA0\xE5\xBA\x95 \xE2\x80\x94 Multiply",
                  "Multiply forced COMPACT tooltip");
}

static void test_dynamic_patterns(void) {
    char out[256];
    char tip[256];

    /* Layer 12 */
    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(l10n_translate("Layer 12", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Layer 12 matched in BILINGUAL");
    EXPECT_STR_EQ(out, "\xE5\x9B\xBE\xE5\xB1\x82 12 (Layer 12)", "Layer 12 BILINGUAL");

    l10n_set_mode(L10N_MODE_ZH_ONLY);
    EXPECT_TRUE(l10n_translate("Layer 12", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Layer 12 matched in ZH_ONLY");
    EXPECT_STR_EQ(out, "\xE5\x9B\xBE\xE5\xB1\x82 12", "Layer 12 ZH_ONLY");

    /* Group 3 */
    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(l10n_translate("Group 3", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Group 3 matched");
    EXPECT_STR_EQ(out, "\xE7\xBB\x84 3 (Group 3)", "Group 3 BILINGUAL");

    /* Copy of <X> */
    EXPECT_TRUE(l10n_translate("Copy of Layer 1", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Copy of Layer 1 matched");
    EXPECT_STR_EQ(out, "\xE5\x9B\xBE\xE5\xB1\x82 1 \xE5\x89\xAF\xE6\x9C\xAC (Copy of Layer 1)",
                  "Copy of Layer 1 BILINGUAL");

    /* Zoom: 150% */
    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(l10n_translate("Zoom: 150%", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "Zoom: 150% matched in BILINGUAL");
    EXPECT_STR_EQ(out, "\xE7\xBC\xA9\xE6\x94\xBE: 150%", "Zoom: 150% BILINGUAL");

    l10n_set_mode(L10N_MODE_ZH_ONLY);
    EXPECT_TRUE(l10n_translate("Zoom: 150%", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                "Zoom: 150% matched in ZH_ONLY");
    EXPECT_STR_EQ(out, "\xE7\xBC\xA9\xE6\x94\xBE: 150%", "Zoom: 150% ZH_ONLY");

    /* Numeric / unit patterns (<N> px, <N>%, <W> × <H>) */
    l10n_set_mode(L10N_MODE_BILINGUAL);
    EXPECT_TRUE(l10n_translate("128 px", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)), "128 px matched");
    EXPECT_STR_EQ(out, "128 px", "128 px text");
    EXPECT_TRUE(l10n_translate("150%", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)), "150% matched");
    EXPECT_STR_EQ(out, "150%", "150% text");
    EXPECT_TRUE(l10n_translate("1920 \xC3\x97 1080", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip)),
                "1920 × 1080 matched");
    EXPECT_STR_EQ(out, "1920 \xC3\x97 1080", "1920 × 1080 text");
}

static void test_unicode_file_io_scale_and_truncation(void) {
    /* 1. Load from Unicode path (exe directory contains non-ASCII user directory) */
    wchar_t exePath[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    EXPECT_TRUE(n > 0 && n < MAX_PATH, "GetModuleFileNameW succeeded");

    wchar_t* lastSlash = wcsrchr(exePath, L'\\');
    if (lastSlash) {
        *(lastSlash + 1) = L'\0';
    }
    wchar_t tmpJsonPath[MAX_PATH];
    _snwprintf(tmpJsonPath, MAX_PATH, L"%s_tmp_\x6D4B\x8BD5_dict.json", exePath);
    tmpJsonPath[MAX_PATH - 1] = L'\0';

    HANDLE hFile = CreateFileW(tmpJsonPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    EXPECT_TRUE(hFile != INVALID_HANDLE_VALUE, "Created Unicode temp JSON file");
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        DWORD toWrite = (DWORD)strlen(kSampleJsonWithBom);
        BOOL wok = WriteFile(hFile, kSampleJsonWithBom, toWrite, &written, NULL);
        CloseHandle(hFile);
        EXPECT_TRUE(wok && written == toWrite, "Wrote sample JSON to Unicode path");

        EXPECT_TRUE(l10n_dict_load_file(tmpJsonPath), "l10n_dict_load_file loaded Unicode path");
        char out[128];
        l10n_set_mode(L10N_MODE_ZH_ONLY);
        EXPECT_TRUE(l10n_translate("Multiply", L10N_STYLE_FULL, out, sizeof(out), NULL, 0),
                    "Multiply translates after l10n_dict_load_file");
        EXPECT_STR_EQ(out, "\xE6\xAD\xA3\xE7\x89\x87\xE5\x8F\xA0\xE5\xBA\x95", "Multiply from file");
        DeleteFileW(tmpJsonPath);
    }

    EXPECT_TRUE(!l10n_dict_load_file(L"C:\\nonexistent_dir_xyz_987\\missing.json"),
                "Missing file returns false");

    /* 2. Small buffer truncation safety */
    l10n_set_mode(L10N_MODE_BILINGUAL);
    char tiny[8];
    memset(tiny, 0x7F, sizeof(tiny));
    EXPECT_TRUE(l10n_translate("Multiply", L10N_STYLE_FULL, tiny, 7, NULL, 0),
                "Small buffer translate still matches");
    EXPECT_TRUE(tiny[6] == '\0' && tiny[7] == 0x7F, "Buffer cap respected without overflow");

    /* 3. Scale test: 1500 entries to exercise dynamic hash table capacity / low load factor */
    size_t cap = 1500 * 80;
    char* bigJson = (char*)malloc(cap);
    EXPECT_TRUE(bigJson != NULL, "Allocated big JSON buffer");
    if (bigJson) {
        size_t pos = 0;
        bigJson[pos++] = '{';
        for (int i = 0; i < 1500; i++) {
            int w = snprintf(bigJson + pos, cap - pos,
                             "%s\"SyntheticKey_%d\": {\"zh\": \"\xE8\xAF\x8D\xE6\x9D\xA1_%d\", \"mode\": \"%s\"}",
                             (i == 0 ? "" : ","), i, i, (i % 2 == 0 ? "full" : "compact"));
            pos += (size_t)w;
        }
        bigJson[pos++] = '}';
        bigJson[pos] = '\0';

        EXPECT_TRUE(l10n_dict_load_buffer(bigJson, pos), "Loaded 1500-entry JSON");
        l10n_set_mode(L10N_MODE_ZH_ONLY);
        char out[128];
        bool allFound = true;
        for (int i = 0; i < 1500; i++) {
            char key[64];
            char exp[64];
            snprintf(key, sizeof(key), "SyntheticKey_%d", i);
            snprintf(exp, sizeof(exp), "\xE8\xAF\x8D\xE6\x9D\xA1_%d", i);
            if (!l10n_translate(key, L10N_STYLE_FULL, out, sizeof(out), NULL, 0) || strcmp(out, exp) != 0) {
                allFound = false;
                break;
            }
        }
        EXPECT_TRUE(allFound, "All 1500 entries resolved accurately in O(1)");
        free(bigJson);
    }

    /* Clear dictionary */
    l10n_dict_clear();
    char outAfterClear[64];
    EXPECT_TRUE(!l10n_translate("SyntheticKey_0", L10N_STYLE_FULL, outAfterClear, sizeof(outAfterClear), NULL, 0),
                "Cleared dictionary no longer matches entries");
}

int main(void) {
    /* Check CLI arguments via Win32 Unicode command line */
    HMODULE hShell32 = LoadLibraryW(L"shell32.dll");
    if (hShell32) {
        fn_CommandLineToArgvW pCommandLineToArgvW =
            (fn_CommandLineToArgvW)(void*)GetProcAddress(hShell32, "CommandLineToArgvW");
        if (pCommandLineToArgvW) {
            int wargc = 0;
            LPWSTR* wargv = pCommandLineToArgvW(GetCommandLineW(), &wargc);
            if (wargv != NULL) {
                if (wargc >= 2 && wcscmp(wargv[1], L"--verify-json") == 0) {
                    if (wargc != 3) {
                        fprintf(stderr, "Usage: test_dict.exe --verify-json <jsonPath>\n");
                        LocalFree(wargv);
                        FreeLibrary(hShell32);
                        return 1;
                    }
                    bool ok = l10n_dict_load_file(wargv[2]);
                    LocalFree(wargv);
                    FreeLibrary(hShell32);
                    if (!ok) {
                        fprintf(stderr, "FAIL: invalid or unreadable dictionary JSON\n");
                        return 1;
                    }
                    printf("OK: dictionary JSON verified successfully\n");
                    l10n_dict_clear();
                    return 0;
                }
                LocalFree(wargv);
            }
        }
        FreeLibrary(hShell32);
    }

    test_bom_and_malformed_json();
    test_three_modes_full_entry();
    test_mnemonics_ellipsis_and_shortcuts();
    test_force_compact_style();
    test_dynamic_patterns();
    test_unicode_file_io_scale_and_truncation();

    if (g_failures > 0) {
        fprintf(stderr, "FAILED: %d assertion(s) failed\n", g_failures);
        return 1;
    }

    printf("ALL DICT TESTS PASSED\n");
    return 0;
}
