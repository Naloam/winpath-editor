#include "path.h"
#include <shlwapi.h>
#include <shlobj.h>
#define STRSAFE_NO_DEPRECATE
#include <strsafe.h>

/* ---- PathList core ---- */

void PathList_Init(PathList *pl, BOOL is_system)
{
    pl->count = 0;
    pl->is_system = is_system;
    ZeroMemory(pl->entries, sizeof(pl->entries));
}

/* The editor cannot represent longer segments or more than PATH_MAX_ENTRIES.
   Check the entire input before any parse can silently discard data. */
BOOL PathList_CanParse(const wchar_t *raw)
{
    const wchar_t *p = raw;
    int count = 0;
    if (!p) return TRUE;

    while (*p) {
        const wchar_t *start;
        size_t len;
        while (*p == L';') p++;
        if (!*p) break;
        start = p;
        while (*p && *p != L';') p++;
        len = (size_t)(p - start);
        if (len >= PATH_MAX_LEN) return FALSE;
        while (len > 0 && (start[len - 1] == L' ' || start[len - 1] == L'\t'))
            len--;
        if (len > 0 && ++count > PATH_MAX_ENTRIES) return FALSE;
    }
    return TRUE;
}

BOOL PathList_Parse(PathList *pl, const wchar_t *raw)
{
    const wchar_t *p = raw;

    if (!PathList_CanParse(raw)) return FALSE;
    pl->count = 0;
    if (!raw || !*raw)
        return TRUE;

    while (*p && pl->count < PATH_MAX_ENTRIES) {
        while (*p == L';') p++;
        if (!*p) break;

        const wchar_t *start = p;
        while (*p && *p != L';') p++;

        int len = (int)(p - start);
        if (len > 0 && len < PATH_MAX_LEN) {
            /* Trim trailing whitespace. */
            while (len > 0 && (start[len - 1] == L' ' || start[len - 1] == L'\t'))
                len--;
            if (len > 0) {
                CopyMemory(pl->entries[pl->count].path, start, len * sizeof(wchar_t));
                pl->entries[pl->count].path[len] = L'\0';
                pl->entries[pl->count].status = 0;
                pl->entries[pl->count].expanded[0] = L'\0';
                pl->count++;
            }
        }
    }
    return TRUE;
}

/* Check if a path is a UNC/network path. */
static BOOL IsNetworkPath(const wchar_t *path)
{
    return (path[0] == L'\\' && path[1] == L'\\');
}

/* Trim trailing backslash (but not for root like C:\). */
static void TrimTrailingSlash(wchar_t *buf, int len)
{
    if (len > 1 && buf[len - 1] == L'\\' &&
        !(len == 3 && buf[1] == L':')) {
        buf[len - 1] = L'\0';
    }
}

/* Expand only when the complete result fits. Windows returns the required
   size (including the terminator) when the destination is too small. */
static BOOL ExpandPath(const wchar_t *src, wchar_t *dst, DWORD capacity)
{
    DWORD written;
    if (!wcschr(src, L'%'))
        return SUCCEEDED(StringCchCopyW(dst, capacity, src));
    written = ExpandEnvironmentStringsW(src, dst, capacity);
    if (written == 0 || written > capacity) {
        dst[0] = L'\0';
        return FALSE;
    }
    return TRUE;
}

void PathList_Validate(PathList *pl)
{
    int i;
    DWORD attr;
    wchar_t expanded[PATH_MAX_LEN];

    for (i = 0; i < pl->count; i++) {
        PathEntry *pe = &pl->entries[i];
        pe->status = 0;

        /* Check if it contains environment variables. */
        if (wcschr(pe->path, L'%'))
            pe->status |= PST_HAS_ENVVAR;
        if (!ExpandPath(pe->path, expanded, PATH_MAX_LEN)) {
            /* The existing unknown status is safer than a false missing path.
               Never pass an incomplete result to filesystem checks. */
            pe->expanded[0] = L'\0';
            continue;
        }
        lstrcpyW(pe->expanded, expanded);

        /* Check for network path. */
        if (IsNetworkPath(expanded))
            pe->status |= PST_NETWORK;

        /* Check existence. */
        attr = GetFileAttributesW(expanded);
        if (attr == INVALID_FILE_ATTRIBUTES) {
            pe->status |= PST_MISSING;
        } else if (attr & FILE_ATTRIBUTE_DIRECTORY) {
            pe->status |= PST_EXISTS;
        } else {
            pe->status |= PST_NOT_DIR;
        }
    }

    /* Mark duplicates. */
    PathList_MarkDuplicates(pl);
}

wchar_t *PathList_Join(const PathList *pl)
{
    int i, total = 0;
    wchar_t *buf;

    for (i = 0; i < pl->count; i++)
        total += lstrlenW(pl->entries[i].path) + 1;

    if (total == 0) total = 1;
    buf = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (total + 1) * sizeof(wchar_t));
    if (!buf) return NULL;

    buf[0] = L'\0';
    for (i = 0; i < pl->count; i++) {
        if (i > 0) lstrcatW(buf, L";");
        lstrcatW(buf, pl->entries[i].path);
    }
    return buf;
}

/* Match the serializer/parser's single-entry contract for new edits.
   Imported text remains governed by PathList_Parse. */
BOOL PathList_IsValidEntry(const wchar_t *path)
{
    size_t len;
    if (!path) return FALSE;
    len = wcslen(path);
    if (len == 0 || len >= PATH_MAX_LEN) return FALSE;
    if (path[len - 1] == L' ' || path[len - 1] == L'\t') return FALSE;
    return wcspbrk(path, L";\r\n") == NULL;
}

BOOL PathList_Add(PathList *pl, const wchar_t *path)
{
    if (pl->count >= PATH_MAX_ENTRIES || !PathList_IsValidEntry(path))
        return FALSE;
    lstrcpyW(pl->entries[pl->count].path, path);
    pl->entries[pl->count].expanded[0] = L'\0';
    pl->entries[pl->count].status = 0;
    pl->count++;
    return TRUE;
}

BOOL PathList_Remove(PathList *pl, int index)
{
    int i;
    if (index < 0 || index >= pl->count)
        return FALSE;
    for (i = index; i < pl->count - 1; i++)
        pl->entries[i] = pl->entries[i + 1];
    pl->count--;
    ZeroMemory(&pl->entries[pl->count], sizeof(PathEntry));
    return TRUE;
}

BOOL PathList_MoveUp(PathList *pl, int index)
{
    PathEntry tmp;
    if (index <= 0 || index >= pl->count)
        return FALSE;
    tmp = pl->entries[index];
    pl->entries[index] = pl->entries[index - 1];
    pl->entries[index - 1] = tmp;
    return TRUE;
}

BOOL PathList_MoveDown(PathList *pl, int index)
{
    PathEntry tmp;
    if (index < 0 || index >= pl->count - 1)
        return FALSE;
    tmp = pl->entries[index];
    pl->entries[index] = pl->entries[index + 1];
    pl->entries[index + 1] = tmp;
    return TRUE;
}

BOOL PathList_Set(PathList *pl, int index, const wchar_t *path)
{
    if (index < 0 || index >= pl->count || !PathList_IsValidEntry(path))
        return FALSE;
    lstrcpyW(pl->entries[index].path, path);
    return TRUE;
}

/* ---- Normalized dedup ---- */

/* Normalize a path for comparison: expand env vars, trim slash, lowercase. */
static BOOL NormalizePath(const wchar_t *src, wchar_t *dst, int dst_size)
{
    wchar_t tmp[PATH_MAX_LEN];

    if (!ExpandPath(src, tmp, PATH_MAX_LEN))
        return FALSE;

    /* Remove surrounding quotes. */
    {
        int len = lstrlenW(tmp);
        if (len >= 2 && tmp[0] == L'"' && tmp[len - 1] == L'"') {
            MoveMemory(tmp, tmp + 1, (len - 2) * sizeof(wchar_t));
            tmp[len - 2] = L'\0';
        }
    }

    /* Trim trailing slash. */
    {
        int len = lstrlenW(tmp);
        TrimTrailingSlash(tmp, len);
    }

    /* Lowercase. */
    CharLowerW(tmp);

    return SUCCEEDED(StringCchCopyW(dst, dst_size, tmp));
}

int PathList_MarkDuplicates(PathList *pl)
{
    int i, j, count = 0;
    wchar_t norm_i[PATH_MAX_LEN], norm_j[PATH_MAX_LEN];

    /* Clear existing duplicate flags. */
    for (i = 0; i < pl->count; i++)
        pl->entries[i].status &= ~PST_DUPLICATE;

    for (i = 0; i < pl->count; i++) {
        if (pl->entries[i].status & PST_DUPLICATE)
            continue;
        if (!NormalizePath(pl->entries[i].path, norm_i, PATH_MAX_LEN))
            continue;
        for (j = i + 1; j < pl->count; j++) {
            if (pl->entries[j].status & PST_DUPLICATE)
                continue;
            if (!NormalizePath(pl->entries[j].path, norm_j, PATH_MAX_LEN))
                continue;
            if (lstrcmpiW(norm_i, norm_j) == 0) {
                pl->entries[j].status |= PST_DUPLICATE;
                count++;
            }
        }
    }
    return count;
}

int PathList_RemoveDuplicates(PathList *pl)
{
    int removed = 0;
    int i;
    /* Flags travel with entries and may be stale after a deletion, move,
       edit or environment expansion change. Recompute against current order. */
    PathList_MarkDuplicates(pl);
    for (i = pl->count - 1; i >= 0; i--) {
        if (pl->entries[i].status & PST_DUPLICATE) {
            PathList_Remove(pl, i);
            removed++;
        }
    }
    return removed;
}

/* ---- Diff ---- */

static BOOL AppendStr(wchar_t **buf, int *len, int *cap, const wchar_t *text)
{
    int needed = lstrlenW(text) + 1;
    if (*len + needed > *cap) {
        int newcap = *cap;
        wchar_t *newbuf;
        while (*len + needed > newcap) newcap *= 2;
        newbuf = (wchar_t *)HeapReAlloc(GetProcessHeap(), 0, *buf,
                                      (SIZE_T)newcap * sizeof(wchar_t));
        if (!newbuf) return FALSE;
        *buf = newbuf;
        *cap = newcap;
    }
    CopyMemory(*buf + *len, text, (SIZE_T)needed * sizeof(wchar_t));
    *len += needed - 1;
    return TRUE;
}

wchar_t *PathList_Diff(const PathList *old_pl, const PathList *new_pl, const wchar_t *label)
{
    int cap = 4096, len = 0;
    wchar_t *buf = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, cap * sizeof(wchar_t));
    wchar_t line[PATH_MAX_LEN + 32];
    int i, j;
    BOOL found;
    BOOL matched[PATH_MAX_ENTRIES] = { FALSE };

    if (!buf) return NULL;
    buf[0] = L'\0';

    /* wsprintfW has a 1024-byte limit; a valid editor entry can be much longer. */
    if (FAILED(StringCchPrintfW(line, ARRAYSIZE(line), L"%s:\r\n", label)) ||
        !AppendStr(&buf, &len, &cap, line)) goto failed;

    /* Match each old occurrence at most once, in stable order. Identical
       text can appear more than once; matching only by membership hides
       duplicate additions/removals and invents moves in unchanged lists. */
    for (i = 0; i < new_pl->count; i++) {
        found = FALSE;
        for (j = 0; j < old_pl->count; j++) {
            if (!matched[j] && lstrcmpW(new_pl->entries[i].path, old_pl->entries[j].path) == 0) {
                matched[j] = TRUE;
                found = TRUE;
                if (i != j) {
                    if (FAILED(StringCchPrintfW(line, ARRAYSIZE(line), L"  \x2191 %s #%d -> #%d\r\n",
                                               new_pl->entries[i].path, j + 1, i + 1)) ||
                        !AppendStr(&buf, &len, &cap, line)) goto failed;
                }
                break;
            }
        }
        if (!found) {
            if (FAILED(StringCchPrintfW(line, ARRAYSIZE(line), L"  + %s\r\n", new_pl->entries[i].path)) ||
                !AppendStr(&buf, &len, &cap, line)) goto failed;
        }
    }

    /* Every unmatched old occurrence was removed. */
    for (i = 0; i < old_pl->count; i++) {
        if (!matched[i]) {
            if (FAILED(StringCchPrintfW(line, ARRAYSIZE(line), L"  - %s\r\n", old_pl->entries[i].path)) ||
                !AppendStr(&buf, &len, &cap, line)) goto failed;
        }
    }

    /* If no changes, say so. */
    if (len == lstrlenW(label) + 3 &&
        !AppendStr(&buf, &len, &cap, L"  (no changes)\r\n")) goto failed;

    return buf;

failed:
    HeapFree(GetProcessHeap(), 0, buf);
    return NULL;
}

/* ---- Backup ---- */

#define BACKUP_MAX_BYTES 65536

static BOOL GetBackupDir(wchar_t *dir, int max_len)
{
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, max_len);
    if (!n) {
        wchar_t *lastslash;
        n = GetModuleFileNameW(NULL, dir, max_len);
        if (!n || n >= (DWORD)max_len) return FALSE;
        lastslash = wcsrchr(dir, L'\\');
        if (!lastslash) return FALSE;
        *lastslash = L'\0';
    } else if (n >= (DWORD)max_len) {
        return FALSE;
    }
    return SUCCEEDED(StringCchCatW(dir, max_len, L"\\WinPathEditor\\backup"));
}

static BOOL WriteBackupText(HANDLE file, const wchar_t *text)
{
    DWORD written, bytes = lstrlenW(text) * sizeof(wchar_t);
    return !bytes || (WriteFile(file, text, bytes, &written, NULL) && written == bytes);
}

wchar_t *Backup_Save(const wchar_t *user, const wchar_t *sys)
{
    static const wchar_t userHeader[] = L"User PATH:\r\n";
    static const wchar_t sysHeader[] = L"\r\n\r\nSystem PATH:\r\n";
    SYSTEMTIME st;
    wchar_t dirname[MAX_PATH], filename[MAX_PATH], parent[MAX_PATH], *p, *result;
    HANDLE hFile;
    BOOL ok;
    int i;
    size_t bytes = (wcslen(user) + wcslen(sys)) * sizeof(wchar_t)
                   + sizeof(userHeader) + sizeof(sysHeader);
    if (bytes > BACKUP_MAX_BYTES) return NULL;
    if (!GetBackupDir(dirname, MAX_PATH)) return NULL;
    if (FAILED(StringCchCopyW(parent, MAX_PATH, dirname))) return NULL;
    p = wcsrchr(parent, L'\\');
    if (!p) return NULL;
    *p = L'\0';
    CreateDirectoryW(parent, NULL);
    CreateDirectoryW(dirname, NULL);

    GetLocalTime(&st);
    for (i = 0; i < 100; i++) {
        if (FAILED(StringCchPrintfW(filename, MAX_PATH,
            L"%s\\path-backup-%04d%02d%02d-%02d%02d%02d-%03d%02d.txt",
            dirname, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
            st.wSecond, st.wMilliseconds, i))) return NULL;
        hFile = CreateFileW(filename, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_FILE_EXISTS) return NULL;
    }
    if (i == 100) return NULL;

    ok = WriteBackupText(hFile, userHeader) && WriteBackupText(hFile, user)
      && WriteBackupText(hFile, sysHeader) && WriteBackupText(hFile, sys)
      && WriteBackupText(hFile, L"\r\n") && FlushFileBuffers(hFile);
    if (!CloseHandle(hFile)) ok = FALSE;
    if (!ok) {
        DeleteFileW(filename);
        return NULL;
    }

    result = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (lstrlenW(filename) + 1) * sizeof(wchar_t));
    if (result) lstrcpyW(result, filename);
    return result;
}

wchar_t *Backup_FindLatest(void)
{
    WIN32_FIND_DATAW fd;
    HANDLE hFind;
    wchar_t pattern[MAX_PATH], latest[MAX_PATH], backupDir[MAX_PATH];
    wchar_t *result;

    if (!GetBackupDir(backupDir, MAX_PATH)) return NULL;
    if (FAILED(StringCchPrintfW(pattern, MAX_PATH, L"%s\\path-backup-*.txt", backupDir))) return NULL;

    latest[0] = L'\0';
    hFind = FindFirstFileW(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return NULL;

    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            if (lstrcmpW(fd.cFileName, latest) > 0) {
                lstrcpyW(latest, fd.cFileName);
            }
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    if (latest[0] == L'\0') return NULL;

    if (FAILED(StringCchPrintfW(pattern, MAX_PATH, L"%s\\%s", backupDir, latest))) return NULL;

    result = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (lstrlenW(pattern) + 1) * sizeof(wchar_t));
    if (result) lstrcpyW(result, pattern);
    return result;
}

static wchar_t *BackupSectionBody(wchar_t *line, const wchar_t *label)
{
    size_t labelLen = wcslen(label);
    if (wcsncmp(line, label, labelLen) != 0) return NULL;
    line += labelLen;

    /* Older backups wrote the entry count in the heading. */
    if (wcsncmp(line, L" (", 2) == 0) {
        line += 2;
        if (*line < L'0' || *line > L'9') return NULL;
        do { line++; } while (*line >= L'0' && *line <= L'9');
        if (wcsncmp(line, L" entries)", 9) != 0) return NULL;
        line += 9;
    }
    return wcsncmp(line, L":\r\n", 3) == 0 ? line + 3 : NULL;
}

BOOL Backup_Load(const wchar_t *filepath, PathList *user, PathList *sys)
{
    HANDLE hFile;
    DWORD size, read;
    wchar_t *buf, *p, *userStart, *userEnd, *sysStart, *end;
    BOOL ok = FALSE;

    hFile = CreateFileW(filepath, GENERIC_READ, FILE_SHARE_READ, NULL,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return FALSE;

    size = GetFileSize(hFile, NULL);
    if (size == 0 || size > BACKUP_MAX_BYTES || size % sizeof(wchar_t) != 0) {
        CloseHandle(hFile);
        return FALSE;
    }

    buf = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, size + sizeof(wchar_t));
    if (!buf) { CloseHandle(hFile); return FALSE; }

    ok = ReadFile(hFile, buf, size, &read, NULL) && read == size;
    CloseHandle(hFile);
    if (!ok) goto done;
    ok = FALSE;
    for (p = buf; p < buf + size / sizeof(wchar_t); p++) {
        if (*p == L'\0') goto done;
    }
    buf[size / sizeof(wchar_t)] = L'\0';

    p = buf + (*buf == 0xFEFF);
    userStart = BackupSectionBody(p, L"User PATH");
    if (!userStart) goto done;
    userEnd = wcsstr(userStart, L"\r\n\r\n");
    if (!userEnd) goto done;
    sysStart = BackupSectionBody(userEnd + 4, L"System PATH");
    if (!sysStart) goto done;

    *userEnd = L'\0';
    end = sysStart + wcslen(sysStart);
    while (end > sysStart && (end[-1] == L'\r' || end[-1] == L'\n')) *--end = L'\0';

    /* Validate both sections before changing either list. */
    if (wcschr(userStart, L'\r') || wcschr(userStart, L'\n') ||
        wcschr(sysStart, L'\r') || wcschr(sysStart, L'\n')) goto done;
    if (!PathList_CanParse(userStart) || !PathList_CanParse(sysStart)) goto done;
    PathList_Parse(user, userStart);
    PathList_Parse(sys, sysStart);
    ok = TRUE;

done:
    HeapFree(GetProcessHeap(), 0, buf);
    return ok;
}
