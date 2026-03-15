# 01 - Parser TOML

Parser TOML minimalista para leitura de `fig.toml`.

## Arquivos

- `src/ftoml.h` — Header com a struct `FigToml` e declaracao das funcoes.
- `src/ftoml.c` — Implementacao do parser.

## Struct `FigToml`

```c
typedef struct {
    /* [project] */
    char *name;
    char *version;
    char *description;
    char *main;

    /* [authors] */
    char *author_name;

    /* [deps] */
    struct {
        char *key;       /* "author/package" */
        char *version;
    } deps[FIG_TOML_MAX_DEPS]; /* max 64 */
    int dep_count;

    /* [native] */
    char *native_libs[FIG_TOML_MAX_NATIVE]; /* max 16 */
    int native_count;
} FigToml;
```

## API

```c
int  fig_toml_parse_file(const char *path, FigToml *out);
int  fig_toml_parse(const char *content, FigToml *out);
void fig_toml_free(FigToml *t);
```

- `fig_toml_parse_file()` — Le um arquivo e faz o parse. Retorna 0 em sucesso.
- `fig_toml_parse()` — Parse de uma string em memoria. Retorna 0 em sucesso.
- `fig_toml_free()` — Libera toda a memoria alocada dentro da struct.

## Secoes suportadas

| Secao       | Campos                              |
|-------------|--------------------------------------|
| `[project]` | name, version, description, main     |
| `[authors]` | name                                 |
| `[deps]`    | `"author/package" = 'version'`       |
| `[native]`  | `libs = ['path', ...]`               |

## Exemplo de `fig.toml`

```toml
[project]
name = 'my-app'
version = '1.0.0'
description = 'Meu projeto'
main = 'main.fig'

[authors]
name = 'Carlos'

[deps]
"carlos/utils" = '1.0.0'
"alice/http-client" = '2.3.1'

[native]
libs = ['./libs/mylib.so']
```

## Suporta

- Comentarios com `#`
- Valores com aspas simples ou duplas
- Chaves bare ou entre aspas
- Arrays de strings (single ou multi-line)
- Secoes desconhecidas sao ignoradas silenciosamente

## Testes

32/32 testes unitarios passando cobrindo:
- Parse completo com todas as secoes
- Conteudo vazio
- Apenas comentarios
- Valores com aspas duplas
- Secoes desconhecidas
- Arrays multi-linha em `[native]`
