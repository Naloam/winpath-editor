#include "registry.h"
#include <windows.h>

#define ENV_USER_PATH_KEY   L"Environment"
#define ENV_SYS_PATH_KEY    L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"
#define ENV_PATH_VALUE      L"Path"

static LONG ReadRegValue(HKEY root, const wchar_t *subkey, const wchar_t *value,
                         wchar_t **out, DWORD *out_len)
{
    HKEY hKey;
    DWORD type, size = 0;
    LONG rc;

    *out = NULL;
    if (out_len) *out_len = 0;
    rc = RegOpenKeyExW(root, subkey, 0, KEY_READ, &hKey);
    if (rc != ERROR_SUCCESS) return rc;

    rc = RegQueryValueExW(hKey, value, NULL, &type, NULL, &size);
    if (rc != ERROR_SUCCESS) goto done;
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        rc = ERROR_INVALID_DATATYPE;
        goto done;
    }

    *out = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)size + sizeof(wchar_t));
    if (!*out) {
        rc = ERROR_NOT_ENOUGH_MEMORY;
        goto done;
    }

    rc = RegQueryValueExW(hKey, value, NULL, &type, (LPBYTE)*out, &size);
    if (rc == ERROR_SUCCESS && (type != REG_SZ && type != REG_EXPAND_SZ))
        rc = ERROR_INVALID_DATATYPE;
    if (rc == ERROR_SUCCESS && size % sizeof(wchar_t) != 0)
        rc = ERROR_INVALID_DATA;
    if (rc != ERROR_SUCCESS) {
        HeapFree(GetProcessHeap(), 0, *out);
        *out = NULL;
        goto done;
    }

    (*out)[size / sizeof(wchar_t)] = L'\0';
    if (out_len) *out_len = size;
done:
    RegCloseKey(hKey);
    return rc;
}

static BOOL WriteRegValue(HKEY root, const wchar_t *subkey, const wchar_t *value,
                          const wchar_t *data, DWORD len_bytes)
{
    HKEY hKey;
    LONG rc;
    DWORD type = REG_SZ;

    rc = RegCreateKeyExW(root, subkey, 0, NULL, 0,
                         KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &hKey, NULL);
    if (rc != ERROR_SUCCESS)
        return FALSE;

    /* Preserve the existing type so embedded %VARIABLE% references
       remain expandable. Do not overwrite unexpected registry types. */
    rc = RegQueryValueExW(hKey, value, NULL, &type, NULL, NULL);
    if (rc == ERROR_FILE_NOT_FOUND) {
        type = REG_SZ;
    } else if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        RegCloseKey(hKey);
        return FALSE;
    }

    rc = RegSetValueExW(hKey, value, 0, type, (const BYTE *)data, len_bytes);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS);
}

BOOL Reg_ReadUserPath(HKEY root, wchar_t **out, DWORD *out_len)
{
    return ReadRegValue(root, ENV_USER_PATH_KEY, ENV_PATH_VALUE, out, out_len) == ERROR_SUCCESS;
}

BOOL Reg_ReadSystemPath(wchar_t **out, DWORD *out_len)
{
    return ReadRegValue(HKEY_LOCAL_MACHINE, ENV_SYS_PATH_KEY, ENV_PATH_VALUE, out, out_len) == ERROR_SUCCESS;
}

LONG Reg_ReadPathForBackup(BOOL is_system, wchar_t **out)
{
    return ReadRegValue(is_system ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER,
                        is_system ? ENV_SYS_PATH_KEY : ENV_USER_PATH_KEY,
                        ENV_PATH_VALUE, out, NULL);
}

BOOL Reg_WriteUserPath(const wchar_t *value, DWORD len_bytes)
{
    return WriteRegValue(HKEY_CURRENT_USER, ENV_USER_PATH_KEY, ENV_PATH_VALUE, value, len_bytes);
}

BOOL Reg_WriteSystemPath(const wchar_t *value, DWORD len_bytes)
{
    return WriteRegValue(HKEY_LOCAL_MACHINE, ENV_SYS_PATH_KEY, ENV_PATH_VALUE, value, len_bytes);
}

void Reg_BroadcastEnvChange(void)
{
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        (LPARAM)L"Environment", SMTO_ABORTIFHUNG, 5000, NULL);
}
