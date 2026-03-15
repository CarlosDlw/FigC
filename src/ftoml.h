/*
** ftoml.h — minimal TOML parser for fig.toml
*/

#ifndef ftoml_h
#define ftoml_h

#define FIG_TOML_MAX_DEPS   64
#define FIG_TOML_MAX_NATIVE 16
#define FIG_TOML_MAX_TASKS  32

/* Parsed fig.toml */
typedef struct {
    /* [project] */
    char *name;          /* project name          */
    char *version;       /* project version       */
    char *description;   /* project description   */
    char *main;          /* entry point path      */

    /* [authors] */
    char *author_name;   /* author name           */

    /* [deps] — key=version pairs */
    struct {
        char *key;       /* "author/package"      */
        char *version;   /* version string        */
    } deps[FIG_TOML_MAX_DEPS];
    int dep_count;

    /* [native] */
    char *native_libs[FIG_TOML_MAX_NATIVE];
    int native_count;

    /* [tasks] — name=command pairs */
    struct {
        char *name;      /* task name             */
        char *command;   /* shell command         */
    } tasks[FIG_TOML_MAX_TASKS];
    int task_count;
} FigToml;

/* Parse a fig.toml file. Returns 0 on success, non-zero on error.
** Caller must call fig_toml_free() when done. */
int fig_toml_parse_file(const char *path, FigToml *out);

/* Parse TOML from a string buffer. Returns 0 on success. */
int fig_toml_parse(const char *content, FigToml *out);

/* Free all memory allocated inside a FigToml struct. */
void fig_toml_free(FigToml *t);

#endif
