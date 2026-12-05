/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* sdtfix: version.dll for the Sonic Dream Team Wine prefix on the PS5.
 *
 * Every version.dll function is forwarded to kernelbase (see version.def), so programs see
 * the normal Wine version.dll. In addition it watches for Project Dream's GameAssembly.dll
 * to be loaded and fixes its Mach-O loader in memory, leaving the file on disk untouched:
 *
 * The loader maps read-only Mach-O segments with PAGE_READONLY. The PS5 has 16 KB pages, so
 * protecting __LINKEDIT (which starts 8 KB into a 16 KB page) also made the end of __DATA
 * read-only, and the game crashed writing there. The fix makes those segments
 * PAGE_READWRITE; executable segments stay PAGE_EXECUTE_READ. Two bytes at RVA 0x2caa,
 * changed only if the bytes around them are exactly the expected ones.
 *
 * Unity's UnityPlayer.dll imports version.dll, so this DLL is loaded before GameAssembly.dll.
 * Set SDTFIX_LOG to a file path for a log.
 *
 * Copyright (C) 2026 the SonicDreamTeam-PS5 contributors
 *
 * This library is free software; you can redistribute it and/or modify it under the terms of
 * the GNU Lesser General Public License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 * This library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU Lesser General Public License (LICENSE) for more details.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdarg.h>

static char log_path[MAX_PATH];

static void lg(const char *fmt, ...)
{
    FILE *f;
    va_list ap;
    if (!log_path[0] || !(f = fopen(log_path, "a"))) return;
    va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* ---- the GameAssembly.dll fix */
static const DWORD fix_rva = 0x2caa;
static const BYTE fix_expect[] = { 0x41, 0x89, 0xc0, 0x41, 0x83, 0xe0, 0x02, 0x44, 0x89, 0xc1, 0xc1, 0xe1, 0x04,
                                   0x83, 0xc1, 0x20, 0x41, 0x83, 0xc0, 0x02, 0xa8, 0x04 };
/* and $0x2,%r8d -> and $0x0,%r8d (executable -> PAGE_EXECUTE_READ);
   add $0x2,%r8d -> add $0x4,%r8d (others -> PAGE_READWRITE) */
static const struct { int offset; BYTE value; } fix_bytes[] = { { 6, 0x00 }, { 19, 0x04 } };

static void fix_game_assembly(BYTE *base, SIZE_T size)
{
    BYTE *p = base + fix_rva;
    BYTE want[sizeof(fix_expect)];
    DWORD old;
    unsigned int i;

    if (size < fix_rva + sizeof(fix_expect)) { lg("GameAssembly.dll too small, left alone"); return; }
    memcpy(want, fix_expect, sizeof(want));
    for (i = 0; i < ARRAYSIZE(fix_bytes); ++i) want[fix_bytes[i].offset] = fix_bytes[i].value;
    if (!memcmp(p, want, sizeof(want))) { lg("GameAssembly.dll already fixed"); return; }
    if (memcmp(p, fix_expect, sizeof(fix_expect))) { lg("GameAssembly.dll is a different version, left alone"); return; }

    if (!VirtualProtect(p, sizeof(fix_expect), PAGE_EXECUTE_READWRITE, &old))
    {
        lg("VirtualProtect failed %lu", GetLastError());
        return;
    }
    for (i = 0; i < ARRAYSIZE(fix_bytes); ++i) p[fix_bytes[i].offset] = fix_bytes[i].value;
    VirtualProtect(p, sizeof(fix_expect), old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, sizeof(fix_expect));
    lg("GameAssembly.dll fixed in memory at %p", p);
}

/* ---- DLL load notifications (ntdll) */
typedef struct
{
    ULONG Flags;
    const UNICODE_STRING *FullDllName;
    const UNICODE_STRING *BaseDllName;
    void *DllBase;
    ULONG SizeOfImage;
} LDR_DLL_LOADED_NOTIFICATION_DATA;

typedef VOID (CALLBACK *LDR_DLL_NOTIFICATION_FUNCTION)(ULONG reason, const LDR_DLL_LOADED_NOTIFICATION_DATA *data, void *context);
typedef NTSTATUS (NTAPI *LdrRegisterDllNotification_t)(ULONG, LDR_DLL_NOTIFICATION_FUNCTION, void *, void **);

static void *cookie;

static BOOL is_game_assembly(const UNICODE_STRING *name)
{
    static const WCHAR target[] = L"GameAssembly.dll";
    return name && name->Length == (sizeof(target) - sizeof(WCHAR))
        && !_wcsnicmp(name->Buffer, target, ARRAYSIZE(target) - 1);
}

static VOID CALLBACK on_dll(ULONG reason, const LDR_DLL_LOADED_NOTIFICATION_DATA *data, void *context)
{
    if (reason == 1 /* LDR_DLL_NOTIFICATION_REASON_LOADED */ && is_game_assembly(data->BaseDllName))
        fix_game_assembly(data->DllBase, data->SizeOfImage);
}

/* ---- version.dll functions that kernelbase doesn't have */
DWORD WINAPI VerInstallFileA(DWORD flags, LPSTR src, LPSTR dst, LPSTR srcdir, LPSTR dstdir, LPSTR curdir,
                             LPSTR tmp, PUINT tmplen)
{ return 0x00200000; /* VIF_CANNOTREADSRC */ }
DWORD WINAPI VerInstallFileW(DWORD flags, LPWSTR src, LPWSTR dst, LPWSTR srcdir, LPWSTR dstdir, LPWSTR curdir,
                             LPWSTR tmp, PUINT tmplen)
{ return 0x00200000; }

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        LdrRegisterDllNotification_t reg;
        HMODULE ga;

        DisableThreadLibraryCalls(inst);
        if (!GetEnvironmentVariableA("SDTFIX_LOG", log_path, sizeof(log_path))) log_path[0] = 0;
        /* already loaded (unlikely: it's loaded by UnityPlayer after us) */
        if ((ga = GetModuleHandleW(L"GameAssembly.dll")))
        {
            IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((BYTE *)ga + ((IMAGE_DOS_HEADER *)ga)->e_lfanew);
            fix_game_assembly((BYTE *)ga, nt->OptionalHeader.SizeOfImage);
        }
        reg = (LdrRegisterDllNotification_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
        if (reg && !reg(0, on_dll, NULL, &cookie)) lg("sdtfix loaded, watching for GameAssembly.dll");
        else lg("sdtfix: LdrRegisterDllNotification unavailable");
    }
    return TRUE;
}
