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
#include "fmodlib_system.h"
#include "fmodule.h"

#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>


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

    int result = fig_execute(program, &state, source, filename);

    fig_state_free(&state);
    fig_node_free(program);
    fig_module_cache_free();
    return result;
}

static int run_file(const char *path) {
    char *source = fig_read_file(path);
    if (!source) return 1;
    int result = run_source(source, path);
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
    int result = run_file(main_path);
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
    FigState state;
    fig_state_init(&state);
    fig_execute(program, &state, source, path);
    figtest_run_and_summarize(&state);
    figtest_cleanup();
    fig_state_free(&state);
    fig_node_free(program);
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

static int cmd_test_discover(void) {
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
        printf("\033[1m%s\033[0m\n", files[i]);
        if (run_test_file(files[i]) != 0) had_failure = 1;
        fig_free(files[i]);
    }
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


/* ---- usage ---- */

static void print_usage(void) {
    fprintf(stderr, "%s\n", FIG_VERSION);
    fprintf(stderr, "usage:\n");
    fprintf(stderr, "  fig run <script.fig>   run a script\n");
    fprintf(stderr, "  fig run                run project (reads fig.toml)\n");
    fprintf(stderr, "  fig init [path]        initialize a new project\n");
    fprintf(stderr, "  fig test               run tests\n");
    fprintf(stderr, "  fig check <script.fig> check a script for errors\n");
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
        if (argc >= 3)
            return run_file(argv[2]);
        return cmd_run_project();
    }

    if (strcmp(cmd, "init") == 0) {
        const char *path = (argc >= 3) ? argv[2] : NULL;
        return cmd_init(path);
    }

    if (strcmp(cmd, "test") == 0) {
        const char *path = (argc >= 3) ? argv[2] : NULL;
        if (path) {
            return run_test_file(path);
        }
        return cmd_test_discover();
    }

    if (strcmp(cmd, "check") == 0) {
        if (argc < 3) {
            fprintf(stderr, "fig: 'check' requires a file argument\n");
            return 1;
        }
        return check_file(argv[2]);
    }

    fprintf(stderr, "fig: unknown command '%s'\n", cmd);
    print_usage();
    return 1;
}
