# Step 13 — LSP Completions para Third-Party

## Objetivo

Oferecer completions no LSP para pacotes de terceiros:
1. **Após `use "`**: listar pacotes do registry como opções de completion
2. **Após `pkg.`**: listar exports (variáveis/funções top-level) do pacote

## Mudanças em `flsp.c`

### 1. Include

```c
#include "fregistry.h"
```

### 2. Exceção no bloco de supressão de completions por `"`

O LSP tem um bloco que suprime completions quando o caractere antes do cursor
é `"` (para evitar ruído ao digitar strings). Foi adicionada uma exceção para
o contexto `use`:

```c
if (c > 0 && lp[c-1] == '"' &&
    !is_use_context(doc->content, line)) {
    /* suppress completions inside regular strings */
}
```

### 3. Branch `is_use_context` — completions de pacotes

O branch `is_use_context` foi dividido em dois sub-branches:

- **String context (`use "..."`)**: Navega até a linha, detecta a `"` após
  `use `, extrai o texto digitado entre a `"` e o cursor, carrega o registry
  (cache estático), e oferece as chaves dos pacotes como completion items com
  `textEdit` para substituição correta.

- **Identifier context (`use ident`)**: Mantém o comportamento existente
  (oferecer módulos builtin).

```
use "|"        → lista todos: "testuser/testlib", ...
use "test|"    → filtra: "testuser/testlib"
use ma|        → filtra: "math", "maps" (builtins)
```

### 4. Função `collect_third_party_exports`

Nova função estática que coleta exports de pacotes third-party para completions
de membros (`pkg.`):

1. Itera os `NODE_USE` do programa buscando `is_third_party` com nome matching
2. Carrega o registry (cache estático)
3. Encontra o entry pelo `path` (key do pacote)
4. Constrói o caminho absoluto do entry point
5. Lê e parseia o arquivo `.fig`
6. Reutiliza `collect_user_completions` para coletar os exports

### 5. Chamada no branch de membros

A `collect_third_party_exports` é chamada junto com `collect_file_module_exports`
no branch de completions de membros de módulos:

```c
} else if (program) {
    collect_dot_user(program, module, prefix, &b, &first);
    collect_file_module_exports(program, module, prefix,
                                uri_to_path(uri), &b, &first);
    collect_third_party_exports(program, module, prefix,
                                &b, &first);
}
```

## Notas

- `is_module_imported` já funciona para third-party (checa `!is_file`, que é
  true para third-party com `is_file=0`)
- O registry é carregado com cache estático em cada ponto de uso (use context
  e member context), seguindo o mesmo padrão de `fcheck.c` e `fmodule.c`
- Se o registry não existir ou estiver corrompido, o LSP ignora silenciosamente
  (sem crash, sem completions de terceiros)
- `textEdit` garante substituição correta do texto após a `"` no contexto `use`

## Testes

- ✅ 64/64 testes LSP de regressão
- ✅ 29/29 exemplos
- ✅ Zero warnings (`gcc -Wall -Wextra`)
- ✅ Teste manual: completion de nomes de pacotes após `use "`
- ✅ Teste manual: filtragem por prefixo (`use "test"`)
- ✅ Teste manual: completion de membros (`testlib.` → `greet`, `version`)
- ✅ Teste manual: filtragem de membros (`testlib.gr` → `greet` apenas)
