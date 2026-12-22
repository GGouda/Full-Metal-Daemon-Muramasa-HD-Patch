#include <stdint.h>
#include <windows.h>

typedef HMODULE (WINAPI *PFN_GetModuleHandleA)(LPCSTR);
typedef FARPROC (WINAPI *PFN_GetProcAddress)(HMODULE, LPCSTR);
typedef DWORD   (WINAPI *PFN_GetModuleFileNameW)(HMODULE, LPWSTR, DWORD);
typedef DWORD   (WINAPI *PFN_GetShortPathNameW)(LPCWSTR, LPWSTR, DWORD);
typedef BOOL    (WINAPI *PFN_SetCurrentDirectoryW)(LPCWSTR);

static int is_pure_ascii_w(const WCHAR *s, DWORD *out_len) {
    DWORD i = 0;
    while (s[i]) {
        if (s[i] >= 0x80) return 0;
        i++;
    }
    if (out_len) *out_len = i;
    return 1;
}

static void copy_ascii_w_to_a(char *dst, const WCHAR *src, DWORD cap) {
    DWORD i = 0;
    while (src[i] && i + 1 < cap) {
        dst[i] = (char)(src[i] & 0x7F);
        i++;
    }
    dst[i] = '\0';
}

__attribute__((section(".ufix"), noinline))
void __cdecl ResolveBaseDirW(
    PFN_GetProcAddress pGetProcAddress,
    PFN_GetModuleHandleA pGetModuleHandleA,
    char *outBaseDir
) {
    volatile char s_k32[13];
    s_k32[0]='k'; s_k32[1]='e'; s_k32[2]='r'; s_k32[3]='n'; s_k32[4]='e'; s_k32[5]='l';
    s_k32[6]='3'; s_k32[7]='2'; s_k32[8]='.'; s_k32[9]='d'; s_k32[10]='l'; s_k32[11]='l'; s_k32[12]=0;

    volatile char s_gmfnw[19];
    s_gmfnw[0]='G'; s_gmfnw[1]='e'; s_gmfnw[2]='t'; s_gmfnw[3]='M'; s_gmfnw[4]='o'; s_gmfnw[5]='d';
    s_gmfnw[6]='u'; s_gmfnw[7]='l'; s_gmfnw[8]='e'; s_gmfnw[9]='F'; s_gmfnw[10]='i'; s_gmfnw[11]='l';
    s_gmfnw[12]='e'; s_gmfnw[13]='N'; s_gmfnw[14]='a'; s_gmfnw[15]='m'; s_gmfnw[16]='e'; s_gmfnw[17]='W'; s_gmfnw[18]=0;

    volatile char s_gspnw[18];
    s_gspnw[0]='G'; s_gspnw[1]='e'; s_gspnw[2]='t'; s_gspnw[3]='S'; s_gspnw[4]='h'; s_gspnw[5]='o';
    s_gspnw[6]='r'; s_gspnw[7]='t'; s_gspnw[8]='P'; s_gspnw[9]='a'; s_gspnw[10]='t'; s_gspnw[11]='h';
    s_gspnw[12]='N'; s_gspnw[13]='a'; s_gspnw[14]='m'; s_gspnw[15]='e'; s_gspnw[16]='W'; s_gspnw[17]=0;

    volatile char s_scdw[21];
    s_scdw[0]='S'; s_scdw[1]='e'; s_scdw[2]='t'; s_scdw[3]='C'; s_scdw[4]='u'; s_scdw[5]='r';
    s_scdw[6]='r'; s_scdw[7]='e'; s_scdw[8]='n'; s_scdw[9]='t'; s_scdw[10]='D'; s_scdw[11]='i';
    s_scdw[12]='r'; s_scdw[13]='e'; s_scdw[14]='c'; s_scdw[15]='t'; s_scdw[16]='o'; s_scdw[17]='r';
    s_scdw[18]='y'; s_scdw[19]='W'; s_scdw[20]=0;

    HMODULE k32 = pGetModuleHandleA((LPCSTR)s_k32);
    if (!k32) {
        outBaseDir[0] = '.';
        outBaseDir[1] = '\0';
        return;
    }

    PFN_GetModuleFileNameW   pGMFNW = (PFN_GetModuleFileNameW)pGetProcAddress(k32, (LPCSTR)s_gmfnw);
    PFN_GetShortPathNameW    pGSPNW = (PFN_GetShortPathNameW)pGetProcAddress(k32, (LPCSTR)s_gspnw);
    PFN_SetCurrentDirectoryW pSCDW  = (PFN_SetCurrentDirectoryW)pGetProcAddress(k32, (LPCSTR)s_scdw);

    WCHAR wpath[640];
    DWORD n = pGMFNW ? pGMFNW(NULL, wpath, 640) : 0;
    if (n == 0 || n >= 640) {
        outBaseDir[0] = '.';
        outBaseDir[1] = '\0';
        return;
    }
    wpath[n] = 0;

    int last_sep = -1;
    for (DWORD i = 0; i < n; i++) {
        if (wpath[i] == L'\\' || wpath[i] == L'/') last_sep = (int)i;
    }
    if (last_sep > 0) {
        wpath[last_sep] = 0;
    }

    DWORD len = 0;
    if (is_pure_ascii_w(wpath, &len) && len > 0 && len < 250) {
        copy_ascii_w_to_a(outBaseDir, wpath, 260);
        return;
    }

    if (pGSPNW) {
        WCHAR wshort[640];
        DWORD sn = pGSPNW(wpath, wshort, 640);
        DWORD slen = 0;
        if (sn > 0 && sn < 640 && is_pure_ascii_w(wshort, &slen) && slen > 0 && slen < 250) {
            copy_ascii_w_to_a(outBaseDir, wshort, 260);
            return;
        }
    }

    if (pSCDW) {
        pSCDW(wpath);
    }
    outBaseDir[0] = '.';
    outBaseDir[1] = '\0';
}
