#ifndef COMP_L10N_DICT_H
#define COMP_L10N_DICT_H

#include <stdbool.h>
#include <stddef.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    L10N_MODE_BILINGUAL = 0,
    L10N_MODE_ZH_ONLY   = 1,
    L10N_MODE_EN_ONLY   = 2
} L10nMode;

typedef enum {
    L10N_STYLE_FULL    = 0, /* bilingual: "中文 (English)" */
    L10N_STYLE_COMPACT = 1  /* bilingual: "中文", tooltip gets "中文 — English" */
} L10nStyle;

bool l10n_dict_load_file(const wchar_t* jsonPath);
bool l10n_dict_load_buffer(const char* utf8Json, size_t len);
void l10n_dict_clear(void);
void l10n_set_mode(L10nMode mode);
L10nMode l10n_get_mode(void);

/* Translates rawEn into outText (capacity outCap). If outCompactTooltip != NULL and entry is COMPACT in BILINGUAL mode, writes "中文 — English" tooltip hint. Returns true if matched. */
bool l10n_translate(const char* rawEn, L10nStyle forceMaxStyle, char* outText, size_t outCap, char* outCompactTooltip, size_t tipCap);

#ifdef __cplusplus
}
#endif

#endif /* COMP_L10N_DICT_H */
