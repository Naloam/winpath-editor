#ifndef REGISTRY_H
#define REGISTRY_H

#include <windows.h>

/* Read user PATH from HKCU\Environment. Caller must free *out with HeapFree. */
BOOL Reg_ReadUserPath(HKEY root, wchar_t **out, DWORD *out_len);

/* Read system PATH from HKLM\...\Environment. Caller must free *out with HeapFree. */
BOOL Reg_ReadSystemPath(wchar_t **out, DWORD *out_len);

/* Read current PATH for backup. ERROR_FILE_NOT_FOUND means no value; other errors
   must not be treated as an empty PATH. Free a successful read with HeapFree. */
LONG Reg_ReadPathForBackup(BOOL is_system, wchar_t **out);

/* Write user PATH to HKCU\Environment. */
BOOL Reg_WriteUserPath(const wchar_t *value, DWORD len_bytes);

/* Write system PATH to HKLM (requires admin). */
BOOL Reg_WriteSystemPath(const wchar_t *value, DWORD len_bytes);

/* Broadcast WM_SETTINGCHANGE so other processes refresh their env. */
void Reg_BroadcastEnvChange(void);

#endif /* REGISTRY_H */
