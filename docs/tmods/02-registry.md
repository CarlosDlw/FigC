# 02 - Registry JSON

Gerenciamento do registro global de pacotes em `~/.fig/registry.json`.

## Arquivos

- `src/fregistry.h` — Header com structs e API.
- `src/fregistry.c` — Implementacao (JSON reader/writer + operacoes).

## Struct `FigRegEntry`

```c
typedef struct {
    char *key;          /* "author/package"                     */
    char *author;       /* author name                          */
    char *name;         /* package name                         */
    char *version;      /* version string                       */
    char *description;  /* description                          */
    char *main_file;    /* relative entry point                 */
    char *source;       /* "github" or "local"                  */
    char *path;         /* absolute path to package directory   */
    char *deps[FIG_REG_MAX_DEPS]; /* dependency keys            */
    int dep_count;
} FigRegEntry;
```

## Struct `FigRegistry`

```c
typedef struct {
    FigRegEntry entries[FIG_REG_MAX_ENTRIES]; /* max 256 */
    int count;
} FigRegistry;
```

## API

| Funcao                        | Descricao                                      |
|-------------------------------|-------------------------------------------------|
| `fig_registry_ensure_dirs()`  | Garante que `~/.fig/` e `~/.fig/libs/` existem  |
| `fig_registry_path()`        | Retorna caminho para `~/.fig/registry.json`     |
| `fig_registry_load(reg)`     | Carrega o registry do disco (0 = sucesso)       |
| `fig_registry_save(reg)`     | Salva o registry no disco (0 = sucesso)         |
| `fig_registry_find(reg, key)` | Busca entrada por chave, retorna ponteiro/NULL  |
| `fig_registry_add(reg, entry)` | Adiciona/atualiza entrada (copia strings)      |
| `fig_registry_remove(reg, key)` | Remove entrada por chave                      |
| `fig_registry_free(reg)`     | Libera toda a memoria do registry               |
| `fig_registry_entry_free(e)` | Libera toda a memoria de uma entrada            |

## Formato JSON

```json
{
  "carlos/my-lib": {
    "author": "carlos",
    "name": "my-lib",
    "version": "1.0.0",
    "description": "A cool lib",
    "main": "src/main.fig",
    "source": "github",
    "path": "/home/user/.fig/libs/carlos/my-lib",
    "deps": ["alice/utils"]
  }
}
```

## Comportamentos

- Se `~/.fig/registry.json` nao existe, `fig_registry_load()` retorna registry vazio (count=0).
- `fig_registry_add()` com chave existente faz update (nao duplica).
- `fig_registry_save()` cria `~/.fig/` e `~/.fig/libs/` se necessario.
- Todas as strings sao copiadas internamente (safe ownership).

## Testes

31/31 testes unitarios passando cobrindo:
- Add / find / remove
- Save / load roundtrip (JSON serialization + deserialization)
- Update de entrada existente (sem duplicacao)
