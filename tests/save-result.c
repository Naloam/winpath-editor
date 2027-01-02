/* Exercise the real UI save and close logic without touching PATH or opening dialogs. */
#include <windows.h>
#include <commdlg.h>
#include <assert.h>
#include <stdio.h>
#include <wchar.h>
#include <string.h>
#include "../src/path.h"
#include "../src/registry.h"

static int cancelAt, prompts, warnings, broadcasts, userWrites, sysWrites, closeAttempts;
static BOOL userOK, sysOK;
static BOOL externalUser, backupExists, backupReadable, backupOK, missingUser, readFails;
static BOOL writeBeforeBackup, userWasWritten, sysWasWritten;
static int backups;
static BOOL failDiff, previewSeen, changeDuringPreview;
static int externalWarnings;
static const wchar_t *expectedPreviewPath;
static const wchar_t *rawUserFixture, *rawSysFixture;
static const wchar_t *exportTarget;
static int exportSuccess, exportErrors, exportWrites, exportFailure;
static BOOL exportShortWrite, exportFlushFailure, exportCloseFailure, exportJoinFailure;
static int exportJoins;


static int WINAPI FakeMessageBox(HWND owner, LPCWSTR text, LPCWSTR title, UINT flags)
{
    (void)owner;
    if (lstrcmpW(title, L"External Changes Detected") == 0) externalWarnings++;
    if (lstrcmpW(title, L"Export") == 0) {
        if (flags == (MB_OK | MB_ICONINFORMATION)) exportSuccess++;
        if (flags == (MB_OK | MB_ICONERROR)) exportErrors++;
    }
    if (changeDuringPreview && flags == (MB_OKCANCEL | MB_ICONINFORMATION))
        externalUser = TRUE;
    if (expectedPreviewPath && flags == (MB_OKCANCEL | MB_ICONINFORMATION)) {
        assert(wcsstr(text, expectedPreviewPath));
        assert(wcsstr(text, L"Proceed with save?"));
        previewSeen = TRUE;
    }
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

static wchar_t *FakeBackup(const wchar_t *user, const wchar_t *sys)
{
    static const wchar_t name[] = L"fixture-created.txt";
    const wchar_t *expectedUser = userWasWritten ? L"NewUserPath"
        : missingUser ? L"" : externalUser ? L"ExternalUserPath" : L"OldUserPath";
    const wchar_t *expectedSys = sysWasWritten ? L"NewSystemPath" : L"OldSystemPath";
    wchar_t *copy;
    assert(lstrcmpW(user, expectedUser) == 0);
    assert(lstrcmpW(sys, expectedSys) == 0);
    backups++;
    if (!backupOK) return NULL;
    copy = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, sizeof(name));
    assert(copy);
    CopyMemory(copy, name, sizeof(name));
    writeBeforeBackup = FALSE;
    return copy;
}

static wchar_t *FakeLatestBackup(void)
{
    const wchar_t name[] = L"fixture-backup.txt";
    if (!backupExists) return NULL;
    wchar_t *copy = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, sizeof(name));
    assert(copy);
    CopyMemory(copy, name, sizeof(name));
    return copy;
}

static BOOL FakeLoadBackup(const wchar_t *name, PathList *user, PathList *sys)
{
    assert(lstrcmpW(name, L"fixture-backup.txt") == 0);
    assert(!user->is_system && sys->is_system);
    if (!backupReadable) return FALSE;
    assert(PathList_Add(user, L"RestoredUserPath"));
    assert(PathList_Add(sys, L"RestoredSystemPath"));
    return TRUE;
}

static wchar_t *FakeDiff(const PathList *old_pl, const PathList *new_pl, const wchar_t *label)
{
    return failDiff ? NULL : PathList_Diff(old_pl, new_pl, label);
}

static BOOL WINAPI FakeSaveFileName(LPOPENFILENAMEW ofn)
{
    if (!exportTarget) return FALSE;
    assert(wcslen(exportTarget) < ofn->nMaxFile);
    lstrcpyW(ofn->lpstrFile, exportTarget);
    return TRUE;
}

static BOOL WINAPI FakeExportWrite(HANDLE h, LPCVOID data, DWORD size, LPDWORD written, LPOVERLAPPED ov)
{
    exportWrites++;
    if (exportWrites == exportFailure) {
        if (exportShortWrite) return WriteFile(h, data, size / 2, written, ov);
        SetLastError(ERROR_DISK_FULL);
        *written = 0;
        return FALSE;
    }
    return WriteFile(h, data, size, written, ov);
}

static BOOL WINAPI FakeExportFlush(HANDLE h)
{
    if (exportFlushFailure) {
        SetLastError(ERROR_WRITE_FAULT);
        return FALSE;
    }
    return FlushFileBuffers(h);
}

static BOOL WINAPI FakeExportClose(HANDLE h)
{
    BOOL ok = CloseHandle(h);
    return exportCloseFailure ? FALSE : ok;
}

static wchar_t *FakeExportJoin(const PathList *pl)
{
    if (exportJoinFailure && ++exportJoins == 2) return NULL;
    return PathList_Join(pl);
}

#define GetSaveFileNameW FakeSaveFileName
#define WriteFile FakeExportWrite
#define FlushFileBuffers FakeExportFlush
#define CloseHandle FakeExportClose
#define PathList_Join FakeExportJoin
#define PathList_Diff FakeDiff
#define MessageBoxW FakeMessageBox
#define RegCreateKeyExW FakeCreateKey
#define Backup_Save FakeBackup
#define Backup_FindLatest FakeLatestBackup
#define Backup_Load FakeLoadBackup
#include "../src/ui.c"
#undef Backup_Save
#undef Backup_FindLatest
#undef Backup_Load
#undef PathList_Diff
#undef GetSaveFileNameW
#undef WriteFile
#undef FlushFileBuffers
#undef CloseHandle
#undef PathList_Join

LONG Reg_ReadPathForBackup(BOOL is_system, wchar_t **out)
{
    const wchar_t *value;
    size_t bytes;
    *out = NULL;
    if (readFails) return ERROR_ACCESS_DENIED;
    if (!is_system && missingUser && !userWasWritten) return ERROR_FILE_NOT_FOUND;
    value = is_system ? (sysWasWritten ? L"NewSystemPath" : L"OldSystemPath")
                      : (userWasWritten ? L"NewUserPath" : externalUser ? L"ExternalUserPath" : L"OldUserPath");
    if (is_system && rawSysFixture) value = rawSysFixture;
    if (!is_system && rawUserFixture) value = rawUserFixture;
    bytes = (wcslen(value) + 1) * sizeof(wchar_t);
    *out = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, bytes);
    assert(*out);
    CopyMemory(*out, value, bytes);
    return ERROR_SUCCESS;
}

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
    assert(!writeBeforeBackup && backups > 0);
    userWrites++;
    if (userOK) userWasWritten = TRUE;
    return userOK;
}

BOOL Reg_WriteSystemPath(const wchar_t *text, DWORD bytes)
{
    assert(lstrcmpW(text, L"NewSystemPath") == 0);
    assert(bytes == sizeof(L"NewSystemPath"));
    assert(!writeBeforeBackup && backups > 0);
    sysWrites++;
    if (sysOK) sysWasWritten = TRUE;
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
    g_rawUserAtLoad = PathList_Join(&g_snapshotUser);
    g_rawSysAtLoad = PathList_Join(&g_snapshotSys);
    assert(g_rawUserAtLoad && g_rawSysAtLoad);
    CopyMemory(&g_userPath, &g_snapshotUser, sizeof(PathList));
    CopyMemory(&g_sysPath, &g_snapshotSys, sizeof(PathList));
    if (editUser) assert(PathList_Set(&g_userPath, 0, L"NewUserPath"));
    if (editSys) assert(PathList_Set(&g_sysPath, 0, L"NewSystemPath"));
    g_hasSnapshot = g_app.dirty = TRUE;
    userOK = sysOK = TRUE;
    externalUser = backupExists = backupReadable = missingUser = readFails = FALSE;
    rawUserFixture = rawSysFixture = NULL;
    failDiff = previewSeen = changeDuringPreview = FALSE;
    externalWarnings = 0;
    expectedPreviewPath = NULL;
    userWasWritten = sysWasWritten = FALSE;
    writeBeforeBackup = backupOK = TRUE;
    backups = 0;
    cancelAt = prompts = warnings = broadcasts = userWrites = sysWrites = closeAttempts = 0;
}

/* Use a per-process temporary directory for real backup file I/O. */
static void TestBackupFiles(void)
{
    wchar_t temp[MAX_PATH], testDir[MAX_PATH], folder[MAX_PATH];
    wchar_t *first, *second;
    PathList *loaded = (PathList *)HeapAlloc(GetProcessHeap(), 0, 2 * sizeof(PathList));
    assert(loaded);
    assert(GetTempPathW(MAX_PATH, temp) > 0);
    assert(GetTempFileNameW(temp, L"wpe", 0, testDir));
    assert(DeleteFileW(testDir) && CreateDirectoryW(testDir, NULL));
    assert(SetEnvironmentVariableW(L"LOCALAPPDATA", testDir));

    first = Backup_Save(L"C:\\first;%SystemRoot%\\System32", L"C:\\system");
    second = Backup_Save(L"C:\\second", L"C:\\system");
    assert(first && second && lstrcmpW(first, second) != 0);
    PathList_Init(&loaded[0], FALSE);
    PathList_Init(&loaded[1], TRUE);
    assert(Backup_Load(first, &loaded[0], &loaded[1]));
    assert(loaded[0].count == 2 && loaded[1].count == 1);
    assert(lstrcmpW(loaded[0].entries[0].path, L"C:\\first") == 0);
    assert(lstrcmpW(loaded[0].entries[1].path, L"%SystemRoot%\\System32") == 0);
    assert(Backup_Load(second, &loaded[0], &loaded[1]));
    assert(loaded[0].count == 1 && lstrcmpW(loaded[0].entries[0].path, L"C:\\second") == 0);

    {
        static const wchar_t incomplete[] = L"User PATH:\r\nC:\\changed\r\n\r\n";
        static const wchar_t legacy[] =
            L"\xFEFF" L"User PATH (1 entries):\r\nC:\\legacy\r\n\r\nSystem PATH (0 entries):\r\n";
        const wchar_t *samples[] = {incomplete, legacy, legacy};
        const DWORD sizes[] = {
            sizeof(incomplete) - sizeof(wchar_t),
            sizeof(legacy) - sizeof(wchar_t) - 1,
            sizeof(legacy) - sizeof(wchar_t)
        };
        wchar_t file[MAX_PATH];
        unsigned int i;
        assert(GetTempFileNameW(testDir, L"wpe", 0, file));
        for (i = 0; i < ARRAYSIZE(samples); i++) {
            DWORD written;
            HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
            assert(h != INVALID_HANDLE_VALUE);
            assert(WriteFile(h, samples[i], sizes[i], &written, NULL) && written == sizes[i]);
            assert(CloseHandle(h));
            if (i < 2) {
                assert(!Backup_Load(file, &loaded[0], &loaded[1]));
                assert(loaded[0].count == 1 && lstrcmpW(loaded[0].entries[0].path, L"C:\\second") == 0);
                assert(loaded[1].count == 1 && lstrcmpW(loaded[1].entries[0].path, L"C:\\system") == 0);
            } else {
                assert(Backup_Load(file, &loaded[0], &loaded[1]));
                assert(loaded[0].count == 1 && lstrcmpW(loaded[0].entries[0].path, L"C:\\legacy") == 0);
                assert(loaded[1].count == 0);
            }
        }
        assert(DeleteFileW(file));
    }

    {
        wchar_t tooLong[PATH_MAX_LEN + 1], *oversized;
        wmemset(tooLong, L'A', PATH_MAX_LEN);
        tooLong[PATH_MAX_LEN] = L'\0';
        oversized = Backup_Save(L"C:\\changed", tooLong);
        assert(oversized);
        assert(!Backup_Load(oversized, &loaded[0], &loaded[1]));
        /* Neither list may have changed when the second section is too large. */
        assert(loaded[0].count == 1 && lstrcmpW(loaded[0].entries[0].path, L"C:\\legacy") == 0);
        assert(loaded[1].count == 0);
        assert(DeleteFileW(oversized));
        HeapFree(GetProcessHeap(), 0, oversized);
    }

    assert(DeleteFileW(first) && DeleteFileW(second));
    HeapFree(GetProcessHeap(), 0, first);
    HeapFree(GetProcessHeap(), 0, second);
    HeapFree(GetProcessHeap(), 0, loaded);
    assert(swprintf_s(folder, MAX_PATH, L"%s\\WinPathEditor\\backup", testDir) > 0);
    assert(RemoveDirectoryW(folder));
    assert(swprintf_s(folder, MAX_PATH, L"%s\\WinPathEditor", testDir) > 0);
    assert(RemoveDirectoryW(folder) && RemoveDirectoryW(testDir));
}


/* Process-local fixture variables only; never change the real PATH. */
static void TestExpansionBounds(void)
{
    static const wchar_t longName[] = L"WINPATH_EDITOR_TEST_LONG";
    static const wchar_t shortName[] = L"WINPATH_EDITOR_TEST_SHORT";
    wchar_t longValue[PATH_MAX_LEN + 65];
    PathList *list = (PathList *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(PathList));
    wchar_t *joined;
    assert(list);
    wmemset(longValue, L'A', PATH_MAX_LEN + 64);
    longValue[PATH_MAX_LEN + 64] = L'\0';
    assert(SetEnvironmentVariableW(longName, longValue));
    assert(SetEnvironmentVariableW(shortName, L"C:\\WinPathEditorFixture"));
    PathList_Init(list, FALSE);
    assert(PathList_Add(list, L"%WINPATH_EDITOR_TEST_SHORT%"));
    assert(PathList_Add(list, L"%WINPATH_EDITOR_TEST_LONG%\\A"));
    assert(PathList_Add(list, L"%WINPATH_EDITOR_TEST_LONG%\\B"));
    assert(PathList_Add(list, L"c:\\WinPathEditorFixture\\"));
    /* Confirm Windows really reports insufficient buffer space. */
    assert(ExpandEnvironmentStringsW(list->entries[1].path, NULL, 0) > PATH_MAX_LEN);
    PathList_Validate(list);
    assert(lstrcmpW(list->entries[0].expanded, L"C:\\WinPathEditorFixture") == 0);
    assert(list->entries[1].expanded[0] == L'\0');
    assert(list->entries[2].expanded[0] == L'\0');
    assert(list->entries[1].status == PST_HAS_ENVVAR);
    assert(list->entries[2].status == PST_HAS_ENVVAR);
    assert(PathList_MarkDuplicates(list) == 1);
    assert(list->entries[3].status & PST_DUPLICATE);
    assert(PathList_RemoveDuplicates(list) == 1);
    joined = PathList_Join(list);
    assert(joined && lstrcmpW(joined, L"%WINPATH_EDITOR_TEST_SHORT%;%WINPATH_EDITOR_TEST_LONG%\\A;%WINPATH_EDITOR_TEST_LONG%\\B") == 0);
    HeapFree(GetProcessHeap(), 0, joined);
    HeapFree(GetProcessHeap(), 0, list);
    assert(SetEnvironmentVariableW(longName, NULL));
    assert(SetEnvironmentVariableW(shortName, NULL));
}

static void TestLoadCapacity(void)
{
    wchar_t tooLong[PATH_MAX_LEN + 1], many[2 * (PATH_MAX_ENTRIES + 1) + 1];
    int i;
    PathList *list = (PathList *)HeapAlloc(GetProcessHeap(), 0, sizeof(PathList));
    assert(list);
    PathList_Init(list, FALSE);
    assert(PathList_Add(list, L"Original"));
    wmemset(tooLong, L'A', PATH_MAX_LEN);
    tooLong[PATH_MAX_LEN] = L'\0';
    assert(!PathList_Parse(list, tooLong));
    assert(list->count == 1 && lstrcmpW(list->entries[0].path, L"Original") == 0);
    tooLong[PATH_MAX_LEN - 1] = L'\0';
    assert(PathList_Parse(list, tooLong) && list->count == 1);
    assert(lstrlenW(list->entries[0].path) == PATH_MAX_LEN - 1);
    for (i = 0; i < PATH_MAX_ENTRIES + 1; i++) {
        many[2 * i] = L'A';
        many[2 * i + 1] = L';';
    }
    many[2 * (PATH_MAX_ENTRIES + 1)] = L'\0';
    assert(!PathList_Parse(list, many));
    assert(list->count == 1 && lstrlenW(list->entries[0].path) == PATH_MAX_LEN - 1);
    many[2 * PATH_MAX_ENTRIES] = L'\0';
    assert(PathList_Parse(list, many) && list->count == PATH_MAX_ENTRIES);
    assert(PathList_Parse(list, L";; \t;A; B ;") && list->count == 2);
    HeapFree(GetProcessHeap(), 0, list);

    /* Simulate a bad system PATH at startup; never use the real registry. */
    Reset(FALSE, FALSE);
    rawUserFixture = L"ChangedUserPath";
    rawSysFixture = tooLong;
    tooLong[PATH_MAX_LEN - 1] = L'A';
    assert(!DoRefresh());
    assert(lstrcmpW(g_userPath.entries[0].path, L"OldUserPath") == 0);
    assert(lstrcmpW(g_sysPath.entries[0].path, L"OldSystemPath") == 0);
    assert(prompts == 1 && !userWrites && !sysWrites && !broadcasts);

    Reset(FALSE, FALSE);
    readFails = TRUE;
    assert(!DoRefresh() && prompts == 1 && !userWrites && !sysWrites);
    Reset(FALSE, FALSE);
    missingUser = TRUE;
    assert(DoRefresh() && g_userPath.count == 0 && g_sysPath.count == 1);
    assert(!userWrites && !sysWrites);
}

/* Exercise max-length additions, removals, moves and diff buffer growth. */
static void TestLongDiff(void)
{
    wchar_t a[PATH_MAX_LEN], b[PATH_MAX_LEN], c[PATH_MAX_LEN];
    wchar_t *diff;
    wmemset(a, L'A', PATH_MAX_LEN - 1);
    wmemset(b, L'B', PATH_MAX_LEN - 1);
    wmemset(c, L'C', PATH_MAX_LEN - 1);
    a[PATH_MAX_LEN - 1] = b[PATH_MAX_LEN - 1] = c[PATH_MAX_LEN - 1] = L'\0';
    Reset(FALSE, FALSE);
    PathList_Init(&g_snapshotUser, FALSE);
    PathList_Init(&g_userPath, FALSE);
    assert(PathList_Add(&g_snapshotUser, a));
    assert(PathList_Add(&g_snapshotUser, b));
    assert(PathList_Add(&g_userPath, b));
    assert(PathList_Add(&g_userPath, c));
    diff = PathList_Diff(&g_snapshotUser, &g_userPath, L"User PATH");
    assert(diff && wcsstr(diff, a) && wcsstr(diff, b) && wcsstr(diff, c));
    assert(wcsstr(diff, L" #2 -> #1\r\n"));
    assert(wcsstr(diff, L"  + C") && wcsstr(diff, L"  - A"));
    assert(lstrlenW(diff) > 4096);
    HeapFree(GetProcessHeap(), 0, diff);

    HeapFree(GetProcessHeap(), 0, g_rawUserAtLoad);
    g_rawUserAtLoad = PathList_Join(&g_snapshotUser);
    assert(g_rawUserAtLoad);
    rawUserFixture = g_rawUserAtLoad;
    expectedPreviewPath = c;
    cancelAt = 1;
    assert(!DoSave() && previewSeen && g_app.dirty);
    assert(!userWrites && !sysWrites && !backups && !broadcasts);
    expectedPreviewPath = NULL;

    Reset(TRUE, TRUE);
    failDiff = TRUE;
    assert(!DoSave() && g_app.dirty && prompts == 1);
    assert(!userWrites && !sysWrites && !backups && !broadcasts);
}

/* Equal path strings are separate occurrences in a PATH list. */
static void TestDuplicateDiff(void)
{
    static const struct {
        const wchar_t *oldText, *newText, *expected;
    } cases[] = {
        {L"A;A", L"A;A", L"User PATH:\r\n  (no changes)\r\n"},
        {L"A;A", L"A", L"User PATH:\r\n  - A\r\n"},
        {L"A", L"A;A", L"User PATH:\r\n  + A\r\n"},
        {L"A;B;A", L"A;A;B",
         L"User PATH:\r\n  \x2191 A #3 -> #2\r\n  \x2191 B #2 -> #3\r\n"},
        {L"A;A;A", L"A", L"User PATH:\r\n  - A\r\n  - A\r\n"},
        {L"A", L"A;A;A", L"User PATH:\r\n  + A\r\n  + A\r\n"},
    };
    unsigned int i;
    wchar_t *diff;
    Reset(FALSE, FALSE);
    for (i = 0; i < ARRAYSIZE(cases); i++) {
        assert(PathList_Parse(&g_snapshotUser, cases[i].oldText));
        assert(PathList_Parse(&g_userPath, cases[i].newText));
        diff = PathList_Diff(&g_snapshotUser, &g_userPath, L"User PATH");
        assert(diff && lstrcmpW(diff, cases[i].expected) == 0);
        HeapFree(GetProcessHeap(), 0, diff);
    }

    /* The actual Save confirmation must display the removed duplicate. */
    assert(PathList_Parse(&g_snapshotUser, L"Duplicate;Duplicate"));
    assert(PathList_Parse(&g_userPath, L"Duplicate"));
    HeapFree(GetProcessHeap(), 0, g_rawUserAtLoad);
    g_rawUserAtLoad = PathList_Join(&g_snapshotUser);
    assert(g_rawUserAtLoad);
    rawUserFixture = g_rawUserAtLoad;
    expectedPreviewPath = L"  - Duplicate\r\n";
    cancelAt = 1;
    assert(!DoSave() && previewSeen && g_app.dirty);
    assert(!userWrites && !sysWrites && !backups && !broadcasts);
    expectedPreviewPath = NULL;
}

static void TestExternalChanges(void)
{
    /* A missing value at load is distinct from an empty/present value. */
    Reset(FALSE, FALSE);
    missingUser = TRUE;
    assert(DoRefresh());
    assert(g_rawUserAtLoad == NULL);
    assert(PathList_Add(&g_userPath, L"NewUserPath"));
    g_app.dirty = TRUE;
    missingUser = FALSE;
    externalUser = TRUE;
    cancelAt = 1;
    assert(!DoSave() && externalWarnings == 1 && g_app.dirty);
    assert(!backups && !userWrites && !sysWrites && !broadcasts);

    /* An external deletion also requires explicit overwrite approval. */
    Reset(FALSE, FALSE);
    assert(DoRefresh());
    assert(g_rawUserAtLoad && lstrcmpW(g_rawUserAtLoad, L"OldUserPath") == 0);
    assert(PathList_Set(&g_userPath, 0, L"NewUserPath"));
    g_app.dirty = TRUE;
    missingUser = TRUE;
    cancelAt = 1;
    assert(!DoSave() && externalWarnings == 1 && g_app.dirty);
    assert(!backups && !userWrites && !sysWrites && !broadcasts);

    /* Do not overwrite changes that arrive while the save preview is open. */
    Reset(TRUE, FALSE);
    changeDuringPreview = TRUE;
    assert(!DoSave() && g_app.dirty && externalWarnings == 0);
    assert(!backups && !userWrites && !sysWrites && !broadcasts);

    /* A change to an unedited PATH does not prevent saving the edited list;
       the backup still captures the live external value. */
    Reset(FALSE, TRUE);
    changeDuringPreview = TRUE;
    assert(DoSave() && externalWarnings == 0 && backups == 1 && sysWrites == 1);
    assert(userWrites == 0 && broadcasts == 1);

    /* Missing at both load and save is not a conflict. */
    Reset(FALSE, FALSE);
    missingUser = TRUE;
    assert(DoRefresh());
    assert(PathList_Add(&g_userPath, L"NewUserPath"));
    g_app.dirty = TRUE;
    assert(DoSave() && externalWarnings == 0 && backups == 1 && userWrites == 1);
}

/* Reordering/deleting after validation must not let cached flags delete
   the last copy or the wrong (now first) occurrence. */
static void TestDedupAfterEdits(void)
{
    PathList *list = (PathList *)HeapAlloc(GetProcessHeap(), 0, sizeof(PathList));
    assert(list);
    PathList_Init(list, FALSE);

    assert(PathList_Parse(list, L"C:\\A;c:\\a\\;C:\\B"));
    assert(PathList_MarkDuplicates(list) == 1);
    assert(PathList_Remove(list, 0));
    assert(PathList_RemoveDuplicates(list) == 0);
    assert(list->count == 2 && lstrcmpW(list->entries[0].path, L"c:\\a\\") == 0);
    assert(!(list->entries[0].status & PST_DUPLICATE));

    assert(PathList_Parse(list, L"C:\\A;C:\\B;c:\\a\\"));
    assert(PathList_MarkDuplicates(list) == 1);
    assert(PathList_MoveUp(list, 2));
    assert(PathList_MoveUp(list, 1));
    assert(PathList_RemoveDuplicates(list) == 1);
    assert(list->count == 2 && lstrcmpW(list->entries[0].path, L"c:\\a\\") == 0);
    assert(lstrcmpW(list->entries[1].path, L"C:\\B") == 0);

    assert(PathList_Parse(list, L"C:\\A;C:\\B"));
    assert(PathList_MarkDuplicates(list) == 0);
    assert(PathList_Add(list, L"c:\\a\\"));
    assert(PathList_RemoveDuplicates(list) == 1 && list->count == 2);
    HeapFree(GetProcessHeap(), 0, list);
}

static void TestDedupExpansionChange(void)
{
    PathList *list = (PathList *)HeapAlloc(GetProcessHeap(), 0, sizeof(PathList));
    static const wchar_t fixture[] = L"WINPATH_EDITOR_DEDUP_FIXTURE";
    assert(list);
    PathList_Init(list, FALSE);
    assert(SetEnvironmentVariableW(fixture, L"C:\\FixtureA"));
    assert(PathList_Parse(list, L"C:\\FixtureA;%WINPATH_EDITOR_DEDUP_FIXTURE%"));
    assert(PathList_MarkDuplicates(list) == 1);
    assert(SetEnvironmentVariableW(fixture, L"C:\\FixtureB"));
    assert(PathList_RemoveDuplicates(list) == 0 && list->count == 2);
    assert(!(list->entries[1].status & PST_DUPLICATE));
    assert(SetEnvironmentVariableW(fixture, NULL));
    HeapFree(GetProcessHeap(), 0, list);
}

static void TestDedupUndo(void)
{
    Reset(FALSE, FALSE);
    g_hasUndo = FALSE;
    assert(PathList_Parse(&g_userPath, L"C:\\A;c:\\a\\;C:\\B"));
    assert(PathList_Parse(&g_sysPath, L"D:\\X;d:\\x\\"));
    assert(PathList_MarkDuplicates(&g_userPath) == 1);
    assert(PathList_MarkDuplicates(&g_sysPath) == 1);
    DoDedup();
    assert(g_userPath.count == 2 && g_sysPath.count == 1);
    assert(g_hasUndo);
    DoDedup(); /* A no-op must not replace the useful undo snapshot. */
    RestoreUndoSnapshot();
    assert(g_userPath.count == 3 && g_sysPath.count == 2);
    assert(g_userPath.entries[1].status & PST_DUPLICATE);
    assert(g_sysPath.entries[1].status & PST_DUPLICATE);
    assert(!g_hasUndo && !userWrites && !sysWrites && !broadcasts);
}


static void TestSingleEntryRoundTrip(void)
{
    static const wchar_t *invalid[] = {
        NULL, L"", L";", L"C:\\A;C:\\B", L"A\rB", L"A\nB", L"A ", L"A\t", L" \t"
    };
    static const wchar_t *valid[] = {
        L"C:\\Program Files\\Tool", L" leading", L"%SystemRoot%\\bin", L"C:\\",
        L"\\\\fixture\\share", L"C:\\\x76EE\x5F55"
    };
    PathList *list = (PathList *)HeapAlloc(GetProcessHeap(), 0, sizeof(PathList));
    PathList *roundtrip = (PathList *)HeapAlloc(GetProcessHeap(), 0, sizeof(PathList));
    wchar_t longPath[PATH_MAX_LEN + 1], *joined;
    size_t i;
    assert(list && roundtrip);
    PathList_Init(list, FALSE);
    PathList_Init(roundtrip, FALSE);
    assert(PathList_Add(list, L"Original"));
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        assert(!PathList_Add(list, invalid[i]));
        assert(!PathList_Set(list, 0, invalid[i]));
        assert(list->count == 1 && lstrcmpW(list->entries[0].path, L"Original") == 0);
    }
    wmemset(longPath, L'x', PATH_MAX_LEN);
    longPath[PATH_MAX_LEN] = L'\0';
    assert(!PathList_Add(list, longPath));
    assert(!PathList_Set(list, 0, longPath));
    longPath[PATH_MAX_LEN - 1] = L'\0';
    assert(PathList_Set(list, 0, longPath));
    for (i = 0; i < sizeof(valid) / sizeof(valid[0]); i++)
        assert(PathList_Add(list, valid[i]));
    joined = PathList_Join(list);
    assert(joined && PathList_Parse(roundtrip, joined));
    assert(roundtrip->count == list->count);
    for (i = 0; i < (size_t)list->count; i++)
        assert(lstrcmpW(roundtrip->entries[i].path, list->entries[i].path) == 0);
    HeapFree(GetProcessHeap(), 0, joined);
    HeapFree(GetProcessHeap(), 0, list);
    HeapFree(GetProcessHeap(), 0, roundtrip);
}


static void TestSingleEntryEditUndo(void)
{
    int i;
    Reset(FALSE, FALSE);
    g_app.dirty = g_hasUndo = FALSE;
    assert(!ApplyPathEdit(&g_userPath, 0, L"New;Extra"));
    assert(!ApplyPathEdit(&g_userPath, -1, L""));
    assert(ApplyPathEdit(&g_userPath, 0, L"OldUserPath"));
    assert(!g_app.dirty && !g_hasUndo);

    assert(ApplyPathEdit(&g_userPath, 0, L"EditedPath"));
    assert(g_app.dirty && g_hasUndo);
    assert(!ApplyPathEdit(&g_userPath, 0, L"Bad "));
    assert(ApplyPathEdit(&g_userPath, 0, L"EditedPath"));
    RestoreUndoSnapshot();
    assert(lstrcmpW(g_userPath.entries[0].path, L"OldUserPath") == 0);
    assert(lstrcmpW(g_sysPath.entries[0].path, L"OldSystemPath") == 0);

    Reset(FALSE, FALSE);
    g_app.dirty = g_hasUndo = FALSE;
    for (i = 1; i < PATH_MAX_ENTRIES; i++)
        assert(PathList_Add(&g_userPath, L"Fixture"));
    assert(!ApplyPathEdit(&g_userPath, -1, L"Overflow"));
    assert(g_userPath.count == PATH_MAX_ENTRIES && !g_app.dirty && !g_hasUndo);
    assert(!userWrites && !sysWrites && !broadcasts);
}

static void TestOverlongInlineEdit(void)
{
    HWND parent, edit;
    wchar_t overlong[PATH_MAX_LEN + 1];
    Reset(FALSE, FALSE);
    g_app.dirty = g_hasUndo = FALSE;
    wmemset(overlong, L'x', PATH_MAX_LEN);
    overlong[PATH_MAX_LEN] = L'\0';
    parent = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED,
        0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
    assert(parent);
    edit = CreateWindowExW(0, L"EDIT", overlong, WS_CHILD | ES_AUTOHSCROLL,
        0, 0, 100, 20, parent, NULL, GetModuleHandleW(NULL), NULL);
    assert(edit && GetWindowTextLengthW(edit) == PATH_MAX_LEN);
    g_app.hListUser = parent;
    SetWindowLongPtrW(edit, GWLP_USERDATA, 0);
    assert(SetWindowSubclass(edit, EditSubclassProc, 0, 0));
    EditSubclassProc(edit, WM_KEYDOWN, VK_RETURN, 0, 0, 0);
    assert(!IsWindow(edit) && warnings == 1);
    assert(!g_app.dirty && !g_hasUndo);
    assert(lstrcmpW(g_userPath.entries[0].path, L"OldUserPath") == 0);
    assert(!userWrites && !sysWrites && !broadcasts);
    g_app.hListUser = NULL;
    DestroyWindow(parent);
}

static void ExpectExportFile(const wchar_t *file, const wchar_t *expected)
{
    wchar_t contents[256] = {0};
    DWORD read = 0, size = (DWORD)(wcslen(expected) * sizeof(wchar_t));
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    assert(h != INVALID_HANDLE_VALUE);
    assert(GetFileSize(h, NULL) == size);
    assert(ReadFile(h, contents, sizeof(contents), &read, NULL) && read == size);
    assert(memcmp(contents, expected, size) == 0);
    assert(CloseHandle(h));
}

static void TestExportFiles(void)
{
    static const wchar_t initial[] = L"previous export";
    static const wchar_t complete[] =
        L"User PATH:\r\nNewUserPath;%SystemRoot%\\System32\r\n\r\nSystem PATH:\r\nNewSystemPath\r\n";
    static const wchar_t empty[] = L"User PATH:\r\n\r\n\r\nSystem PATH:\r\n\r\n";
    wchar_t temp[MAX_PATH], dir[MAX_PATH], file[MAX_PATH], other[MAX_PATH];
    DWORD written;
    HANDLE h;
    int failure;
    BOOL dirty;
    Reset(TRUE, TRUE);
    assert(PathList_Add(&g_userPath, L"%SystemRoot%\\System32"));
    dirty = g_app.dirty;
    assert(GetTempPathW(MAX_PATH, temp) > 0);
    assert(GetTempFileNameW(temp, L"wpe", 0, dir));
    assert(DeleteFileW(dir) && CreateDirectoryW(dir, NULL));
    assert(swprintf_s(file, MAX_PATH, L"%s\\export.txt", dir) > 0);
    assert(swprintf_s(other, MAX_PATH, L"%s\\new.txt", dir) > 0);

    h = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    assert(h != INVALID_HANDLE_VALUE);
    assert(WriteFile(h, initial, sizeof(initial) - sizeof(wchar_t), &written, NULL));
    assert(written == sizeof(initial) - sizeof(wchar_t) && CloseHandle(h));

    exportTarget = file;
    /* Every individual write, a short write, flush, close and allocation
       failure must report failure without damaging the old export. */
    for (failure = 1; failure <= 9; failure++) {
        exportWrites = exportSuccess = exportErrors = exportJoins = 0;
        exportFailure = failure <= 5 ? failure : failure == 6 ? 4 : 0;
        exportShortWrite = failure == 6;
        exportFlushFailure = failure == 7;
        exportCloseFailure = failure == 8;
        exportJoinFailure = failure == 9;
        DoExport();
        assert(exportSuccess == 0 && exportErrors == 1);
        ExpectExportFile(file, initial);
    }
    exportFailure = 0;
    exportShortWrite = exportFlushFailure = exportCloseFailure = exportJoinFailure = FALSE;

    /* A real file held open without FILE_SHARE_DELETE blocks replacement. */
    h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    assert(h != INVALID_HANDLE_VALUE);
    exportSuccess = exportErrors = 0;
    DoExport();
    assert(exportSuccess == 0 && exportErrors == 1);
    assert(CloseHandle(h));
    ExpectExportFile(file, initial);

    exportSuccess = exportErrors = 0;
    DoExport();
    assert(exportSuccess == 1 && exportErrors == 0);
    ExpectExportFile(file, complete);

    /* A new destination must not appear after a failed or cancelled export. */
    exportTarget = other;
    exportSuccess = exportErrors = exportWrites = 0;
    exportFailure = 2;
    DoExport();
    assert(exportSuccess == 0 && exportErrors == 1);
    assert(GetFileAttributesW(other) == INVALID_FILE_ATTRIBUTES);
    exportFailure = 0;
    exportTarget = NULL;
    exportSuccess = exportErrors = 0;
    DoExport();
    assert(!exportSuccess && !exportErrors);
    assert(GetFileAttributesW(other) == INVALID_FILE_ATTRIBUTES);

    exportTarget = other;
    PathList_Init(&g_userPath, FALSE);
    PathList_Init(&g_sysPath, TRUE);
    DoExport();
    assert(exportSuccess == 1 && !exportErrors);
    ExpectExportFile(other, empty);
    assert(g_app.dirty == dirty && !userWrites && !sysWrites && !broadcasts);
    exportTarget = NULL;
    /* A successful directory removal also detects leftover temporary files. */
    assert(DeleteFileW(file) && DeleteFileW(other) && RemoveDirectoryW(dir));
}

int main(void)
{
    TestSingleEntryRoundTrip();
    TestSingleEntryEditUndo();
    TestOverlongInlineEdit();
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
    externalUser = TRUE;
    cancelAt = 1;
    assert(!DoSave() && g_app.dirty && userWrites == 0 &&
           lstrcmpW(g_userPath.entries[0].path, L"NewUserPath") == 0);

    Reset(TRUE, FALSE);
    externalUser = TRUE;
    assert(DoSave() && backups == 1 && userWrites == 1 && prompts == 3);

    Reset(TRUE, FALSE);
    missingUser = TRUE;
    assert(DoSave() && backups == 1 && userWrites == 1);

    Reset(TRUE, TRUE);
    readFails = TRUE;
    assert(!DoSave() && backups == 0 && !userWrites && !sysWrites && !broadcasts && g_app.dirty);

    Reset(TRUE, TRUE);
    backupOK = FALSE;
    assert(!DoSave() && backups == 1 && !userWrites && !sysWrites && !broadcasts && g_app.dirty);

    Reset(FALSE, FALSE);
    assert(DoSave() && !g_app.dirty && prompts == 0 && userWrites == 0 && sysWrites == 0);
    Reset(FALSE, FALSE);
    g_app.dirty = FALSE;
    DoRestore();
    assert(!g_app.dirty && prompts == 1);

    Reset(FALSE, FALSE);
    g_app.dirty = FALSE;
    backupExists = TRUE;
    DoRestore();
    assert(!g_app.dirty && lstrcmpW(g_sysPath.entries[0].path, L"OldSystemPath") == 0);

    Reset(TRUE, FALSE);
    backupExists = backupReadable = TRUE;
    cancelAt = 1;
    DoRestore();
    assert(g_app.dirty && lstrcmpW(g_userPath.entries[0].path, L"NewUserPath") == 0);

    Reset(FALSE, FALSE);
    g_app.dirty = FALSE;
    backupExists = backupReadable = TRUE;
    DoRestore();
    assert(g_app.dirty && lstrcmpW(g_userPath.entries[0].path, L"RestoredUserPath") == 0);
    assert(lstrcmpW(g_sysPath.entries[0].path, L"RestoredSystemPath") == 0);
    assert(!userWrites && !sysWrites && !broadcasts);

    TestBackupFiles();
    TestExportFiles();
    TestExpansionBounds();
    TestLoadCapacity();
    TestLongDiff();
    TestDuplicateDiff();
    TestDedupAfterEdits();
    TestDedupExpansionChange();
    TestDedupUndo();
    TestExternalChanges();
    puts("WinPath save, close, restore, backup, export and expansion regression tests passed.");
    return 0;
}
