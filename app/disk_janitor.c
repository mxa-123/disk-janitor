#define _WIN32_WINNT 0x0A00
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#ifndef PBS_MARQUEE
#define PBS_MARQUEE 0x08
#endif

#define APP_TITLE L"disk-janitor \u00b7 C \u76d8\u6e05\u7406"

/* Resource IDs (must match app.rc). */
#define IDR_ENGINE 101
#define IDR_CONFIG 102

/* Control IDs. */
#define IDC_SCAN          1001
#define IDC_CLEAN         1002
#define IDC_CHK_RECYCLE   1003
#define IDC_CHK_RESIDUAL  1004
#define IDC_BTN_CONFIG    1005
#define IDC_BTN_DATA      1006
#define IDC_SUMMARY       1007
#define IDC_LIST          1008
#define IDC_STATUS        1009
#define IDC_DATA_PATH     1010
#define IDC_FREE          1011
#define IDC_USAGE         1012
#define IDC_BAR           1013
#define IDC_TITLE         1014
#define IDC_SUBTITLE      1015
#define IDC_BUSYBAR       1016

#define WM_APP_DONE (WM_APP + 1)

#define BG_R 244
#define BG_G 247
#define BG_B 251

static HINSTANCE g_inst;
static HWND g_hwnd;
static HWND g_hTitle, g_hSub, g_hFree, g_hUsage, g_hBar, g_hBusyBar;
static HWND g_hScan, g_hClean, g_hChkRecycle, g_hChkResidual;
static HWND g_hBtnConfig, g_hBtnData, g_hSummary, g_hList, g_hStatus, g_hDataPath;
static HFONT g_fTitle, g_fSub, g_fFree, g_fSmall, g_fBtn, g_fSummary, g_fList, g_fStatus;
static HBRUSH g_brBg;
static int g_dpi = 96;

static BOOL g_busy = FALSE;
static BOOL g_pendingClean = FALSE;
static BOOL g_scannedThisSession = FALSE;
static BOOL g_hasReport = FALSE;
static BOOL g_modeApply = FALSE;

static wchar_t g_exeDir[MAX_PATH];
static wchar_t g_dataDir[MAX_PATH];
static wchar_t g_configPath[MAX_PATH];
static wchar_t g_enginePath[MAX_PATH];
static wchar_t g_reportPath[MAX_PATH];
static wchar_t g_logPath[MAX_PATH];
static wchar_t g_summaryPath[MAX_PATH];

static double g_freeBefore = 0, g_freeAfter = 0, g_freed = 0, g_estMB = 0;
static long long g_totalFiles = 0, g_totalBytes = 0;
static int g_errorCount = 0;
static int g_residCount = 0;
static wchar_t g_resid[3][300];

typedef struct {
    wchar_t name[64];
    wchar_t label[96];
} LabelEntry;
static LabelEntry g_labels[80];
static int g_labelCount = 0;

typedef struct {
    BOOL apply;
    BOOL recycle;
    BOOL residual;
} WorkerArg;

/* ------------------------------------------------------------------ utils */
static int S(int v) { return MulDiv(v, g_dpi, 96); }

static void SetFont(HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE); }

static HFONT MakeFont(int px, int weight)
{
    return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

static BOOL FileExistsW(const wchar_t *path)
{
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static void Utf8ToWide(const char *src, wchar_t *dst, int cch)
{
    if (cch <= 0) return;
    dst[0] = 0;
    if (!src) return;
    if (MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, cch) == 0)
        MultiByteToWideChar(CP_ACP, 0, src, -1, dst, cch);
}

static BOOL WriteAllBytes(const wchar_t *path, const void *data, DWORD size)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data, size, &written, NULL);
    CloseHandle(h);
    return ok && written == size;
}

static BOOL ExtractResToFile(DWORD resId, const wchar_t *path)
{
    HRSRC hr = FindResourceW(NULL, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hr) return FALSE;
    DWORD sz = SizeofResource(NULL, hr);
    HGLOBAL hg = LoadResource(NULL, hr);
    if (!hg) return FALSE;
    const void *data = LockResource(hg);
    if (!data) return FALSE;
    return WriteAllBytes(path, data, sz);
}

static void FormatSize(double bytes, wchar_t *out, int cch)
{
    static const wchar_t *units[] = { L"B", L"KB", L"MB", L"GB", L"TB" };
    int i = 0;
    if (bytes < 0) bytes = 0;
    while (bytes >= 1024.0 && i < 4) { bytes /= 1024.0; i++; }
    if (i == 0) swprintf(out, cch, L"%.0f %ls", bytes, units[i]);
    else swprintf(out, cch, L"%.1f %ls", bytes, units[i]);
}

static const wchar_t *LabelFor(const wchar_t *name)
{
    int i;
    for (i = 0; i < g_labelCount; i++) {
        if (wcscmp(g_labels[i].name, name) == 0) return g_labels[i].label;
    }
    return name;
}

/* ------------------------------------------------------------------ paths */
static void BuildPaths(void)
{
    wchar_t tmp[MAX_PATH];
    wchar_t env[MAX_PATH];

    GetModuleFileNameW(NULL, g_exeDir, MAX_PATH);
    wchar_t *slash = wcsrchr(g_exeDir, L'\\');
    if (slash) *slash = 0;

    if (GetEnvironmentVariableW(L"LOCALAPPDATA", env, MAX_PATH) == 0 || env[0] == 0) {
        swprintf(env, MAX_PATH, L"%ls", g_exeDir);
    }
    swprintf(g_dataDir, MAX_PATH, L"%ls\\disk-janitor", env);
    CreateDirectoryW(g_dataDir, NULL);

    swprintf(tmp, MAX_PATH, L"%ls\\engine", g_dataDir);
    CreateDirectoryW(tmp, NULL);
    swprintf(tmp, MAX_PATH, L"%ls\\engine\\scripts", g_dataDir);
    CreateDirectoryW(tmp, NULL);

    swprintf(g_enginePath, MAX_PATH, L"%ls\\engine\\scripts\\clean-drive.ps1", g_dataDir);
    ExtractResToFile(IDR_ENGINE, g_enginePath);

    swprintf(g_reportPath, MAX_PATH, L"%ls\\report.json", g_dataDir);
    swprintf(g_logPath, MAX_PATH, L"%ls\\clean.log", g_dataDir);
    swprintf(g_summaryPath, MAX_PATH, L"%ls\\summary.txt", g_dataDir);

    /* Editable config: prefer next to the exe, fall back to data dir. */
    swprintf(tmp, MAX_PATH, L"%ls\\config", g_exeDir);
    CreateDirectoryW(tmp, NULL);
    swprintf(g_configPath, MAX_PATH, L"%ls\\config\\targets.json", g_exeDir);
    if (!FileExistsW(g_configPath)) {
        if (!ExtractResToFile(IDR_CONFIG, g_configPath)) {
            swprintf(tmp, MAX_PATH, L"%ls\\config", g_dataDir);
            CreateDirectoryW(tmp, NULL);
            swprintf(g_configPath, MAX_PATH, L"%ls\\config\\targets.json", g_dataDir);
            if (!FileExistsW(g_configPath)) ExtractResToFile(IDR_CONFIG, g_configPath);
        }
    }
}

static BOOL ExtractJsonString(const wchar_t *line, const wchar_t *key, wchar_t *out, int cch)
{
    wchar_t pat[64];
    swprintf(pat, 64, L"\"%ls\"", key);
    const wchar_t *p = wcsstr(line, pat);
    if (!p) return FALSE;
    p += wcslen(pat);
    while (*p && *p != L':') p++;
    if (*p != L':') return FALSE;
    p++;
    while (*p && *p != L'"') p++;
    if (*p != L'"') return FALSE;
    p++;
    int i = 0;
    while (*p && *p != L'"' && *p != L'\r' && *p != L'\n' && i < cch - 1) out[i++] = *p++;
    out[i] = 0;
    return i > 0;
}

static void LoadLabels(void)
{
    g_labelCount = 0;
    HANDLE h = CreateFileW(g_configPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD sz = GetFileSize(h, NULL);
    if (sz == 0 || sz > 1024 * 1024) { CloseHandle(h); return; }
    char *raw = (char *)malloc(sz + 1);
    if (!raw) { CloseHandle(h); return; }
    DWORD rd = 0;
    ReadFile(h, raw, sz, &rd, NULL);
    raw[rd] = 0;
    CloseHandle(h);

    char *start = raw;
    if (rd >= 3 && (unsigned char)start[0] == 0xEF && (unsigned char)start[1] == 0xBB &&
        (unsigned char)start[2] == 0xBF) start += 3;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, start, -1, NULL, 0);
    wchar_t *wbuf = (wchar_t *)malloc(sizeof(wchar_t) * (wlen + 1));
    if (!wbuf) { free(raw); return; }
    MultiByteToWideChar(CP_UTF8, 0, start, -1, wbuf, wlen);
    free(raw);

    wchar_t *p = wbuf;
    while (*p && g_labelCount < 80) {
        wchar_t *line = p;
        while (*p && *p != L'\n' && *p != L'\r') p++;
        if (*p) { *p = 0; p++; if (*p == L'\n') p++; }
        wchar_t name[64], label[96];
        if (ExtractJsonString(line, L"name", name, 64) &&
            ExtractJsonString(line, L"label", label, 96)) {
            wcscpy(g_labels[g_labelCount].name, name);
            wcscpy(g_labels[g_labelCount].label, label);
            g_labelCount++;
        }
    }
    free(wbuf);
}

/* ------------------------------------------------------------------ summary */
static wchar_t *NextLine(wchar_t **pp)
{
    wchar_t *p = *pp;
    if (!p || !*p) return NULL;
    wchar_t *start = p;
    while (*p && *p != L'\n' && *p != L'\r') p++;
    if (*p) { *p = 0; p++; if (*p == L'\n') p++; }
    *pp = p;
    return start;
}

static void AddTargetRow(const wchar_t *rec)
{
    wchar_t copy[512];
    wcsncpy(copy, rec, 511);
    copy[511] = 0;

    wchar_t *name = copy;
    wchar_t *p = wcschr(copy, L'|');
    if (!p) return;
    *p++ = 0;
    wchar_t *files = p;
    p = wcschr(p, L'|');
    if (!p) return;
    *p++ = 0;
    wchar_t *bytes = p;
    p = wcschr(p, L'|');
    if (!p) return;
    *p++ = 0;
    wchar_t *kind = p;

    long long nFiles = _wtoi64(files);
    long long nBytes = _wtoi64(bytes);
    g_totalFiles += nFiles;
    g_totalBytes += nBytes;

    wchar_t sbuf[64], sizebuf[64];
    swprintf(sbuf, 64, L"%lld", nFiles);
    FormatSize((double)nBytes, sizebuf, 64);

    const wchar_t *label = LabelFor(name);
    const wchar_t *kindLabel = wcscmp(kind, L"mirror") == 0 ? L"整个目录" : L"匹配文件";

    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = ListView_GetItemCount(g_hList);
    it.pszText = (LPWSTR)label;
    int idx = ListView_InsertItem(g_hList, &it);
    if (idx >= 0) {
        ListView_SetItemText(g_hList, idx, 1, sbuf);
        ListView_SetItemText(g_hList, idx, 2, sizebuf);
        ListView_SetItemText(g_hList, idx, 3, (LPWSTR)kindLabel);
    }
}

static BOOL LoadSummary(void)
{
    HANDLE h = CreateFileW(g_summaryPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    DWORD sz = GetFileSize(h, NULL);
    if (sz == 0 || sz > 1024 * 1024) { CloseHandle(h); return FALSE; }
    char *raw = (char *)malloc(sz + 1);
    if (!raw) { CloseHandle(h); return FALSE; }
    DWORD rd = 0;
    ReadFile(h, raw, sz, &rd, NULL);
    raw[rd] = 0;
    CloseHandle(h);

    char *start = raw;
    if (rd >= 3 && (unsigned char)start[0] == 0xEF && (unsigned char)start[1] == 0xBB &&
        (unsigned char)start[2] == 0xBF) start += 3;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, start, -1, NULL, 0);
    wchar_t *wbuf = (wchar_t *)malloc(sizeof(wchar_t) * (wlen + 1));
    if (!wbuf) { free(raw); return FALSE; }
    MultiByteToWideChar(CP_UTF8, 0, start, -1, wbuf, wlen);
    free(raw);

    g_hasReport = FALSE;
    g_modeApply = FALSE;
    g_totalFiles = 0;
    g_totalBytes = 0;
    g_errorCount = 0;
    g_residCount = 0;
    g_freeBefore = g_freeAfter = g_freed = g_estMB = 0;
    ListView_DeleteAllItems(g_hList);

    wchar_t *p = wbuf;
    wchar_t *line;
    BOOL sawMode = FALSE;
    while ((line = NextLine(&p)) != NULL) {
        if (!line[0]) continue;
        if (wcsncmp(line, L"mode=", 5) == 0) {
            g_modeApply = wcscmp(line + 5, L"apply") == 0;
            sawMode = TRUE;
        } else if (wcsncmp(line, L"freeGBBefore=", 13) == 0) {
            g_freeBefore = _wtof(line + 13);
        } else if (wcsncmp(line, L"freeGBAfter=", 12) == 0) {
            g_freeAfter = _wtof(line + 12);
        } else if (wcsncmp(line, L"freedGB=", 8) == 0) {
            g_freed = _wtof(line + 8);
        } else if (wcsncmp(line, L"estimatedMB=", 12) == 0) {
            g_estMB = _wtof(line + 12);
        } else if (wcsncmp(line, L"target=", 7) == 0) {
            AddTargetRow(line + 7);
        } else if (wcsncmp(line, L"residual=", 9) == 0) {
            if (g_residCount < 3) {
                wcsncpy(g_resid[g_residCount], line + 9, 299);
                g_resid[g_residCount][299] = 0;
                g_residCount++;
            }
        } else if (wcsncmp(line, L"error=", 6) == 0) {
            g_errorCount++;
        }
    }
    free(wbuf);
    g_hasReport = sawMode;
    return g_hasReport;
}

static void UpdateSummaryUI(BOOL startup)
{
    wchar_t buf[512];
    wchar_t szbuf[64];
    int n = ListView_GetItemCount(g_hList);
    const wchar_t *prefix = startup ? L"上次记录 · " : L"";

    if (g_modeApply) {
        swprintf(buf, 512, L"%ls清理完成：C 盘可用 %.1f GB → %.1f GB（%+.1f GB）",
                 prefix, g_freeBefore, g_freeAfter, g_freed);
    } else {
        FormatSize((double)g_totalBytes, szbuf, 64);
        swprintf(buf, 512, L"%ls扫描完成（没有删除任何东西）：%d 项，%lld 个文件，约 %ls",
                 prefix, n, g_totalFiles, szbuf);
    }
    if (g_errorCount > 0) {
        wchar_t ebuf[96];
        swprintf(ebuf, 96, L" · %d 条警告（详见日志）", g_errorCount);
        wcscat(buf, ebuf);
    }
    SetWindowTextW(g_hSummary, buf);

    if (g_residCount > 0 && !g_modeApply) {
        wchar_t rbuf[96];
        swprintf(rbuf, 96, L" · 另有 %d 个残留目录仅提示", g_residCount);
        wcscat(buf, rbuf);
        SetWindowTextW(g_hSummary, buf);
    }
}

static void RefreshDisk(void)
{
    ULARGE_INTEGER freeb, totalb, totalfree;
    if (GetDiskFreeSpaceExW(L"C:\\", &freeb, &totalb, &totalfree)) {
        double freeGb = (double)freeb.QuadPart / 1073741824.0;
        double totalGb = (double)totalb.QuadPart / 1073741824.0;
        double used = totalGb > 0 ? (totalGb - freeGb) / totalGb : 0;
        wchar_t buf[128];
        swprintf(buf, 128, L"%.1f GB 可用", freeGb);
        SetWindowTextW(g_hFree, buf);
        swprintf(buf, 128, L"C 盘共 %.0f GB，已用 %.0f%%", totalGb, used * 100.0);
        SetWindowTextW(g_hUsage, buf);
        SendMessageW(g_hBar, PBM_SETPOS, (WPARAM)(int)(used * 100.0), 0);
    }
}

/* ------------------------------------------------------------------ engine */
static int FindPowerShell(wchar_t *out, int cch)
{
    wchar_t sysroot[MAX_PATH];
    if (GetEnvironmentVariableW(L"SystemRoot", sysroot, MAX_PATH) == 0)
        wcscpy(sysroot, L"C:\\Windows");
    swprintf(out, cch, L"%ls\\System32\\WindowsPowerShell\\v1.0\\powershell.exe", sysroot);
    if (FileExistsW(out)) return 1;
    wcscpy(out, L"powershell.exe");
    return 0;
}

static DWORD WINAPI WorkerProc(LPVOID param)
{
    WorkerArg *a = (WorkerArg *)param;
    wchar_t ps[MAX_PATH];
    wchar_t cmd[4096];
    FindPowerShell(ps, MAX_PATH);

    swprintf(cmd, 4096,
             L"\"%ls\" -NoProfile -ExecutionPolicy Bypass -File \"%ls\""
             L" -ConfigPath \"%ls\" -ReportPath \"%ls\" -LogPath \"%ls\" -SummaryPath \"%ls\" -Quiet%ls%ls%ls",
             ps, g_enginePath, g_configPath, g_reportPath, g_logPath, g_summaryPath,
             a->apply ? L" -Apply" : L"",
             a->recycle ? L"" : L" -NoRecycleBin",
             a->residual ? L"" : L" -SkipResidualScan");

    int exitCode = -1;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    ZeroMemory(&pi, sizeof(pi));

    if (CreateProcessW(ps, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        exitCode = (int)code;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    BOOL apply = a->apply;
    free(a);
    PostMessageW(g_hwnd, WM_APP_DONE, (WPARAM)apply, (LPARAM)exitCode);
    return 0;
}

static void SetBusyUI(BOOL busy, const wchar_t *msg)
{
    g_busy = busy;
    EnableWindow(g_hScan, !busy);
    EnableWindow(g_hClean, !busy);
    SendMessageW(g_hBusyBar, PBM_SETMARQUEE, busy ? TRUE : FALSE, 40);
    ShowWindow(g_hBusyBar, busy ? SW_SHOW : SW_HIDE);
    if (msg) SetWindowTextW(g_hStatus, msg);
}

static void StartEngine(BOOL apply)
{
    if (g_busy) return;
    if (!FileExistsW(g_enginePath)) {
        MessageBoxW(g_hwnd, L"找不到清理引擎脚本，无法继续。", APP_TITLE, MB_ICONERROR);
        return;
    }
    SetBusyUI(TRUE, apply ? L"正在清理，请稍等…" : L"正在扫描，请稍等…");

    WorkerArg *a = (WorkerArg *)calloc(1, sizeof(WorkerArg));
    if (!a) { SetBusyUI(FALSE, L"就绪"); return; }
    a->apply = apply;
    a->recycle = IsDlgButtonChecked(g_hwnd, IDC_CHK_RECYCLE) == BST_CHECKED;
    a->residual = IsDlgButtonChecked(g_hwnd, IDC_CHK_RESIDUAL) == BST_CHECKED;

    HANDLE th = CreateThread(NULL, 0, WorkerProc, a, 0, NULL);
    if (th) CloseHandle(th);
    else { free(a); SetBusyUI(FALSE, L"就绪"); }
}

static void ConfirmClean(void)
{
    wchar_t msg[512];
    BOOL rec = IsDlgButtonChecked(g_hwnd, IDC_CHK_RECYCLE) == BST_CHECKED;
    swprintf(msg, 512,
             L"将真正删除白名单里的临时文件和缓存。\n\n预计可释放：约 %.2f GB\n%ls\n\n删除后无法恢复，确定继续吗？",
             g_estMB / 1024.0,
             rec ? L"会同时清空回收站。" : L"不会清空回收站。");
    if (MessageBoxW(g_hwnd, msg, L"确认清理",
                    MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) == IDOK) {
        StartEngine(TRUE);
    } else {
        SetWindowTextW(g_hStatus, L"已取消清理");
    }
}

static void OnScan(void)
{
    if (g_busy) return;
    g_pendingClean = FALSE;
    StartEngine(FALSE);
}

static void OnClean(void)
{
    if (g_busy) return;
    if (!g_scannedThisSession || !g_hasReport || g_modeApply) {
        g_pendingClean = TRUE;
        StartEngine(FALSE);
        return;
    }
    ConfirmClean();
}

/* ------------------------------------------------------------------ layout */
static void Layout(HWND hwnd)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    int m = S(24);

    MoveWindow(g_hTitle, m, S(14), S(420), S(40), TRUE);
    MoveWindow(g_hSub, m, S(56), S(620), S(22), TRUE);

    int rw = S(280);
    MoveWindow(g_hFree, W - m - rw, S(12), rw, S(34), TRUE);
    MoveWindow(g_hBar, W - m - rw, S(50), rw, S(12), TRUE);
    MoveWindow(g_hUsage, W - m - rw, S(66), rw, S(20), TRUE);

    int y = S(96);
    MoveWindow(g_hScan, m, y, S(210), S(34), TRUE);
    MoveWindow(g_hClean, m + S(222), y, S(96), S(34), TRUE);
    MoveWindow(g_hChkRecycle, m + S(334), y + S(6), S(128), S(24), TRUE);
    MoveWindow(g_hChkResidual, m + S(470), y + S(6), S(186), S(24), TRUE);
    MoveWindow(g_hBtnData, W - m - S(100), y + S(3), S(100), S(28), TRUE);
    MoveWindow(g_hBtnConfig, W - m - S(208), y + S(3), S(100), S(28), TRUE);

    MoveWindow(g_hSummary, m, S(142), W - 2 * m, S(26), TRUE);

    int listY = S(174);
    int listH = H - listY - S(62);
    if (listH < S(120)) listH = S(120);
    MoveWindow(g_hList, m, listY, W - 2 * m, listH, TRUE);

    int fixedCols = S(130) + S(140) + S(130);
    int firstW = (W - 2 * m - fixedCols) - S(20);
    if (firstW < S(200)) firstW = S(200);
    ListView_SetColumnWidth(g_hList, 0, firstW);

    MoveWindow(g_hBusyBar, m, H - S(42), W - 2 * m, S(6), TRUE);
    MoveWindow(g_hStatus, m, H - S(30), S(420), S(20), TRUE);
    MoveWindow(g_hDataPath, W - m - S(520), H - S(30), S(520), S(20), TRUE);
}

static HWND MakeCtrl(const wchar_t *cls, const wchar_t *text, DWORD style, DWORD exStyle,
                     int id, HFONT font)
{
    HWND h = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                             0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)id, g_inst, NULL);
    if (h && font) SetFont(h, font);
    return h;
}

static void CreateUi(HWND hwnd)
{
    g_dpi = 96;
    {
        HDC hdc = GetDC(hwnd);
        if (hdc) {
            g_dpi = GetDeviceCaps(hdc, LOGPIXELSX);
            if (g_dpi <= 0) g_dpi = 96;
            ReleaseDC(hwnd, hdc);
        }
    }

    g_fTitle = MakeFont(S(24), FW_BOLD);
    g_fSub = MakeFont(S(10), FW_NORMAL);
    g_fFree = MakeFont(S(20), FW_BOLD);
    g_fSmall = MakeFont(S(9), FW_NORMAL);
    g_fBtn = MakeFont(S(10), FW_NORMAL);
    g_fSummary = MakeFont(S(11), FW_BOLD);
    g_fList = MakeFont(S(10), FW_NORMAL);
    g_fStatus = MakeFont(S(9), FW_NORMAL);

    g_hTitle = MakeCtrl(L"STATIC", L"C 盘清理", SS_LEFT | SS_NOPREFIX, 0, IDC_TITLE, g_fTitle);
    g_hSub = MakeCtrl(L"STATIC", L"只清理临时文件和缓存；桌面、文档、系统文件一律不碰。",
                      SS_LEFT | SS_NOPREFIX, 0, IDC_SUBTITLE, g_fSub);

    g_hFree = MakeCtrl(L"STATIC", L"-- GB 可用", SS_RIGHT | SS_NOPREFIX, 0, IDC_FREE, g_fFree);
    g_hBar = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE,
                             0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)IDC_BAR, g_inst, NULL);
    SendMessageW(g_hBar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    SendMessageW(g_hBar, PBM_SETPOS, 0, 0);
    g_hUsage = MakeCtrl(L"STATIC", L"", SS_RIGHT | SS_NOPREFIX, 0, IDC_USAGE, g_fSmall);

    g_hScan = MakeCtrl(L"BUTTON", L"① 扫描（不会删任何东西）", BS_PUSHBUTTON | BS_DEFPUSHBUTTON,
                       0, IDC_SCAN, g_fBtn);
    g_hClean = MakeCtrl(L"BUTTON", L"② 清理…", BS_PUSHBUTTON, 0, IDC_CLEAN, g_fBtn);
    g_hChkRecycle = MakeCtrl(L"BUTTON", L"同时清空回收站", BS_AUTOCHECKBOX,
                             0, IDC_CHK_RECYCLE, g_fBtn);
    g_hChkResidual = MakeCtrl(L"BUTTON", L"列出大体积残留（较慢）", BS_AUTOCHECKBOX,
                              0, IDC_CHK_RESIDUAL, g_fBtn);
    g_hBtnConfig = MakeCtrl(L"BUTTON", L"打开配置", BS_PUSHBUTTON, 0, IDC_BTN_CONFIG, g_fSmall);
    g_hBtnData = MakeCtrl(L"BUTTON", L"打开报告位置", BS_PUSHBUTTON, 0, IDC_BTN_DATA, g_fSmall);

    g_hSummary = MakeCtrl(L"STATIC", L"还没有扫描过。点击「① 扫描」看看能清出多少空间。",
                          SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_SUMMARY, g_fSummary);

    g_hList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                              WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL |
                              LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                              0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)IDC_LIST, g_inst, NULL);
    SetFont(g_hList, g_fList);
    SetWindowTheme(g_hList, L"Explorer", NULL);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

    {
        struct { const wchar_t *text; int width; int fmt; } cols[4] = {
            { L"清理项",   360, LVCFMT_LEFT },
            { L"文件数",   130, LVCFMT_RIGHT },
            { L"估算大小", 140, LVCFMT_RIGHT },
            { L"类型",     130, LVCFMT_LEFT },
        };
        int i;
        for (i = 0; i < 4; i++) {
            LVCOLUMNW c;
            ZeroMemory(&c, sizeof(c));
            c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
            c.fmt = cols[i].fmt;
            c.cx = S(cols[i].width);
            c.pszText = (LPWSTR)cols[i].text;
            c.iSubItem = i;
            ListView_InsertColumn(g_hList, i, &c);
        }
    }

    g_hBusyBar = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE | PBS_MARQUEE,
                                 0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)IDC_BUSYBAR, g_inst, NULL);
    SendMessageW(g_hBusyBar, PBM_SETMARQUEE, FALSE, 40);
    ShowWindow(g_hBusyBar, SW_HIDE);

    g_hStatus = MakeCtrl(L"STATIC", L"就绪", SS_LEFT | SS_NOPREFIX, 0, IDC_STATUS, g_fStatus);
    {
        wchar_t dp[600];
        swprintf(dp, 600, L"报告保存在 %ls", g_dataDir);
        g_hDataPath = MakeCtrl(L"STATIC", dp, SS_RIGHT | SS_NOPREFIX | SS_PATHELLIPSIS,
                               0, IDC_DATA_PATH, g_fStatus);
    }

    Layout(hwnd);
    RefreshDisk();

    LoadLabels();
    if (LoadSummary()) UpdateSummaryUI(TRUE);
}

/* ------------------------------------------------------------------ wndproc */
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE:
        g_hwnd = hwnd;
        CreateUi(hwnd);
        return 0;

    case WM_SIZE:
        Layout(hwnd);
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        mmi->ptMinTrackSize.x = S(940);
        mmi->ptMinTrackSize.y = S(680);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        HWND ctl = (HWND)lParam;
        int id = GetDlgCtrlID(ctl);
        if (id == IDC_SUBTITLE || id == IDC_USAGE || id == IDC_STATUS || id == IDC_DATA_PATH) {
            SetTextColor(hdc, RGB(107, 114, 128));
        } else {
            SetTextColor(hdc, RGB(27, 36, 51));
        }
        SetBkColor(hdc, RGB(BG_R, BG_G, BG_B));
        return (LRESULT)g_brBg;
    }

    case WM_CTLCOLORBTN: {
        HDC hdc = (HDC)wParam;
        SetBkColor(hdc, RGB(BG_R, BG_G, BG_B));
        return (LRESULT)g_brBg;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDC_SCAN) OnScan();
        else if (id == IDC_CLEAN) OnClean();
        else if (id == IDC_BTN_CONFIG) {
            if (FileExistsW(g_configPath))
                ShellExecuteW(hwnd, L"open", g_configPath, NULL, NULL, SW_SHOWNORMAL);
            else
                MessageBoxW(hwnd, L"配置文件不存在。", APP_TITLE, MB_ICONWARNING);
        } else if (id == IDC_BTN_DATA) {
            ShellExecuteW(hwnd, L"open", g_dataDir, NULL, NULL, SW_SHOWNORMAL);
        }
        return 0;
    }

    case WM_APP_DONE: {
        BOOL apply = (BOOL)wParam;
        int code = (int)lParam;
        SetBusyUI(FALSE, NULL);
        RefreshDisk();

        BOOL loaded = LoadSummary();
        if (loaded) UpdateSummaryUI(FALSE);

        if (!apply && loaded) {
            g_scannedThisSession = TRUE;
            SetWindowTextW(g_hStatus, L"扫描完成");
        }

        if (code != 0) {
            wchar_t msg[256];
            swprintf(msg, 256, L"清理引擎运行失败（退出码 %d）。\n\n可以打开报告位置查看 clean.log。", code);
            SetWindowTextW(g_hStatus, L"运行失败");
            MessageBoxW(hwnd, msg, APP_TITLE, MB_ICONERROR);
            return 0;
        }

        if (apply && loaded) {
            wchar_t msg[512];
            swprintf(msg, 512,
                     L"C 盘可用空间：%.1f GB → %.1f GB（%+.1f GB）\n\n详细报告已保存：\n%ls",
                     g_freeBefore, g_freeAfter, g_freed, g_dataDir);
            SetWindowTextW(g_hStatus, L"清理完成");
            MessageBoxW(hwnd, msg, L"清理完成", MB_OK | MB_ICONINFORMATION);
            return 0;
        }

        if (!apply && g_pendingClean) {
            g_pendingClean = FALSE;
            ConfirmClean();
        }
        return 0;
    }

    case WM_CLOSE:
        if (g_busy) {
            if (MessageBoxW(hwnd, L"正在扫描或清理，确定现在退出吗？", APP_TITLE,
                            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                return 0;
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ------------------------------------------------------------------ entry */
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrev, LPWSTR lpCmdLine, int nCmdShow)
{
    (void)hPrev;
    (void)lpCmdLine;
    g_inst = hInstance;

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    g_brBg = CreateSolidBrush(RGB(BG_R, BG_G, BG_B));
    BuildPaths();

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = g_brBg;
    wc.lpszClassName = L"DiskJanitorWnd";
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hIconSm = LoadIconW(NULL, IDI_APPLICATION);
    if (!RegisterClassExW(&wc)) return 1;

    {
        HDC sdc = GetDC(NULL);
        if (sdc) {
            g_dpi = GetDeviceCaps(sdc, LOGPIXELSX);
            if (g_dpi <= 0) g_dpi = 96;
            ReleaseDC(NULL, sdc);
        }
    }

    int w = S(1060), h = S(800);
    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rc = { 0, 0, w, h };
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int x = (sw - (rc.right - rc.left)) / 2;
    int y = (sh - (rc.bottom - rc.top)) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, APP_TITLE, style,
                                x, y, rc.right - rc.left, rc.bottom - rc.top,
                                NULL, NULL, hInstance, NULL);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
