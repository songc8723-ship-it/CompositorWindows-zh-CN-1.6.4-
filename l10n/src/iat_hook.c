#include "iat_hook.h"

static int ascii_tolower(int c) {
    if (c >= 'A' && c <= 'Z') {
        return c + ('a' - 'A');
    }
    return c;
}

static int ascii_stricmp(const char* a, const char* b) {
    while (*a && *b) {
        int ca = ascii_tolower((unsigned char)*a);
        int cb = ascii_tolower((unsigned char)*b);
        if (ca != cb) {
            return ca - cb;
        }
        ++a;
        ++b;
    }
    return ascii_tolower((unsigned char)*a) - ascii_tolower((unsigned char)*b);
}

static bool ascii_streq(const char* a, const char* b) {
    while (*a && *b) {
        if (*a != *b) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == *b;
}

bool iat_patch_module(
    HMODULE targetModule,
    const char* dllName,
    const char* funcName,
    void* newFunc,
    void** outOrigFunc
) {
    if (!targetModule || !dllName || !funcName || !newFunc) {
        return false;
    }

    BYTE* base = (BYTE*)targetModule;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return false;
    }

    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return false;
    }

    if (nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
        return false;
    }

    const IMAGE_DATA_DIRECTORY* impDir =
        &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (impDir->VirtualAddress == 0 || impDir->Size == 0) {
        return false;
    }

    const IMAGE_IMPORT_DESCRIPTOR* desc =
        (const IMAGE_IMPORT_DESCRIPTOR*)(base + impDir->VirtualAddress);

    for (; desc->Name != 0; ++desc) {
        const char* modName = (const char*)(base + desc->Name);
        if (ascii_stricmp(modName, dllName) != 0) {
            continue;
        }

        if (desc->OriginalFirstThunk == 0 || desc->FirstThunk == 0) {
            continue;
        }

        const IMAGE_THUNK_DATA* origThunk =
            (const IMAGE_THUNK_DATA*)(base + desc->OriginalFirstThunk);
        IMAGE_THUNK_DATA* iatThunk =
            (IMAGE_THUNK_DATA*)(base + desc->FirstThunk);

        for (; origThunk->u1.AddressOfData != 0 && iatThunk->u1.Function != 0;
             ++origThunk, ++iatThunk) {
            if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) {
                continue;
            }

            const IMAGE_IMPORT_BY_NAME* byName =
                (const IMAGE_IMPORT_BY_NAME*)(base + origThunk->u1.AddressOfData);
            if (!ascii_streq((const char*)byName->Name, funcName)) {
                continue;
            }

            DWORD oldProtect = 0;
            if (!VirtualProtect(
                    &iatThunk->u1.Function,
                    sizeof(iatThunk->u1.Function),
                    PAGE_READWRITE,
                    &oldProtect)) {
                return false;
            }

            if (outOrigFunc != NULL) {
                *outOrigFunc = (void*)(ULONG_PTR)iatThunk->u1.Function;
            }
            iatThunk->u1.Function = (ULONGLONG)(ULONG_PTR)newFunc;

            DWORD dummyProtect = 0;
            VirtualProtect(
                &iatThunk->u1.Function,
                sizeof(iatThunk->u1.Function),
                oldProtect,
                &dummyProtect
            );
            return true;
        }
    }

    return false;
}
