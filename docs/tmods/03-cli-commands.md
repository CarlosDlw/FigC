# 03 - Comandos CLI

Implementacao dos comandos de gerenciamento de pacotes no `fig.c`.

## Comandos

### `fig install <user/package>`

1. Valida formato `user/package`
2. Verifica se ja esta instalado no registry
3. Clona de `https://github.com/<user>/<package>.git` (depth 1)
4. Le `fig.toml` do clone, exige `[project].name`
5. Instala dependencias recursivamente (campo `[deps]`)
6. Copia para `~/.fig/libs/<user>/<package>/` (ignora `.git/`)
7. Registra no `registry.json` com `source: "github"`
8. Imprime resumo: `installed <key>@<version>`

### `fig remove <user/package>`

1. Verifica se o pacote existe no registry
2. Verifica se outro pacote depende dele (bloqueia se sim)
3. Remove o diretorio em `~/.fig/libs/`
4. Remove do `registry.json`
5. Imprime: `removed <key>@<version>`

### `fig list`

Lista todos os pacotes instalados globalmente:
```
  carlos/my-lib    0.1.0  (github)
  alice/utils      2.0.0  (local)
```

### `fig list .`

Mostra deps do `fig.toml` do diretorio atual com status:
```
  alice/utils              1.0.0    ✓ installed
  bob/tools                0.5.0    ✗ missing
```

### `fig register .`

1. Le `fig.toml` do diretorio atual (exige `[project].name` + `[authors].name`)
2. Copia o projeto para `~/.fig/libs/<author>/<name>/`
3. Registra no `registry.json` com `source: "local"`

### `fig update <user/package>`

1. Verifica se pacote esta instalado com `source: "github"` (bloqueia local)
2. Clona novamente do GitHub
3. Compara versao: se igual, informa e sai
4. Remove versao antiga, copia nova, atualiza registry

## Funcoes auxiliares adicionadas

| Funcao                  | Descricao                                |
|-------------------------|------------------------------------------|
| `copy_dir_recursive()`  | Copia diretorio recursivamente (ignora .git) |
| `remove_dir_recursive()`| Remove diretorio recursivamente          |
| `validate_pkg_key()`    | Valida formato `user/package`            |

## Help atualizado

```
fig run <script.fig>   run a script
fig run                run project (reads fig.toml)
fig init [path]        initialize a new project
fig test               run tests
fig check <script.fig> check a script for errors
fig install <user/pkg> install a package from GitHub
fig remove <user/pkg>  remove an installed package
fig list               list installed packages
fig list .             list project dependencies
fig register .         register current project locally
fig update <user/pkg>  update a package from GitHub
fig lsp                start the LSP server
```

## Testes manuais realizados

- `fig list` (vazio) -> "no packages installed"
- `fig init projecttest` -> cria projeto
- `fig register .` -> "registered carlos/projecttest@0.1.0 (local)"
- `fig list` -> mostra o pacote registrado
- `fig remove carlos/projecttest` -> "removed carlos/projecttest@0.1.0"
- `fig list` -> "no packages installed"
- `fig list .` com dep faltante -> mostra "✗ missing"
- 64/64 testes LSP passando
- Zero warnings na compilacao
