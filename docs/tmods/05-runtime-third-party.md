# Steps 9-11 — Runtime third-party modules

## Resumo

Implementação completa do carregamento de módulos third-party: função de load, handler na VM, e validação no checker.

## Alterações

### `fmodule.h` — nova declaração

```c
FigValue fig_module_load_third_party(const char *pkg_key, FigState *state);
```

### `fmodule.c` — `fig_module_load_third_party`

- Inclui `fregistry.h`
- Cache estático do registry (carregado uma única vez)
- Busca o pacote no registry por chave (`"author/package"`)
- Constrói caminho absoluto: `entry->path + "/" + entry->main_file`
- Extrai o basename sem `.fig` e delega para `fig_module_load_file()` (reutiliza todo o pipeline: cache, detecção de ciclo, parse, check, execute, extract)
- Se pacote não encontrado → erro com sugestão de `fig install`

### `fvm.c` — NODE_USE com 3 caminhos

```c
case NODE_USE:
    if (is_file)             → fig_module_load_file()     // file module
    else if (is_third_party) → fig_module_load_third_party() // third-party
    else                     → fig_module_load()           // builtin
```

### `fcheck.c` — NODE_USE com 3 caminhos

- Inclui `fregistry.h`
- Cache estático do registry (separado do runtime)
- Para third-party: busca no registry, resolve caminho, delega para `check_file_module()`
- Se pacote não instalado → erro: `"package 'x/y' not installed"`

## Validação

- Zero warnings na compilação
- 64/64 testes LSP passando
- 29/29 exemplos executando
- Teste manual completo:
  - Pacote registrado → `use "testuser/testlib"` → `testlib.greet("World")` → `"Hello, World!"`
  - Name sanitization → `use "testuser/my-lib"` → `my_lib.value` → `42`
  - Pacote não instalado → erro correto no checker e no runtime
  - Formato inválido (`use "invalid"`) → erro no parser
