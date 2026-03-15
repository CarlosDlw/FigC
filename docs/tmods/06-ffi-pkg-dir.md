# Step 12 — FFI `__pkg_dir` injection

## Resumo

Injeção automática da variável `__pkg_dir` no escopo de módulos third-party, permitindo que pacotes referenciem seus próprios arquivos nativos via caminho absoluto.

## Alterações

### `fmodule.c` — injeção no runtime

Dentro de `fig_module_load_file`, após `fig_state_init`, verifica se o caminho canônico do módulo está sob `~/.fig/libs/`. Se sim, extrai a raiz do pacote (`~/.fig/libs/author/name/`) e declara `__pkg_dir` no estado isolado antes da execução.

### `fcheck.c` — pré-declaração no checker

Em `fig_check_ex` e `fig_check_module`, verifica se o `filename` está sob `~/.fig/libs/`. Se sim, pré-declara `__pkg_dir` como `SYM_VAR` de tipo `TYPE_STRING`, marcada como initialized e used (nunca gera warning de unused).

## Uso

```fig
// Dentro de um pacote third-party:
use ffi

let lib = ffi.open(__pkg_dir + "/native/libcoisa.so")
```

## Validação

- Zero warnings na compilação
- 64/64 testes LSP passando
- `__pkg_dir` retorna o caminho correto: `/home/user/.fig/libs/author/package`
- Checker aceita `__pkg_dir` sem erros em módulos third-party
- Módulos locais (file modules) não recebem `__pkg_dir` — comportamento correto
