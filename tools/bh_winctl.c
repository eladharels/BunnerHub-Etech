/*
 * bh_winctl.exe - window helper for BunnerHub Etech's trainer programs,
 * run inside the game's Wine (built by CI with mingw-w64, shipped in the APK
 * as assets/bunnerhub-etech/bh_winctl.exe).
 *
 * GameHub's Wine has no taskbar or Alt+Tab, so a trainer window that comes up
 * over the game can't be put away. The trainer's cheats are hotkeys and keep
 * working with its window hidden, so the app hides it and brings the game
 * back.
 *
 *   bh_winctl hide  <match>   hide every visible window of matching processes
 *   bh_winctl show  <match>   show and activate their titled windows
 *   bh_winctl focus <match>   restore and activate the largest window of them
 *   bh_winctl flush <match>   make matching processes flush their translated code
 *
 * <match> is a case-insensitive part of the process image path
 * (e.g. "bh_trainer" or "sdhdship.exe"). Exit code 0 when a window was
 * found and handled, 1 when none, 2 on bad arguments.
 *
 * flush ("sync cheats"): a trainer patches the game's x86 code from its own
 * process, and the emulator running the game (FEX / Box64) keeps executing its
 * old translation of that code, which can freeze the game. Windows programs
 * that change code are meant to call FlushInstructionCache afterwards; inside
 * the game's own process that call reaches the emulator (Wine's
 * BTCpuNotifyFlushInstructionCache2) and it drops those translations. So for
 * each matching process this copies a tiny stub into it that calls
 * NtFlushInstructionCache(current process, base, size) for each of the game's
 * own modules (not Windows' DLLs), runs it there with CreateRemoteThread and
 * waits. The helper must have the target's bitness: the 64-bit build hands
 * 32-bit games to bh_winctl32.exe (same folder). Exit code 0 when flushed,
 * 1 when no process matched, 4 when it failed. Notes go to stdout (winctl.log).
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum { CMD_HIDE, CMD_SHOW, CMD_FOCUS, CMD_FLUSH };

static int g_cmd;
static wchar_t g_match[512];
static int g_count;
static HWND g_best;
static LONGLONG g_best_area;

static BOOL image_matches(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    wchar_t path[1024];
    DWORD n = 1024;
    BOOL ok;
    if (!h) return FALSE;
    ok = QueryFullProcessImageNameW(h, 0, path, &n);
    CloseHandle(h);
    if (!ok) return FALSE;
    _wcslwr(path);
    return wcsstr(path, g_match) != NULL;
}

static BOOL CALLBACK each_window(HWND w, LPARAM lp)
{
    DWORD pid = 0;
    RECT r;
    LONGLONG area;
    (void)lp;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == GetCurrentProcessId() || !image_matches(pid)) return TRUE;

    switch (g_cmd) {
    case CMD_HIDE:
        if (IsWindowVisible(w)) {
            ShowWindow(w, SW_HIDE);
            g_count++;
        }
        break;
    case CMD_SHOW:
        GetWindowRect(w, &r);
        if (GetWindowTextLengthW(w) > 0 && r.right - r.left > 50 && r.bottom - r.top > 50) {
            ShowWindow(w, SW_SHOWNORMAL);
            SetForegroundWindow(w);
            g_count++;
        }
        break;
    case CMD_FOCUS:
        if (!IsWindowVisible(w) && !IsIconic(w)) break;
        GetWindowRect(w, &r);
        area = (LONGLONG)(r.right - r.left) * (LONGLONG)(r.bottom - r.top);
        if (IsIconic(w)) area = 1; /* a minimised window still counts */
        if (!g_best || area > g_best_area) {
            g_best = w;
            g_best_area = area;
        }
        break;
    }
    return TRUE;
}

/* ── flush ───────────────────────────────────────────────────────────── */

/* Stubs, assembled from (intel syntax):
 *   x64: push rbx; push rsi; sub rsp,0x28; mov rsi,rcx; mov rbx,[rsi]; add rsi,8;
 *        L: test rbx,rbx; jz E; mov rcx,-1; mov rdx,[rsi]; mov r8,[rsi+8];
 *        movabs rax,<NtFlushInstructionCache>; call rax; add rsi,16; dec rbx; jmp L;
 *        E: add rsp,0x28; pop rsi; pop rbx; xor eax,eax; ret
 *   x86: push ebp; mov ebp,esp; push esi; push edi; mov esi,[ebp+8]; mov edi,[esi];
 *        add esi,4; L: test edi,edi; jz E; push [esi+4]; push [esi]; push -1;
 *        mov eax,<NtFlushInstructionCache>; call eax; add esi,8; dec edi; jmp L;
 *        E: pop edi; pop esi; pop ebp; xor eax,eax; ret 4
 * Data (thread parameter): count, then (address, size) pairs, pointer-sized. */
#ifdef _WIN64
static const unsigned char STUB[] = {
    0x53, 0x56, 0x48, 0x83, 0xec, 0x28, 0x48, 0x89, 0xce, 0x48, 0x8b, 0x1e, 0x48, 0x83, 0xc6, 0x08,
    0x48, 0x85, 0xdb, 0x74, 0x23, 0x48, 0xc7, 0xc1, 0xff, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x16, 0x4c,
    0x8b, 0x46, 0x08, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0x48,
    0x83, 0xc6, 0x10, 0x48, 0xff, 0xcb, 0xeb, 0xd8, 0x48, 0x83, 0xc4, 0x28, 0x5e, 0x5b, 0x31, 0xc0,
    0xc3,
};
#define STUB_FN_AT 0x25
#else
static const unsigned char STUB[] = {
    0x55, 0x89, 0xe5, 0x56, 0x57, 0x8b, 0x75, 0x08, 0x8b, 0x3e, 0x83, 0xc6, 0x04, 0x85, 0xff, 0x74,
    0x14, 0xff, 0x76, 0x04, 0xff, 0x36, 0x6a, 0xff, 0xb8, 0, 0, 0, 0, 0xff, 0xd0, 0x83,
    0xc6, 0x08, 0x4f, 0xeb, 0xe8, 0x5f, 0x5e, 0x5d, 0x31, 0xc0, 0xc2, 0x04, 0x00,
};
#define STUB_FN_AT 0x19
#endif

#define MAX_RANGES 256

/* Flushes the game's own modules in one process of our bitness. 0 on success. */
static int flush_process(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION
                           | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, pid);
    HMODULE mods[1024], ntdll_local = GetModuleHandleW(L"ntdll.dll");
    DWORD needed = 0, i, n;
    ULONG_PTR fn = (ULONG_PTR)GetProcAddress(ntdll_local, "NtFlushInstructionCache");
    ULONG_PTR data[1 + 2 * MAX_RANGES];
    ULONG_PTR count = 0, total = 0;
    unsigned char stub[sizeof(STUB)];
    unsigned char *mem;
    HANDLE th;
    DWORD wait;
    int rc = 4;

    if (!h) { printf("flush %lu: cannot open the process (%lu)\n", pid, GetLastError()); return 4; }
    if (!fn) { printf("flush %lu: no NtFlushInstructionCache\n", pid); CloseHandle(h); return 4; }
    if (!K32EnumProcessModulesEx(h, mods, sizeof(mods), &needed, LIST_MODULES_DEFAULT)) {
        printf("flush %lu: cannot list modules (%lu)\n", pid, GetLastError());
        CloseHandle(h);
        return 4;
    }
    n = needed / sizeof(HMODULE);
    if (n > 1024) n = 1024;
    for (i = 0; i < n; i++) {
        wchar_t path[MAX_PATH], low[MAX_PATH];
        MODULEINFO mi;
        if (!K32GetModuleFileNameExW(h, mods[i], path, MAX_PATH)) continue;
        wcsncpy(low, path, MAX_PATH - 1);
        low[MAX_PATH - 1] = 0;
        _wcslwr(low);
        if (wcsstr(low, L"\\ntdll.dll")) {
            /* the same ntdll is mapped at the same place in every process; adjust if not */
            fn = fn - (ULONG_PTR)ntdll_local + (ULONG_PTR)mods[i];
            continue;
        }
        if (wcsstr(low, L"\\windows\\") || wcsstr(low, L"\\bh_tools\\") || wcsstr(low, L"\\bh_trainer\\")) continue;
        if (!K32GetModuleInformation(h, mods[i], &mi, sizeof(mi)) || count >= MAX_RANGES) continue;
        data[1 + 2 * count] = (ULONG_PTR)mi.lpBaseOfDll;
        data[2 + 2 * count] = mi.SizeOfImage;
        total += mi.SizeOfImage;
        count++;
        wprintf(L"flush %lu: %ls (%lu KB)\n", pid, path, (unsigned long)(mi.SizeOfImage >> 10));
    }
    data[0] = count;
    if (!count) { printf("flush %lu: no game modules\n", pid); CloseHandle(h); return 4; }

    memcpy(stub, STUB, sizeof(STUB));
    memcpy(stub + STUB_FN_AT, &fn, sizeof(fn));
    mem = VirtualAllocEx(h, NULL, 0x1000 + sizeof(data), MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) { printf("flush %lu: cannot allocate (%lu)\n", pid, GetLastError()); CloseHandle(h); return 4; }
    if (WriteProcessMemory(h, mem, stub, sizeof(stub), NULL)
            && WriteProcessMemory(h, mem + 0x1000, data, sizeof(ULONG_PTR) * (1 + 2 * count), NULL)) {
        th = CreateRemoteThread(h, NULL, 0, (LPTHREAD_START_ROUTINE)mem, mem + 0x1000, 0, NULL);
        if (th) {
            wait = WaitForSingleObject(th, 15000);
            CloseHandle(th);
            if (wait == WAIT_OBJECT_0) {
                printf("flush %lu: done, %lu modules, %lu MB\n", pid, (unsigned long)count,
                       (unsigned long)(total >> 20));
                rc = 0;
            } else {
                printf("flush %lu: the flush thread didn't finish\n", pid);
            }
        } else {
            printf("flush %lu: cannot start a thread (%lu)\n", pid, GetLastError());
        }
    } else {
        printf("flush %lu: cannot write (%lu)\n", pid, GetLastError());
    }
    if (rc == 0) VirtualFreeEx(h, mem, 0, MEM_RELEASE); /* a stuck thread may still run it: leave it */
    CloseHandle(h);
    return rc;
}

#ifdef _WIN64
/* A 32-bit game: run bh_winctl32.exe from our folder for that one process. */
static int flush_with_32bit(DWORD pid)
{
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 64], *slash;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 4;
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    slash = wcsrchr(exe, L'\\');
    if (!slash) return 4;
    wcscpy(slash + 1, L"bh_winctl32.exe");
    swprintf(cmd, MAX_PATH + 64, L"\"%ls\" flush-pid %lu", exe, pid);
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        printf("flush %lu: cannot start bh_winctl32.exe (%lu)\n", pid, GetLastError());
        return 4;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}
#endif

static int flush_matching(void)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe;
    int found = 0, ok = 0;
    if (snap == INVALID_HANDLE_VALUE) return 4;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            HANDLE h;
            BOOL wow = FALSE;
            if (pe.th32ProcessID == GetCurrentProcessId() || !image_matches(pe.th32ProcessID)) continue;
            found++;
            h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (h) {
                IsWow64Process(h, &wow);
                CloseHandle(h);
            }
#ifdef _WIN64
            if (wow) {
                if (flush_with_32bit(pe.th32ProcessID) == 0) ok++;
                continue;
            }
#else
            if (!wow) {
                printf("flush %lu: a 64-bit process needs bh_winctl.exe\n", pe.th32ProcessID);
                continue;
            }
#endif
            if (flush_process(pe.th32ProcessID) == 0) ok++;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (!found) printf("flush: no process matches\n");
    return !found ? 1 : ok ? 0 : 4;
}

int wmain(int argc, wchar_t **argv)
{
    if (argc < 3) return 2;
    if (!_wcsicmp(argv[1], L"flush-pid")) return flush_process((DWORD)wcstoul(argv[2], NULL, 10));
    if (!_wcsicmp(argv[1], L"hide")) g_cmd = CMD_HIDE;
    else if (!_wcsicmp(argv[1], L"show")) g_cmd = CMD_SHOW;
    else if (!_wcsicmp(argv[1], L"focus")) g_cmd = CMD_FOCUS;
    else if (!_wcsicmp(argv[1], L"flush")) g_cmd = CMD_FLUSH;
    else return 2;
    wcsncpy(g_match, argv[2], 511);
    g_match[511] = 0;
    _wcslwr(g_match);

    if (g_cmd == CMD_FLUSH) {
        int r = flush_matching();
        fflush(stdout);
        return r;
    }

    EnumWindows(each_window, 0);

    if (g_cmd == CMD_FOCUS && g_best) {
        if (IsIconic(g_best)) ShowWindow(g_best, SW_RESTORE);
        else ShowWindow(g_best, SW_SHOW);
        BringWindowToTop(g_best);
        SetForegroundWindow(g_best);
        g_count = 1;
    }
    return g_count > 0 ? 0 : 1;
}
