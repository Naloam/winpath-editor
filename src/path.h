#ifndef PATH_H
#define PATH_H

#include <windows.h>

#define PATH_MAX_ENTRIES 256
#define PATH_MAX_LEN     2048

/* Path status flags (can be combined). */
#define PST_EXISTS      0x0001   /* directory exists */
#define PST_MISSING     0x0002   /* does not exist */
#define PST_NOT_DIR     0x0004   /* exists but is not a directory */
#define PST_HAS_ENVVAR  0x0008   /* contains %VAR% references */
#define PST_NETWORK     0x0010   /* UNC or network path */
#define PST_DUPLICATE   0x0020   /* duplicate of another entry */

typedef struct {
    wchar_t path[PATH_MAX_LEN];       /* original text (preserved on save) */
    wchar_t expanded[PATH_MAX_LEN];   /* expanded form (for validation) */
    DWORD   status;                    /* PST_* flags */
} PathEntry;

typedef struct {
    PathEntry entries[PATH_MAX_ENTRIES];
    int       count;
    BOOL      is_system;   /* TRUE = system PATH, FALSE = user PATH */
} PathList;

/* Initialize a PathList. */
void PathList_Init(PathList *pl, BOOL is_system);

/* Check whether a raw PATH fits the editor without dropping oversized entries. */
BOOL PathList_CanParse(const wchar_t *raw);

/* Parse a PATH string; on capacity failure, return FALSE and leave the list unchanged. */
BOOL PathList_Parse(PathList *pl, const wchar_t *raw);

/* Re-check existence, expand env vars, detect status flags. */
void PathList_Validate(PathList *pl);

/* Serialize PathList back to semicolon-delimited string (uses original paths). Caller must free. */
wchar_t *PathList_Join(const PathList *pl);

/* Check whether a new entry round-trips intact through PATH serialization. */
BOOL PathList_IsValidEntry(const wchar_t *path);

/* Add a path at the end. Returns TRUE on success. */
BOOL PathList_Add(PathList *pl, const wchar_t *path);

/* Remove entry at index. */
BOOL PathList_Remove(PathList *pl, int index);

/* Swap entries. */
BOOL PathList_MoveUp(PathList *pl, int index);
BOOL PathList_MoveDown(PathList *pl, int index);

/* Replace entry at index with new text. */
BOOL PathList_Set(PathList *pl, int index, const wchar_t *path);

/* Mark duplicate entries (normalized comparison). Returns count of duplicates found. */
int PathList_MarkDuplicates(PathList *pl);

/* Recompute duplicates in current list order and remove later occurrences. */
int PathList_RemoveDuplicates(PathList *pl);

/* Compute a complete diff; returns NULL on failure. Caller must free the returned string. */
wchar_t *PathList_Diff(const PathList *old_pl, const PathList *new_pl, const wchar_t *label);

/* Back up current PATH text. Returns a heap-allocated filename only on success. */
wchar_t *Backup_Save(const wchar_t *user, const wchar_t *sys);

/* Find the most recent backup file. Returns filename or NULL (caller must free). */
wchar_t *Backup_FindLatest(void);

/* Load PathLists from a backup file. Returns TRUE on success. */
BOOL Backup_Load(const wchar_t *filepath, PathList *user, PathList *sys);

#endif /* PATH_H */
