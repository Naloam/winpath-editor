#include <stdio.h>
#include <wchar.h>
#include "../src/registry.c"

static BOOL CheckString(HKEY key, const wchar_t *name, DWORD expected_type,
                        const wchar_t *expected)
{
    wchar_t value[128];
    DWORD type, size = sizeof(value);
    return RegQueryValueExW(key, name, NULL, &type, (BYTE *)value, &size) == ERROR_SUCCESS
        && type == expected_type
        && size == (DWORD)((lstrlenW(expected) + 1) * sizeof(wchar_t))
        && lstrcmpW(value, expected) == 0;
}

int main(void)
{
    static const wchar_t old_path[] = L"C:\\old";
    static const wchar_t new_path[] = L"%SystemRoot%\\System32;C:\\tools";
    static const wchar_t plain[] = L"C:\\tools";
    HKEY key;
    wchar_t subkey[128];
    DWORD disposition, marker = 42, observed = 0, size = sizeof(observed), type = 0;
    int result = 1;

    swprintf_s(subkey, sizeof(subkey) / sizeof(subkey[0]),
               L"Software\\WinPathEditor-RegistryTest-%lu-%llu",
               (unsigned long)GetCurrentProcessId(),
               (unsigned long long)GetTickCount64());
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, NULL, 0, KEY_ALL_ACCESS,
                        NULL, &key, &disposition) != ERROR_SUCCESS)
        return 1;
    if (disposition != REG_CREATED_NEW_KEY) {
        RegCloseKey(key);
        return 1;
    }

    if (RegSetValueExW(key, L"Expandable", 0, REG_EXPAND_SZ,
                       (const BYTE *)old_path, sizeof(old_path)) != ERROR_SUCCESS
        || !WriteRegValue(HKEY_CURRENT_USER, subkey, L"Expandable",
                          new_path, sizeof(new_path))
        || !CheckString(key, L"Expandable", REG_EXPAND_SZ, new_path)) {
        fputs("Expandable value lost its type or raw text\n", stderr);
        goto cleanup;
    }
    if (RegSetValueExW(key, L"Plain", 0, REG_SZ,
                       (const BYTE *)old_path, sizeof(old_path)) != ERROR_SUCCESS
        || !WriteRegValue(HKEY_CURRENT_USER, subkey, L"Plain", plain, sizeof(plain))
        || !CheckString(key, L"Plain", REG_SZ, plain)
        || !WriteRegValue(HKEY_CURRENT_USER, subkey, L"New", plain, sizeof(plain))
        || !CheckString(key, L"New", REG_SZ, plain)) {
        fputs("Plain or new value has unexpected type or text\n", stderr);
        goto cleanup;
    }
    if (RegSetValueExW(key, L"Other", 0, REG_DWORD,
                       (const BYTE *)&marker, sizeof(marker)) != ERROR_SUCCESS
        || WriteRegValue(HKEY_CURRENT_USER, subkey, L"Other", plain, sizeof(plain))
        || RegQueryValueExW(key, L"Other", NULL, &type,
                            (BYTE *)&observed, &size) != ERROR_SUCCESS
        || type != REG_DWORD || observed != marker) {
        fputs("Unexpected value should be left untouched\n", stderr);
        goto cleanup;
    }
    {
        wchar_t *raw = NULL;
        LONG rc = ReadRegValue(HKEY_CURRENT_USER, subkey, L"Expandable", &raw, NULL);
        BOOL matches = rc == ERROR_SUCCESS && raw && lstrcmpW(raw, new_path) == 0;
        if (raw) HeapFree(GetProcessHeap(), 0, raw);
        if (!matches
            || ReadRegValue(HKEY_CURRENT_USER, subkey, L"Missing", &raw, NULL) != ERROR_FILE_NOT_FOUND
            || raw != NULL
            || ReadRegValue(HKEY_CURRENT_USER, subkey, L"Other", &raw, NULL) != ERROR_INVALID_DATATYPE
            || raw != NULL) {
            fputs("Backup read must preserve raw text and distinguish missing from unreadable values\n", stderr);
            goto cleanup;
        }
    }
    puts("Registry PATH value type checks passed");
    result = 0;

cleanup:
    RegCloseKey(key);
    if (RegDeleteKeyW(HKEY_CURRENT_USER, subkey) != ERROR_SUCCESS)
        result = 1;
    return result;
}
