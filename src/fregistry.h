/*
** fregistry.h — manage ~/.fig/registry.json
*/

#ifndef fregistry_h
#define fregistry_h

#define FIG_REG_MAX_DEPS 64

/* A single registry entry (one installed package). */
typedef struct {
    char *key;          /* "author/package"                     */
    char *author;       /* author name                          */
    char *name;         /* package name                         */
    char *version;      /* version string                       */
    char *description;  /* description                          */
    char *main_file;    /* relative entry point (e.g. src/main.fig) */
    char *source;       /* "github" or "local"                  */
    char *path;         /* absolute path to package directory   */
    char *deps[FIG_REG_MAX_DEPS]; /* dependency keys            */
    int dep_count;
} FigRegEntry;

#define FIG_REG_MAX_ENTRIES 256

/* The full registry (all installed packages). */
typedef struct {
    FigRegEntry entries[FIG_REG_MAX_ENTRIES];
    int count;
} FigRegistry;

/* Ensure ~/.fig/ and ~/.fig/libs/ directories exist. */
int fig_registry_ensure_dirs(void);

/* Return the path to ~/.fig/registry.json. Caller must fig_free() it. */
char *fig_registry_path(void);

/* Load the registry from ~/.fig/registry.json. Returns 0 on success.
** If the file does not exist, returns 0 with count = 0 (empty registry). */
int fig_registry_load(FigRegistry *reg);

/* Save the registry to ~/.fig/registry.json. Returns 0 on success. */
int fig_registry_save(const FigRegistry *reg);

/* Find an entry by key ("author/package"). Returns pointer or NULL. */
FigRegEntry *fig_registry_find(FigRegistry *reg, const char *key);

/* Add an entry to the registry. Copies all strings. Returns 0 on success. */
int fig_registry_add(FigRegistry *reg, const FigRegEntry *entry);

/* Remove an entry by key. Returns 0 if removed, -1 if not found. */
int fig_registry_remove(FigRegistry *reg, const char *key);

/* Free all memory inside a registry. */
void fig_registry_free(FigRegistry *reg);

/* Free all memory inside a single entry. */
void fig_registry_entry_free(FigRegEntry *e);

#endif
