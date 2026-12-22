#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <dwmapi.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define APP_VERSION_A  "1.0.4"
#define APP_VERSION_W  L"1.0.4"
#define APP_TITLE_W    L"Full Metal Daemon Muramasa HD Patch Installer v" APP_VERSION_W
#define DEFAULT_MANIFEST_URL L"https://raw.githubusercontent.com/GGouda/Full-Metal-Daemon-Muramasa-HD-Patch/main/release_manifest.json"
#define RELEASES_URL   L"https://github.com/GGouda/Full-Metal-Daemon-Muramasa-HD-Patch/releases/latest"

#define PATH_CAP                 1024
#define GOG_18PLUS_CG_NPK_EXACT  1480008048ULL
#define GOG_18PLUS_CG_NPK_MIN    1450000000ULL
#define CORE_MANIFEST_EXACT_SZ   579536ULL
#define VIDEO_MANIFEST_EXACT_SZ  4595ULL
#define SCRIPT_FUNC_EXACT_SZ     112881ULL
#define OVERRIDE_PHOTO_EXACT_SZ  245850ULL
#define POEM25_EXACT_SZ          46193ULL
#define FRESH_DISK_REQ_BYTES     (11ULL * 1024ULL * 1024ULL * 1024ULL)
#define UPDATE_DISK_HEADROOM     (512ULL * 1024ULL * 1024ULL)
#define MAX_PACKS                32
#define MAX_DOWNLOAD_RETRIES     5
#define IO_BUF_SIZE              (256 * 1024)

/* Control IDs */
#define IDC_EDIT_PATH        1001
#define IDC_BTN_BROWSE       1002
#define IDC_CHK_ENABLE2K     1003
#define IDC_CHK_CRISPFONTS   1004
#define IDC_CHK_SHARP        1005
#define IDC_CHK_BORDERLESS   1006
#define IDC_CHK_SKIPINTRO    1007
#define IDC_LBL_ENABLE2K     1103
#define IDC_LBL_CRISPFONTS   1104
#define IDC_LBL_SHARP        1105
#define IDC_LBL_BORDERLESS   1106
#define IDC_LBL_SKIPINTRO    1107
#define IDC_PROGRESS         1008
#define IDC_STATUS_TEXT      1009
#define IDC_DETAIL_TEXT      1010
#define IDC_WARN_TEXT        1011
#define IDC_UPDATE_LINK      1012
#define IDC_BTN_INSTALL      1020
#define IDC_BTN_VERIFY       1021
#define IDC_BTN_UNINSTALL    1022
#define IDC_BTN_CANCEL       1023
#define IDC_BTN_LAUNCH       1024
#define IDC_BTN_OPENDIR      1025
#define IDC_BTN_OPENLOG      1026

/* Custom Window Messages */
#define WM_APP_STATUS        (WM_APP + 1)
#define WM_APP_DETAIL        (WM_APP + 2)
#define WM_APP_PROGRESS      (WM_APP + 3)
#define WM_APP_DONE          (WM_APP + 4)
#define WM_APP_UPDATE_CHECK  (WM_APP + 5)

/* Theme palette */
#define CLR_BG               RGB(13, 13, 15)
#define CLR_SURFACE          RGB(24, 24, 28)
#define CLR_BTN_BG           RGB(30, 30, 36)
#define CLR_BTN_HOVER        RGB(44, 44, 52)
#define CLR_BTN_BORDER       RGB(64, 64, 74)
#define CLR_BTN_DISABLED     RGB(20, 20, 24)
#define CLR_TEXT             RGB(242, 242, 245)
#define CLR_MUTED            RGB(165, 165, 175)
#define CLR_DISABLED_TEXT    RGB(105, 105, 115)
#define CLR_WARN             RGB(245, 180, 65)
#define CLR_CRIMSON          RGB(220, 38, 38)
#define CLR_CRIMSON_DARK     RGB(185, 28, 28)
#define CLR_ACCENT_OK        RGB(74, 222, 128)

typedef enum {
    OP_NONE = 0,
    OP_INSTALL,
    OP_VERIFY,
    OP_UNINSTALL
} OperationMode;

typedef struct {
    char id[64];
    char name[256];
    char url[1024];
    char sha256[65];
    uint64_t size;
} ManifestPack;

typedef struct {
    char patch_version[32];
    ManifestPack packs[MAX_PACKS];
    int count;
} ReleaseManifest;

typedef struct {
    int enable_2k;
    int crisp_fonts;
    int sharp_filtering;
    int borderless_2k;
    int skip_intro;
} IniOptions;

typedef struct {
    HWND hwnd;
    WCHAR target_dir[PATH_CAP];
    WCHAR exe_name[64];
    OperationMode mode;
    IniOptions opts;
    bool silent;
    bool is_gog;
    bool ok;
    WCHAR error_msg[1024];
    WCHAR done_msg[512];
} WorkerCtx;

/* Globals */
static HWND g_hwnd = NULL;
static HFONT g_font_title = NULL;
static HFONT g_font_ui = NULL;
static HFONT g_font_small = NULL;
static HBRUSH g_br_bg = NULL;
static HBRUSH g_br_surface = NULL;
static volatile LONG g_cancel = 0;
static volatile LONG g_busy = 0;
static int g_progress_val = 0;
static HINTERNET g_active_req = NULL;
static CRITICAL_SECTION g_net_cs;
static HANDLE g_worker_thread = NULL;
static WorkerCtx g_ctx;
static WCHAR g_latest_remote_ver[32] = L"";
static WCHAR g_session_log[16384] = L"";
static CRITICAL_SECTION g_log_cs;

static void set_active_request(HINTERNET hReq) {
    EnterCriticalSection(&g_net_cs);
    g_active_req = hReq;
    LeaveCriticalSection(&g_net_cs);
}

static void abort_active_request(void) {
    EnterCriticalSection(&g_net_cs);
    if (g_active_req) {
        WinHttpCloseHandle(g_active_req);
        g_active_req = NULL;
    }
    LeaveCriticalSection(&g_net_cs);
}

static void log_append(const WCHAR *msg) {
    EnterCriticalSection(&g_log_cs);
    size_t cur = wcslen(g_session_log);
    size_t cap = _countof(g_session_log);
    if (cur + 4 < cap) {
        _snwprintf(g_session_log + cur, cap - cur, L"%ls\r\n", msg);
        g_session_log[cap - 1] = 0;
    }
    LeaveCriticalSection(&g_log_cs);
}

static void post_ui_text(HWND hwnd, UINT msg, const WCHAR *text) {
    if (!hwnd) return;
    size_t len = wcslen(text) + 1;
    WCHAR *copy = (WCHAR *)malloc(len * sizeof(WCHAR));
    if (!copy) return;
    memcpy(copy, text, len * sizeof(WCHAR));
    if (!PostMessageW(hwnd, msg, 0, (LPARAM)copy)) {
        free(copy);
    }
}

static void ui_status(WorkerCtx *ctx, const WCHAR *fmt, ...) {
    WCHAR buf[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, _countof(buf), fmt, ap);
    va_end(ap);
    buf[_countof(buf) - 1] = 0;
    log_append(buf);
    if (ctx && ctx->hwnd && !ctx->silent) {
        post_ui_text(ctx->hwnd, WM_APP_STATUS, buf);
    } else if (ctx && ctx->silent) {
        fwprintf(stdout, L"%ls\n", buf);
        fflush(stdout);
    }
}

static void ui_detail(WorkerCtx *ctx, const WCHAR *fmt, ...) {
    WCHAR buf[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, _countof(buf), fmt, ap);
    va_end(ap);
    buf[_countof(buf) - 1] = 0;
    if (ctx && ctx->hwnd && !ctx->silent) {
        post_ui_text(ctx->hwnd, WM_APP_DETAIL, buf);
    }
}

static void ui_progress(WorkerCtx *ctx, int pct) {
    if (pct < 0) pct = 0;
    if (pct > 1000) pct = 1000;
    if (ctx && ctx->hwnd && !ctx->silent) {
        PostMessageW(ctx->hwnd, WM_APP_PROGRESS, (WPARAM)pct, 0);
    }
}

static void set_error(WorkerCtx *ctx, const WCHAR *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(ctx->error_msg, _countof(ctx->error_msg), fmt, ap);
    va_end(ap);
    ctx->error_msg[_countof(ctx->error_msg) - 1] = 0;
    log_append(ctx->error_msg);
}

/* ---------------- Path & Filesystem Helpers ---------------- */

static bool file_exists_w(const WCHAR *path) {
    DWORD attr = GetFileAttributesW(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool dir_exists_w(const WCHAR *path) {
    DWORD attr = GetFileAttributesW(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool get_file_size_w(const WCHAR *path, uint64_t *out_sz) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    *out_sz = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
    return true;
}

static void trim_trailing_slashes(WCHAR *path) {
    size_t n = wcslen(path);
    while (n > 3 && (path[n - 1] == L'\\' || path[n - 1] == L'/')) {
        path[--n] = 0;
    }
}

static void join_path_w(WCHAR *out, size_t cap, const WCHAR *a, const WCHAR *b) {
    size_t alen = wcslen(a);
    if (alen > 0 && (a[alen - 1] == L'\\' || a[alen - 1] == L'/')) {
        _snwprintf(out, cap, L"%ls%ls", a, b);
    } else {
        _snwprintf(out, cap, L"%ls\\%ls", a, b);
    }
    out[cap - 1] = 0;
}

static bool has_non_ascii_w(const WCHAR *s) {
    for (; *s; s++) {
        if (*s >= 0x80) return true;
    }
    return false;
}

static bool contains_ci_w(const WCHAR *hay, const WCHAR *needle) {
    size_t nlen = wcslen(needle);
    if (nlen == 0) return true;
    for (const WCHAR *p = hay; *p; p++) {
        if (_wcsnicmp(p, needle, nlen) == 0) return true;
    }
    return false;
}

static bool ensure_parent_dirs_w(const WCHAR *file_path) {
    WCHAR buf[1024];
    wcsncpy(buf, file_path, _countof(buf) - 1);
    buf[_countof(buf) - 1] = 0;
    for (WCHAR *p = buf; *p; p++) {
        if (*p == L'/') *p = L'\\';
    }
    WCHAR *start = buf;
    if (buf[0] && buf[1] == L':') start = buf + 3;
    else if (buf[0] == L'\\' && buf[1] == L'\\') start = buf + 2;

    for (WCHAR *p = start; *p; p++) {
        if (*p == L'\\') {
            *p = 0;
            if (buf[0] && !dir_exists_w(buf)) {
                if (!CreateDirectoryW(buf, NULL)) {
                    DWORD err = GetLastError();
                    if (err != ERROR_ALREADY_EXISTS) return false;
                }
            }
            *p = L'\\';
        }
    }
    return true;
}

static void remove_dir_recursive_w(const WCHAR *dir) {
    WCHAR pattern[1024];
    join_path_w(pattern, _countof(pattern), dir, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            WCHAR sub[1024];
            join_path_w(sub, _countof(sub), dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                remove_dir_recursive_w(sub);
            } else {
                SetFileAttributesW(sub, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(sub);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

static void get_installer_dir_w(WCHAR *out, size_t cap) {
    GetModuleFileNameW(NULL, out, (DWORD)cap);
    out[cap - 1] = 0;
    WCHAR *slash = wcsrchr(out, L'\\');
    if (slash) *slash = 0;
}

static bool test_dir_writable_w(const WCHAR *dir, DWORD *out_err) {
    WCHAR probe[1024];
    join_path_w(probe, _countof(probe), dir, L"._hd_patch_write_test");
    HANDLE h = CreateFileW(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (out_err) *out_err = GetLastError();
        return false;
    }
    CloseHandle(h);
    return true;
}

static bool is_process_running_w(const WCHAR *exe_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exe_name) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

static bool validate_game_dir_w(const WCHAR *dir, WCHAR *out_exe, size_t exe_cap, bool *out_is_gog, WCHAR *err_buf, size_t err_cap) {
    if (!dir || !dir[0] || !dir_exists_w(dir)) {
        _snwprintf(err_buf, err_cap, L"Selected folder does not exist.");
        return false;
    }
    WCHAR p_jast[1024], p_gog[1024], p_mware[1024], p_cg[1024];
    join_path_w(p_jast, _countof(p_jast), dir, L"muramasa_en.exe");
    join_path_w(p_gog, _countof(p_gog), dir, L"muramasa_en_GOG.exe");
    join_path_w(p_mware, _countof(p_mware), dir, L"Mware.dll");
    join_path_w(p_cg, _countof(p_cg), dir, L"cg.npk");

    if (file_exists_w(p_jast)) {
        wcsncpy(out_exe, L"muramasa_en.exe", exe_cap - 1);
        out_exe[exe_cap - 1] = 0;
        *out_is_gog = false;
    } else if (file_exists_w(p_gog)) {
        wcsncpy(out_exe, L"muramasa_en_GOG.exe", exe_cap - 1);
        out_exe[exe_cap - 1] = 0;
        *out_is_gog = true;
    } else {
        _snwprintf(err_buf, err_cap, L"Missing muramasa_en.exe (or muramasa_en_GOG.exe) in the selected folder.");
        return false;
    }

    if (!file_exists_w(p_mware)) {
        _snwprintf(err_buf, err_cap, L"Missing required base game file: Mware.dll");
        return false;
    }
    if (!file_exists_w(p_cg)) {
        _snwprintf(err_buf, err_cap, L"Missing required base game file: cg.npk");
        return false;
    }
    return true;
}

static bool auto_detect_game_dir_w(WCHAR *out_dir, size_t cap) {
    WCHAR exe_tmp[64], err_tmp[256];
    bool is_gog = false;

    /* 1. Check installer's own folder */
    WCHAR self_dir[MAX_PATH];
    get_installer_dir_w(self_dir, _countof(self_dir));
    if (validate_game_dir_w(self_dir, exe_tmp, _countof(exe_tmp), &is_gog, err_tmp, _countof(err_tmp))) {
        wcsncpy(out_dir, self_dir, cap - 1);
        out_dir[cap - 1] = 0;
        return true;
    }

    /* 2. Check GOG registry keys */
    const WCHAR *gog_roots[] = {
        L"SOFTWARE\\WOW6432Node\\GOG.com\\Games",
        L"SOFTWARE\\GOG.com\\Games"
    };
    for (int r = 0; r < 2; r++) {
        HKEY hRoot = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, gog_roots[r], 0, KEY_READ, &hRoot) == ERROR_SUCCESS) {
            WCHAR subname[128];
            DWORD idx = 0;
            while (1) {
                DWORD slen = _countof(subname);
                if (RegEnumKeyExW(hRoot, idx++, subname, &slen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
                HKEY hGame = NULL;
                if (RegOpenKeyExW(hRoot, subname, 0, KEY_READ, &hGame) == ERROR_SUCCESS) {
                    WCHAR gname[256] = {0}, gpath[MAX_PATH] = {0};
                    DWORD sz = sizeof(gname);
                    if (RegQueryValueExW(hGame, L"gameName", NULL, NULL, (LPBYTE)gname, &sz) == ERROR_SUCCESS &&
                        contains_ci_w(gname, L"Muramasa")) {
                        sz = sizeof(gpath);
                        if (RegQueryValueExW(hGame, L"path", NULL, NULL, (LPBYTE)gpath, &sz) == ERROR_SUCCESS) {
                            trim_trailing_slashes(gpath);
                            if (validate_game_dir_w(gpath, exe_tmp, _countof(exe_tmp), &is_gog, err_tmp, _countof(err_tmp))) {
                                RegCloseKey(hGame);
                                RegCloseKey(hRoot);
                                wcsncpy(out_dir, gpath, cap - 1);
                                out_dir[cap - 1] = 0;
                                return true;
                            }
                        }
                    }
                    RegCloseKey(hGame);
                }
            }
            RegCloseKey(hRoot);
        }
    }

    /* 3. Common JAST / GOG install directories */
    const WCHAR *candidates[] = {
        L"D:\\Games\\Full Metal Daemon Muramasa",
        L"C:\\Games\\Full Metal Daemon Muramasa",
        L"C:\\GOG Games\\Full Metal Daemon Muramasa",
        L"D:\\GOG Games\\Full Metal Daemon Muramasa",
        L"C:\\Program Files (x86)\\JAST USA\\Full Metal Daemon Muramasa",
        L"C:\\Program Files\\JAST USA\\Full Metal Daemon Muramasa",
        L"C:\\Program Files (x86)\\GOG Galaxy\\Games\\Full Metal Daemon Muramasa",
        L"D:\\Program Files (x86)\\JAST USA\\Full Metal Daemon Muramasa"
    };
    for (size_t i = 0; i < _countof(candidates); i++) {
        if (validate_game_dir_w(candidates[i], exe_tmp, _countof(exe_tmp), &is_gog, err_tmp, _countof(err_tmp))) {
            wcsncpy(out_dir, candidates[i], cap - 1);
            out_dir[cap - 1] = 0;
            return true;
        }
    }
    return false;
}

/* ---------------- Silent 4 GiB LAA Patching (Hidden from UI) ---------------- */

static bool is_pe32_laa_set(const WCHAR *exe_path, bool *out_is_laa) {
    HANDLE h = CreateFileW(exe_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    IMAGE_DOS_HEADER dos;
    DWORD rd = 0;
    bool ok = false;
    if (ReadFile(h, &dos, sizeof(dos), &rd, NULL) && rd == sizeof(dos) && dos.e_magic == IMAGE_DOS_SIGNATURE) {
        if (SetFilePointer(h, dos.e_lfanew, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER) {
            DWORD sig = 0;
            IMAGE_FILE_HEADER fh;
            if (ReadFile(h, &sig, sizeof(sig), &rd, NULL) && rd == sizeof(sig) && sig == IMAGE_NT_SIGNATURE &&
                ReadFile(h, &fh, sizeof(fh), &rd, NULL) && rd == sizeof(fh) && fh.Machine == IMAGE_FILE_MACHINE_I386) {
                *out_is_laa = (fh.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
                ok = true;
            }
        }
    }
    CloseHandle(h);
    return ok;
}

static bool apply_laa_patch_silently(WorkerCtx *ctx) {
    WCHAR exe_path[1024], bak_path[1024], bak_alt[1024];
    join_path_w(exe_path, _countof(exe_path), ctx->target_dir, ctx->exe_name);
    if (ctx->is_gog) {
        join_path_w(bak_path, _countof(bak_path), ctx->target_dir, L"muramasa_en_GOG_stock_backup.exe");
    } else {
        join_path_w(bak_path, _countof(bak_path), ctx->target_dir, L"muramasa_en_stock_backup.exe");
    }
    _snwprintf(bak_alt, _countof(bak_alt), L"%ls.bak", exe_path);
    bak_alt[_countof(bak_alt) - 1] = 0;

    bool already_laa = false;
    if (!is_pe32_laa_set(exe_path, &already_laa)) {
        set_error(ctx, L"Invalid 32-bit executable: %ls", ctx->exe_name);
        return false;
    }

    if (already_laa) {
        /* Never overwrite an existing backup if target exe is already patched */
        return true;
    }

    if (!file_exists_w(bak_path) && !file_exists_w(bak_alt)) {
        if (!CopyFileW(exe_path, bak_path, TRUE)) {
            DWORD err = GetLastError();
            if (err != ERROR_FILE_EXISTS) {
                set_error(ctx, L"Failed creating executable backup (err=%lu).", err);
                return false;
            }
        }
    }

    HANDLE h = CreateFileW(exe_path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        set_error(ctx, L"Cannot open %ls for writing (close the game first).", ctx->exe_name);
        return false;
    }

    IMAGE_DOS_HEADER dos;
    DWORD io = 0;
    bool ok = false;
    if (ReadFile(h, &dos, sizeof(dos), &io, NULL) && io == sizeof(dos) && dos.e_magic == IMAGE_DOS_SIGNATURE) {
        LONG char_off = dos.e_lfanew + 4 + (LONG)offsetof(IMAGE_FILE_HEADER, Characteristics);
        WORD chars = 0;
        if (SetFilePointer(h, char_off, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
            ReadFile(h, &chars, sizeof(chars), &io, NULL) && io == sizeof(chars)) {
            chars |= IMAGE_FILE_LARGE_ADDRESS_AWARE;
            if (SetFilePointer(h, char_off, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
                WriteFile(h, &chars, sizeof(chars), &io, NULL) && io == sizeof(chars)) {
                ok = true;
            }
        }
    }
    CloseHandle(h);
    if (!ok) {
        set_error(ctx, L"Failed updating executable header in %ls.", ctx->exe_name);
    }
    return ok;
}

/* ---------------- SHA-256 via BCrypt ---------------- */

static bool compute_file_sha256(const WCHAR *path, char out_hex[65]) {
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    HANDLE hFile = INVALID_HANDLE_VALUE;
    uint8_t *buf = NULL;
    bool ok = false;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) goto cleanup;
    if (BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0) != 0) goto cleanup;

    hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hFile == INVALID_HANDLE_VALUE) goto cleanup;

    buf = (uint8_t *)malloc(IO_BUF_SIZE);
    if (!buf) goto cleanup;

    DWORD rd = 0;
    while (ReadFile(hFile, buf, IO_BUF_SIZE, &rd, NULL) && rd > 0) {
        if (InterlockedCompareExchange(&g_cancel, 0, 0)) goto cleanup;
        if (BCryptHashData(hHash, buf, rd, 0) != 0) goto cleanup;
    }

    uint8_t digest[32];
    if (BCryptFinishHash(hHash, digest, sizeof(digest), 0) != 0) goto cleanup;

    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2]     = hex[(digest[i] >> 4) & 0xF];
        out_hex[i * 2 + 1] = hex[digest[i] & 0xF];
    }
    out_hex[64] = '\0';
    ok = true;

cleanup:
    if (buf) free(buf);
    if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
    if (hHash) BCryptDestroyHash(hHash);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

/* ---------------- Strict ZIP_STORED UTF-8 Extractor ---------------- */

static bool is_safe_rel_zip_path(const char *name, size_t len) {
    if (len == 0 || len >= 512) return false;
    if (name[0] == '/' || name[0] == '\\') return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            return false;
        }
    }
    /* Reject any ".." path segment */
    const char *p = name;
    const char *end = name + len;
    while (p < end) {
        const char *seg = p;
        while (p < end && *p != '/' && *p != '\\') p++;
        size_t slen = (size_t)(p - seg);
        if (slen == 2 && seg[0] == '.' && seg[1] == '.') return false;
        if (p < end) p++;
    }
    return true;
}

static bool read_exact_h(HANDLE h, void *dst, DWORD n) {
    uint8_t *p = (uint8_t *)dst;
    DWORD rem = n;
    while (rem > 0) {
        DWORD rd = 0;
        if (!ReadFile(h, p, rem, &rd, NULL) || rd == 0) return false;
        p += rd;
        rem -= rd;
    }
    return true;
}

static bool write_exact_h(HANDLE h, const void *src, DWORD n) {
    const uint8_t *p = (const uint8_t *)src;
    DWORD rem = n;
    while (rem > 0) {
        DWORD wr = 0;
        if (!WriteFile(h, p, rem, &wr, NULL) || wr == 0) return false;
        p += wr;
        rem -= wr;
    }
    return true;
}

static bool extract_zip_stored(WorkerCtx *ctx, const WCHAR *zip_path, const WCHAR *dest_dir) {
    HANDLE hZip = CreateFileW(zip_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hZip == INVALID_HANDLE_VALUE) {
        set_error(ctx, L"Cannot open archive: %ls", zip_path);
        return false;
    }

    uint8_t *buf = (uint8_t *)malloc(IO_BUF_SIZE);
    if (!buf) {
        CloseHandle(hZip);
        set_error(ctx, L"Out of memory allocating extraction buffer.");
        return false;
    }

    bool ok = false;
    while (1) {
        if (InterlockedCompareExchange(&g_cancel, 0, 0)) {
            set_error(ctx, L"Installation cancelled by user.");
            goto done;
        }

        uint32_t sig = 0;
        DWORD rd = 0;
        if (!ReadFile(hZip, &sig, 4, &rd, NULL)) {
            set_error(ctx, L"Read error while extracting archive.");
            goto done;
        }
        if (rd == 0 || sig == 0x02014B50 || sig == 0x06054B50 || sig == 0x06064B50) {
            ok = true;
            break;
        }
        if (sig != 0x04034B50) {
            set_error(ctx, L"Invalid ZIP local header signature (0x%08X).", sig);
            goto done;
        }

        uint8_t hdr[26];
        if (!read_exact_h(hZip, hdr, sizeof(hdr))) {
            set_error(ctx, L"Truncated ZIP local header.");
            goto done;
        }

        uint16_t flags     = *(uint16_t *)(hdr + 2);
        uint16_t method    = *(uint16_t *)(hdr + 4);
        uint32_t comp_sz32 = *(uint32_t *)(hdr + 14);
        uint32_t uncp_sz32 = *(uint32_t *)(hdr + 18);
        uint16_t name_len  = *(uint16_t *)(hdr + 22);
        uint16_t extra_len = *(uint16_t *)(hdr + 24);

        if (method != 0) {
            set_error(ctx, L"Unsupported ZIP compression method (%u); archive must be ZIP_STORED.", method);
            goto done;
        }
        if (flags & 0x08) {
            set_error(ctx, L"Unsupported streaming ZIP data descriptor in archive.");
            goto done;
        }
        if (name_len == 0 || name_len >= 512) {
            set_error(ctx, L"Invalid ZIP filename length (%u).", name_len);
            goto done;
        }

        char name_utf8[512];
        if (!read_exact_h(hZip, name_utf8, name_len)) {
            set_error(ctx, L"Truncated ZIP entry filename.");
            goto done;
        }
        name_utf8[name_len] = '\0';

        uint64_t data_size = uncp_sz32;
        if (extra_len > 0) {
            uint8_t *extra = (uint8_t *)malloc(extra_len);
            if (!extra) { set_error(ctx, L"Out of memory reading ZIP extra field."); goto done; }
            if (!read_exact_h(hZip, extra, extra_len)) {
                free(extra);
                set_error(ctx, L"Truncated ZIP extra field.");
                goto done;
            }
            /* Parse ZIP64 extended info if sizes == 0xFFFFFFFF */
            if (uncp_sz32 == 0xFFFFFFFF || comp_sz32 == 0xFFFFFFFF) {
                size_t pos = 0;
                while (pos + 4 <= extra_len) {
                    uint16_t eid = *(uint16_t *)(extra + pos);
                    uint16_t esz = *(uint16_t *)(extra + pos + 2);
                    pos += 4;
                    if (pos + esz > extra_len) break;
                    if (eid == 0x0001 && esz >= 8) {
                        data_size = *(uint64_t *)(extra + pos);
                        break;
                    }
                    pos += esz;
                }
            }
            free(extra);
        }

        if (!is_safe_rel_zip_path(name_utf8, name_len)) {
            set_error(ctx, L"Unsafe path traversal entry in archive.");
            goto done;
        }

        WCHAR rel_w[512];
        int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name_utf8, name_len, rel_w, _countof(rel_w) - 1);
        if (wlen <= 0) {
            set_error(ctx, L"Failed decoding UTF-8 archive path.");
            goto done;
        }
        rel_w[wlen] = 0;
        for (int i = 0; i < wlen; i++) {
            if (rel_w[i] == L'/') rel_w[i] = L'\\';
        }

        bool is_dir = (wlen > 0 && rel_w[wlen - 1] == L'\\');
        WCHAR full_out[1024];
        join_path_w(full_out, _countof(full_out), dest_dir, rel_w);

        if (is_dir) {
            ensure_parent_dirs_w(full_out);
            CreateDirectoryW(full_out, NULL);
            if (data_size > 0) {
                LARGE_INTEGER move;
                move.QuadPart = (LONGLONG)data_size;
                SetFilePointerEx(hZip, move, NULL, FILE_CURRENT);
            }
            continue;
        }

        if (!ensure_parent_dirs_w(full_out)) {
            set_error(ctx, L"Failed creating parent directory for %ls.", rel_w);
            goto done;
        }

        SetFileAttributesW(full_out, FILE_ATTRIBUTE_NORMAL);
        HANDLE hOut = CreateFileW(full_out, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hOut == INVALID_HANDLE_VALUE) {
            set_error(ctx, L"Failed creating %ls (err=%lu). Close the game if running.", rel_w, GetLastError());
            goto done;
        }

        uint64_t rem = data_size;
        while (rem > 0) {
            if (InterlockedCompareExchange(&g_cancel, 0, 0)) {
                CloseHandle(hOut);
                DeleteFileW(full_out);
                set_error(ctx, L"Installation cancelled by user.");
                goto done;
            }
            DWORD chunk = (rem > IO_BUF_SIZE) ? IO_BUF_SIZE : (DWORD)rem;
            if (!read_exact_h(hZip, buf, chunk)) {
                CloseHandle(hOut);
                DeleteFileW(full_out);
                set_error(ctx, L"Unexpected EOF while extracting %ls.", rel_w);
                goto done;
            }
            if (!write_exact_h(hOut, buf, chunk)) {
                CloseHandle(hOut);
                DeleteFileW(full_out);
                set_error(ctx, L"Disk write failed while extracting %ls.", rel_w);
                goto done;
            }
            rem -= chunk;
        }
        CloseHandle(hOut);
    }

done:
    free(buf);
    CloseHandle(hZip);
    return ok;
}

/* ---------------- WinHTTP Helpers (with Range Resume + Speed/ETA) ---------------- */

static bool crack_url_w(const WCHAR *url, WCHAR *host, size_t host_cap, WCHAR *path, size_t path_cap, INTERNET_PORT *port, bool *is_https) {
    URL_COMPONENTS uc;
    ZeroMemory(&uc, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)host_cap;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)path_cap;
    if (!WinHttpCrackUrl(url, 0, 0, &uc)) return false;
    *port = uc.nPort;
    *is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    return true;
}

static char *http_get_text(const WCHAR *url, size_t max_bytes) {
    WCHAR host[256], path[1024];
    INTERNET_PORT port = 443;
    bool is_https = true;
    if (!crack_url_w(url, host, _countof(host), path, _countof(path), &port, &is_https)) return NULL;

    HINTERNET hSess = WinHttpOpen(L"MuramasaHDPatch/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return NULL;
    WinHttpSetTimeouts(hSess, 8000, 10000, 10000, 15000);

    HINTERNET hConn = WinHttpConnect(hSess, host, port, 0);
    HINTERNET hReq = hConn ? WinHttpOpenRequest(hConn, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, is_https ? WINHTTP_FLAG_SECURE : 0) : NULL;
    char *out = NULL;
    if (hReq) {
        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
        if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hReq, NULL)) {
            DWORD status = 0, ssz = sizeof(status);
            WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                size_t cap = 8192, len = 0;
                out = (char *)malloc(cap);
                while (out) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(hReq, &avail) || avail == 0) break;
                    if (len + avail + 1 > max_bytes) { free(out); out = NULL; break; }
                    if (len + avail + 1 > cap) {
                        cap = (len + avail + 1) * 2;
                        char *nb = (char *)realloc(out, cap);
                        if (!nb) { free(out); out = NULL; break; }
                        out = nb;
                    }
                    DWORD rd = 0;
                    if (!WinHttpReadData(hReq, out + len, avail, &rd) || rd == 0) break;
                    len += rd;
                }
                if (out) out[len] = '\0';
            }
        }
        WinHttpCloseHandle(hReq);
    }
    if (hConn) WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return out;
}

static bool http_download_file_resumable(
    WorkerCtx *ctx,
    const char *url_utf8,
    const WCHAR *dest_path,
    uint64_t expected_size,
    const WCHAR *pack_label,
    int pack_idx,
    int pack_total
) {
    WCHAR url_w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, url_utf8, -1, url_w, _countof(url_w)) <= 0) {
        set_error(ctx, L"Invalid URL for %ls.", pack_label);
        return false;
    }

    uint8_t *buf = (uint8_t *)malloc(IO_BUF_SIZE);
    if (!buf) {
        set_error(ctx, L"Out of memory allocating download buffer.");
        return false;
    }

    bool ok = false;
    for (int attempt = 1; attempt <= MAX_DOWNLOAD_RETRIES; attempt++) {
        if (InterlockedCompareExchange(&g_cancel, 0, 0)) {
            set_error(ctx, L"Download cancelled by user.");
            break;
        }

        uint64_t resume_off = 0;
        if (get_file_size_w(dest_path, &resume_off)) {
            if (expected_size > 0 && resume_off == expected_size) {
                ok = true;
                break;
            }
            if (expected_size > 0 && resume_off > expected_size) {
                DeleteFileW(dest_path);
                resume_off = 0;
            }
        }

        WCHAR host[256], path[1024];
        INTERNET_PORT port = 443;
        bool is_https = true;
        if (!crack_url_w(url_w, host, _countof(host), path, _countof(path), &port, &is_https)) {
            set_error(ctx, L"Malformed download URL for %ls.", pack_label);
            break;
        }

        HINTERNET hSess = WinHttpOpen(L"MuramasaHDPatch/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSess) continue;
        WinHttpSetTimeouts(hSess, 10000, 15000, 15000, 30000);

        HINTERNET hConn = WinHttpConnect(hSess, host, port, 0);
        HINTERNET hReq = hConn ? WinHttpOpenRequest(hConn, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                                    WINHTTP_DEFAULT_ACCEPT_TYPES, is_https ? WINHTTP_FLAG_SECURE : 0) : NULL;
        HANDLE hFile = INVALID_HANDLE_VALUE;
        bool transfer_ok = false;

        if (hReq) {
            set_active_request(hReq);
            DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
            WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

            WCHAR hdrs[128] = L"";
            if (resume_off > 0) {
                _snwprintf(hdrs, _countof(hdrs), L"Range: bytes=%llu-\r\n", (unsigned long long)resume_off);
            }

            if (WinHttpSendRequest(hReq, hdrs[0] ? hdrs : WINHTTP_NO_ADDITIONAL_HEADERS, (DWORD)-1L,
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, NULL)) {
                DWORD status = 0, ssz = sizeof(status);
                WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);

                if (status == 416) {
                    DeleteFileW(dest_path);
                    resume_off = 0;
                } else if (status == 200 || status == 206) {
                    uint64_t total_len = expected_size;
                    WCHAR cl_buf[64] = L"";
                    DWORD cl_sz = sizeof(cl_buf);
                    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                            cl_buf, &cl_sz, WINHTTP_NO_HEADER_INDEX)) {
                        uint64_t cl = _wcstoui64(cl_buf, NULL, 10);
                        if (status == 206) total_len = resume_off + cl;
                        else if (cl > 0) total_len = cl;
                    }

                    if (status == 200) {
                        resume_off = 0;
                        hFile = CreateFileW(dest_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                    } else {
                        hFile = CreateFileW(dest_path, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                        if (hFile != INVALID_HANDLE_VALUE) {
                            LARGE_INTEGER li;
                            li.QuadPart = (LONGLONG)resume_off;
                            SetFilePointerEx(hFile, li, NULL, FILE_BEGIN);
                            SetEndOfFile(hFile);
                        }
                    }

                    if (hFile != INVALID_HANDLE_VALUE) {
                        uint64_t done = resume_off;
                        uint64_t session_bytes = 0;
                        ULONGLONG t_start = GetTickCount64();
                        ULONGLONG t_last = 0;

                        transfer_ok = true;
                        while (1) {
                            if (InterlockedCompareExchange(&g_cancel, 0, 0)) {
                                transfer_ok = false;
                                set_error(ctx, L"Download cancelled by user.");
                                break;
                            }
                            DWORD rd = 0;
                            if (!WinHttpReadData(hReq, buf, IO_BUF_SIZE, &rd)) {
                                transfer_ok = false;
                                break;
                            }
                            if (rd == 0) break;
                            if (!write_exact_h(hFile, buf, rd)) {
                                transfer_ok = false;
                                set_error(ctx, L"Disk write failed while downloading %ls.", pack_label);
                                break;
                            }
                            done += rd;
                            session_bytes += rd;

                            ULONGLONG now = GetTickCount64();
                            if (now - t_last >= 250 || (total_len > 0 && done >= total_len)) {
                                t_last = now;
                                double elapsed = (double)(now - t_start) / 1000.0;
                                double bps = (elapsed > 0.2) ? ((double)session_bytes / elapsed) : 0.0;
                                double mibs = bps / (1024.0 * 1024.0);
                                int pct = (total_len > 0) ? (int)((done * 100ULL) / total_len) : 0;
                                if (pct > 100) pct = 100;

                                int base_p = ((pack_idx) * 1000) / (pack_total > 0 ? pack_total : 1);
                                int span_p = 1000 / (pack_total > 0 ? pack_total : 1);
                                ui_progress(ctx, base_p + (span_p * pct) / 100);

                                if (bps > 1024.0 && total_len > done) {
                                    uint64_t eta_s = (uint64_t)((double)(total_len - done) / bps);
                                    ui_detail(ctx, L"%.1f / %.1f MiB (%d%%)  |  %.2f MiB/s  |  ETA %llu:%02llu",
                                              (double)done / 1048576.0, (double)total_len / 1048576.0, pct,
                                              mibs, (unsigned long long)(eta_s / 60), (unsigned long long)(eta_s % 60));
                                } else {
                                    ui_detail(ctx, L"%.1f / %.1f MiB (%d%%)  |  %.2f MiB/s",
                                              (double)done / 1048576.0, (double)total_len / 1048576.0, pct, mibs);
                                }
                            }
                        }

                        CloseHandle(hFile);
                        hFile = INVALID_HANDLE_VALUE;
                        if (transfer_ok && expected_size > 0 && done != expected_size) {
                            transfer_ok = false;
                        }
                    }
                }
            }
            EnterCriticalSection(&g_net_cs);
            if (g_active_req == hReq) {
                g_active_req = NULL;
                WinHttpCloseHandle(hReq);
            }
            LeaveCriticalSection(&g_net_cs);
        }
        if (hConn) WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);

        if (transfer_ok) {
            ok = true;
            break;
        }
        if (InterlockedCompareExchange(&g_cancel, 0, 0)) break;

        if (attempt < MAX_DOWNLOAD_RETRIES) {
            ui_detail(ctx, L"Connection interrupted — resuming automatically (retry %d/%d)...", attempt + 1, MAX_DOWNLOAD_RETRIES);
            for (int w = 0; w < 20 && !InterlockedCompareExchange(&g_cancel, 0, 0); w++) Sleep(100);
        }
    }

    if (!ok && !ctx->error_msg[0]) {
        set_error(ctx, L"Failed downloading %ls after %d attempts. Check your internet connection.", pack_label, MAX_DOWNLOAD_RETRIES);
    }
    free(buf);
    return ok;
}

/* ---------------- Minimal Manifest JSON Parser ---------------- */

static bool json_extract_str(const char *start, const char *limit, const char *key, char *out, size_t cap) {
    char pat[80];
    _snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(start, pat);
    if (!p || p >= limit) return false;
    p += strlen(pat);
    while (p < limit && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ':')) p++;
    if (p >= limit || *p != '"') return false;
    p++;
    size_t i = 0;
    while (p < limit && *p && *p != '"') {
        if (*p == '\\' && p + 1 < limit) p++;
        if (i + 1 < cap) out[i++] = *p;
        p++;
    }
    out[i] = '\0';
    return i > 0;
}

static bool json_extract_u64(const char *start, const char *limit, const char *key, uint64_t *out) {
    char pat[80];
    _snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(start, pat);
    if (!p || p >= limit) return false;
    p += strlen(pat);
    while (p < limit && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ':')) p++;
    if (p >= limit || *p < '0' || *p > '9') return false;
    *out = _strtoui64(p, NULL, 10);
    return true;
}

static bool parse_release_manifest(const char *json, ReleaseManifest *m) {
    ZeroMemory(m, sizeof(*m));
    const char *end_all = json + strlen(json);
    json_extract_str(json, end_all, "patch_version", m->patch_version, sizeof(m->patch_version));

    const char *packs = strstr(json, "\"packs\"");
    if (!packs) return false;
    const char *arr = strchr(packs, '[');
    if (!arr) return false;
    const char *p = arr + 1;

    while (*p && m->count < MAX_PACKS) {
        while (*p && *p != '{' && *p != ']') p++;
        if (*p != '{') break;
        const char *obj_start = p + 1;
        const char *obj_end = strchr(obj_start, '}');
        if (!obj_end) break;

        ManifestPack *pk = &m->packs[m->count];
        ZeroMemory(pk, sizeof(*pk));
        if (json_extract_str(obj_start, obj_end, "id", pk->id, sizeof(pk->id)) &&
            json_extract_str(obj_start, obj_end, "url", pk->url, sizeof(pk->url)) &&
            json_extract_str(obj_start, obj_end, "sha256", pk->sha256, sizeof(pk->sha256))) {
            json_extract_str(obj_start, obj_end, "name", pk->name, sizeof(pk->name));
            if (!pk->name[0]) strncpy(pk->name, pk->id, sizeof(pk->name) - 1);
            json_extract_u64(obj_start, obj_end, "size", &pk->size);
            m->count++;
        }
        p = obj_end + 1;
    }
    return m->count > 0;
}

/* ---------------- .installed_packs.txt (Keyed by id:sha256) ---------------- */

static bool pack_is_recorded_installed(const WCHAR *target_dir, const ManifestPack *pk) {
    WCHAR rec_path[1024];
    join_path_w(rec_path, _countof(rec_path), target_dir, L".installed_packs.txt");
    FILE *f = _wfopen(rec_path, L"rb");
    if (!f) return false;

    char want_exact[160];
    _snprintf(want_exact, sizeof(want_exact), "%s:%s", pk->id, pk->sha256);

    bool matched = false;
    char line[256];
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        char *s = line;
        if (first && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
            s += 3;
        }
        first = false;
        size_t n = strlen(s);
        while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = 0;
        if (_stricmp(s, want_exact) == 0) {
            matched = true;
            break;
        }
        /* Backward compatibility: accept legacy id-only entry for static assets_01..06 packs */
        if (strncmp(pk->id, "assets_0", 8) == 0 && _stricmp(s, pk->id) == 0) {
            matched = true;
            break;
        }
    }
    fclose(f);
    return matched;
}

static bool has_exact_file_size(const WCHAR *dir, const WCHAR *rel, uint64_t expected) {
    WCHAR p[1024];
    uint64_t sz = 0;
    join_path_w(p, _countof(p), dir, rel);
    return get_file_size_w(p, &sz) && sz == expected;
}

static int count_files_up_to(const WCHAR *dir, int limit) {
    int count = 0;
    WCHAR pat[1024];
    join_path_w(pat, _countof(pat), dir, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            WCHAR sub[1024];
            join_path_w(sub, _countof(sub), dir, fd.cFileName);
            count += count_files_up_to(sub, limit - count);
        } else {
            count++;
        }
        if (count >= limit) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return count;
}

static bool core_data_v102_files_intact(const WCHAR *target_dir) {
    return has_exact_file_size(target_dir, L"muramasa_2k.manifest", CORE_MANIFEST_EXACT_SZ) &&
           has_exact_file_size(target_dir, L"muramasa_videos.manifest", VIDEO_MANIFEST_EXACT_SZ) &&
           has_exact_file_size(target_dir, L"hd_assets\\scripts\\function.nut", SCRIPT_FUNC_EXACT_SZ) &&
           has_exact_file_size(target_dir, L"hd_assets\\overrides\\ui\\title\\photo.png", OVERRIDE_PHOTO_EXACT_SZ) &&
           has_exact_file_size(target_dir, L"hd_assets\\images\\ui\\telop\\tp_\x9280\x661F\x53F7\x306E\x5504" L"25.png", POEM25_EXACT_SZ);
}

static bool pack_marker_files_present(const WCHAR *target_dir, const ManifestPack *pk, bool deep) {
    WCHAR p[1024];
    uint64_t sz = 0;
    if (strcmp(pk->id, "core_patch") == 0) {
        join_path_w(p, _countof(p), target_dir, L"d3d11.dll");
        return deep ? (get_file_size_w(p, &sz) && sz >= 200000ULL) : file_exists_w(p);
    }
    if (strcmp(pk->id, "core_data_v102") == 0) {
        if (deep) return core_data_v102_files_intact(target_dir);
        join_path_w(p, _countof(p), target_dir, L"muramasa_2k.manifest");
        if (!file_exists_w(p)) return false;
        join_path_w(p, _countof(p), target_dir, L"hd_assets\\scripts\\function.nut");
        if (!file_exists_w(p)) return false;
        join_path_w(p, _countof(p), target_dir, L"hd_assets\\overrides\\ui\\title\\photo.png");
        return file_exists_w(p);
    }
    if (strcmp(pk->id, "assets_06_vid") == 0) {
        join_path_w(p, _countof(p), target_dir, L"hd_assets\\videos");
        if (!dir_exists_w(p)) return false;
        return deep ? (count_files_up_to(p, 70) >= 70) : true;
    }
    join_path_w(p, _countof(p), target_dir, L"hd_assets\\images");
    if (!dir_exists_w(p)) return false;
    return deep ? (count_files_up_to(p, 5000) >= 5000) : true;
}

static void record_pack_installed(const WCHAR *target_dir, const ManifestPack *pk) {
    WCHAR rec_path[1024];
    join_path_w(rec_path, _countof(rec_path), target_dir, L".installed_packs.txt");

    /* Read existing lines, dropping old entries for the same pack id */
    char lines[64][256];
    int nlines = 0;
    FILE *f = _wfopen(rec_path, L"rb");
    if (f) {
        char line[256];
        while (nlines < 63 && fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n' || line[n - 1] == ' ')) line[--n] = 0;
            if (!line[0]) continue;
            size_t idlen = strlen(pk->id);
            if (_strnicmp(line, pk->id, idlen) == 0 && (line[idlen] == '\0' || line[idlen] == ':')) {
                continue;
            }
            strncpy(lines[nlines], line, sizeof(lines[0]) - 1);
            lines[nlines][sizeof(lines[0]) - 1] = 0;
            nlines++;
        }
        fclose(f);
    }

    _snprintf(lines[nlines], sizeof(lines[0]), "%s:%s", pk->id, pk->sha256);
    nlines++;

    f = _wfopen(rec_path, L"wb");
    if (f) {
        for (int i = 0; i < nlines; i++) {
            fprintf(f, "%s\n", lines[i]);
        }
        fclose(f);
    }
}

/* ---------------- muramasa_2k.ini Preservation & Toggles ---------------- */

static void default_ini_options(IniOptions *o) {
    o->enable_2k = 1;
    o->crisp_fonts = 1;
    o->sharp_filtering = 1;
    o->borderless_2k = 1;
    o->skip_intro = 1;
}

static void load_ini_options_from_dir(const WCHAR *dir, IniOptions *o) {
    default_ini_options(o);
    WCHAR ini_path[1024];
    join_path_w(ini_path, _countof(ini_path), dir, L"muramasa_2k.ini");
    if (!file_exists_w(ini_path)) return;
    o->enable_2k       = GetPrivateProfileIntW(L"Patch2K", L"Enable2KAssets", 1, ini_path) ? 1 : 0;
    o->crisp_fonts     = GetPrivateProfileIntW(L"Patch2K", L"CrispFonts", 1, ini_path) ? 1 : 0;
    o->sharp_filtering = GetPrivateProfileIntW(L"Patch2K", L"SharpFiltering", 1, ini_path) ? 1 : 0;
    o->borderless_2k   = GetPrivateProfileIntW(L"Patch2K", L"Borderless2K", 1, ini_path) ? 1 : 0;
    o->skip_intro      = GetPrivateProfileIntW(L"Patch2K", L"SkipIntro", 1, ini_path) ? 1 : 0;
}

static void apply_ini_options(const WCHAR *dir, const IniOptions *o, const WCHAR *saved_ini_backup) {
    WCHAR ini_path[1024];
    join_path_w(ini_path, _countof(ini_path), dir, L"muramasa_2k.ini");
    /* Restore user's previous muramasa_2k.ini first so all custom keys survive updates */
    if (saved_ini_backup && file_exists_w(saved_ini_backup)) {
        CopyFileW(saved_ini_backup, ini_path, FALSE);
    }
    WritePrivateProfileStringW(L"Patch2K", L"Enable2KAssets",  o->enable_2k       ? L"1" : L"0", ini_path);
    WritePrivateProfileStringW(L"Patch2K", L"CrispFonts",      o->crisp_fonts     ? L"1" : L"0", ini_path);
    WritePrivateProfileStringW(L"Patch2K", L"SharpFiltering",  o->sharp_filtering ? L"1" : L"0", ini_path);
    WritePrivateProfileStringW(L"Patch2K", L"Borderless2K",    o->borderless_2k   ? L"1" : L"0", ini_path);
    WritePrivateProfileStringW(L"Patch2K", L"SkipIntro",       o->skip_intro      ? L"1" : L"0", ini_path);
}

/* ---------------- Local Payload Fallback (Offline) ---------------- */

static bool copy_dir_recursive_w(WorkerCtx *ctx, const WCHAR *src, const WCHAR *dst) {
    if (!dir_exists_w(dst) && !CreateDirectoryW(dst, NULL)) {
        if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    WCHAR pat[1024];
    join_path_w(pat, _countof(pat), src, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do {
        if (InterlockedCompareExchange(&g_cancel, 0, 0)) {
            set_error(ctx, L"Installation cancelled by user.");
            ok = false;
            break;
        }
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        WCHAR ssub[1024], dsub[1024];
        join_path_w(ssub, _countof(ssub), src, fd.cFileName);
        join_path_w(dsub, _countof(dsub), dst, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!copy_dir_recursive_w(ctx, ssub, dsub)) { ok = false; break; }
        } else {
            SetFileAttributesW(dsub, FILE_ATTRIBUTE_NORMAL);
            if (!CopyFileW(ssub, dsub, FALSE)) {
                set_error(ctx, L"Failed deploying %ls (err=%lu). Close game if running.", fd.cFileName, GetLastError());
                ok = false;
                break;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

/* ---------------- Core Install / Verify / Uninstall Worker ---------------- */

static void get_url_basename_w(const char *url, WCHAR *out, size_t cap) {
    const char *sl = strrchr(url, '/');
    const char *base = sl ? sl + 1 : url;
    MultiByteToWideChar(CP_UTF8, 0, base, -1, out, (int)cap);
    out[cap - 1] = 0;
}

static bool do_install_or_verify(WorkerCtx *ctx, bool force_verify) {
    WCHAR tmp_dir[1024], saved_ini[1024];
    join_path_w(tmp_dir, _countof(tmp_dir), ctx->target_dir, L"_hd_patch_tmp");
    join_path_w(saved_ini, _countof(saved_ini), tmp_dir, L"_saved_muramasa_2k.ini");

    /* Snapshot existing muramasa_2k.ini before any pack extraction */
    CreateDirectoryW(tmp_dir, NULL);
    WCHAR cur_ini[1024];
    join_path_w(cur_ini, _countof(cur_ini), ctx->target_dir, L"muramasa_2k.ini");
    bool had_ini = file_exists_w(cur_ini);
    if (had_ini) {
        CopyFileW(cur_ini, saved_ini, FALSE);
    }

    /* Check manifest URL (env override or default) */
    WCHAR manifest_url[1024];
    DWORD env_len = GetEnvironmentVariableW(L"MURAMASA_MANIFEST_URL", manifest_url, _countof(manifest_url));
    if (env_len == 0 || env_len >= _countof(manifest_url)) {
        wcsncpy(manifest_url, DEFAULT_MANIFEST_URL, _countof(manifest_url) - 1);
        manifest_url[_countof(manifest_url) - 1] = 0;
    }

    ui_status(ctx, L"Checking release manifest on GitHub...");
    ui_detail(ctx, L"");
    ui_progress(ctx, 10);

    char *manifest_json = http_get_text(manifest_url, 512 * 1024);
    if (!manifest_json) {
        /* Fallback: local payload/ folder next to installer */
        WCHAR self_dir[MAX_PATH], local_payload[1024];
        get_installer_dir_w(self_dir, _countof(self_dir));
        join_path_w(local_payload, _countof(local_payload), self_dir, L"payload");
        if (dir_exists_w(local_payload)) {
            ui_status(ctx, L"Offline mode: deploying local payload folder...");
            if (!copy_dir_recursive_w(ctx, local_payload, ctx->target_dir)) {
                remove_dir_recursive_w(tmp_dir);
                return false;
            }
            apply_ini_options(ctx->target_dir, &ctx->opts, had_ini ? saved_ini : NULL);
            remove_dir_recursive_w(tmp_dir);
            if (!apply_laa_patch_silently(ctx)) return false;
            ui_progress(ctx, 1000);
            _snwprintf(ctx->done_msg, _countof(ctx->done_msg), L"Installed from local payload folder.");
            return true;
        }
        remove_dir_recursive_w(tmp_dir);
        set_error(ctx, L"Could not download release_manifest.json from GitHub.\nCheck your internet connection or place a local 'payload' folder next to the installer.");
        return false;
    }

    ReleaseManifest manifest;
    bool parsed = parse_release_manifest(manifest_json, &manifest);
    free(manifest_json);
    if (!parsed) {
        remove_dir_recursive_w(tmp_dir);
        set_error(ctx, L"Invalid release_manifest.json (no packs found).");
        return false;
    }

    /* Decide which packs need installation */
    bool need_pack[MAX_PACKS];
    int needed_count = 0;
    uint64_t largest_needed_zip = 0;
    uint64_t total_needed_bytes = 0;
    bool any_installed_before = false;

    for (int i = 0; i < manifest.count; i++) {
        bool rec = pack_is_recorded_installed(ctx->target_dir, &manifest.packs[i]);
        bool markers = pack_marker_files_present(ctx->target_dir, &manifest.packs[i], force_verify);

        /* Zero-waste upgrade from v1.0.2: if all core_data_v102 files match exact sizes, skip re-downloading 75 MiB */
        if (!rec && strcmp(manifest.packs[i].id, "core_data_v102") == 0 && core_data_v102_files_intact(ctx->target_dir)) {
            record_pack_installed(ctx->target_dir, &manifest.packs[i]);
            rec = true;
            markers = true;
        }

        if (rec) any_installed_before = true;

        if (force_verify) {
            /* In Verify / Repair mode, always re-verify the tiny (~315 KB) core_patch DLL + deep-checked packs */
            need_pack[i] = (!rec || !markers || strcmp(manifest.packs[i].id, "core_patch") == 0);
        } else {
            need_pack[i] = (!rec || !markers);
        }
        if (need_pack[i]) {
            needed_count++;
            total_needed_bytes += manifest.packs[i].size;
            if (manifest.packs[i].size > largest_needed_zip) {
                largest_needed_zip = manifest.packs[i].size;
            }
        }
    }

    /* Pre-flight disk space check */
    ULARGE_INTEGER avail_bytes;
    avail_bytes.QuadPart = 0;
    if (GetDiskFreeSpaceExW(ctx->target_dir, &avail_bytes, NULL, NULL)) {
        uint64_t req_bytes = !any_installed_before
            ? FRESH_DISK_REQ_BYTES
            : (total_needed_bytes + largest_needed_zip + UPDATE_DISK_HEADROOM);
        if (needed_count > 0 && avail_bytes.QuadPart < req_bytes) {
            remove_dir_recursive_w(tmp_dir);
            set_error(ctx, L"Insufficient free disk space on the game drive.\nAvailable: %.2f GiB — Required: %.2f GiB.",
                      (double)avail_bytes.QuadPart / (1024.0 * 1024.0 * 1024.0),
                      (double)req_bytes / (1024.0 * 1024.0 * 1024.0));
            return false;
        }
    }

    WCHAR self_dir[MAX_PATH], offline_packs_dir[1024];
    get_installer_dir_w(self_dir, _countof(self_dir));
    join_path_w(offline_packs_dir, _countof(offline_packs_dir), self_dir, L"packs");

    int done_needed = 0;
    for (int i = 0; i < manifest.count; i++) {
        if (!need_pack[i]) continue;
        if (InterlockedCompareExchange(&g_cancel, 0, 0)) {
            remove_dir_recursive_w(tmp_dir);
            set_error(ctx, L"Installation cancelled by user.");
            return false;
        }

        const ManifestPack *pk = &manifest.packs[i];
        WCHAR pk_name_w[256], zip_base_w[256];
        MultiByteToWideChar(CP_UTF8, 0, pk->name, -1, pk_name_w, _countof(pk_name_w));
        get_url_basename_w(pk->url, zip_base_w, _countof(zip_base_w));

        /* Check offline packs/<filename> next to installer first */
        WCHAR offline_zip[1024];
        join_path_w(offline_zip, _countof(offline_zip), offline_packs_dir, zip_base_w);
        WCHAR work_zip[1024];
        bool using_offline = false;

        if (file_exists_w(offline_zip)) {
            ui_status(ctx, L"[%d/%d] Verifying local %ls...", done_needed + 1, needed_count, zip_base_w);
            char local_sha[65];
            if (compute_file_sha256(offline_zip, local_sha) && _stricmp(local_sha, pk->sha256) == 0) {
                wcsncpy(work_zip, offline_zip, _countof(work_zip) - 1);
                work_zip[_countof(work_zip) - 1] = 0;
                using_offline = true;
            }
        }

        if (!using_offline) {
            join_path_w(work_zip, _countof(work_zip), tmp_dir, zip_base_w);
            ui_status(ctx, L"[%d/%d] Downloading %ls...", done_needed + 1, needed_count, pk_name_w);
            if (!http_download_file_resumable(ctx, pk->url, work_zip, pk->size, pk_name_w, done_needed, needed_count)) {
                remove_dir_recursive_w(tmp_dir);
                return false;
            }

            ui_status(ctx, L"[%d/%d] Verifying SHA-256 for %ls...", done_needed + 1, needed_count, pk_name_w);
            ui_detail(ctx, L"Checking integrity...");
            char got_sha[65];
            if (!compute_file_sha256(work_zip, got_sha)) {
                remove_dir_recursive_w(tmp_dir);
                if (!ctx->error_msg[0]) set_error(ctx, L"Failed computing SHA-256 for %ls.", pk_name_w);
                return false;
            }
            if (_stricmp(got_sha, pk->sha256) != 0) {
                DeleteFileW(work_zip);
                remove_dir_recursive_w(tmp_dir);
                set_error(ctx, L"SHA-256 checksum mismatch for %ls.\nPlease retry the installation.", pk_name_w);
                return false;
            }
        }

        ui_status(ctx, L"[%d/%d] Extracting %ls...", done_needed + 1, needed_count, pk_name_w);
        ui_detail(ctx, L"Writing files directly to game directory...");
        if (!extract_zip_stored(ctx, work_zip, ctx->target_dir)) {
            if (!using_offline) DeleteFileW(work_zip);
            remove_dir_recursive_w(tmp_dir);
            return false;
        }

        /* Delete staged zip immediately to keep peak temp space <= ~1.9 GiB */
        if (!using_offline) {
            DeleteFileW(work_zip);
        }

        record_pack_installed(ctx->target_dir, pk);
        done_needed++;
        ui_progress(ctx, (done_needed * 980) / (needed_count > 0 ? needed_count : 1));
    }

    /* Restore user INI keys and apply selected GUI toggles */
    apply_ini_options(ctx->target_dir, &ctx->opts, had_ini ? saved_ini : NULL);
    remove_dir_recursive_w(tmp_dir);

    /* Silent 4 GiB LAA patching */
    if (!apply_laa_patch_silently(ctx)) {
        return false;
    }

    ui_progress(ctx, 1000);
    if (force_verify && needed_count == 0) {
        ui_status(ctx, L"Verified: all packs are up to date (v%hs).", manifest.patch_version[0] ? manifest.patch_version : APP_VERSION_A);
        _snwprintf(ctx->done_msg, _countof(ctx->done_msg), L"All HD Patch packs are intact and up to date.");
    } else {
        ui_status(ctx, L"Complete! Full Metal Daemon Muramasa HD Patch v%hs installed.", manifest.patch_version[0] ? manifest.patch_version : APP_VERSION_A);
        _snwprintf(ctx->done_msg, _countof(ctx->done_msg),
                   L"Full Metal Daemon Muramasa HD Patch installed successfully!\nLaunch %ls to play.", ctx->exe_name);
    }
    ui_detail(ctx, L"Ready to launch.");
    return true;
}

static bool do_uninstall(WorkerCtx *ctx) {
    ui_status(ctx, L"Uninstalling HD Patch...");
    ui_detail(ctx, L"Restoring stock executable and removing patch files...");
    ui_progress(ctx, 200);

    WCHAR exe_path[1024], bak_path[1024];
    join_path_w(exe_path, _countof(exe_path), ctx->target_dir, ctx->exe_name);
    if (ctx->is_gog) {
        join_path_w(bak_path, _countof(bak_path), ctx->target_dir, L"muramasa_en_GOG_stock_backup.exe");
    } else {
        join_path_w(bak_path, _countof(bak_path), ctx->target_dir, L"muramasa_en_stock_backup.exe");
    }

    if (file_exists_w(bak_path)) {
        if (!CopyFileW(bak_path, exe_path, FALSE)) {
            set_error(ctx, L"Failed restoring original executable (close the game first).");
            return false;
        }
        DeleteFileW(bak_path);
    }

    const WCHAR *files_to_remove[] = {
        L"d3d11.dll",
        L"muramasa_2k.ini",
        L"muramasa_2k.manifest",
        L"muramasa_videos.manifest",
        L"patch2k.log",
        L".installed_packs.txt"
    };
    for (size_t i = 0; i < _countof(files_to_remove); i++) {
        WCHAR p[1024];
        join_path_w(p, _countof(p), ctx->target_dir, files_to_remove[i]);
        SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(p);
    }

    ui_progress(ctx, 600);
    WCHAR hd_dir[1024], tmp_dir[1024];
    join_path_w(hd_dir, _countof(hd_dir), ctx->target_dir, L"hd_assets");
    join_path_w(tmp_dir, _countof(tmp_dir), ctx->target_dir, L"_hd_patch_tmp");
    if (dir_exists_w(hd_dir)) remove_dir_recursive_w(hd_dir);
    if (dir_exists_w(tmp_dir)) remove_dir_recursive_w(tmp_dir);

    ui_progress(ctx, 1000);
    ui_status(ctx, L"Uninstalled cleanly.");
    ui_detail(ctx, L"Original game files restored.");
    _snwprintf(ctx->done_msg, _countof(ctx->done_msg), L"HD Patch uninstalled and original files restored.");
    return true;
}

static DWORD WINAPI worker_proc(LPVOID param) {
    WorkerCtx *ctx = (WorkerCtx *)param;
    ctx->ok = false;
    ctx->error_msg[0] = 0;
    ctx->done_msg[0] = 0;

    if (ctx->mode == OP_INSTALL) {
        ctx->ok = do_install_or_verify(ctx, false);
    } else if (ctx->mode == OP_VERIFY) {
        ctx->ok = do_install_or_verify(ctx, true);
    } else if (ctx->mode == OP_UNINSTALL) {
        ctx->ok = do_uninstall(ctx);
    }

    InterlockedExchange(&g_busy, 0);
    if (ctx->hwnd) {
        PostMessageW(ctx->hwnd, WM_APP_DONE, ctx->ok ? 1 : 0, 0);
    }
    return ctx->ok ? 0 : 1;
}

/* ---------------- Lightweight Background Update Check ---------------- */

static int compare_semver_a(const char *a, const char *b) {
    int a1 = 0, a2 = 0, a3 = 0, b1 = 0, b2 = 0, b3 = 0;
    sscanf(a, "%d.%d.%d", &a1, &a2, &a3);
    sscanf(b, "%d.%d.%d", &b1, &b2, &b3);
    if (a1 != b1) return (a1 > b1) ? 1 : -1;
    if (a2 != b2) return (a2 > b2) ? 1 : -1;
    if (a3 != b3) return (a3 > b3) ? 1 : -1;
    return 0;
}

static DWORD WINAPI update_check_proc(LPVOID param) {
    HWND hwnd = (HWND)param;
    WCHAR url[1024];
    DWORD len = GetEnvironmentVariableW(L"MURAMASA_MANIFEST_URL", url, _countof(url));
    if (len == 0 || len >= _countof(url)) {
        wcsncpy(url, DEFAULT_MANIFEST_URL, _countof(url) - 1);
        url[_countof(url) - 1] = 0;
    }
    char *json = http_get_text(url, 64 * 1024);
    if (!json) return 0;

    char ver[32] = "";
    if (json_extract_str(json, json + strlen(json), "patch_version", ver, sizeof(ver))) {
        WCHAR ver_w[32];
        MultiByteToWideChar(CP_UTF8, 0, ver, -1, ver_w, _countof(ver_w));
        wcsncpy(g_latest_remote_ver, ver_w, _countof(g_latest_remote_ver) - 1);
        int cmp = compare_semver_a(ver, APP_VERSION_A);
        if (IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_UPDATE_CHECK, (WPARAM)(cmp > 0 ? 1 : 0), 0);
        }
    }
    free(json);
    return 0;
}

/* ---------------- GUI Helpers ---------------- */

static void sync_checkboxes_from_dir(HWND hwnd, const WCHAR *dir) {
    IniOptions o;
    load_ini_options_from_dir(dir, &o);
    SendDlgItemMessageW(hwnd, IDC_CHK_ENABLE2K,   BM_SETCHECK, o.enable_2k       ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_CHK_CRISPFONTS, BM_SETCHECK, o.crisp_fonts     ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_CHK_SHARP,      BM_SETCHECK, o.sharp_filtering ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_CHK_BORDERLESS, BM_SETCHECK, o.borderless_2k   ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_CHK_SKIPINTRO,  BM_SETCHECK, o.skip_intro      ? BST_CHECKED : BST_UNCHECKED, 0);
}

static void read_checkboxes(HWND hwnd, IniOptions *o) {
    o->enable_2k       = (SendDlgItemMessageW(hwnd, IDC_CHK_ENABLE2K,   BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    o->crisp_fonts     = (SendDlgItemMessageW(hwnd, IDC_CHK_CRISPFONTS, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    o->sharp_filtering = (SendDlgItemMessageW(hwnd, IDC_CHK_SHARP,      BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    o->borderless_2k   = (SendDlgItemMessageW(hwnd, IDC_CHK_BORDERLESS, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    o->skip_intro      = (SendDlgItemMessageW(hwnd, IDC_CHK_SKIPINTRO,  BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
}

static void update_path_warnings(HWND hwnd) {
    WCHAR dir[MAX_PATH] = L"";
    GetDlgItemTextW(hwnd, IDC_EDIT_PATH, dir, _countof(dir));
    trim_trailing_slashes(dir);

    WCHAR warn[320] = L"";
    if (dir[0]) {
        if (has_non_ascii_w(dir)) {
            wcscat(warn, L"Note: Non-ASCII path detected (v1.0.3 DLL handles this automatically; ASCII path recommended if issues occur). ");
        }
        if (contains_ci_w(dir, L"\\OneDrive")) {
            wcscat(warn, L"Warning: Folder is inside OneDrive (cloud sync may interfere with large asset files).");
        }
    }
    SetDlgItemTextW(hwnd, IDC_WARN_TEXT, warn);

    WCHAR exe_tmp[64], err_tmp[256];
    bool is_gog = false;
    bool valid = validate_game_dir_w(dir, exe_tmp, _countof(exe_tmp), &is_gog, err_tmp, _countof(err_tmp));
    WCHAR dll_p[1024];
    join_path_w(dll_p, _countof(dll_p), dir, L"d3d11.dll");
    bool patched = valid && file_exists_w(dll_p);

    if (!InterlockedCompareExchange(&g_busy, 0, 0)) {
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_LAUNCH), valid);
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_OPENDIR), dir_exists_w(dir));
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_OPENLOG), valid);
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_UNINSTALL), patched);
    }
}

static void set_controls_busy(HWND hwnd, bool busy) {
    int lock_ids[] = {
        IDC_EDIT_PATH, IDC_BTN_BROWSE,
        IDC_CHK_ENABLE2K, IDC_CHK_CRISPFONTS, IDC_CHK_SHARP, IDC_CHK_BORDERLESS, IDC_CHK_SKIPINTRO,
        IDC_BTN_INSTALL, IDC_BTN_VERIFY, IDC_BTN_UNINSTALL, IDC_BTN_LAUNCH
    };
    for (size_t i = 0; i < _countof(lock_ids); i++) {
        EnableWindow(GetDlgItem(hwnd, lock_ids[i]), !busy);
    }
    EnableWindow(GetDlgItem(hwnd, IDC_BTN_CANCEL), busy);
    if (!busy) update_path_warnings(hwnd);
}

static bool browse_folder_dialog(HWND hwnd, WCHAR *out_path, size_t cap) {
    IFileDialog *pfd = NULL;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileDialog, (void **)&pfd))) {
        DWORD opts = 0;
        pfd->lpVtbl->GetOptions(pfd, &opts);
        pfd->lpVtbl->SetOptions(pfd, opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        pfd->lpVtbl->SetTitle(pfd, L"Select your Full Metal Daemon Muramasa folder (JAST or GOG)");
        if (SUCCEEDED(pfd->lpVtbl->Show(pfd, hwnd))) {
            IShellItem *psi = NULL;
            if (SUCCEEDED(pfd->lpVtbl->GetResult(pfd, &psi))) {
                PWSTR psz = NULL;
                if (SUCCEEDED(psi->lpVtbl->GetDisplayName(psi, SIGDN_FILESYSPATH, &psz)) && psz) {
                    wcsncpy(out_path, psz, cap - 1);
                    out_path[cap - 1] = 0;
                    CoTaskMemFree(psz);
                    ok = true;
                }
                psi->lpVtbl->Release(psi);
            }
        }
        pfd->lpVtbl->Release(pfd);
    }
    return ok;
}

static bool preflight_and_launch_worker(HWND hwnd, OperationMode mode) {
    WCHAR dir[MAX_PATH] = L"";
    GetDlgItemTextW(hwnd, IDC_EDIT_PATH, dir, _countof(dir));
    trim_trailing_slashes(dir);

    WCHAR exe_name[64], err[512];
    bool is_gog = false;
    if (!validate_game_dir_w(dir, exe_name, _countof(exe_name), &is_gog, err, _countof(err))) {
        MessageBoxW(hwnd, err, L"Muramasa HD Patch", MB_ICONWARNING | MB_OK);
        return false;
    }

    /* Running game check */
    if (is_process_running_w(L"muramasa_en.exe") || is_process_running_w(L"muramasa_en_GOG.exe")) {
        MessageBoxW(hwnd, L"Full Metal Daemon Muramasa is currently running.\nPlease close the game before continuing.",
                    L"Muramasa HD Patch", MB_ICONWARNING | MB_OK);
        return false;
    }

    /* Write permission check -> offer UAC relaunch via runas */
    DWORD werr = 0;
    if (!test_dir_writable_w(dir, &werr)) {
        if (werr == ERROR_ACCESS_DENIED) {
            int ans = MessageBoxW(hwnd,
                L"The selected game folder requires Administrator privileges to modify (e.g. inside Program Files).\n\nRelaunch installer as Administrator?",
                L"Administrator Permission Required", MB_ICONQUESTION | MB_YESNO);
            if (ans == IDYES) {
                WCHAR self_exe[MAX_PATH], params[MAX_PATH + 32];
                GetModuleFileNameW(NULL, self_exe, _countof(self_exe));
                _snwprintf(params, _countof(params), L"--target \"%ls\"", dir);
                HINSTANCE hInst = ShellExecuteW(hwnd, L"runas", self_exe, params, NULL, SW_SHOWNORMAL);
                if ((INT_PTR)hInst > 32) {
                    PostQuitMessage(0);
                }
            }
            return false;
        }
        WCHAR msg[512];
        _snwprintf(msg, _countof(msg), L"Cannot write to selected folder (error %lu).", werr);
        MessageBoxW(hwnd, msg, L"Muramasa HD Patch", MB_ICONERROR | MB_OK);
        return false;
    }

    if (mode != OP_UNINSTALL) {
        /* OneDrive confirmation */
        if (contains_ci_w(dir, L"\\OneDrive")) {
            int ans = MessageBoxW(hwnd,
                L"The selected folder is inside OneDrive. Cloud sync can lock or corrupt the ~8 GiB HD asset pack.\n\nProceed anyway?",
                L"OneDrive Warning", MB_ICONWARNING | MB_YESNO);
            if (ans != IDYES) return false;
        }

        /* GOG 18+ restoration check */
        if (is_gog) {
            WCHAR cg_path[1024];
            join_path_w(cg_path, _countof(cg_path), dir, L"cg.npk");
            uint64_t cg_sz = 0;
            if (!get_file_size_w(cg_path, &cg_sz) || cg_sz < GOG_18PLUS_CG_NPK_MIN) {
                WCHAR msg[512];
                _snwprintf(msg, _countof(msg),
                    L"GOG version detected, but cg.npk (%llu bytes) does not match the 18+ restoration patch (expected ~1.38 GiB / %llu bytes).\n\nPlease install the official 18+ restoration patch first, then run this installer again.",
                    (unsigned long long)cg_sz, (unsigned long long)GOG_18PLUS_CG_NPK_EXACT);
                MessageBoxW(hwnd, msg, L"GOG 18+ Restoration Patch Required", MB_ICONERROR | MB_OK);
                return false;
            }
            if (cg_sz != GOG_18PLUS_CG_NPK_EXACT) {
                WCHAR msg[512];
                _snwprintf(msg, _countof(msg),
                    L"GOG cg.npk size (%llu bytes) differs slightly from the standard 18+ build (%llu bytes).\n\nContinue anyway?",
                    (unsigned long long)cg_sz, (unsigned long long)GOG_18PLUS_CG_NPK_EXACT);
                if (MessageBoxW(hwnd, msg, L"GOG Version Check", MB_ICONWARNING | MB_YESNO) != IDYES) {
                    return false;
                }
            }
        }
    } else {
        if (MessageBoxW(hwnd, L"Remove the HD Patch and restore your original game executable?\n(Your save files will NOT be touched.)",
                        L"Confirm Uninstall", MB_ICONQUESTION | MB_YESNO) != IDYES) {
            return false;
        }
    }

    ZeroMemory(&g_ctx, sizeof(g_ctx));
    g_ctx.hwnd = hwnd;
    wcsncpy(g_ctx.target_dir, dir, _countof(g_ctx.target_dir) - 1);
    wcsncpy(g_ctx.exe_name, exe_name, _countof(g_ctx.exe_name) - 1);
    g_ctx.is_gog = is_gog;
    g_ctx.mode = mode;
    g_ctx.silent = false;
    read_checkboxes(hwnd, &g_ctx.opts);

    InterlockedExchange(&g_cancel, 0);
    InterlockedExchange(&g_busy, 1);
    set_controls_busy(hwnd, true);
    g_progress_val = 0;
    InvalidateRect(GetDlgItem(hwnd, IDC_PROGRESS), NULL, FALSE);

    g_worker_thread = CreateThread(NULL, 0, worker_proc, &g_ctx, 0, NULL);
    if (!g_worker_thread) {
        InterlockedExchange(&g_busy, 0);
        set_controls_busy(hwnd, false);
        MessageBoxW(hwnd, L"Failed starting worker thread.", L"Muramasa HD Patch Error", MB_ICONERROR | MB_OK);
        return false;
    }
    return true;
}

static void copy_text_to_clipboard(HWND hwnd, const WCHAR *text) {
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    size_t bytes = (wcslen(text) + 1) * sizeof(WCHAR);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hMem) {
        void *p = GlobalLock(hMem);
        if (p) {
            memcpy(p, text, bytes);
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
    }
    CloseClipboard();
}

/* ---------------- Window Procedure ---------------- */

static int g_dpi = 96;
static int dpi_s(int px) { return MulDiv(px, g_dpi, 96); }

static void create_labeled_checkbox(HWND parent, int chk_id, int lbl_id, const WCHAR *text, int x, int y, int w) {
    HWND hChk = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                              dpi_s(x), dpi_s(y + 2), dpi_s(18), dpi_s(18), parent, (HMENU)(INT_PTR)chk_id, NULL, NULL);
    SendMessageW(hChk, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
    HWND hLbl = CreateWindowW(L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOTIFY,
                              dpi_s(x + 22), dpi_s(y + 1), dpi_s(w - 22), dpi_s(20), parent, (HMENU)(INT_PTR)lbl_id, NULL, NULL);
    SendMessageW(hLbl, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
}

static LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));

        HDC hdc = GetDC(hwnd);
        if (hdc) {
            g_dpi = GetDeviceCaps(hdc, LOGPIXELSX);
            if (g_dpi < 96) g_dpi = 96;
            ReleaseDC(hwnd, hdc);
        }

        g_br_bg = CreateSolidBrush(CLR_BG);
        g_br_surface = CreateSolidBrush(CLR_SURFACE);
        g_font_title = CreateFontW(-dpi_s(18), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_font_ui    = CreateFontW(-dpi_s(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_font_small = CreateFontW(-dpi_s(11), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

        HWND h;
        h = CreateWindowW(L"STATIC", L"FULL METAL DAEMON MURAMASA  |  HD PATCH", WS_CHILD | WS_VISIBLE,
                          dpi_s(22), dpi_s(18), dpi_s(455), dpi_s(26), hwnd, NULL, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_title, TRUE);

        h = CreateWindowW(L"STATIC", L"v" APP_VERSION_W L"  (Checking...)", WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_NOTIFY,
                          dpi_s(480), dpi_s(23), dpi_s(158), dpi_s(20), hwnd, (HMENU)IDC_UPDATE_LINK, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_small, TRUE);

        h = CreateWindowW(L"STATIC", L"Game Folder (JAST USA or GOG):", WS_CHILD | WS_VISIBLE,
                          dpi_s(22), dpi_s(56), dpi_s(340), dpi_s(20), hwnd, NULL, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                          dpi_s(22), dpi_s(80), dpi_s(504), dpi_s(28), hwnd, (HMENU)IDC_EDIT_PATH, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
        SendMessageW(h, EM_SETLIMITTEXT, PATH_CAP - 1, 0);

        h = CreateWindowW(L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          dpi_s(536), dpi_s(80), dpi_s(102), dpi_s(28), hwnd, (HMENU)IDC_BTN_BROWSE, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                          dpi_s(22), dpi_s(112), dpi_s(616), dpi_s(32), hwnd, (HMENU)IDC_WARN_TEXT, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_small, TRUE);

        /* Patch Options (muramasa_2k.ini toggles) */
        h = CreateWindowW(L"STATIC", L"Patch Settings (saved in muramasa_2k.ini):", WS_CHILD | WS_VISIBLE,
                          dpi_s(22), dpi_s(150), dpi_s(360), dpi_s(20), hwnd, NULL, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        create_labeled_checkbox(hwnd, IDC_CHK_ENABLE2K,   IDC_LBL_ENABLE2K,   L"Enable 2K HD Assets",       24, 176, 200);
        create_labeled_checkbox(hwnd, IDC_CHK_CRISPFONTS, IDC_LBL_CRISPFONTS, L"Crisp HD Fonts",           236, 176, 185);
        create_labeled_checkbox(hwnd, IDC_CHK_SHARP,      IDC_LBL_SHARP,      L"Sharp Filtering (AF)",     436, 176, 200);
        create_labeled_checkbox(hwnd, IDC_CHK_BORDERLESS, IDC_LBL_BORDERLESS, L"2560x1440 Borderless Mode", 24, 204, 210);
        create_labeled_checkbox(hwnd, IDC_CHK_SKIPINTRO,  IDC_LBL_SKIPINTRO,  L"Skip Intro Movie",         236, 204, 185);

        /* Dark custom-painted crimson progress bar */
        CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
                      dpi_s(22), dpi_s(244), dpi_s(616), dpi_s(20), hwnd, (HMENU)IDC_PROGRESS, NULL, NULL);

        h = CreateWindowW(L"STATIC", L"Ready. Select your game folder and click Install / Update Patch.", WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
                          dpi_s(22), dpi_s(272), dpi_s(616), dpi_s(20), hwnd, (HMENU)IDC_STATUS_TEXT, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
                          dpi_s(22), dpi_s(295), dpi_s(616), dpi_s(18), hwnd, (HMENU)IDC_DETAIL_TEXT, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_small, TRUE);

        /* Primary Action Buttons */
        h = CreateWindowW(L"BUTTON", L"Install / Update Patch", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          dpi_s(22), dpi_s(328), dpi_s(186), dpi_s(36), hwnd, (HMENU)IDC_BTN_INSTALL, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"BUTTON", L"Verify / Repair", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          dpi_s(218), dpi_s(328), dpi_s(134), dpi_s(36), hwnd, (HMENU)IDC_BTN_VERIFY, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"BUTTON", L"Uninstall Patch", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          dpi_s(362), dpi_s(328), dpi_s(134), dpi_s(36), hwnd, (HMENU)IDC_BTN_UNINSTALL, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW | WS_DISABLED,
                          dpi_s(506), dpi_s(328), dpi_s(132), dpi_s(36), hwnd, (HMENU)IDC_BTN_CANCEL, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        /* Post-Install / Utility Row */
        h = CreateWindowW(L"BUTTON", L"Launch Game", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          dpi_s(22), dpi_s(376), dpi_s(198), dpi_s(30), hwnd, (HMENU)IDC_BTN_LAUNCH, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"BUTTON", L"Open Folder", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          dpi_s(230), dpi_s(376), dpi_s(198), dpi_s(30), hwnd, (HMENU)IDC_BTN_OPENDIR, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        h = CreateWindowW(L"BUTTON", L"Open / Copy Log", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          dpi_s(438), dpi_s(376), dpi_s(200), dpi_s(30), hwnd, (HMENU)IDC_BTN_OPENLOG, NULL, NULL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font_ui, TRUE);

        /* Pre-populate path (CLI --target or auto-detect) */
        WCHAR init_dir[MAX_PATH] = L"";
        if (g_ctx.target_dir[0]) {
            wcsncpy(init_dir, g_ctx.target_dir, _countof(init_dir) - 1);
        } else {
            auto_detect_game_dir_w(init_dir, _countof(init_dir));
        }
        SetDlgItemTextW(hwnd, IDC_EDIT_PATH, init_dir);
        sync_checkboxes_from_dir(hwnd, init_dir);
        update_path_warnings(hwnd);

        /* Background update check */
        HANDLE hUpd = CreateThread(NULL, 0, update_check_proc, hwnd, 0, NULL);
        if (hUpd) CloseHandle(hUpd);
        return 0;
    }

    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lp;
        if (dis->CtlID == IDC_PROGRESS) {
            RECT rc = dis->rcItem;
            HBRUSH bg = CreateSolidBrush(CLR_SURFACE);
            FillRect(dis->hDC, &rc, bg);
            DeleteObject(bg);

            int fill_w = MulDiv(rc.right - rc.left - 2, g_progress_val, 1000);
            if (fill_w > 0) {
                RECT fill = { rc.left + 1, rc.top + 1, rc.left + 1 + fill_w, rc.bottom - 1 };
                HBRUSH red = CreateSolidBrush(CLR_CRIMSON);
                FillRect(dis->hDC, &fill, red);
                DeleteObject(red);
            }

            HPEN pen = CreatePen(PS_SOLID, 1, CLR_BTN_BORDER);
            HPEN oldp = (HPEN)SelectObject(dis->hDC, pen);
            HBRUSH oldb = (HBRUSH)SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
            Rectangle(dis->hDC, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(dis->hDC, oldb);
            SelectObject(dis->hDC, oldp);
            DeleteObject(pen);

            if (g_progress_val > 0) {
                WCHAR pbuf[16];
                _snwprintf(pbuf, _countof(pbuf), L"%d%%", g_progress_val / 10);
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, RGB(255, 255, 255));
                HFONT oldf = (HFONT)SelectObject(dis->hDC, g_font_small);
                DrawTextW(dis->hDC, pbuf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dis->hDC, oldf);
            }
            return TRUE;
        }
        if (dis->CtlType != ODT_BUTTON) break;
        bool disabled = (dis->itemState & ODS_DISABLED) != 0;
        bool pressed  = (dis->itemState & ODS_SELECTED) != 0;
        bool focused  = (dis->itemState & ODS_FOCUS) != 0;
        bool primary  = (dis->CtlID == IDC_BTN_INSTALL);

        COLORREF bg = primary ? (disabled ? CLR_BTN_DISABLED : (pressed ? CLR_CRIMSON_DARK : CLR_CRIMSON))
                              : (disabled ? CLR_BTN_DISABLED : (pressed ? CLR_BTN_HOVER : CLR_BTN_BG));
        COLORREF border = primary ? (disabled ? CLR_BTN_BORDER : RGB(239, 68, 68)) : CLR_BTN_BORDER;
        COLORREF fg = disabled ? CLR_DISABLED_TEXT : (primary ? RGB(255, 255, 255) : CLR_TEXT);

        HBRUSH hbr = CreateSolidBrush(bg);
        FillRect(dis->hDC, &dis->rcItem, hbr);
        DeleteObject(hbr);

        HPEN hpen = CreatePen(PS_SOLID, 1, focused ? RGB(239, 68, 68) : border);
        HPEN oldp = (HPEN)SelectObject(dis->hDC, hpen);
        HBRUSH oldb = (HBRUSH)SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
        Rectangle(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom);
        SelectObject(dis->hDC, oldb);
        SelectObject(dis->hDC, oldp);
        DeleteObject(hpen);

        WCHAR text[128] = L"";
        GetWindowTextW(dis->hwndItem, text, _countof(text));
        SetBkMode(dis->hDC, TRANSPARENT);
        SetTextColor(dis->hDC, fg);
        HFONT oldf = (HFONT)SelectObject(dis->hDC, g_font_ui);
        DrawTextW(dis->hDC, text, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dis->hDC, oldf);

        if (focused) {
            RECT fr = dis->rcItem;
            InflateRect(&fr, -3, -3);
            DrawFocusRect(dis->hDC, &fr);
        }
        return TRUE;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wp;
        HWND ctrl = (HWND)lp;
        int id = GetDlgCtrlID(ctrl);
        SetBkColor(hdc, CLR_BG);
        if (id == IDC_WARN_TEXT) SetTextColor(hdc, CLR_WARN);
        else if (id == IDC_DETAIL_TEXT) SetTextColor(hdc, CLR_MUTED);
        else if (id == IDC_UPDATE_LINK) {
            WCHAR txt[64] = L"";
            GetWindowTextW(ctrl, txt, _countof(txt));
            SetTextColor(hdc, wcsstr(txt, L"Update") ? CLR_ACCENT_OK : CLR_MUTED);
        } else {
            SetTextColor(hdc, CLR_TEXT);
        }
        return (LRESULT)g_br_bg;
    }

    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC)wp;
        SetBkColor(hdc, CLR_SURFACE);
        SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)g_br_surface;
    }

    case WM_ERASEBKGND: {
        HDC hdc = (HDC)wp;
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_br_bg);
        /* Top crimson accent bar (3px) */
        RECT bar = { 0, 0, rc.right, 3 };
        HBRUSH red = CreateSolidBrush(CLR_CRIMSON);
        FillRect(hdc, &bar, red);
        DeleteObject(red);
        return 1;
    }

    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);

        if (id >= IDC_LBL_ENABLE2K && id <= IDC_LBL_SKIPINTRO && code == STN_CLICKED) {
            HWND chk = GetDlgItem(hwnd, id - 100);
            if (chk && IsWindowEnabled(chk)) SendMessageW(chk, BM_CLICK, 0, 0);
            return 0;
        }
        if (id >= IDC_CHK_ENABLE2K && id <= IDC_CHK_SKIPINTRO && code == BN_CLICKED && !InterlockedCompareExchange(&g_busy, 0, 0)) {
            WCHAR dir[PATH_CAP] = L"", ini_p[1024];
            GetDlgItemTextW(hwnd, IDC_EDIT_PATH, dir, _countof(dir));
            trim_trailing_slashes(dir);
            join_path_w(ini_p, _countof(ini_p), dir, L"muramasa_2k.ini");
            if (file_exists_w(ini_p)) {
                IniOptions o;
                read_checkboxes(hwnd, &o);
                apply_ini_options(dir, &o, NULL);
                SetDlgItemTextW(hwnd, IDC_DETAIL_TEXT, L"Saved setting to muramasa_2k.ini.");
            }
            return 0;
        }
        if (id == IDC_EDIT_PATH && code == EN_CHANGE) {
            WCHAR dir[MAX_PATH] = L"";
            GetDlgItemTextW(hwnd, IDC_EDIT_PATH, dir, _countof(dir));
            trim_trailing_slashes(dir);
            if (dir_exists_w(dir)) sync_checkboxes_from_dir(hwnd, dir);
            update_path_warnings(hwnd);
            return 0;
        }
        if (id == IDC_BTN_BROWSE && code == BN_CLICKED) {
            WCHAR chosen[MAX_PATH] = L"";
            if (browse_folder_dialog(hwnd, chosen, _countof(chosen))) {
                SetDlgItemTextW(hwnd, IDC_EDIT_PATH, chosen);
                sync_checkboxes_from_dir(hwnd, chosen);
                update_path_warnings(hwnd);
            }
            return 0;
        }
        if (id == IDC_BTN_INSTALL && code == BN_CLICKED) {
            preflight_and_launch_worker(hwnd, OP_INSTALL);
            return 0;
        }
        if (id == IDC_BTN_VERIFY && code == BN_CLICKED) {
            preflight_and_launch_worker(hwnd, OP_VERIFY);
            return 0;
        }
        if (id == IDC_BTN_UNINSTALL && code == BN_CLICKED) {
            preflight_and_launch_worker(hwnd, OP_UNINSTALL);
            return 0;
        }
        if (id == IDC_BTN_CANCEL && code == BN_CLICKED) {
            InterlockedExchange(&g_cancel, 1);
            abort_active_request();
            SetDlgItemTextW(hwnd, IDC_STATUS_TEXT, L"Cancelling and cleaning up temporary files...");
            EnableWindow(GetDlgItem(hwnd, IDC_BTN_CANCEL), FALSE);
            return 0;
        }
        if (id == IDC_BTN_LAUNCH && code == BN_CLICKED) {
            WCHAR dir[MAX_PATH] = L"", exe_name[64], err[256];
            bool is_gog = false;
            GetDlgItemTextW(hwnd, IDC_EDIT_PATH, dir, _countof(dir));
            trim_trailing_slashes(dir);
            if (validate_game_dir_w(dir, exe_name, _countof(exe_name), &is_gog, err, _countof(err))) {
                WCHAR full_exe[1024];
                join_path_w(full_exe, _countof(full_exe), dir, exe_name);
                ShellExecuteW(hwnd, L"open", full_exe, NULL, dir, SW_SHOWNORMAL);
            }
            return 0;
        }
        if (id == IDC_BTN_OPENDIR && code == BN_CLICKED) {
            WCHAR dir[MAX_PATH] = L"";
            GetDlgItemTextW(hwnd, IDC_EDIT_PATH, dir, _countof(dir));
            if (dir_exists_w(dir)) ShellExecuteW(hwnd, L"open", dir, NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_BTN_OPENLOG && code == BN_CLICKED) {
            WCHAR dir[MAX_PATH] = L"", log_p[1024];
            GetDlgItemTextW(hwnd, IDC_EDIT_PATH, dir, _countof(dir));
            trim_trailing_slashes(dir);
            join_path_w(log_p, _countof(log_p), dir, L"patch2k.log");
            if (file_exists_w(log_p)) {
                ShellExecuteW(hwnd, L"open", log_p, NULL, dir, SW_SHOWNORMAL);
            } else {
                EnterCriticalSection(&g_log_cs);
                copy_text_to_clipboard(hwnd, g_session_log[0] ? g_session_log : L"No patch2k.log yet (launch the game once to generate it).");
                LeaveCriticalSection(&g_log_cs);
                SetDlgItemTextW(hwnd, IDC_DETAIL_TEXT, L"Installer session log copied to clipboard.");
            }
            return 0;
        }
        if (id == IDC_UPDATE_LINK && code == STN_CLICKED) {
            ShellExecuteW(hwnd, L"open", RELEASES_URL, NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        break;
    }

    case WM_APP_STATUS: {
        WCHAR *s = (WCHAR *)lp;
        if (s) { SetDlgItemTextW(hwnd, IDC_STATUS_TEXT, s); free(s); }
        return 0;
    }
    case WM_APP_DETAIL: {
        WCHAR *s = (WCHAR *)lp;
        if (s) { SetDlgItemTextW(hwnd, IDC_DETAIL_TEXT, s); free(s); }
        return 0;
    }
    case WM_APP_PROGRESS: {
        g_progress_val = (int)wp;
        if (g_progress_val < 0) g_progress_val = 0;
        if (g_progress_val > 1000) g_progress_val = 1000;
        InvalidateRect(GetDlgItem(hwnd, IDC_PROGRESS), NULL, FALSE);
        return 0;
    }
    case WM_APP_UPDATE_CHECK: {
        WCHAR buf[64];
        if (wp == 1 && g_latest_remote_ver[0]) {
            _snwprintf(buf, _countof(buf), L"Update available: v%ls", g_latest_remote_ver);
        } else {
            _snwprintf(buf, _countof(buf), L"v" APP_VERSION_W L"  (Up to date)");
        }
        SetDlgItemTextW(hwnd, IDC_UPDATE_LINK, buf);
        InvalidateRect(GetDlgItem(hwnd, IDC_UPDATE_LINK), NULL, TRUE);
        return 0;
    }
    case WM_APP_DONE: {
        if (g_worker_thread) {
            WaitForSingleObject(g_worker_thread, 2000);
            CloseHandle(g_worker_thread);
            g_worker_thread = NULL;
        }
        set_controls_busy(hwnd, false);
        if (wp == 1) {
            MessageBoxW(hwnd, g_ctx.done_msg[0] ? g_ctx.done_msg : L"Done!", L"Muramasa HD Patch", MB_ICONINFORMATION | MB_OK);
        } else {
            SetDlgItemTextW(hwnd, IDC_STATUS_TEXT, L"Failed. See error message.");
            MessageBoxW(hwnd, g_ctx.error_msg[0] ? g_ctx.error_msg : L"Operation failed.", L"Muramasa HD Patch Error", MB_ICONERROR | MB_OK);
        }
        return 0;
    }

    case WM_CLOSE:
        if (InterlockedCompareExchange(&g_busy, 0, 0)) {
            if (MessageBoxW(hwnd, L"An operation is in progress. Cancel and exit?", L"Muramasa HD Patch", MB_ICONQUESTION | MB_YESNO) != IDYES) {
                return 0;
            }
            InterlockedExchange(&g_cancel, 1);
            abort_active_request();
            if (g_worker_thread) {
                WaitForSingleObject(g_worker_thread, 5000);
                CloseHandle(g_worker_thread);
                g_worker_thread = NULL;
            }
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        if (g_font_title) DeleteObject(g_font_title);
        if (g_font_ui) DeleteObject(g_font_ui);
        if (g_font_small) DeleteObject(g_font_small);
        if (g_br_bg) DeleteObject(g_br_bg);
        if (g_br_surface) DeleteObject(g_br_surface);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---------------- Entry Point (GUI + --silent CLI) ---------------- */

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nShowCmd) {
    (void)hPrev; (void)lpCmdLine;
    InitializeCriticalSection(&g_log_cs);
    InitializeCriticalSection(&g_net_cs);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    ZeroMemory(&g_ctx, sizeof(g_ctx));
    default_ini_options(&g_ctx.opts);

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool cli_silent = false;
    bool cli_uninstall = false;
    bool cli_no_skip_intro = false;
    bool cli_verify = false;

    if (argv) {
        for (int i = 1; i < argc; i++) {
            if (_wcsicmp(argv[i], L"--target") == 0 && i + 1 < argc) {
                wcsncpy(g_ctx.target_dir, argv[++i], _countof(g_ctx.target_dir) - 1);
                trim_trailing_slashes(g_ctx.target_dir);
            } else if (_wcsicmp(argv[i], L"--silent") == 0) {
                cli_silent = true;
            } else if (_wcsicmp(argv[i], L"--uninstall") == 0) {
                cli_uninstall = true;
            } else if (_wcsicmp(argv[i], L"--verify") == 0) {
                cli_verify = true;
            } else if (_wcsicmp(argv[i], L"--no-skip-intro") == 0) {
                cli_no_skip_intro = true;
            }
        }
        LocalFree(argv);
    }

    if (cli_silent) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            freopen("CONOUT$", "w", stdout);
            freopen("CONOUT$", "w", stderr);
        }
        if (!g_ctx.target_dir[0]) auto_detect_game_dir_w(g_ctx.target_dir, _countof(g_ctx.target_dir));
        WCHAR err[512];
        if (!validate_game_dir_w(g_ctx.target_dir, g_ctx.exe_name, _countof(g_ctx.exe_name), &g_ctx.is_gog, err, _countof(err))) {
            fwprintf(stderr, L"ERROR: %ls\n", err);
            CoUninitialize();
            DeleteCriticalSection(&g_net_cs);
            DeleteCriticalSection(&g_log_cs);
            return 1;
        }
        if (is_process_running_w(L"muramasa_en.exe") || is_process_running_w(L"muramasa_en_GOG.exe")) {
            fwprintf(stderr, L"ERROR: Game is currently running.\n");
            CoUninitialize();
            DeleteCriticalSection(&g_net_cs);
            DeleteCriticalSection(&g_log_cs);
            return 1;
        }
        if (!cli_uninstall && g_ctx.is_gog) {
            WCHAR cg_p[1024];
            uint64_t cg_sz = 0;
            join_path_w(cg_p, _countof(cg_p), g_ctx.target_dir, L"cg.npk");
            if (!get_file_size_w(cg_p, &cg_sz) || cg_sz < GOG_18PLUS_CG_NPK_MIN) {
                fwprintf(stderr, L"ERROR: GOG 18+ restoration patch required before installing HD Patch.\n");
                CoUninitialize();
                DeleteCriticalSection(&g_net_cs);
                DeleteCriticalSection(&g_log_cs);
                return 1;
            }
        }
        load_ini_options_from_dir(g_ctx.target_dir, &g_ctx.opts);
        if (cli_no_skip_intro) g_ctx.opts.skip_intro = 0;
        g_ctx.silent = true;
        g_ctx.mode = cli_uninstall ? OP_UNINSTALL : (cli_verify ? OP_VERIFY : OP_INSTALL);
        worker_proc(&g_ctx);
        int rc = g_ctx.ok ? 0 : 1;
        if (!g_ctx.ok && g_ctx.error_msg[0]) fwprintf(stderr, L"ERROR: %ls\n", g_ctx.error_msg);
        CoUninitialize();
        DeleteCriticalSection(&g_net_cs);
        DeleteCriticalSection(&g_log_cs);
        return rc;
    }

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = main_wnd_proc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"MuramasaHDPatchInstaller";
    RegisterClassExW(&wc);

    HDC scr = GetDC(NULL);
    if (scr) {
        g_dpi = GetDeviceCaps(scr, LOGPIXELSX);
        if (g_dpi < 96) g_dpi = 96;
        ReleaseDC(NULL, scr);
    }

    RECT wr = { 0, 0, dpi_s(660), dpi_s(426) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&wr, style, FALSE);
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, APP_TITLE_W, style,
                             sx, sy, w, h, NULL, NULL, hInst, NULL);
    ShowWindow(g_hwnd, nShowCmd);
    UpdateWindow(g_hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(g_hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    CoUninitialize();
    DeleteCriticalSection(&g_net_cs);
    DeleteCriticalSection(&g_log_cs);
    return (int)msg.wParam;
}
