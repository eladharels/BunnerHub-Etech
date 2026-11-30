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
 *   bh_winctl snap  <match>   fingerprint the game's code (before a cheat key press)
 *   bh_winctl flush <match>   flush the translated code that changed since "snap"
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
 * BTCpuNotifyFlushInstructionCache2) and it drops those translations.
 * "snap" saves a hash of every 4 KB page of executable memory in the game's own
 * modules (not Windows' DLLs) to snap_<pid>.bin next to this exe; "flush"
 * hashes them again and, for the pages that changed (the trainer's patches),
 * copies a tiny stub into the game that calls NtFlushInstructionCache(current
 * process, page, size), runs it there with CreateRemoteThread and waits.
 * Flushing only the patched pages keeps the emulator's work (and risk) small;
 * nothing changed, nothing is flushed. The helper must have the target's
 * bitness: the 64-bit build hands 32-bit games to bh_winctl32.exe (same folder).
 * Exit codes for snap/flush: 0 done, 1 no process matched, 4 failed,
 * 5 nothing changed, 6 no snapshot. Each step is printed (winctl.log).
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
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum { CMD_HIDE, CMD_SHOW, CMD_FOCUS, CMD_SNAP, CMD_FLUSH };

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

/*
 * Notes for winctl.log. Wine doesn't always hand a console program's output to
 * the app, so each line also goes to winctl-steps.log next to this exe (opened
 * per line, so the 32-bit helper can add to it too and nothing is lost if the
 * helper is stopped); the app copies it into logs/winctl.log.
 */
static void note_line(const wchar_t *line)
{
    wchar_t path[MAX_PATH], *slash;
    SYSTEMTIME t;
    FILE *f;
    fputws(line, stdout);
    GetModuleFileNameW(NULL, path, MAX_PATH);
    slash = wcsrchr(path, L'\\');
    if (!slash) return;
    wcscpy(slash + 1, L"winctl-steps.log");
    f = _wfopen(path, L"a");
    if (!f) return;
    GetLocalTime(&t);
    fwprintf(f, L"%02u:%02u:%02u.%03u %ls", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, line);
    fclose(f);
}

static void wout(const wchar_t *fmt, ...)
{
    wchar_t buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 1023, fmt, ap);
    va_end(ap);
    buf[1023] = 0;
    note_line(buf);
}

static void out(const char *fmt, ...)
{
    char buf[1024];
    wchar_t w[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, 1023, fmt, ap);
    va_end(ap);
    buf[1023] = 0;
    MultiByteToWideChar(CP_ACP, 0, buf, -1, w, 1024);
    w[1023] = 0;
    note_line(w);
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
#define PAGE 4096u

typedef struct { ULONG_PTR base, size; } range_t;

static const DWORD EXEC = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

static void snap_path(DWORD pid, wchar_t *out)
{
    wchar_t *slash;
    GetModuleFileNameW(NULL, out, MAX_PATH);
    slash = wcsrchr(out, L'\\');
    if (slash) swprintf(slash + 1, 40, L"snap_%lu.bin", pid);
}

/*
 * The executable memory of the game's own modules (not Windows' DLLs, not our
 * tools or the trainer), page aligned; and NtFlushInstructionCache's address
 * in the target (ntdll sits at the same place in every process; corrected by
 * the target's ntdll base if not). Returns the number of ranges, -1 on error.
 */
static int code_ranges(HANDLE h, DWORD pid, range_t *r, int max, ULONG_PTR *fn)
{
    HMODULE mods[1024], ntdll_local = GetModuleHandleW(L"ntdll.dll");
    DWORD needed = 0, i, n;
    int count = 0;
    *fn = (ULONG_PTR)GetProcAddress(ntdll_local, "NtFlushInstructionCache");
    if (!K32EnumProcessModulesEx(h, mods, sizeof(mods), &needed, LIST_MODULES_DEFAULT)) {
        out("%lu: cannot list modules (%lu)\n", pid, GetLastError());
        return -1;
    }
    n = needed / sizeof(HMODULE);
    if (n > 1024) n = 1024;
    for (i = 0; i < n; i++) {
        wchar_t path[MAX_PATH], low[MAX_PATH];
        MODULEINFO mi;
        ULONG_PTR a, end;
        int before = count;
        if (!K32GetModuleFileNameExW(h, mods[i], path, MAX_PATH)) continue;
        wcsncpy(low, path, MAX_PATH - 1);
        low[MAX_PATH - 1] = 0;
        _wcslwr(low);
        if (wcsstr(low, L"\\ntdll.dll")) {
            *fn = *fn - (ULONG_PTR)ntdll_local + (ULONG_PTR)mods[i];
            continue;
        }
        if (wcsstr(low, L"\\windows\\") || wcsstr(low, L"\\bh_tools\\") || wcsstr(low, L"\\bh_trainer\\")) continue;
        if (!K32GetModuleInformation(h, mods[i], &mi, sizeof(mi))) continue;
        a = (ULONG_PTR)mi.lpBaseOfDll;
        end = a + mi.SizeOfImage;
        while (a < end && count < max) {
            MEMORY_BASIC_INFORMATION mb;
            ULONG_PTR rb, re;
            if (!VirtualQueryEx(h, (void *)a, &mb, sizeof(mb)) || !mb.RegionSize) break;
            rb = (ULONG_PTR)mb.BaseAddress;
            re = rb + mb.RegionSize;
            if (rb < a) rb = a;
            if (re > end) re = end;
            if (mb.State == MEM_COMMIT && (mb.Protect & EXEC) && !(mb.Protect & PAGE_GUARD) && re > rb) {
                r[count].base = rb & ~(ULONG_PTR)(PAGE - 1);
                r[count].size = ((re + PAGE - 1) & ~(ULONG_PTR)(PAGE - 1)) - r[count].base;
                count++;
            }
            a = (ULONG_PTR)mb.BaseAddress + mb.RegionSize;
        }
        if (count == before && count < max) { /* no protection info: the whole module */
            r[count].base = (ULONG_PTR)mi.lpBaseOfDll;
            r[count].size = (mi.SizeOfImage + PAGE - 1) & ~(PAGE - 1);
            count++;
        }
        wout(L"%lu: module %ls, %d code range(s)\n", pid, path, count - before);
    }
    return count;
}

/* FNV-1a over each page; 0 = unreadable. */
static void hash_pages(HANDLE h, range_t rg, unsigned long long *out)
{
    static unsigned char buf[64 * 1024];
    ULONG_PTR off;
    for (off = 0; off < rg.size; off += sizeof(buf)) {
        SIZE_T want = rg.size - off < sizeof(buf) ? (SIZE_T)(rg.size - off) : sizeof(buf), got = 0, p;
        BOOL ok = ReadProcessMemory(h, (void *)(rg.base + off), buf, want, &got) && got == want;
        for (p = 0; p < want; p += PAGE) {
            unsigned long long x = 1469598103934665603ULL;
            SIZE_T k;
            if (ok) {
                for (k = 0; k < PAGE; k++) x = (x ^ buf[p + k]) * 1099511628211ULL;
                if (!x) x = 1;
            } else {
                x = 0;
            }
            out[(off + p) / PAGE] = x;
        }
    }
}

static HANDLE open_target(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION
                           | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, pid);
    if (!h) out("%lu: cannot open the process (%lu)\n", pid, GetLastError());
    return h;
}

/* snap: hash the game's code pages into snap_<pid>.bin. */
static int snap_process(DWORD pid)
{
    static range_t r[MAX_RANGES];
    HANDLE h = open_target(pid);
    ULONG_PTR fn, pages = 0;
    wchar_t path[MAX_PATH];
    FILE *f;
    int n, i;
    if (!h) return 4;
    n = code_ranges(h, pid, r, MAX_RANGES, &fn);
    if (n <= 0) { CloseHandle(h); out("%lu: no game code found\n", pid); return 4; }
    snap_path(pid, path);
    f = _wfopen(path, L"wb");
    if (!f) { CloseHandle(h); out("%lu: cannot write the snapshot\n", pid); return 4; }
    fwrite("BHS2", 1, 4, f);
    fwrite(&n, sizeof(n), 1, f);
    for (i = 0; i < n; i++) {
        unsigned long long *hs = malloc((r[i].size / PAGE) * sizeof(unsigned long long));
        if (!hs) continue;
        hash_pages(h, r[i], hs);
        fwrite(&r[i], sizeof(range_t), 1, f);
        fwrite(hs, sizeof(unsigned long long), r[i].size / PAGE, f);
        pages += r[i].size / PAGE;
        free(hs);
    }
    fclose(f);
    CloseHandle(h);
    out("%lu: snapshot of %lu code pages (%lu KB)\n", pid, (unsigned long)pages, (unsigned long)(pages * 4));
    return 0;
}

/* Runs the stub in the target for the given ranges; 0 when it finished. */
static int run_flush(HANDLE h, DWORD pid, ULONG_PTR fn, range_t *r, int n)
{
    ULONG_PTR data[1 + 2 * MAX_RANGES];
    unsigned char stub[sizeof(STUB)];
    unsigned char *mem;
    HANDLE th;
    DWORD wait;
    int i, rc = 4;
    data[0] = n;
    for (i = 0; i < n; i++) {
        data[1 + 2 * i] = r[i].base;
        data[2 + 2 * i] = r[i].size;
    }
    memcpy(stub, STUB, sizeof(STUB));
    memcpy(stub + STUB_FN_AT, &fn, sizeof(fn));
    mem = VirtualAllocEx(h, NULL, 0x1000 + sizeof(data), MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) { out("%lu: cannot allocate (%lu)\n", pid, GetLastError()); return 4; }
    if (!WriteProcessMemory(h, mem, stub, sizeof(stub), NULL)
            || !WriteProcessMemory(h, mem + 0x1000, data, sizeof(ULONG_PTR) * (1 + 2 * n), NULL)) {
        out("%lu: cannot write the stub (%lu)\n", pid, GetLastError());
        return 4;
    }
    out("%lu: starting the flush in the game (%d range(s), NtFlushInstructionCache at %p)\n", pid, n, (void *)fn);
    th = CreateRemoteThread(h, NULL, 0, (LPTHREAD_START_ROUTINE)mem, mem + 0x1000, 0, NULL);
    if (!th) { out("%lu: cannot start a thread (%lu)\n", pid, GetLastError()); return 4; }
    wait = WaitForSingleObject(th, 15000);
    CloseHandle(th);
    if (wait == WAIT_OBJECT_0) {
        out("%lu: flush finished\n", pid);
        rc = 0;
        VirtualFreeEx(h, mem, 0, MEM_RELEASE); /* a stuck thread may still run it: only when done */
    } else {
        out("%lu: the flush thread didn't finish\n", pid);
    }
    return rc;
}

/* flush: the pages that changed since snap. */
static int flush_process(DWORD pid)
{
    static range_t changed[MAX_RANGES];
    HANDLE h;
    wchar_t path[MAX_PATH];
    FILE *f;
    char magic[4];
    int n = 0, i, nc = 0, rc;
    ULONG_PTR fn, pages = 0;
    static range_t dummy[MAX_RANGES];

    snap_path(pid, path);
    f = _wfopen(path, L"rb");
    if (!f) { out("%lu: no snapshot to compare with\n", pid); return 6; }
    h = open_target(pid);
    if (!h) { fclose(f); return 4; }
    if (code_ranges(h, pid, dummy, MAX_RANGES, &fn) < 0) { fclose(f); CloseHandle(h); return 4; }
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "BHS2", 4) || fread(&n, sizeof(n), 1, f) != 1) n = 0;
    for (i = 0; i < n; i++) {
        range_t rg;
        unsigned long long *old, *now;
        ULONG_PTR np, k;
        if (fread(&rg, sizeof(rg), 1, f) != 1) break;
        np = rg.size / PAGE;
        old = malloc(np * sizeof(unsigned long long));
        now = malloc(np * sizeof(unsigned long long));
        if (!old || !now || fread(old, sizeof(unsigned long long), np, f) != np) { free(old); free(now); break; }
        hash_pages(h, rg, now);
        for (k = 0; k < np; k++) {
            ULONG_PTR a = rg.base + k * PAGE;
            if (!old[k] || !now[k] || old[k] == now[k]) continue;
            pages++;
            if (nc > 0 && changed[nc - 1].base + changed[nc - 1].size == a) {
                changed[nc - 1].size += PAGE;
            } else if (nc < MAX_RANGES) {
                changed[nc].base = a;
                changed[nc].size = PAGE;
                nc++;
            } else { /* too many separate patches: widen the last range */
                changed[nc - 1].size = a + PAGE - changed[nc - 1].base;
            }
            out("%lu: code changed at %p\n", pid, (void *)a);
        }
        free(old);
        free(now);
    }
    fclose(f);
    if (!nc) {
        CloseHandle(h);
        out("%lu: no code changed since the snapshot (nothing to flush)\n", pid);
        return 5;
    }
    out("%lu: %lu changed page(s) in %d range(s)\n", pid, (unsigned long)pages, nc);
    rc = run_flush(h, pid, fn, changed, nc);
    CloseHandle(h);
    return rc;
}

#ifdef _WIN64
/* A 32-bit game: run bh_winctl32.exe from our folder for that one process. */
static int run_32bit(const wchar_t *cmd, DWORD pid)
{
    wchar_t exe[MAX_PATH], line[MAX_PATH + 64], *slash;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 4;
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    slash = wcsrchr(exe, L'\\');
    if (!slash) return 4;
    wcscpy(slash + 1, L"bh_winctl32.exe");
    swprintf(line, MAX_PATH + 64, L"\"%ls\" %ls %lu", exe, cmd, pid);
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(exe, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        out("%lu: cannot start bh_winctl32.exe (%lu)\n", pid, GetLastError());
        return 4;
    }
    WaitForSingleObject(pi.hProcess, 40000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}
#endif

/* snap / flush every process whose image path matches; the first result that isn't "not found" wins. */
static int each_match(int flush)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe;
    int found = 0, rc = 1;
    if (snap == INVALID_HANDLE_VALUE) return 4;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            HANDLE h;
            BOOL wow = FALSE;
            int r;
            if (pe.th32ProcessID == GetCurrentProcessId() || !image_matches(pe.th32ProcessID)) continue;
            found++;
            h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (h) {
                IsWow64Process(h, &wow);
                CloseHandle(h);
            }
            wout(L"%lu: %ls (%ls)\n", pe.th32ProcessID, pe.szExeFile, wow ? L"32-bit" : L"64-bit");
#ifdef _WIN64
            if (wow) {
                r = run_32bit(flush ? L"flush-pid" : L"snap-pid", pe.th32ProcessID);
            } else
#else
            if (!wow) {
                out("%lu: a 64-bit process needs bh_winctl.exe\n", pe.th32ProcessID);
                r = 4;
            } else
#endif
            {
                r = flush ? flush_process(pe.th32ProcessID) : snap_process(pe.th32ProcessID);
            }
            if (rc == 1 || r == 0) rc = r;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (!found) out("no process matches\n");
    return rc;
}

int wmain(int argc, wchar_t **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0); /* every line reaches winctl.log at once */
    if (argc < 3) return 2;
    if (!_wcsicmp(argv[1], L"snap-pid")) return snap_process((DWORD)wcstoul(argv[2], NULL, 10));
    if (!_wcsicmp(argv[1], L"flush-pid")) return flush_process((DWORD)wcstoul(argv[2], NULL, 10));
    if (!_wcsicmp(argv[1], L"hide")) g_cmd = CMD_HIDE;
    else if (!_wcsicmp(argv[1], L"show")) g_cmd = CMD_SHOW;
    else if (!_wcsicmp(argv[1], L"focus")) g_cmd = CMD_FOCUS;
    else if (!_wcsicmp(argv[1], L"snap")) g_cmd = CMD_SNAP;
    else if (!_wcsicmp(argv[1], L"flush")) g_cmd = CMD_FLUSH;
    else return 2;
    wcsncpy(g_match, argv[2], 511);
    g_match[511] = 0;
    _wcslwr(g_match);

    if (g_cmd == CMD_SNAP || g_cmd == CMD_FLUSH) {
        out("bh_winctl %ls %ls\n", argv[1], argv[2]);
        return each_match(g_cmd == CMD_FLUSH);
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
