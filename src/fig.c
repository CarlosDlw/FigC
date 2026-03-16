/*
** fig.c — FigC interpreter entry point
*/

#include "figconf.h"
#include "fparser.h"
#include "fcheck.h"
#include "fvm.h"
#include "fstate.h"
#include "fmem.h"
#include "fmodlib_test.h"
#include "flsp.h"
#include "fmodlib_system.h"
#include "fmodule.h"
#include "ftoml.h"
#include "fregistry.h"
#include "fintern.h"
#include "farena.h"
#include "fpool.h"
#include "fchunk.h"
#include "fcompiler.h"
#include "fbvm.h"

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <dirent.h>
#include <limits.h>
#include <libgen.h>


/* ---- helpers ---- */

static char *fig_read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "fig: cannot open '%s': %s\n", path, strerror(errno));
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = fig_alloc(size + 1);
    size_t read = fread(buf, 1, size, f);
    buf[read] = '\0';
    fclose(f);
    return buf;
}

static int run_source(const char *source, const char *filename) {
    FigParser parser;
    FigNode *program = fig_parse(source, filename, &parser);

    if (parser.had_error) {
        fig_node_free(program);
        return 1;
    }

    CheckResult cr = fig_check_ex(program, source, filename);
    if (cr.errors > 0) {
        fig_node_free(program);
        return 1;
    }

    FigState state;
    fig_state_init(&state);

    /* Inject __pkg_dir: search upward for fig.toml to find project root */
    {
        char pkg_dir[PATH_MAX];
        int found = 0;
        if (filename) {
            char tmp[PATH_MAX];
            snprintf(tmp, sizeof(tmp), "%s", filename);
            char *dir = dirname(tmp);
            char search[PATH_MAX - 16];
            snprintf(search, sizeof(search), "%s", dir);
            while (1) {
                char toml[PATH_MAX];
                snprintf(toml, sizeof(toml), "%s/fig.toml", search);
                if (access(toml, F_OK) == 0) {
                    realpath(search, pkg_dir);
                    found = 1;
                    break;
                }
                char *sl = strrchr(search, '/');
                if (!sl) break;
                *sl = '\0';
            }
            if (!found) {
                realpath(dir, pkg_dir);
                found = 1;
            }
        }
        if (!found) {
            getcwd(pkg_dir, sizeof(pkg_dir));
        }
        fig_state_declare(&state, "__pkg_dir", fig_string(pkg_dir));
    }

    fig_arena_init();
    int result = fig_execute(program, &state, source, filename);

    fig_state_free(&state);
    fig_node_free(program);
    fig_module_cache_free();
    fig_intern_free_all();
    fig_pool_free_all();
    fig_arena_free();
    return result;
}

static int run_source_bytecode(const char *source, const char *filename) {
    FigParser parser;
    FigNode *program = fig_parse(source, filename, &parser);

    if (parser.had_error) {
        fig_node_free(program);
        return 1;
    }

    CheckResult cr = fig_check_ex(program, source, filename);
    if (cr.errors > 0) {
        fig_node_free(program);
        return 1;
    }

    FigChunk chunk;
    if (fig_compile(program, &chunk) != 0) {
        fig_node_free(program);
        return 1;
    }

    FigState state;
    fig_state_init(&state);
    state.source = source;
    state.filename = filename;

    /* Inject __pkg_dir: search upward for fig.toml to find project root */
    {
        char pkg_dir[PATH_MAX];
        int found = 0;
        if (filename) {
            char tmp[PATH_MAX];
            snprintf(tmp, sizeof(tmp), "%s", filename);
            char *dir = dirname(tmp);
            char search[PATH_MAX - 16];
            snprintf(search, sizeof(search), "%s", dir);
            while (1) {
                char toml[PATH_MAX];
                snprintf(toml, sizeof(toml), "%s/fig.toml", search);
                if (access(toml, F_OK) == 0) {
                    realpath(search, pkg_dir);
                    found = 1;
                    break;
                }
                char *sl = strrchr(search, '/');
                if (!sl) break;
                *sl = '\0';
            }
            if (!found) {
                realpath(dir, pkg_dir);
                found = 1;
            }
        }
        if (!found) {
            getcwd(pkg_dir, sizeof(pkg_dir));
        }
        fig_state_declare(&state, "__pkg_dir", fig_string(pkg_dir));
    }

    fig_arena_init();
    int result = fig_bvm_execute(&chunk, &state, NULL);

    fig_state_free(&state);
    fig_chunk_free(&chunk);
    fig_node_free(program);
    fig_intern_free_all();
    fig_pool_free_all();
    fig_arena_free();
    return result;
}

static int run_file(const char *path) {
    char *source = fig_read_file(path);
    if (!source) return 1;
    int result = run_source(source, path);
    fig_free(source);
    return result;
}

static int run_file_bytecode(const char *path) {
    char *source = fig_read_file(path);
    if (!source) return 1;
    int result = run_source_bytecode(source, path);
    fig_free(source);
    return result;
}


/* ---- fig run (project mode) ---- */

static char *find_main_in_toml(const char *toml_path) {
    char *content = fig_read_file(toml_path);
    if (!content) return NULL;

    char *main_value = NULL;
    char *line = content;

    while (*line) {
        while (*line == ' ' || *line == '\t') line++;

        if (strncmp(line, "main", 4) == 0) {
            char *p = line + 4;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') {
                p++;
                while (*p == ' ' || *p == '\t') p++;
                char quote = *p;
                if (quote == '\'' || quote == '"') {
                    p++;
                    char *start = p;
                    while (*p && *p != quote && *p != '\n') p++;
                    if (*p == quote) {
                        size_t len = (size_t)(p - start);
                        main_value = fig_alloc(len + 1);
                        memcpy(main_value, start, len);
                        main_value[len] = '\0';
                    }
                }
            }
        }

        while (*line && *line != '\n') line++;
        if (*line == '\n') line++;
    }

    fig_free(content);
    return main_value;
}

static int cmd_run_project(void) {
    char *main_path = find_main_in_toml("fig.toml");
    if (!main_path) {
        fprintf(stderr, "fig: could not find 'main' in fig.toml\n");
        return 1;
    }
    int result = run_file_bytecode(main_path);
    fig_free(main_path);
    return result;
}


/* ---- fig init ---- */

static int make_dir(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) return 0;
    return mkdir(path, 0755);
}

static int write_new_file(const char *path, const char *content) {
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "fig: cannot create '%s': %s\n", path, strerror(errno));
        return 1;
    }
    fputs(content, f);
    fclose(f);
    return 0;
}

static const char *dir_basename(const char *path) {
    const char *last = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' && *(p + 1)) last = p + 1;
    }
    return last;
}

static int cmd_init(const char *path) {
    char base[512];
    char filepath[512];

    if (!path || strcmp(path, ".") == 0) {
        base[0] = '.';
        base[1] = '\0';
    } else {
        snprintf(base, sizeof(base), "%s", path);
        if (make_dir(base) != 0) {
            fprintf(stderr, "fig: cannot create directory '%s': %s\n",
                    base, strerror(errno));
            return 1;
        }
    }

    /* project name from directory */
    const char *project_name;
    char cwd[512];
    if (strcmp(base, ".") == 0) {
        if (getcwd(cwd, sizeof(cwd)))
            project_name = dir_basename(cwd);
        else
            project_name = "myproject";
    } else {
        project_name = dir_basename(base);
    }

    /* create src/ */
    snprintf(filepath, sizeof(filepath), "%s/src", base);
    if (make_dir(filepath) != 0) {
        fprintf(stderr, "fig: cannot create directory '%s': %s\n",
                filepath, strerror(errno));
        return 1;
    }

    /* create fig.toml */
    char toml[1024];
    snprintf(toml, sizeof(toml),
        "[project]\n"
        "name = '%s'\n"
        "version = '0.1.0'\n"
        "description = ''\n"
        "main = 'src/main.fig'\n"
        "\n"
        "[authors]\n"
        "name = ''\n",
        project_name);

    snprintf(filepath, sizeof(filepath), "%s/fig.toml", base);
    if (write_new_file(filepath, toml) != 0) return 1;

    /* create src/main.fig */
    snprintf(filepath, sizeof(filepath), "%s/src/main.fig", base);
    if (write_new_file(filepath, "print(\"Hello, Fig!\")\n") != 0) return 1;

    printf("initialized fig project '%s'\n", project_name);
    return 0;
}


/* ---- fig test ---- */

#define MAX_TEST_FILES 256

static int run_test_file(const char *path) {
    char *source = fig_read_file(path);
    if (!source) return 1;

    FigParser parser;
    FigNode *program = fig_parse(source, path, &parser);
    if (parser.had_error) {
        fig_node_free(program);
        fig_free(source);
        return 1;
    }
    CheckResult cr = fig_check_ex(program, source, path);
    if (cr.errors > 0) {
        fig_node_free(program);
        fig_free(source);
        return 1;
    }

    FigChunk chunk;
    if (fig_compile(program, &chunk) != 0) {
        fig_node_free(program);
        fig_free(source);
        return 1;
    }

    FigState state;
    fig_state_init(&state);
    state.source = source;
    state.filename = path;

    /* Inject __pkg_dir */
    {
        char pkg_dir[PATH_MAX];
        int found = 0;
        if (path) {
            char tmp[PATH_MAX];
            snprintf(tmp, sizeof(tmp), "%s", path);
            char *dir = dirname(tmp);
            char search[PATH_MAX - 16];
            snprintf(search, sizeof(search), "%s", dir);
            while (1) {
                char toml[PATH_MAX];
                snprintf(toml, sizeof(toml), "%s/fig.toml", search);
                if (access(toml, F_OK) == 0) {
                    realpath(search, pkg_dir);
                    found = 1;
                    break;
                }
                char *sl = strrchr(search, '/');
                if (!sl) break;
                *sl = '\0';
            }
            if (!found) {
                realpath(dir, pkg_dir);
                found = 1;
            }
        }
        if (!found) {
            getcwd(pkg_dir, sizeof(pkg_dir));
        }
        fig_state_declare(&state, "__pkg_dir", fig_string(pkg_dir));
    }

    fig_arena_init();
    fig_bvm_execute(&chunk, &state, NULL);
    figtest_run_and_summarize(&state);
    figtest_cleanup();
    fig_state_free(&state);
    fig_chunk_free(&chunk);
    fig_node_free(program);
    fig_module_cache_free();
    fig_intern_free_all();
    fig_pool_free_all();
    fig_arena_free();
    fig_free(source);
    return 0;
}

static int ends_with(const char *str, const char *suffix) {
    size_t slen = strlen(str);
    size_t xlen = strlen(suffix);
    if (xlen > slen) return 0;
    return strcmp(str + slen - xlen, suffix) == 0;
}

static void scan_dir_recursive(const char *dir, char **files, int *count) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && *count < MAX_TEST_FILES) {
        if (ent->d_name[0] == '.') continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            scan_dir_recursive(path, files, count);
        } else if (S_ISREG(st.st_mode) && ends_with(ent->d_name, "_test.fig")) {
            const char *normalized = path;
            if (path[0] == '.' && path[1] == '/') normalized = path + 2;
            files[*count] = fig_strdup(normalized);
            (*count)++;
        }
    }
    closedir(d);
}

static int cmd_test_discover(int verbose) {
    char *files[MAX_TEST_FILES];
    int count = 0;

    /* 1. tests dir: all .fig files */
    DIR *d = opendir("tests");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && count < MAX_TEST_FILES) {
            if (ent->d_name[0] == '.') continue;
            if (!ends_with(ent->d_name, ".fig")) continue;
            char path[1024];
            snprintf(path, sizeof(path), "tests/%s", ent->d_name);
            struct stat st;
            if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
                files[count++] = fig_strdup(path);
            }
        }
        closedir(d);
    }

    /* 2. recursive: any _test.fig from current dir */
    scan_dir_recursive(".", files, &count);

    /* Deduplicate (tests/ files might also match *_test.fig) */
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            if (files[i] && files[j] && strcmp(files[i], files[j]) == 0) {
                fig_free(files[j]);
                files[j] = NULL;
            }
        }
    }

    /* Compact */
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (files[i]) files[n++] = files[i];
    }
    count = n;

    if (count == 0) {
        printf("fig: no test files found\n");
        printf("  looked for: tests/*.fig, **/*_test.fig\n");
        return 0;
    }

    int had_failure = 0;
    for (int i = 0; i < count; i++) {
        if (verbose) {
            printf("\033[1m%s\033[0m\n", files[i]);
            figtest_set_verbose(1);
        } else {
            /* Extract basename for compact output */
            const char *base = strrchr(files[i], '/');
            base = base ? base + 1 : files[i];
            printf("%s: ", base);
            figtest_set_verbose(0);
        }
        if (run_test_file(files[i]) != 0) had_failure = 1;
        fig_free(files[i]);
    }
    figtest_set_verbose(1);
    return had_failure ? 1 : 0;
}


/* ---- fig check ---- */

static int check_file(const char *path) {
    char *source = fig_read_file(path);
    if (!source) return 1;

    FigParser parser;
    FigNode *program = fig_parse(source, path, &parser);
    int errors = parser.had_error ? 1 : 0;
    int warnings = 0;

    if (!parser.had_error) {
        CheckResult cr = fig_check_ex(program, source, path);
        errors = cr.errors;
        warnings = cr.warnings;
    }

    fig_node_free(program);
    fig_free(source);

    if (errors == 0 && warnings == 0) {
        printf("\033[32m✓\033[0m %s: no errors\n", path);
    } else if (errors == 0) {
        printf("\033[33m⚠\033[0m %s: %d warning(s)\n", path, warnings);
    }
    return errors > 0 ? 1 : 0;
}


/* ---- fig install ---- */

static int copy_dir_recursive(const char *src, const char *dst) {
    struct stat st;
    if (stat(src, &st) != 0) return -1;

    if (mkdir(dst, 0755) != 0 && errno != EEXIST) return -1;

    DIR *d = opendir(src);
    if (!d) return -1;

    struct dirent *ent;
    char src_path[1024], dst_path[1024];
    int result = 0;

    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (strcmp(ent->d_name, ".git") == 0) continue;

        snprintf(src_path, sizeof(src_path), "%s/%s", src, ent->d_name);
        snprintf(dst_path, sizeof(dst_path), "%s/%s", dst, ent->d_name);

        if (stat(src_path, &st) != 0) { result = -1; continue; }

        if (S_ISDIR(st.st_mode)) {
            if (copy_dir_recursive(src_path, dst_path) != 0) result = -1;
        } else {
            FILE *fin = fopen(src_path, "rb");
            if (!fin) { result = -1; continue; }
            FILE *fout = fopen(dst_path, "wb");
            if (!fout) { fclose(fin); result = -1; continue; }
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), fin)) > 0)
                fwrite(buf, 1, n, fout);
            fclose(fin);
            fclose(fout);
        }
    }
    closedir(d);
    return result;
}

static int remove_dir_recursive(const char *path) {
    DIR *d = opendir(path);
    if (!d) return -1;

    struct dirent *ent;
    char child[1024];
    struct stat st;

    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        if (stat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode))
            remove_dir_recursive(child);
        else
            remove(child);
    }
    closedir(d);
    return rmdir(path);
}

static int validate_pkg_key(const char *key) {
    const char *slash = strchr(key, '/');
    if (!slash || slash == key || slash[1] == '\0') return 0;
    if (strchr(slash + 1, '/')) return 0;
    return 1;
}

/* Add a dependency to the local fig.toml [deps] section.
** Does nothing if no fig.toml exists in cwd. */
static void add_dep_to_project_toml(const char *pkg_key,
                                     const char *version) {
    FILE *f = fopen("fig.toml", "r");
    if (!f) return;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return; }
    fread(buf, 1, sz, f);
    buf[sz] = '\0';
    fclose(f);

    /* Check if this dep already exists */
    const char *p = strstr(buf, "[deps]");
    if (p) {
        const char *line = p + 6;
        while (*line == '\r' || *line == '\n') line++;
        while (*line && *line != '[') {
            /* Check if this line has our key */
            const char *eol = strchr(line, '\n');
            if (!eol) eol = line + strlen(line);
            size_t key_len = strlen(pkg_key);
            /* Match: "author/package" or 'author/package' */
            if ((size_t)(eol - line) > key_len + 2) {
                if ((line[0] == '"' || line[0] == '\'') &&
                    strncmp(line + 1, pkg_key, key_len) == 0 &&
                    (line[1 + key_len] == '"' || line[1 + key_len] == '\'')) {
                    free(buf);
                    return; /* already listed */
                }
            }
            line = (*eol) ? eol + 1 : eol;
        }
    }

    f = fopen("fig.toml", "w");
    if (!f) { free(buf); return; }

    if (p) {
        /* [deps] exists — insert new entry after the header line */
        const char *after_header = p + 6; /* skip "[deps]" */
        while (*after_header == ' ' || *after_header == '\t') after_header++;
        if (*after_header == '\r') after_header++;
        if (*after_header == '\n') after_header++;

        fwrite(buf, 1, (size_t)(after_header - buf), f);
        fprintf(f, "\"%s\" = '%s'\n", pkg_key, version);
        fputs(after_header, f);
    } else {
        /* No [deps] section — append it */
        fputs(buf, f);
        if (sz > 0 && buf[sz - 1] != '\n') fputc('\n', f);
        fprintf(f, "\n[deps]\n\"%s\" = '%s'\n", pkg_key, version);
    }

    fclose(f);
    free(buf);
}

static int cmd_install(const char *pkg_key) {
    if (!validate_pkg_key(pkg_key)) {
        fprintf(stderr, "fig: invalid package key '%s' (expected 'user/package')\n",
                pkg_key);
        return 1;
    }

    if (fig_registry_ensure_dirs() != 0) {
        fprintf(stderr, "fig: cannot create ~/.fig/ directories\n");
        return 1;
    }

    FigRegistry reg;
    fig_registry_load(&reg);

    if (fig_registry_find(&reg, pkg_key)) {
        printf("  %s is already installed\n", pkg_key);
        FigRegEntry *existing = fig_registry_find(&reg, pkg_key);
        add_dep_to_project_toml(pkg_key,
                                existing->version ? existing->version : "0.0.0");
        fig_registry_free(&reg);
        return 0;
    }

    /* Clone from GitHub to a temp directory */
    char tmpdir[] = "/tmp/fig_install_XXXXXX";
    if (!mkdtemp(tmpdir)) {
        fprintf(stderr, "fig: cannot create temp directory\n");
        fig_registry_free(&reg);
        return 1;
    }

    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "git clone --depth 1 --quiet https://github.com/%s.git %s 2>&1",
             pkg_key, tmpdir);

    int rc = system(cmd);
    if (rc != 0) {
        fprintf(stderr, "fig: failed to clone https://github.com/%s.git\n",
                pkg_key);
        remove_dir_recursive(tmpdir);
        fig_registry_free(&reg);
        return 1;
    }

    /* Read fig.toml from clone */
    char toml_path[1024];
    snprintf(toml_path, sizeof(toml_path), "%s/fig.toml", tmpdir);

    FigToml toml;
    if (fig_toml_parse_file(toml_path, &toml) != 0 || !toml.name) {
        fprintf(stderr, "fig: %s does not have a valid fig.toml\n", pkg_key);
        fig_toml_free(&toml);
        remove_dir_recursive(tmpdir);
        fig_registry_free(&reg);
        return 1;
    }

    /* Install dependencies recursively */
    int dep_installed = 0;
    for (int i = 0; i < toml.dep_count; i++) {
        const char *dep_key = toml.deps[i].key;
        if (!fig_registry_find(&reg, dep_key)) {
            printf("  installing dependency %s...\n", dep_key);
            if (cmd_install(dep_key) == 0) {
                dep_installed++;
                /* Reload registry after dep install */
                fig_registry_free(&reg);
                fig_registry_load(&reg);
            }
        }
    }

    /* Copy to ~/.fig/libs/<user>/<package>/ */
    char *home = fig_registry_path();
    /* strip /registry.json to get ~/.fig/ */
    char *slash = strrchr(home, '/');
    if (slash) *slash = '\0';

    /* Extract user and package from key */
    char user[256], package[256];
    const char *key_slash = strchr(pkg_key, '/');
    size_t user_len = (size_t)(key_slash - pkg_key);
    memcpy(user, pkg_key, user_len);
    user[user_len] = '\0';
    snprintf(package, sizeof(package), "%s", key_slash + 1);

    char author_dir[1024], pkg_dir[1024];
    snprintf(author_dir, sizeof(author_dir), "%s/libs/%s", home, user);
    snprintf(pkg_dir, sizeof(pkg_dir), "%s/libs/%s/%s", home, user, package);

    struct stat st;
    if (stat(author_dir, &st) != 0)
        mkdir(author_dir, 0755);

    copy_dir_recursive(tmpdir, pkg_dir);
    remove_dir_recursive(tmpdir);

    /* Register */
    FigRegEntry entry = {0};
    entry.key = (char *)pkg_key;
    entry.author = toml.author_name ? toml.author_name : user;
    entry.name = toml.name;
    entry.version = toml.version ? toml.version : "0.0.0";
    entry.description = toml.description ? toml.description : "";
    entry.main_file = toml.main ? toml.main : "src/main.fig";
    entry.source = "github";
    entry.path = pkg_dir;
    entry.dep_count = 0;
    for (int i = 0; i < toml.dep_count && i < FIG_REG_MAX_DEPS; i++) {
        entry.deps[entry.dep_count++] = toml.deps[i].key;
    }

    fig_registry_add(&reg, &entry);
    fig_registry_save(&reg);

    add_dep_to_project_toml(pkg_key, entry.version);

    printf("  installed %s@%s\n", pkg_key, entry.version);
    if (dep_installed > 0)
        printf("  + %d dependenc%s\n", dep_installed,
               dep_installed == 1 ? "y" : "ies");

    fig_toml_free(&toml);
    fig_registry_free(&reg);
    fig_free(home);
    return 0;
}


/* ---- fig remove ---- */

static int cmd_remove(const char *pkg_key) {
    if (!validate_pkg_key(pkg_key)) {
        fprintf(stderr, "fig: invalid package key '%s'\n", pkg_key);
        return 1;
    }

    FigRegistry reg;
    fig_registry_load(&reg);

    FigRegEntry *target = fig_registry_find(&reg, pkg_key);
    if (!target) {
        fprintf(stderr, "fig: package '%s' is not installed\n", pkg_key);
        fig_registry_free(&reg);
        return 1;
    }

    /* Check if any other package depends on this one */
    for (int i = 0; i < reg.count; i++) {
        FigRegEntry *e = &reg.entries[i];
        if (e->key && strcmp(e->key, pkg_key) != 0) {
            for (int j = 0; j < e->dep_count; j++) {
                if (strcmp(e->deps[j], pkg_key) == 0) {
                    fprintf(stderr,
                        "fig: cannot remove '%s' (required by '%s')\n",
                        pkg_key, e->key);
                    fig_registry_free(&reg);
                    return 1;
                }
            }
        }
    }

    char *version = target->version ? fig_strdup(target->version) : fig_strdup("?");

    /* Remove directory */
    if (target->path)
        remove_dir_recursive(target->path);

    fig_registry_remove(&reg, pkg_key);
    fig_registry_save(&reg);

    printf("  removed %s@%s\n", pkg_key, version);

    fig_free(version);
    fig_registry_free(&reg);
    return 0;
}


/* ---- fig list ---- */

static int cmd_list(const char *arg) {
    /* fig list . — show project deps */
    if (arg && strcmp(arg, ".") == 0) {
        FigToml toml;
        if (fig_toml_parse_file("fig.toml", &toml) != 0) {
            fprintf(stderr, "fig: no fig.toml in current directory\n");
            return 1;
        }

        if (toml.dep_count == 0) {
            printf("  no dependencies\n");
            fig_toml_free(&toml);
            return 0;
        }

        FigRegistry reg;
        fig_registry_load(&reg);

        for (int i = 0; i < toml.dep_count; i++) {
            const char *key = toml.deps[i].key;
            FigRegEntry *e = fig_registry_find(&reg, key);
            if (e) {
                printf("  %-24s %-8s \033[32m\xe2\x9c\x93 installed\033[0m\n",
                       key, e->version ? e->version : "?");
            } else {
                printf("  %-24s %-8s \033[31m\xe2\x9c\x97 missing\033[0m\n",
                       key, toml.deps[i].version ? toml.deps[i].version : "?");
            }
        }

        fig_registry_free(&reg);
        fig_toml_free(&toml);
        return 0;
    }

    /* fig list — show all installed */
    FigRegistry reg;
    fig_registry_load(&reg);

    if (reg.count == 0) {
        printf("  no packages installed\n");
        fig_registry_free(&reg);
        return 0;
    }

    for (int i = 0; i < reg.count; i++) {
        FigRegEntry *e = &reg.entries[i];
        printf("  %-24s %-8s (%s)\n",
               e->key ? e->key : "?",
               e->version ? e->version : "?",
               e->source ? e->source : "?");
    }

    fig_registry_free(&reg);
    return 0;
}


/* ---- fig register . ---- */

static int cmd_register(void) {
    FigToml toml;
    if (fig_toml_parse_file("fig.toml", &toml) != 0 || !toml.name) {
        fprintf(stderr, "fig: no valid fig.toml in current directory\n");
        return 1;
    }

    if (!toml.author_name) {
        fprintf(stderr, "fig: fig.toml must have [authors] name\n");
        fig_toml_free(&toml);
        return 1;
    }

    /* Build key: author/name */
    char key[512];
    snprintf(key, sizeof(key), "%s/%s", toml.author_name, toml.name);

    if (fig_registry_ensure_dirs() != 0) {
        fprintf(stderr, "fig: cannot create ~/.fig/ directories\n");
        fig_toml_free(&toml);
        return 1;
    }

    /* Copy project to ~/.fig/libs/<author>/<name>/ */
    char *reg_path = fig_registry_path();
    char *slash = strrchr(reg_path, '/');
    if (slash) *slash = '\0';

    char author_dir[1024], pkg_dir[1024];
    snprintf(author_dir, sizeof(author_dir), "%s/libs/%s",
             reg_path, toml.author_name);
    snprintf(pkg_dir, sizeof(pkg_dir), "%s/libs/%s/%s",
             reg_path, toml.author_name, toml.name);

    struct stat st;
    if (stat(author_dir, &st) != 0)
        mkdir(author_dir, 0755);

    /* Remove old version if exists */
    if (stat(pkg_dir, &st) == 0)
        remove_dir_recursive(pkg_dir);

    copy_dir_recursive(".", pkg_dir);

    /* Register */
    FigRegistry reg;
    fig_registry_load(&reg);

    FigRegEntry entry = {0};
    entry.key = key;
    entry.author = toml.author_name;
    entry.name = toml.name;
    entry.version = toml.version ? toml.version : "0.0.0";
    entry.description = toml.description ? toml.description : "";
    entry.main_file = toml.main ? toml.main : "src/main.fig";
    entry.source = "local";
    entry.path = pkg_dir;
    entry.dep_count = 0;
    for (int i = 0; i < toml.dep_count && i < FIG_REG_MAX_DEPS; i++) {
        entry.deps[entry.dep_count++] = toml.deps[i].key;
    }

    fig_registry_add(&reg, &entry);
    fig_registry_save(&reg);

    printf("  registered %s@%s (local)\n", key, entry.version);

    fig_registry_free(&reg);
    fig_toml_free(&toml);
    fig_free(reg_path);
    return 0;
}


/* ---- fig update ---- */

static int cmd_update(const char *pkg_key) {
    if (!validate_pkg_key(pkg_key)) {
        fprintf(stderr, "fig: invalid package key '%s'\n", pkg_key);
        return 1;
    }

    FigRegistry reg;
    fig_registry_load(&reg);

    FigRegEntry *existing = fig_registry_find(&reg, pkg_key);
    if (!existing) {
        fprintf(stderr, "fig: package '%s' is not installed\n", pkg_key);
        fig_registry_free(&reg);
        return 1;
    }

    if (existing->source && strcmp(existing->source, "local") == 0) {
        fprintf(stderr, "fig: cannot update local package '%s' (use 'fig register .')\n",
                pkg_key);
        fig_registry_free(&reg);
        return 1;
    }

    char *old_version = existing->version ? fig_strdup(existing->version) : fig_strdup("?");

    /* Clone fresh from GitHub */
    char tmpdir[] = "/tmp/fig_update_XXXXXX";
    if (!mkdtemp(tmpdir)) {
        fprintf(stderr, "fig: cannot create temp directory\n");
        fig_free(old_version);
        fig_registry_free(&reg);
        return 1;
    }

    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "git clone --depth 1 --quiet https://github.com/%s.git %s 2>&1",
             pkg_key, tmpdir);

    int rc = system(cmd);
    if (rc != 0) {
        fprintf(stderr, "fig: failed to clone https://github.com/%s.git\n",
                pkg_key);
        remove_dir_recursive(tmpdir);
        fig_free(old_version);
        fig_registry_free(&reg);
        return 1;
    }

    /* Read new fig.toml */
    char toml_path[1024];
    snprintf(toml_path, sizeof(toml_path), "%s/fig.toml", tmpdir);

    FigToml toml;
    if (fig_toml_parse_file(toml_path, &toml) != 0 || !toml.name) {
        fprintf(stderr, "fig: cloned %s does not have a valid fig.toml\n",
                pkg_key);
        fig_toml_free(&toml);
        remove_dir_recursive(tmpdir);
        fig_free(old_version);
        fig_registry_free(&reg);
        return 1;
    }

    /* Check if version changed */
    const char *new_version = toml.version ? toml.version : "0.0.0";
    if (strcmp(old_version, new_version) == 0) {
        printf("  %s is already up to date (%s)\n", pkg_key, old_version);
        fig_toml_free(&toml);
        remove_dir_recursive(tmpdir);
        fig_free(old_version);
        fig_registry_free(&reg);
        return 0;
    }

    /* Replace old with new */
    if (existing->path)
        remove_dir_recursive(existing->path);

    /* Copy clone to pkg dir */
    char *reg_path_str = fig_registry_path();
    char *rslash = strrchr(reg_path_str, '/');
    if (rslash) *rslash = '\0';

    char user[256], package[256];
    const char *key_slash = strchr(pkg_key, '/');
    size_t ulen = (size_t)(key_slash - pkg_key);
    memcpy(user, pkg_key, ulen);
    user[ulen] = '\0';
    snprintf(package, sizeof(package), "%s", key_slash + 1);

    char pkg_dir[1024];
    snprintf(pkg_dir, sizeof(pkg_dir), "%s/libs/%s/%s",
             reg_path_str, user, package);

    copy_dir_recursive(tmpdir, pkg_dir);
    remove_dir_recursive(tmpdir);

    /* Update registry entry */
    FigRegEntry new_entry = {0};
    new_entry.key = (char *)pkg_key;
    new_entry.author = toml.author_name ? toml.author_name : user;
    new_entry.name = toml.name;
    new_entry.version = (char *)new_version;
    new_entry.description = toml.description ? toml.description : "";
    new_entry.main_file = toml.main ? toml.main : "src/main.fig";
    new_entry.source = "github";
    new_entry.path = pkg_dir;
    new_entry.dep_count = 0;
    for (int i = 0; i < toml.dep_count && i < FIG_REG_MAX_DEPS; i++) {
        new_entry.deps[new_entry.dep_count++] = toml.deps[i].key;
    }

    fig_registry_add(&reg, &new_entry);
    fig_registry_save(&reg);

    printf("  updated %s: %s -> %s\n", pkg_key, old_version, new_version);

    fig_toml_free(&toml);
    fig_registry_free(&reg);
    fig_free(old_version);
    fig_free(reg_path_str);
    return 0;
}


/* ---- fig tasks / fig task ---- */

static int cmd_tasks(void) {
    FigToml toml;
    if (fig_toml_parse_file("fig.toml", &toml) != 0) {
        fprintf(stderr, "fig: no fig.toml in current directory\n");
        return 1;
    }

    if (toml.task_count == 0) {
        printf("no tasks defined in fig.toml\n");
        fig_toml_free(&toml);
        return 0;
    }

    printf("tasks:\n");
    for (int i = 0; i < toml.task_count; i++) {
        printf("  %-16s %s\n", toml.tasks[i].name, toml.tasks[i].command);
    }

    fig_toml_free(&toml);
    return 0;
}

static int cmd_task_run(const char *name) {
    FigToml toml;
    if (fig_toml_parse_file("fig.toml", &toml) != 0) {
        fprintf(stderr, "fig: no fig.toml in current directory\n");
        return 1;
    }

    for (int i = 0; i < toml.task_count; i++) {
        if (strcmp(toml.tasks[i].name, name) == 0) {
            int rc = system(toml.tasks[i].command);
            fig_toml_free(&toml);
            return WEXITSTATUS(rc);
        }
    }

    fprintf(stderr, "fig: unknown task '%s'\n", name);
    fprintf(stderr, "  run 'fig tasks' to see available tasks\n");
    fig_toml_free(&toml);
    return 1;
}


/* ---- usage ---- */

static void print_usage(void) {
    fprintf(stderr, "%s\n", FIG_VERSION);
    fprintf(stderr, "usage:\n");
    fprintf(stderr, "  fig run <script.fig>        run a script (bytecode VM)\n");
    fprintf(stderr, "  fig run <script.fig> -tw    run a script (tree-walk VM)\n");
    fprintf(stderr, "  fig run                     run project (reads fig.toml)\n");
    fprintf(stderr, "  fig init [path]             initialize a new project\n");
    fprintf(stderr, "  fig test                    run tests\n");
    fprintf(stderr, "  fig check <script.fig>      check a script for errors\n");
    fprintf(stderr, "  fig install <user/pkg>      install a package from GitHub\n");
    fprintf(stderr, "  fig remove <user/pkg>       remove an installed package\n");
    fprintf(stderr, "  fig list                    list installed packages\n");
    fprintf(stderr, "  fig list .                  list project dependencies\n");
    fprintf(stderr, "  fig register .              register current project locally\n");
    fprintf(stderr, "  fig update <user/pkg>       update a package from GitHub\n");
    fprintf(stderr, "  fig tasks                   list project tasks\n");
    fprintf(stderr, "  fig task <name>             run a project task\n");
    fprintf(stderr, "  fig lsp                     start the LSP server\n");
}


/* ---- main ---- */

int main(int argc, char **argv) {
    /* Expose CLI args to system.args */
    system_set_args(argc, argv);

    if (argc < 2) {
        print_usage();
        return 1;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "run") == 0) {
        int tree_walk = 0;
        const char *file = NULL;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--tree-walk") == 0 || strcmp(argv[i], "-tw") == 0) {
                tree_walk = 1;
            } else {
                file = argv[i];
            }
        }
        if (file) {
            return tree_walk ? run_file(file) : run_file_bytecode(file);
        }
        return cmd_run_project();
    }

    if (strcmp(cmd, "init") == 0) {
        const char *path = (argc >= 3) ? argv[2] : NULL;
        return cmd_init(path);
    }

    if (strcmp(cmd, "test") == 0) {
        const char *path = NULL;
        int verbose = 0;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) {
                verbose = 1;
            } else {
                path = argv[i];
            }
        }
        if (path) {
            figtest_set_verbose(1);
            return run_test_file(path);
        }
        return cmd_test_discover(verbose);
    }

    if (strcmp(cmd, "check") == 0) {
        if (argc < 3) {
            fprintf(stderr, "fig: 'check' requires a file argument\n");
            return 1;
        }
        return check_file(argv[2]);
    }

    if (strcmp(cmd, "install") == 0) {
        if (argc < 3) {
            fprintf(stderr, "fig: 'install' requires a package (user/package)\n");
            return 1;
        }
        return cmd_install(argv[2]);
    }

    if (strcmp(cmd, "remove") == 0) {
        if (argc < 3) {
            fprintf(stderr, "fig: 'remove' requires a package (user/package)\n");
            return 1;
        }
        return cmd_remove(argv[2]);
    }

    if (strcmp(cmd, "list") == 0) {
        const char *arg = (argc >= 3) ? argv[2] : NULL;
        return cmd_list(arg);
    }

    if (strcmp(cmd, "register") == 0) {
        return cmd_register();
    }

    if (strcmp(cmd, "update") == 0) {
        if (argc < 3) {
            fprintf(stderr, "fig: 'update' requires a package (user/package)\n");
            return 1;
        }
        return cmd_update(argv[2]);
    }

    if (strcmp(cmd, "tasks") == 0) {
        return cmd_tasks();
    }

    if (strcmp(cmd, "task") == 0) {
        if (argc < 3) {
            fprintf(stderr, "fig: 'task' requires a task name\n");
            return 1;
        }
        return cmd_task_run(argv[2]);
    }

    if (strcmp(cmd, "lsp") == 0) {
        return fig_lsp_main();
    }

    fprintf(stderr, "fig: unknown command '%s'\n", cmd);
    print_usage();
    return 1;
}
