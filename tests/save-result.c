/* Exercise the real UI save and close logic without touching PATH or opening dialogs. */
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include "../src/path.h"
#include "../src/registry.h"

static int cancelAt, prompts, warnings, broadcasts, userWrites, sysWrites, closeAttempts;
static BOOL userOK, sysOK;
static BOOL externalUser;

static int WINAPI FakeMessageBox(HWND owner, LPCWSTR text, LPCWSTR title, UINT flags)
{
    (void)owner; (void)text; (void)title;
    if (flags == (MB_OK | MB_ICONWARNING)) warnings++;
    if (++prompts == cancelAt) return IDCANCEL;
    return (flags & MB_YESNOCANCEL) == MB_YESNOCANCEL ? IDYES : IDOK;
}

static LONG WINAPI FakeCreateKey(HKEY root, LPCWSTR key, DWORD reserved,
    LPWSTR cls, DWORD options, REGSAM access, const SECURITY_ATTRIBUTES *attrs,
    PHKEY result, LPDWORD disposition)
{
    (void)root; (void)key; (void)reserved; (void)cls; (void)options;
    (void)access; (void)attrs; (void)result; (void)disposition;
    closeAttempts++;
    return ERROR_ACCESS_DENIED;
}

static wchar_t *FakeBackup(const PathList *user, const PathList *sys)
{
    (void)user; (void)sys;
    return NULL;
}

#define MessageBoxW FakeMessageBox
#define RegCreateKeyExW FakeCreateKey
#define Backup_Save FakeBackup
#include "../src/ui.c"

BOOL Reg_ReadUserPath(HKEY root, wchar_t **out, DWORD *len)
{
    const wchar_t value[] = L"ExternalUserPath";
    (void)root;
    if (!externalUser) return FALSE;
    *out = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, sizeof(value));
    assert(*out);
    CopyMemory(*out, value, sizeof(value));
    if (len) *len = sizeof(value);
    return TRUE;
}

BOOL Reg_ReadSystemPath(wchar_t **out, DWORD *len)
{
    (void)out; (void)len;
    return FALSE;
}

BOOL Reg_WriteUserPath(const wchar_t *text, DWORD bytes)
{
    assert(lstrcmpW(text, L"NewUserPath") == 0);
    assert(bytes == sizeof(L"NewUserPath"));
    userWrites++;
    return userOK;
}

BOOL Reg_WriteSystemPath(const wchar_t *text, DWORD bytes)
{
    assert(lstrcmpW(text, L"NewSystemPath") == 0);
    assert(bytes == sizeof(L"NewSystemPath"));
    sysWrites++;
    return sysOK;
}

void Reg_BroadcastEnvChange(void) { broadcasts++; }

static void Reset(BOOL editUser, BOOL editSys)
{
    if (g_rawUserAtLoad) HeapFree(GetProcessHeap(), 0, g_rawUserAtLoad);
    if (g_rawSysAtLoad) HeapFree(GetProcessHeap(), 0, g_rawSysAtLoad);
    g_rawUserAtLoad = g_rawSysAtLoad = NULL;
    PathList_Init(&g_snapshotUser, FALSE);
    PathList_Init(&g_snapshotSys, TRUE);
    assert(PathList_Add(&g_snapshotUser, L"OldUserPath"));
    assert(PathList_Add(&g_snapshotSys, L"OldSystemPath"));
    CopyMemory(&g_userPath, &g_snapshotUser, sizeof(PathList));
    CopyMemory(&g_sysPath, &g_snapshotSys, sizeof(PathList));
    if (editUser) assert(PathList_Set(&g_userPath, 0, L"NewUserPath"));
    if (editSys) assert(PathList_Set(&g_sysPath, 0, L"NewSystemPath"));
    g_hasSnapshot = g_app.dirty = TRUE;
    userOK = sysOK = TRUE;
    externalUser = FALSE;
    cancelAt = prompts = warnings = broadcasts = userWrites = sysWrites = closeAttempts = 0;
}

int main(void)
{
    Reset(TRUE, FALSE);
    sysOK = FALSE;
    assert(DoSave() && !g_app.dirty && userWrites == 1 && sysWrites == 0 && broadcasts == 1);

    Reset(TRUE, FALSE);
    userOK = FALSE;
    assert(!DoSave() && g_app.dirty && broadcasts == 0 && warnings == 1);

    Reset(TRUE, TRUE);
    sysOK = FALSE;
    assert(!DoSave() && g_app.dirty && userWrites == 1 && sysWrites == 1 && broadcasts == 1);
    assert(!PathTextChanged(&g_snapshotUser, &g_userPath) && PathTextChanged(&g_snapshotSys, &g_sysPath));
    sysOK = TRUE;
    assert(DoSave() && !g_app.dirty && userWrites == 1 && sysWrites == 2 && broadcasts == 2);

    Reset(TRUE, TRUE);
    userOK = FALSE;
    assert(!DoSave() && g_app.dirty && broadcasts == 1 && warnings == 1);
    assert(PathTextChanged(&g_snapshotUser, &g_userPath) && !PathTextChanged(&g_snapshotSys, &g_sysPath));

    Reset(TRUE, TRUE);
    userOK = sysOK = FALSE;
    assert(!DoSave() && g_app.dirty && broadcasts == 0 && warnings == 1);

    Reset(TRUE, FALSE);
    cancelAt = 2; /* Cancel confirmation after choosing Save in the close dialog. */
    MainWndProc(NULL, WM_CLOSE, 0, 0);
    assert(g_app.dirty && closeAttempts == 0 && userWrites == 0 && sysWrites == 0);

    Reset(TRUE, FALSE);
    userOK = FALSE;
    MainWndProc(NULL, WM_CLOSE, 0, 0);
    assert(g_app.dirty && closeAttempts == 0 && userWrites == 1 && warnings == 1);

    Reset(TRUE, FALSE);
    g_rawUserAtLoad = PathList_Join(&g_snapshotUser);
    assert(g_rawUserAtLoad);
    externalUser = TRUE;
    cancelAt = 1;
    assert(!DoSave() && g_app.dirty && userWrites == 0 &&
           lstrcmpW(g_userPath.entries[0].path, L"NewUserPath") == 0);

    Reset(FALSE, FALSE);
    assert(DoSave() && !g_app.dirty && prompts == 0 && userWrites == 0 && sysWrites == 0);
    puts("WinPath save and close regression tests passed.");
    return 0;
}
