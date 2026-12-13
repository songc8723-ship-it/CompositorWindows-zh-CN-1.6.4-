#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "dict.h"

/* =========================================================================
 * Basic ASCII & String Helpers
 * ========================================================================= */

static bool is_ascii_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_ascii_alpha(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool is_ascii_alnum(char c) {
    return is_ascii_alpha(c) || is_ascii_digit(c);
}

static char ascii_toupper(char c) {
    if (c >= 'a' && c <= 'z') {
        return (char)(c - ('a' - 'A'));
    }
    return c;
}

static char ascii_tolower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static bool ascii_strieq(const char* a, const char* b) {
    if (!a || !b) {
        return false;
    }
    while (*a && *b) {
        if (ascii_tolower(*a) != ascii_tolower(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static char* str_dup_len(const char* s, size_t len) {
    char* copy = (char*)malloc(len + 1);
    if (!copy) {
        return NULL;
    }
    if (len > 0) {
        memcpy(copy, s, len);
    }
    copy[len] = '\0';
    return copy;
}

static char* str_dup(const char* s) {
    if (!s) {
        return NULL;
    }
    return str_dup_len(s, strlen(s));
}

/* =========================================================================
 * Bounded Output Buffer Writer (UTF-8 boundary safe)
 * ========================================================================= */

typedef struct {
    char*  buf;
    size_t cap;
    size_t len;
    bool   truncated;
} OutWriter;

static void out_init(OutWriter* w, char* buf, size_t cap) {
    w->buf = buf;
    w->cap = cap;
    w->len = 0;
    w->truncated = false;
    if (buf && cap > 0) {
        buf[0] = '\0';
    }
}

static void out_append_len(OutWriter* w, const char* s, size_t slen) {
    if (!w->buf || w->cap == 0 || !s || slen == 0) {
        return;
    }
    size_t avail = (w->cap - 1 > w->len) ? (w->cap - 1 - w->len) : 0;
    if (slen > avail) {
        if (avail > 0) {
            memcpy(w->buf + w->len, s, avail);
            w->len += avail;
        }
        w->truncated = true;
    } else {
        memcpy(w->buf + w->len, s, slen);
        w->len += slen;
    }
    w->buf[w->len] = '\0';
}

static void out_append_cstr(OutWriter* w, const char* s) {
    if (s) {
        out_append_len(w, s, strlen(s));
    }
}

static void out_append_char(OutWriter* w, char c) {
    out_append_len(w, &c, 1);
}

static void out_finalize_utf8(OutWriter* w) {
    if (!w->buf || w->cap == 0) {
        return;
    }
    if (w->truncated && w->len > 0) {
        /* If truncation cut inside a multi-byte UTF-8 character, step back cleanly */
        size_t cont = 0;
        while (cont < w->len && cont < 3 &&
               (((unsigned char)w->buf[w->len - 1 - cont] & 0xC0u) == 0x80u)) {
            cont++;
        }
        if (cont < w->len) {
            unsigned char lead = (unsigned char)w->buf[w->len - 1 - cont];
            size_t expected = 1;
            if ((lead & 0x80u) == 0x00u) {
                expected = 1;
            } else if ((lead & 0xE0u) == 0xC0u) {
                expected = 2;
            } else if ((lead & 0xF0u) == 0xE0u) {
                expected = 3;
            } else if ((lead & 0xF8u) == 0xF0u) {
                expected = 4;
            }
            size_t actual = cont + 1;
            if (actual < expected) {
                w->len -= actual;
            }
        }
        w->buf[w->cap - 1] = '\0';
    }
    w->buf[w->len] = '\0';
}

/* =========================================================================
 * Raw UI String Normalization (Mnemonic, Ellipsis, Colon, Shortcut)
 * ========================================================================= */

typedef struct {
    char*       core;
    size_t      body_len;
    const char* shortcut;
    const char* trail;
    char        mnemonic;
} ParsedRawEn;

static bool parse_raw_en(const char* rawEn, ParsedRawEn* out) {
    memset(out, 0, sizeof(*out));
    out->shortcut = "";
    out->trail = "";

    if (!rawEn || rawEn[0] == '\0') {
        return false;
    }

    const char* tab = strchr(rawEn, '\t');
    size_t body_len = tab ? (size_t)(tab - rawEn) : strlen(rawEn);
    out->body_len = body_len;
    if (tab) {
        out->shortcut = tab;
    }

    /* Strip trailing ellipsis ("…" \xE2\x80\xA6 or "...") or trailing colon (":" / ": ") */
    size_t work_len = body_len;
    if (work_len >= 3 && memcmp(rawEn + work_len - 3, "\xE2\x80\xA6", 3) == 0) {
        out->trail = "\xE2\x80\xA6";
        work_len -= 3;
    } else if (work_len >= 3 && memcmp(rawEn + work_len - 3, "...", 3) == 0) {
        out->trail = "\xE2\x80\xA6";
        work_len -= 3;
    } else if (work_len >= 2 && rawEn[work_len - 2] == ':' && rawEn[work_len - 1] == ' ') {
        out->trail = ": ";
        work_len -= 2;
    } else if (work_len >= 1 && rawEn[work_len - 1] == ':') {
        out->trail = ":";
        work_len -= 1;
    }

    char* core = (char*)malloc(work_len + 1);
    if (!core) {
        return false;
    }

    size_t cpos = 0;
    for (size_t i = 0; i < work_len; ) {
        if (rawEn[i] == '&' && (i + 1) < work_len && rawEn[i + 1] == '&') {
            /* Escaped ampersand && -> literal & */
            core[cpos++] = '&';
            i += 2;
        } else if (rawEn[i] == '&' && (i + 1) < work_len && is_ascii_alnum(rawEn[i + 1])) {
            /* Single & mnemonic */
            if (out->mnemonic == '\0') {
                out->mnemonic = ascii_toupper(rawEn[i + 1]);
            }
            core[cpos++] = rawEn[i + 1];
            i += 2;
        } else {
            core[cpos++] = rawEn[i];
            i += 1;
        }
    }
    core[cpos] = '\0';

    if (cpos == 0) {
        free(core);
        return false;
    }

    out->core = core;
    return true;
}

static void free_parsed_raw_en(ParsedRawEn* p) {
    if (p && p->core) {
        free(p->core);
        p->core = NULL;
    }
}

static bool str_contains_amp_mnemonic(const char* s) {
    if (!s) {
        return false;
    }
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] == '&') {
            if (s[i + 1] == '&') {
                i++;
                continue;
            }
            if (is_ascii_alnum(s[i + 1])) {
                return true;
            }
        }
    }
    return false;
}

/* =========================================================================
 * Open-Addressing 64-bit FNV-1a Hash Table (Dynamic Capacity >= 8192)
 * ========================================================================= */

#define DICT_INITIAL_CAP 8192u

typedef struct {
    char*     key;
    char*     zh;
    char*     en_label;
    uint64_t  hash;
    L10nStyle style;
    bool      has_custom_en;
    bool      is_derived_norm;
} DictSlot;

typedef struct {
    DictSlot* slots;
    size_t    cap;
    size_t    count;
} DictTable;

static DictTable g_dict = { NULL, 0, 0 };
static L10nMode  g_mode = L10N_MODE_BILINGUAL;

static uint64_t fnv1a_64_len(const char* s, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)(unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t fnv1a_64(const char* s) {
    return fnv1a_64_len(s, strlen(s));
}

static void dict_slot_free(DictSlot* slot) {
    if (slot->key) {
        free(slot->key);
        slot->key = NULL;
    }
    if (slot->zh) {
        free(slot->zh);
        slot->zh = NULL;
    }
    if (slot->en_label) {
        free(slot->en_label);
        slot->en_label = NULL;
    }
}

static void dict_table_free(DictTable* t) {
    if (!t || !t->slots) {
        return;
    }
    for (size_t i = 0; i < t->cap; i++) {
        if (t->slots[i].key != NULL) {
            dict_slot_free(&t->slots[i]);
        }
    }
    free(t->slots);
    t->slots = NULL;
    t->cap = 0;
    t->count = 0;
}

static bool dict_table_grow(DictTable* t, size_t newCap) {
    DictSlot* newSlots = (DictSlot*)calloc(newCap, sizeof(DictSlot));
    if (!newSlots) {
        return false;
    }

    size_t mask = newCap - 1;
    for (size_t i = 0; i < t->cap; i++) {
        if (t->slots[i].key != NULL) {
            size_t idx = (size_t)(t->slots[i].hash & mask);
            while (newSlots[idx].key != NULL) {
                idx = (idx + 1) & mask;
            }
            newSlots[idx] = t->slots[i];
        }
    }

    free(t->slots);
    t->slots = newSlots;
    t->cap = newCap;
    return true;
}

static const DictSlot* dict_table_find_len(const DictTable* t, const char* key, size_t keyLen) {
    if (!t || !t->slots || t->cap == 0 || !key || keyLen == 0) {
        return NULL;
    }
    uint64_t h = fnv1a_64_len(key, keyLen);
    size_t mask = t->cap - 1;
    size_t idx = (size_t)(h & mask);
    for (size_t step = 0; step < t->cap; step++) {
        const DictSlot* slot = &t->slots[idx];
        if (slot->key == NULL) {
            return NULL;
        }
        if (slot->hash == h && strlen(slot->key) == keyLen && memcmp(slot->key, key, keyLen) == 0) {
            return slot;
        }
        idx = (idx + 1) & mask;
    }
    return NULL;
}

static const DictSlot* dict_table_find(const DictTable* t, const char* key) {
    if (!key) {
        return NULL;
    }
    return dict_table_find_len(t, key, strlen(key));
}

static bool dict_table_put_raw(
    DictTable* t,
    const char* key,
    const char* zh,
    const char* enLabel,
    L10nStyle style,
    bool hasCustomEn,
    bool isDerivedNorm
) {
    if (!key || key[0] == '\0' || !zh || zh[0] == '\0' || !enLabel) {
        return false;
    }

    if (t->cap == 0) {
        if (!dict_table_grow(t, DICT_INITIAL_CAP)) {
            return false;
        }
    } else if ((t->count + 1) * 2 > t->cap) {
        if (!dict_table_grow(t, t->cap * 2)) {
            return false;
        }
    }

    uint64_t h = fnv1a_64(key);
    size_t mask = t->cap - 1;
    size_t idx = (size_t)(h & mask);

    while (t->slots[idx].key != NULL) {
        if (t->slots[idx].hash == h && strcmp(t->slots[idx].key, key) == 0) {
            /* Do not overwrite an explicit entry with a derived normalized fallback */
            if (isDerivedNorm && !t->slots[idx].is_derived_norm) {
                return true;
            }
            char* newZh = str_dup(zh);
            char* newEn = str_dup(enLabel);
            if (!newZh || !newEn) {
                free(newZh);
                free(newEn);
                return false;
            }
            free(t->slots[idx].zh);
            free(t->slots[idx].en_label);
            t->slots[idx].zh = newZh;
            t->slots[idx].en_label = newEn;
            t->slots[idx].style = style;
            t->slots[idx].has_custom_en = hasCustomEn;
            t->slots[idx].is_derived_norm = isDerivedNorm;
            return true;
        }
        idx = (idx + 1) & mask;
    }

    char* dupKey = str_dup(key);
    char* dupZh  = str_dup(zh);
    char* dupEn  = str_dup(enLabel);
    if (!dupKey || !dupZh || !dupEn) {
        free(dupKey);
        free(dupZh);
        free(dupEn);
        return false;
    }

    t->slots[idx].key = dupKey;
    t->slots[idx].zh = dupZh;
    t->slots[idx].en_label = dupEn;
    t->slots[idx].hash = h;
    t->slots[idx].style = style;
    t->slots[idx].has_custom_en = hasCustomEn;
    t->slots[idx].is_derived_norm = isDerivedNorm;
    t->count++;
    return true;
}

static bool dict_table_insert_entry(
    DictTable* t,
    const char* rawKey,
    const char* zh,
    const char* customEnLabel,
    L10nStyle style
) {
    if (!rawKey || rawKey[0] == '\0' || !zh) {
        return false;
    }
    if (zh[0] == '\0') {
        /* Empty zh translation is ignored gracefully */
        return true;
    }

    ParsedRawEn parsed;
    bool hasNorm = parse_raw_en(rawKey, &parsed);
    const char* normCore = (hasNorm && parsed.core) ? parsed.core : rawKey;
    bool hasCustomEn = (customEnLabel != NULL && customEnLabel[0] != '\0');
    const char* effectiveEn = hasCustomEn ? customEnLabel : normCore;

    bool ok = dict_table_put_raw(t, rawKey, zh, effectiveEn, style, hasCustomEn, false);
    if (ok && hasNorm && parsed.core && strcmp(parsed.core, rawKey) != 0) {
        ok = dict_table_put_raw(t, parsed.core, zh, effectiveEn, style, hasCustomEn, true);
    }

    free_parsed_raw_en(&parsed);
    return ok;
}

/* =========================================================================
 * Zero-Dependency UTF-8 JSON Parser
 * ========================================================================= */

#define JSON_MAX_DEPTH 64

typedef struct {
    char*  data;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_free(StrBuf* sb) {
    if (sb && sb->data) {
        free(sb->data);
        sb->data = NULL;
        sb->len = 0;
        sb->cap = 0;
    }
}

static bool sb_push_byte(StrBuf* sb, char b) {
    if (sb->len + 2 > sb->cap) {
        size_t newCap = (sb->cap == 0) ? 64 : (sb->cap * 2);
        char* next = (char*)realloc(sb->data, newCap);
        if (!next) {
            return false;
        }
        sb->data = next;
        sb->cap = newCap;
    }
    sb->data[sb->len++] = b;
    sb->data[sb->len] = '\0';
    return true;
}

static bool sb_push_utf8_cp(StrBuf* sb, uint32_t cp) {
    if (cp <= 0x7Fu) {
        return sb_push_byte(sb, (char)cp);
    } else if (cp <= 0x7FFu) {
        return sb_push_byte(sb, (char)(0xC0u | (cp >> 6))) &&
               sb_push_byte(sb, (char)(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        return sb_push_byte(sb, (char)(0xE0u | (cp >> 12))) &&
               sb_push_byte(sb, (char)(0x80u | ((cp >> 6) & 0x3Fu))) &&
               sb_push_byte(sb, (char)(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        return sb_push_byte(sb, (char)(0xF0u | (cp >> 18))) &&
               sb_push_byte(sb, (char)(0x80u | ((cp >> 12) & 0x3Fu))) &&
               sb_push_byte(sb, (char)(0x80u | ((cp >> 6) & 0x3Fu))) &&
               sb_push_byte(sb, (char)(0x80u | (cp & 0x3Fu)));
    }
    return false;
}

typedef struct {
    const char* cur;
    const char* end;
    int         depth;
} JsonParser;

static bool json_skip_ws_and_comments(JsonParser* p) {
    while (p->cur < p->end) {
        char c = *p->cur;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            p->cur++;
            continue;
        }
        if (c == '/' && (p->cur + 1) < p->end) {
            char next = p->cur[1];
            if (next == '/') {
                p->cur += 2;
                while (p->cur < p->end && *p->cur != '\n') {
                    p->cur++;
                }
                continue;
            }
            if (next == '*') {
                p->cur += 2;
                bool closed = false;
                while ((p->cur + 1) < p->end) {
                    if (p->cur[0] == '*' && p->cur[1] == '/') {
                        p->cur += 2;
                        closed = true;
                        break;
                    }
                    p->cur++;
                }
                if (!closed) {
                    return false;
                }
                continue;
            }
        }
        break;
    }
    return true;
}

static bool parse_hex4(const char* s, uint16_t* outVal) {
    uint16_t val = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        uint16_t d = 0;
        if (c >= '0' && c <= '9') {
            d = (uint16_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = (uint16_t)(10 + (c - 'a'));
        } else if (c >= 'A' && c <= 'F') {
            d = (uint16_t)(10 + (c - 'A'));
        } else {
            return false;
        }
        val = (uint16_t)((val << 4) | d);
    }
    *outVal = val;
    return true;
}

static bool json_parse_string(JsonParser* p, char** outStr) {
    *outStr = NULL;
    if (!json_skip_ws_and_comments(p) || p->cur >= p->end || *p->cur != '"') {
        return false;
    }
    p->cur++; /* skip opening quote */

    StrBuf sb = { NULL, 0, 0 };
    /* Ensure empty strings still return a valid heap "" */
    sb.data = (char*)malloc(16);
    if (!sb.data) {
        return false;
    }
    sb.data[0] = '\0';
    sb.cap = 16;

    while (p->cur < p->end) {
        unsigned char uc = (unsigned char)*p->cur++;
        if (uc == '"') {
            *outStr = sb.data;
            return true;
        }
        if (uc < 0x20u) {
            /* Unescaped control character in JSON string */
            sb_free(&sb);
            return false;
        }
        if (uc == '\\') {
            if (p->cur >= p->end) {
                sb_free(&sb);
                return false;
            }
            char esc = *p->cur++;
            switch (esc) {
                case '"':  if (!sb_push_byte(&sb, '"'))  { sb_free(&sb); return false; } break;
                case '\\': if (!sb_push_byte(&sb, '\\')) { sb_free(&sb); return false; } break;
                case '/':  if (!sb_push_byte(&sb, '/'))  { sb_free(&sb); return false; } break;
                case 'b':  if (!sb_push_byte(&sb, '\b')) { sb_free(&sb); return false; } break;
                case 'f':  if (!sb_push_byte(&sb, '\f')) { sb_free(&sb); return false; } break;
                case 'n':  if (!sb_push_byte(&sb, '\n')) { sb_free(&sb); return false; } break;
                case 'r':  if (!sb_push_byte(&sb, '\r')) { sb_free(&sb); return false; } break;
                case 't':  if (!sb_push_byte(&sb, '\t')) { sb_free(&sb); return false; } break;
                case 'u': {
                    if ((size_t)(p->end - p->cur) < 4) {
                        sb_free(&sb);
                        return false;
                    }
                    uint16_t u1 = 0;
                    if (!parse_hex4(p->cur, &u1)) {
                        sb_free(&sb);
                        return false;
                    }
                    p->cur += 4;
                    uint32_t cp = u1;
                    if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                        /* High surrogate must be followed by \uDC00..\uDFFF */
                        if ((size_t)(p->end - p->cur) < 6 || p->cur[0] != '\\' || p->cur[1] != 'u') {
                            sb_free(&sb);
                            return false;
                        }
                        uint16_t u2 = 0;
                        if (!parse_hex4(p->cur + 2, &u2) || u2 < 0xDC00u || u2 > 0xDFFFu) {
                            sb_free(&sb);
                            return false;
                        }
                        p->cur += 6;
                        cp = 0x10000u + (((uint32_t)(u1 - 0xD800u) << 10) | (uint32_t)(u2 - 0xDC00u));
                    } else if (u1 >= 0xDC00u && u1 <= 0xDFFFu) {
                        /* Unpaired low surrogate */
                        sb_free(&sb);
                        return false;
                    }
                    if (!sb_push_utf8_cp(&sb, cp)) {
                        sb_free(&sb);
                        return false;
                    }
                    break;
                }
                default:
                    sb_free(&sb);
                    return false;
            }
        } else {
            if (!sb_push_byte(&sb, (char)uc)) {
                sb_free(&sb);
                return false;
            }
        }
    }

    sb_free(&sb);
    return false;
}

static bool json_skip_value(JsonParser* p);

static bool json_skip_number(JsonParser* p) {
    if (p->cur < p->end && *p->cur == '-') {
        p->cur++;
    }
    if (p->cur >= p->end || !is_ascii_digit(*p->cur)) {
        return false;
    }
    if (*p->cur == '0') {
        p->cur++;
    } else {
        while (p->cur < p->end && is_ascii_digit(*p->cur)) {
            p->cur++;
        }
    }
    if (p->cur < p->end && *p->cur == '.') {
        p->cur++;
        if (p->cur >= p->end || !is_ascii_digit(*p->cur)) {
            return false;
        }
        while (p->cur < p->end && is_ascii_digit(*p->cur)) {
            p->cur++;
        }
    }
    if (p->cur < p->end && (*p->cur == 'e' || *p->cur == 'E')) {
        p->cur++;
        if (p->cur < p->end && (*p->cur == '+' || *p->cur == '-')) {
            p->cur++;
        }
        if (p->cur >= p->end || !is_ascii_digit(*p->cur)) {
            return false;
        }
        while (p->cur < p->end && is_ascii_digit(*p->cur)) {
            p->cur++;
        }
    }
    return true;
}

static bool json_skip_value(JsonParser* p) {
    if (p->depth >= JSON_MAX_DEPTH) {
        return false;
    }
    if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
        return false;
    }
    char c = *p->cur;
    if (c == '"') {
        char* tmp = NULL;
        if (!json_parse_string(p, &tmp)) {
            return false;
        }
        free(tmp);
        return true;
    }
    if (c == '{') {
        p->depth++;
        p->cur++;
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            return false;
        }
        if (*p->cur == '}') {
            p->cur++;
            p->depth--;
            return true;
        }
        while (p->cur < p->end) {
            if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
                return false;
            }
            if (*p->cur == '}') {
                /* Trailing comma before '}' tolerated */
                p->cur++;
                p->depth--;
                return true;
            }
            char* k = NULL;
            if (!json_parse_string(p, &k)) {
                return false;
            }
            free(k);
            if (!json_skip_ws_and_comments(p) || p->cur >= p->end || *p->cur != ':') {
                return false;
            }
            p->cur++;
            if (!json_skip_value(p)) {
                return false;
            }
            if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
                return false;
            }
            if (*p->cur == ',') {
                p->cur++;
                continue;
            }
            if (*p->cur == '}') {
                p->cur++;
                p->depth--;
                return true;
            }
            return false;
        }
        return false;
    }
    if (c == '[') {
        p->depth++;
        p->cur++;
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            return false;
        }
        if (*p->cur == ']') {
            p->cur++;
            p->depth--;
            return true;
        }
        while (p->cur < p->end) {
            if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
                return false;
            }
            if (*p->cur == ']') {
                /* Trailing comma before ']' tolerated */
                p->cur++;
                p->depth--;
                return true;
            }
            if (!json_skip_value(p)) {
                return false;
            }
            if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
                return false;
            }
            if (*p->cur == ',') {
                p->cur++;
                continue;
            }
            if (*p->cur == ']') {
                p->cur++;
                p->depth--;
                return true;
            }
            return false;
        }
        return false;
    }
    if (c == 't' && (size_t)(p->end - p->cur) >= 4 && memcmp(p->cur, "true", 4) == 0) {
        p->cur += 4;
        return true;
    }
    if (c == 'f' && (size_t)(p->end - p->cur) >= 5 && memcmp(p->cur, "false", 5) == 0) {
        p->cur += 5;
        return true;
    }
    if (c == 'n' && (size_t)(p->end - p->cur) >= 4 && memcmp(p->cur, "null", 4) == 0) {
        p->cur += 4;
        return true;
    }
    if (c == '-' || is_ascii_digit(c)) {
        return json_skip_number(p);
    }
    return false;
}

typedef struct {
    bool      has_zh;
    char*     zh;
    char*     mode_str;
    char*     en_label;
    bool      bad_entry_field;
} ParsedEntryObj;

static void free_parsed_entry_obj(ParsedEntryObj* e) {
    if (!e) {
        return;
    }
    free(e->zh);
    free(e->mode_str);
    free(e->en_label);
    e->zh = NULL;
    e->mode_str = NULL;
    e->en_label = NULL;
}

/* Parses an object value `{ ... }`. If it contains `"zh"`, validates entry fields. */
static bool json_parse_potential_entry_obj(JsonParser* p, ParsedEntryObj* out) {
    memset(out, 0, sizeof(*out));
    if (p->depth >= JSON_MAX_DEPTH || !json_skip_ws_and_comments(p) || p->cur >= p->end || *p->cur != '{') {
        return false;
    }
    p->depth++;
    p->cur++;

    if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
        return false;
    }
    if (*p->cur == '}') {
        p->cur++;
        p->depth--;
        return true;
    }

    while (p->cur < p->end) {
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            free_parsed_entry_obj(out);
            return false;
        }
        if (*p->cur == '}') {
            p->cur++;
            p->depth--;
            return true;
        }

        char* field = NULL;
        if (!json_parse_string(p, &field)) {
            free_parsed_entry_obj(out);
            return false;
        }
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end || *p->cur != ':') {
            free(field);
            free_parsed_entry_obj(out);
            return false;
        }
        p->cur++;
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            free(field);
            free_parsed_entry_obj(out);
            return false;
        }

        if (strcmp(field, "zh") == 0) {
            free(field);
            if (*p->cur != '"') {
                /* "zh" field MUST be a JSON string */
                free_parsed_entry_obj(out);
                return false;
            }
            free(out->zh);
            out->zh = NULL;
            if (!json_parse_string(p, &out->zh)) {
                free_parsed_entry_obj(out);
                return false;
            }
            out->has_zh = true;
        } else if (strcmp(field, "mode") == 0 || strcmp(field, "style") == 0) {
            bool isPrimaryMode = (strcmp(field, "mode") == 0);
            free(field);
            if (*p->cur == '"') {
                char* val = NULL;
                if (!json_parse_string(p, &val)) {
                    free_parsed_entry_obj(out);
                    return false;
                }
                if (isPrimaryMode || out->mode_str == NULL) {
                    free(out->mode_str);
                    out->mode_str = val;
                } else {
                    free(val);
                }
            } else {
                out->bad_entry_field = true;
                if (!json_skip_value(p)) {
                    free_parsed_entry_obj(out);
                    return false;
                }
            }
        } else if (strcmp(field, "en_label") == 0) {
            free(field);
            if (*p->cur == '"') {
                free(out->en_label);
                out->en_label = NULL;
                if (!json_parse_string(p, &out->en_label)) {
                    free_parsed_entry_obj(out);
                    return false;
                }
            } else {
                out->bad_entry_field = true;
                if (!json_skip_value(p)) {
                    free_parsed_entry_obj(out);
                    return false;
                }
            }
        } else {
            free(field);
            if (!json_skip_value(p)) {
                free_parsed_entry_obj(out);
                return false;
            }
        }

        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            free_parsed_entry_obj(out);
            return false;
        }
        if (*p->cur == ',') {
            p->cur++;
            continue;
        }
        if (*p->cur == '}') {
            p->cur++;
            p->depth--;
            return true;
        }
        free_parsed_entry_obj(out);
        return false;
    }

    free_parsed_entry_obj(out);
    return false;
}

static bool commit_parsed_entry(DictTable* table, const char* key, const ParsedEntryObj* entry) {
    if (!entry->has_zh) {
        return true;
    }
    if (entry->bad_entry_field) {
        return false;
    }
    L10nStyle style = L10N_STYLE_FULL;
    if (entry->mode_str != NULL) {
        if (ascii_strieq(entry->mode_str, "full")) {
            style = L10N_STYLE_FULL;
        } else if (ascii_strieq(entry->mode_str, "compact")) {
            style = L10N_STYLE_COMPACT;
        } else {
            return false;
        }
    }
    return dict_table_insert_entry(table, key, entry->zh, entry->en_label, style);
}

static bool is_entries_container_key(const char* key) {
    return strcmp(key, "entries") == 0 ||
           strcmp(key, "strings") == 0 ||
           strcmp(key, "terms") == 0 ||
           strcmp(key, "dictionary") == 0;
}

static bool json_parse_entries_map(JsonParser* p, DictTable* table, bool allowContainerUnwrap) {
    if (!json_skip_ws_and_comments(p) || p->cur >= p->end || *p->cur != '{') {
        return false;
    }
    p->depth++;
    p->cur++;

    if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
        return false;
    }
    if (*p->cur == '}') {
        p->cur++;
        p->depth--;
        return true;
    }

    while (p->cur < p->end) {
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            return false;
        }
        if (*p->cur == '}') {
            p->cur++;
            p->depth--;
            return true;
        }

        char* key = NULL;
        if (!json_parse_string(p, &key)) {
            return false;
        }
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end || *p->cur != ':') {
            free(key);
            return false;
        }
        p->cur++;
        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            free(key);
            return false;
        }

        if (*p->cur == '{') {
            const char* savedCur = p->cur;
            int savedDepth = p->depth;
            ParsedEntryObj entry;
            if (!json_parse_potential_entry_obj(p, &entry)) {
                free(key);
                return false;
            }
            if (entry.has_zh) {
                bool ok = commit_parsed_entry(table, key, &entry);
                free_parsed_entry_obj(&entry);
                free(key);
                if (!ok) {
                    return false;
                }
            } else {
                free_parsed_entry_obj(&entry);
                if (allowContainerUnwrap && is_entries_container_key(key)) {
                    p->cur = savedCur;
                    p->depth = savedDepth;
                    bool ok = json_parse_entries_map(p, table, false);
                    free(key);
                    if (!ok) {
                        return false;
                    }
                } else {
                    /* Extra metadata object such as "meta" or "patterns" */
                    free(key);
                }
            }
        } else {
            /* Extra top-level metadata/pattern array or scalar */
            free(key);
            if (!json_skip_value(p)) {
                return false;
            }
        }

        if (!json_skip_ws_and_comments(p) || p->cur >= p->end) {
            return false;
        }
        if (*p->cur == ',') {
            p->cur++;
            continue;
        }
        if (*p->cur == '}') {
            p->cur++;
            p->depth--;
            return true;
        }
        return false;
    }

    return false;
}

/* =========================================================================
 * Public Dictionary Loader & Mode APIs
 * ========================================================================= */

bool l10n_dict_load_buffer(const char* utf8Json, size_t len) {
    if (!utf8Json || len == 0) {
        return false;
    }

    const char* start = utf8Json;
    const char* end   = utf8Json + len;

    /* Strip UTF-8 BOM (\xEF\xBB\xBF) if present */
    if (len >= 3 &&
        (unsigned char)start[0] == 0xEFu &&
        (unsigned char)start[1] == 0xBBu &&
        (unsigned char)start[2] == 0xBFu) {
        start += 3;
    }

    DictTable nextTable = { NULL, 0, 0 };
    if (!dict_table_grow(&nextTable, DICT_INITIAL_CAP)) {
        return false;
    }

    JsonParser parser;
    parser.cur = start;
    parser.end = end;
    parser.depth = 0;

    if (!json_parse_entries_map(&parser, &nextTable, true)) {
        dict_table_free(&nextTable);
        return false;
    }

    if (!json_skip_ws_and_comments(&parser) || parser.cur != parser.end) {
        dict_table_free(&nextTable);
        return false;
    }

    dict_table_free(&g_dict);
    g_dict = nextTable;
    return true;
}

bool l10n_dict_load_file(const wchar_t* jsonPath) {
    if (!jsonPath || jsonPath[0] == L'\0') {
        return false;
    }

    HANDLE hFile = CreateFileW(
        jsonPath,
        GENERIC_READ,
        FILE_SHARE_READ,
        NULL,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER fileSize;
    if (!GetFileSizeEx(hFile, &fileSize) ||
        fileSize.QuadPart <= 0 ||
        fileSize.QuadPart > (64LL * 1024LL * 1024LL)) {
        CloseHandle(hFile);
        return false;
    }

    size_t totalBytes = (size_t)fileSize.QuadPart;
    char* buf = (char*)malloc(totalBytes + 1);
    if (!buf) {
        CloseHandle(hFile);
        return false;
    }

    size_t offset = 0;
    while (offset < totalBytes) {
        DWORD chunk = (DWORD)((totalBytes - offset) > 0x1000000u ? 0x1000000u : (totalBytes - offset));
        DWORD got = 0;
        if (!ReadFile(hFile, buf + offset, chunk, &got, NULL) || got == 0) {
            free(buf);
            CloseHandle(hFile);
            return false;
        }
        offset += (size_t)got;
    }
    CloseHandle(hFile);
    buf[totalBytes] = '\0';

    bool ok = l10n_dict_load_buffer(buf, totalBytes);
    free(buf);
    return ok;
}

void l10n_dict_clear(void) {
    dict_table_free(&g_dict);
}

void l10n_set_mode(L10nMode mode) {
    if (mode >= L10N_MODE_BILINGUAL && mode <= L10N_MODE_EN_ONLY) {
        g_mode = mode;
    }
}

L10nMode l10n_get_mode(void) {
    return g_mode;
}

/* =========================================================================
 * Dynamic Prefix / Number Rules & 3-Mode Formatter
 * ========================================================================= */

static bool is_pure_uint_str(const char* s) {
    if (!s || *s == '\0') {
        return false;
    }
    for (const char* p = s; *p != '\0'; p++) {
        if (!is_ascii_digit(*p)) {
            return false;
        }
    }
    return true;
}

/* Advances past [+-]?[0-9]+(\.[0-9]+)? and returns pointer after number, or NULL */
static const char* scan_number_token(const char* s) {
    if (!s) {
        return NULL;
    }
    const char* p = s;
    if (*p == '+' || *p == '-') {
        p++;
    }
    if (!is_ascii_digit(*p)) {
        return NULL;
    }
    while (is_ascii_digit(*p)) {
        p++;
    }
    if (*p == '.') {
        p++;
        if (!is_ascii_digit(*p)) {
            return NULL;
        }
        while (is_ascii_digit(*p)) {
            p++;
        }
    }
    return p;
}

static const char* skip_spaces(const char* s) {
    while (*s == ' ') {
        s++;
    }
    return s;
}

static bool match_numeric_unit_pattern(const char* core) {
    const char* afterFirst = scan_number_token(core);
    if (!afterFirst) {
        return false;
    }
    const char* p = skip_spaces(afterFirst);

    /* <N>% */
    if (p[0] == '%' && p[1] == '\0') {
        return true;
    }

    /* <N> px */
    if ((p[0] == 'p' || p[0] == 'P') && (p[1] == 'x' || p[1] == 'X') && p[2] == '\0') {
        return true;
    }

    /* <W> × <H> (UTF-8 \xC3\x97 or ASCII x/X), optionally followed by px */
    bool hasTimes = false;
    if ((unsigned char)p[0] == 0xC3u && (unsigned char)p[1] == 0x97u) {
        p += 2;
        hasTimes = true;
    } else if (p[0] == 'x' || p[0] == 'X') {
        p += 1;
        hasTimes = true;
    }
    if (hasTimes) {
        p = skip_spaces(p);
        const char* afterSecond = scan_number_token(p);
        if (!afterSecond) {
            return false;
        }
        p = skip_spaces(afterSecond);
        if (*p == '\0') {
            return true;
        }
        if ((p[0] == 'p' || p[0] == 'P') && (p[1] == 'x' || p[1] == 'X') && p[2] == '\0') {
            return true;
        }
    }

    return false;
}

static const char* lookup_builtin_prefix_zh(const char* prefix, size_t len) {
    typedef struct {
        const char* en;
        const char* zh;
    } BuiltinPair;
    static const BuiltinPair kBuiltins[] = {
        { "Layer",      "\xE5\x9B\xBE\xE5\xB1\x82" },                 /* 图层 */
        { "Group",      "\xE7\xBB\x84" },                             /* 组 */
        { "Zoom",       "\xE7\xBC\xA9\xE6\x94\xBE" },                 /* 缩放 */
        { "Opacity",    "\xE4\xB8\x8D\xE9\x80\x8F\xE6\x98\x8E\xE5\xBA\xA6" }, /* 不透明度 */
        { "Size",       "\xE5\xB0\xBA\xE5\xAF\xB8" },                 /* 尺寸 */
        { "Dimensions", "\xE5\xB0\xBA\xE5\xAF\xB8" },                 /* 尺寸 */
        { "Width",      "\xE5\xAE\xBD\xE5\xBA\xA6" },                 /* 宽度 */
        { "Height",     "\xE9\xAB\x98\xE5\xBA\xA6" },                 /* 高度 */
        { "Scale",      "\xE7\xBC\xA9\xE6\x94\xBE" },                 /* 缩放 */
        { "Position",   "\xE4\xBD\x8D\xE7\xBD\xAE" },                 /* 位置 */
        { "Rotation",   "\xE6\x97\x8B\xE8\xBD\xAC" },                 /* 旋转 */
        { "Angle",      "\xE8\xA7\x92\xE5\xBA\xA6" },                 /* 角度 */
        { "Background", "\xE8\x83\x8C\xE6\x99\xAF" },                 /* 背景 */
        { "Channel",    "\xE9\x80\x9A\xE9\x81\x93" },                 /* 通道 */
        { "Frame",      "\xE5\xB8\xA7" },                             /* 帧 */
        { "FPS",        "\xE5\xB8\xA7\xE7\x8E\x87" }                  /* 帧率 */
    };

    const DictSlot* slot = dict_table_find_len(&g_dict, prefix, len);
    if (slot != NULL) {
        return slot->zh;
    }

    for (size_t i = 0; i < sizeof(kBuiltins) / sizeof(kBuiltins[0]); i++) {
        if (strlen(kBuiltins[i].en) == len && memcmp(kBuiltins[i].en, prefix, len) == 0) {
            return kBuiltins[i].zh;
        }
    }
    return NULL;
}

typedef struct {
    char*     zh_owned;
    L10nStyle style;
} DynamicMatch;

static bool resolve_core_zh_only(const char* core, char* outZh, size_t outCap, int depth);

static bool match_dynamic_rule(const char* core, DynamicMatch* outMatch, int depth) {
    memset(outMatch, 0, sizeof(*outMatch));
    if (!core || core[0] == '\0' || depth > 4) {
        return false;
    }

    /* 1. "Copy of <X>" */
    if (strncmp(core, "Copy of ", 8) == 0 && core[8] != '\0') {
        const char* target = core + 8;
        char subZh[256];
        const char* usedTarget = target;
        if (resolve_core_zh_only(target, subZh, sizeof(subZh), depth + 1)) {
            usedTarget = subZh;
        }
        /* "<zh_X> 副本" */
        const char* copySuffix = " \xE5\x89\xAF\xE6\x9C\xAC";
        size_t need = strlen(usedTarget) + strlen(copySuffix) + 1;
        char* buf = (char*)malloc(need);
        if (!buf) {
            return false;
        }
        snprintf(buf, need, "%s%s", usedTarget, copySuffix);
        outMatch->zh_owned = buf;
        outMatch->style = L10N_STYLE_FULL;
        return true;
    }

    /* 2. "<Prefix>: <Rest>" (e.g. "Zoom: 150%") */
    const char* colonSpace = strstr(core, ": ");
    if (colonSpace != NULL && colonSpace > core && colonSpace[2] != '\0') {
        size_t prefixLen = (size_t)(colonSpace - core);
        const char* zhPrefix = lookup_builtin_prefix_zh(core, prefixLen);
        if (zhPrefix != NULL) {
            const char* rest = colonSpace + 2;
            char restZh[256];
            const char* usedRest = rest;
            if (resolve_core_zh_only(rest, restZh, sizeof(restZh), depth + 1)) {
                usedRest = restZh;
            }
            size_t need = strlen(zhPrefix) + 2 + strlen(usedRest) + 1;
            char* buf = (char*)malloc(need);
            if (!buf) {
                return false;
            }
            snprintf(buf, need, "%s: %s", zhPrefix, usedRest);
            outMatch->zh_owned = buf;
            outMatch->style = L10N_STYLE_COMPACT;
            return true;
        }
    }

    /* 3. "<Prefix> <N>" (e.g. "Layer 12", "Group 3", or any dictionary term + integer) */
    const char* lastSpace = strrchr(core, ' ');
    if (lastSpace != NULL && lastSpace > core && is_pure_uint_str(lastSpace + 1)) {
        size_t prefixLen = (size_t)(lastSpace - core);
        const char* zhPrefix = lookup_builtin_prefix_zh(core, prefixLen);
        if (zhPrefix != NULL) {
            const char* numPart = lastSpace + 1;
            size_t need = strlen(zhPrefix) + 1 + strlen(numPart) + 1;
            char* buf = (char*)malloc(need);
            if (!buf) {
                return false;
            }
            snprintf(buf, need, "%s %s", zhPrefix, numPart);
            outMatch->zh_owned = buf;
            outMatch->style = L10N_STYLE_FULL;
            return true;
        }
    }

    /* 4. Numeric & dimension readouts: "<N> px", "<N>%", "<W> × <H>" */
    if (match_numeric_unit_pattern(core)) {
        outMatch->zh_owned = str_dup(core);
        if (!outMatch->zh_owned) {
            return false;
        }
        outMatch->style = L10N_STYLE_COMPACT;
        return true;
    }

    return false;
}

static bool resolve_core_zh_only(const char* core, char* outZh, size_t outCap, int depth) {
    if (!core || !outZh || outCap == 0 || depth > 4) {
        return false;
    }
    const DictSlot* slot = dict_table_find(&g_dict, core);
    if (slot != NULL) {
        OutWriter w;
        out_init(&w, outZh, outCap);
        out_append_cstr(&w, slot->zh);
        out_finalize_utf8(&w);
        return true;
    }
    DynamicMatch dm;
    if (match_dynamic_rule(core, &dm, depth)) {
        OutWriter w;
        out_init(&w, outZh, outCap);
        out_append_cstr(&w, dm.zh_owned);
        out_finalize_utf8(&w);
        free(dm.zh_owned);
        return true;
    }
    return false;
}

bool l10n_translate(
    const char* rawEn,
    L10nStyle forceMaxStyle,
    char* outText,
    size_t outCap,
    char* outCompactTooltip,
    size_t tipCap
) {
    if (outCompactTooltip != NULL && tipCap > 0) {
        outCompactTooltip[0] = '\0';
    }
    if (!rawEn || rawEn[0] == '\0' || !outText || outCap == 0) {
        if (outText != NULL && outCap > 0) {
            outText[0] = '\0';
        }
        return false;
    }

    ParsedRawEn parsed;
    if (!parse_raw_en(rawEn, &parsed)) {
        outText[0] = '\0';
        return false;
    }

    /* 1. Try explicit raw body match first (e.g., if JSON explicitly defines "&Layer") */
    const DictSlot* slot = NULL;
    if (parsed.body_len != strlen(parsed.core) || memcmp(rawEn, parsed.core, parsed.body_len) != 0) {
        const DictSlot* exactBody = dict_table_find_len(&g_dict, rawEn, parsed.body_len);
        if (exactBody != NULL && !exactBody->is_derived_norm) {
            slot = exactBody;
        }
    }

    /* 2. Try normalized core string in hash table */
    if (slot == NULL) {
        slot = dict_table_find(&g_dict, parsed.core);
    }

    /* 3. Fall back to dynamic prefix / number rules */
    DynamicMatch dyn = { NULL, L10N_STYLE_FULL };
    const char* zhText = NULL;
    const char* enLabel = NULL;
    L10nStyle entryStyle = L10N_STYLE_FULL;
    bool hasCustomEn = false;

    if (slot != NULL) {
        zhText = slot->zh;
        enLabel = slot->en_label;
        entryStyle = slot->style;
        hasCustomEn = slot->has_custom_en;
    } else if (match_dynamic_rule(parsed.core, &dyn, 0)) {
        zhText = dyn.zh_owned;
        enLabel = parsed.core;
        entryStyle = dyn.style;
        hasCustomEn = false;
    } else {
        free_parsed_raw_en(&parsed);
        outText[0] = '\0';
        return false;
    }

    L10nStyle effectiveStyle =
        (entryStyle == L10N_STYLE_COMPACT || forceMaxStyle == L10N_STYLE_COMPACT)
            ? L10N_STYLE_COMPACT
            : L10N_STYLE_FULL;

    bool sameText = (strcmp(zhText, enLabel) == 0);
    OutWriter w;
    out_init(&w, outText, outCap);

    if (g_mode == L10N_MODE_EN_ONLY) {
        if (hasCustomEn) {
            out_append_cstr(&w, enLabel);
            if (parsed.mnemonic != '\0' && !str_contains_amp_mnemonic(enLabel)) {
                out_append_cstr(&w, "(&");
                out_append_char(&w, parsed.mnemonic);
                out_append_char(&w, ')');
            }
            out_append_cstr(&w, parsed.trail);
            out_append_cstr(&w, parsed.shortcut);
        } else {
            out_append_cstr(&w, rawEn);
        }
    } else if (g_mode == L10N_MODE_ZH_ONLY) {
        out_append_cstr(&w, zhText);
        if (parsed.mnemonic != '\0' && !str_contains_amp_mnemonic(zhText)) {
            out_append_cstr(&w, "(&");
            out_append_char(&w, parsed.mnemonic);
            out_append_char(&w, ')');
        }
        out_append_cstr(&w, parsed.trail);
        out_append_cstr(&w, parsed.shortcut);
    } else {
        /* L10N_MODE_BILINGUAL */
        if (effectiveStyle == L10N_STYLE_FULL && !sameText) {
            out_append_cstr(&w, zhText);
            out_append_cstr(&w, " (");
            out_append_cstr(&w, enLabel);
            out_append_char(&w, ')');
            if (parsed.mnemonic != '\0' && !str_contains_amp_mnemonic(zhText)) {
                out_append_cstr(&w, "(&");
                out_append_char(&w, parsed.mnemonic);
                out_append_char(&w, ')');
            }
            out_append_cstr(&w, parsed.trail);
            out_append_cstr(&w, parsed.shortcut);
        } else {
            out_append_cstr(&w, zhText);
            if (parsed.mnemonic != '\0' && !str_contains_amp_mnemonic(zhText)) {
                out_append_cstr(&w, "(&");
                out_append_char(&w, parsed.mnemonic);
                out_append_char(&w, ')');
            }
            out_append_cstr(&w, parsed.trail);
            out_append_cstr(&w, parsed.shortcut);

            if (outCompactTooltip != NULL && tipCap > 0 && !sameText) {
                OutWriter tw;
                out_init(&tw, outCompactTooltip, tipCap);
                out_append_cstr(&tw, zhText);
                out_append_cstr(&tw, " \xE2\x80\x94 ");
                out_append_cstr(&tw, enLabel);
                out_finalize_utf8(&tw);
            }
        }
    }

    out_finalize_utf8(&w);
    free(dyn.zh_owned);
    free_parsed_raw_en(&parsed);
    return true;
}
