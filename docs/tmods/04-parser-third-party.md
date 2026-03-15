# Step 4 — Parser `parse_use` third-party

## Resumo

Modificação do parser para reconhecer imports de pacotes third-party via sintaxe `use "author/package"`.

## Alterações

### `fparser.h` — novo campo `is_third_party`

```c
struct {
    char *name;          /* namespace name (ident or basename) */
    char *path;          /* file path or pkg key (NULL = builtin) */
    int is_file;         /* 1 = file module, 0 = builtin */
    int is_third_party;  /* 1 = third-party package */
} use_stmt;
```

### `fparser.c` — `parse_use` com 3 caminhos

O parser agora distingue 3 tipos de import:

| Sintaxe                | `is_file` | `is_third_party` | `name`     | `path`            |
|------------------------|-----------|-------------------|------------|--------------------|
| `use math`             | 0         | 0                 | `"math"`   | `NULL`             |
| `use "./local/mod"`    | 1         | 0                 | `"mod"`    | `"./local/mod"`    |
| `use "carlos/my-lib"`  | 0         | 1                 | `"my_lib"` | `"carlos/my-lib"`  |

Regras:
- String com prefixo `./` ou `../` → file module (como antes)
- String sem prefixo local → third-party
  - Deve conter `/` no formato `author/package`
  - `name` = parte após `/`, com `-` substituído por `_`
  - `path` = string original
- Identificador → builtin module (como antes)

## Validação

- Zero warnings na compilação
- 64/64 testes LSP passando
- 29/29 exemplos executando corretamente
