# FigC Checker — Plano Completo de Implementação

## Estado Atual

O checker atual (`fcheck.c`, ~335 linhas) faz apenas **6 validações**:

1. `break` fora de loop
2. `continue` fora de loop
3. `match` sem arms
4. `match` sem wildcard `_` no último arm
5. wildcard `_` em posição que não a última
6. padrões literais duplicados no `match`

**Objetivo**: transformar o checker num **analisador semântico completo** que detecte estaticamente o máximo de erros possível, eliminando erros de runtime genéricos e validando funções, variáveis, tipos, módulos, builtins, structs, enums e todas as operações da linguagem.

### Como o checker se integra ao pipeline

O checker é executado **sempre**, tanto no `fig check` quanto no `fig run`:

- **`fig check arquivo.fig`** — roda `fig_parse()` → `fig_check()`, exibe erros e warnings, **não executa**.
- **`fig run arquivo.fig`** — roda `fig_parse()` → `fig_check()` → `fig_execute()`. Se `fig_check()` retorna erros > 0, a execução é **abortada**. Se retorna apenas warnings (sem erros), os warnings são **exibidos** e a execução **prossegue normalmente**.

Ou seja, toda validação implementada neste plano atua automaticamente em ambos os comandos, sem nenhuma mudança adicional no fluxo de `fig.c`.

---

## Fase 0 — Infraestrutura

### 0.1 Tabela de Símbolos + Escopos

O checker precisa de uma tabela de símbolos com suporte a escopos aninhados para rastrear declarações de variáveis, funções, structs, enums e módulos importados.

- [ ] **0.1.1** Criar struct `SymTable` com lista encadeada de escopos (push/pop)
- [ ] **0.1.2** Cada escopo armazena: nome → `SymEntry { kind, type_info, line, used, assigned }`
- [ ] **0.1.3** Kinds: `SYM_VAR`, `SYM_FN`, `SYM_STRUCT`, `SYM_ENUM`, `SYM_MODULE`, `SYM_BUILTIN`, `SYM_PARAM`
- [ ] **0.1.4** Funções: `sym_push_scope()`, `sym_pop_scope()`, `sym_declare()`, `sym_lookup()`, `sym_lookup_local()`
- [ ] **0.1.5** Pré-popular escopo global com os 24 builtins
- [ ] **0.1.6** Pré-popular escopo global com registros dos 15 módulos ao processar `use`

### 0.2 Sistema de Tipos (Inferência)

FigC usa inferência, então o checker precisa rastrear tipos conhecidos quando deriváveis de literais, chamadas e operadores.

- [ ] **0.2.1** Criar enum `FigType`: `TYPE_UNKNOWN`, `TYPE_NULL`, `TYPE_BOOL`, `TYPE_INT`, `TYPE_FLOAT`, `TYPE_STRING`, `TYPE_LIST`, `TYPE_OBJECT`, `TYPE_FUNCTION`, `TYPE_STRUCT_DEF`, `TYPE_INSTANCE`, `TYPE_ENUM`, `TYPE_FUTURE`
- [ ] **0.2.2** Tipo inferido para cada `SymEntry` (atualizado em `let` e `assign`)
- [ ] **0.2.3** Inferência de literais: `NODE_INT_LIT → TYPE_INT`, `NODE_FLOAT_LIT → TYPE_FLOAT`, etc.
- [ ] **0.2.4** Inferência em binários: `int + int → int`, `int + float → float`, `string + string → string`
- [ ] **0.2.5** Inferência de retorno de builtins: `int() → TYPE_INT`, `typeof() → TYPE_STRING`, etc.
- [ ] **0.2.6** Inferência de retorno de funções de módulo (tabela de assinaturas)
- [ ] **0.2.7** `TYPE_UNKNOWN` nunca gera erro — apenas impede checagem de tipo naquele ponto

### 0.3 Sistema de Erros e Warnings

- [ ] **0.3.1** Adicionar nível `WARNING` ao sistema de erros (sem contar como erro, mas exibido)
- [ ] **0.3.2** Função `fig_warning_report(source, filename, line, col, msg)` (formato: `⚠ warning: ...`)
- [ ] **0.3.3** Acumular warnings separadamente (não impedem execução se `fig run`, mas são exibidos)
- [ ] **0.3.4** Manter suporte a erro que impede execução (contagem de `ctx->errors`)

### 0.4 Registro de Assinaturas

- [ ] **0.4.1** Criar struct `FnSignature { name, min_argc, max_argc, param_types[], return_type }`
- [ ] **0.4.2** Tabela estática com assinaturas dos 24 builtins (ver Apêndice A)
- [ ] **0.4.3** Tabela estática com assinaturas das 413+ funções dos 15 módulos (ver Apêndice B)
- [ ] **0.4.4** Função `lookup_builtin_sig(name)` e `lookup_module_fn_sig(module, name)`

### 0.5 Contexto Expandido do Checker

Expandir `CheckCtx` para incluir:

- [ ] **0.5.1** `SymTable *symbols` — tabela de símbolos
- [ ] **0.5.2** `int in_async` — se está dentro de async fn
- [ ] **0.5.3** `int warnings` — contagem de warnings
- [ ] **0.5.4** `const char *current_fn` — nome da função atual (ou NULL)
- [ ] **0.5.5** `const char *current_struct` — nome do struct atual (ou NULL)
- [ ] **0.5.6** Manter `in_loop` e `in_function` existentes

---

## Fase 1 — Validações de Variáveis

- [ ] **1.1** Uso de variável não declarada (buscar em todos os escopos; erro se não encontrada)
- [ ] **1.2** Redeclaração de variável no mesmo escopo (`let x = 1; let x = 2;` → erro)
- [ ] **1.3** Assignment a variável não declarada (`x = 5` sem `let x` prévio → erro)
- [ ] **1.4** Variável declarada mas nunca usada (warning)
- [ ] **1.5** Variável lida antes de ser inicializada (`let x; print(x)` → warning)
- [ ] **1.6** Shadowing de variável de escopo externo (warning, não erro)

---

## Fase 2 — Validações de Funções

### 2.1 Declaração

- [ ] **2.1.1** Redeclaração de função no mesmo escopo (`fn foo() {} fn foo() {}` → erro)
- [ ] **2.1.2** Parâmetros duplicados (`fn f(a, a) {}` → erro)
- [ ] **2.1.3** Parâmetro obrigatório após parâmetro opcional (`fn f(a?, b) {}` → erro)
- [ ] **2.1.4** Nome de função conflita com builtin (warning)
- [ ] **2.1.5** Nome de função conflita com struct/enum/módulo (erro)

### 2.2 Chamada

- [ ] **2.2.1** Chamada a função não declarada (verificar escopos + builtins → erro)
- [ ] **2.2.2** Número de argumentos errado para funções do usuário (menos que mínimo ou mais que máximo → erro)
- [ ] **2.2.3** Número de argumentos errado para builtins (ver Apêndice A para limites exatos)
- [ ] **2.2.4** Tipo de argumento errado para builtins (quando tipo é inferido e incompatível)

### 2.3 Return

- [ ] **2.3.1** `return` fora de função (erro)
- [ ] **2.3.2** Código inalcançável após `return` no mesmo bloco (warning)

---

## Fase 3 — Validações de Structs

- [ ] **3.1** Nomes de campos duplicados na declaração (`struct S { x, x }` → erro)
- [ ] **3.2** Nomes de métodos duplicados (`struct S { fn f() {} fn f() {} }` → erro)
- [ ] **3.3** Campo com mesmo nome de método (warning)
- [ ] **3.4** Redeclaração de struct no mesmo escopo (erro)
- [ ] **3.5** Instanciação com número errado de argumentos: mais args que campos sem default (erro)
- [ ] **3.6** Referência `self` fora de método (erro)
- [ ] **3.7** Acesso a campo/método inexistente em struct conhecido (quando tipo é rastreado) (erro)

---

## Fase 4 — Validações de Enums

- [ ] **4.1** Nomes de variantes duplicados (`enum E { A, A }` → erro)
- [ ] **4.2** Redeclaração de enum no mesmo escopo (erro)
- [ ] **4.3** Valor de variante não é literal constante (quando aplicável) (warning)
- [ ] **4.4** Acesso a variante inexistente em enum conhecido (quando tipo é rastreado) (erro)

---

## Fase 5 — Validações de Módulos (`use` + chamadas)

### 5.1 Import

- [ ] **5.1.1** `use` com nome de módulo inválido (não é um dos 15 módulos) (erro)
- [ ] **5.1.2** `use` duplicado para mesmo módulo (warning)
- [ ] **5.1.3** Módulo importado mas nunca usado (warning)

### 5.2 Funções de Módulo

- [ ] **5.2.1** Chamada a função inexistente no módulo (`math.foo()` → erro)
- [ ] **5.2.2** Número de argumentos errado (menos que min ou mais que max do módulo → erro)
- [ ] **5.2.3** Tipo de argumento errado (quando inferido e incompatível com assinatura → erro)
- [ ] **5.2.4** Acesso a propriedade inexistente (`path.foo` onde `foo` não é `sep` nem `delimiter` → erro)

### 5.3 Tabela de Módulos Válidos

Os 15 módulos reconhecidos: `arrays`, `crypto`, `date`, `debug`, `figtest`, `http`, `io`, `math`, `objects`, `path`, `regex`, `runtime`, `strings`, `system`, `term`.

As 3 propriedades estáticas: `path.sep`, `path.delimiter`, `system.args`.

---

## Fase 6 — Validações de Builtins

Para cada um dos 24 builtins, validar argc e (quando possível) tipos:

- [ ] **6.1** `print(...any)` — argc ≥ 1
- [ ] **6.2** `range(int, int?, int?)` — argc 1-3, args devem ser int
- [ ] **6.3** `enumerate(list)` — argc 1, arg deve ser list
- [ ] **6.4** `bool(any)` — argc 1
- [ ] **6.5** `int(any)` — argc 1
- [ ] **6.6** `float(any)` — argc 1
- [ ] **6.7** `string(any)` / `str(any)` — argc 1
- [ ] **6.8** `typeof(any)` — argc 1
- [ ] **6.9** `parse_int(string)` — argc 1, arg deve ser string
- [ ] **6.10** `parse_float(string)` — argc 1, arg deve ser string
- [ ] **6.11** `parse_bool(string)` — argc 1, arg deve ser string
- [ ] **6.12** `parse_string(any)` — argc 1
- [ ] **6.13** `is_null(any)` — argc 1
- [ ] **6.14** `is_int(any)` — argc 1
- [ ] **6.15** `is_float(any)` — argc 1
- [ ] **6.16** `is_string(any)` — argc 1
- [ ] **6.17** `is_bool(any)` — argc 1
- [ ] **6.18** `is_array(any)` — argc 1
- [ ] **6.19** `is_object(any)` — argc 1
- [ ] **6.20** `is_fn(any)` — argc 1
- [ ] **6.21** `is_struct(any)` — argc 1
- [ ] **6.22** `default(any, any)` — argc 2
- [ ] **6.23** `panic(string)` — argc 1
- [ ] **6.24** `assert(any, string?)` — argc 1-2

---

## Fase 7 — Validações de Operadores

### 7.1 Operadores Binários

Quando os tipos de ambos os lados forem conhecidos:

- [ ] **7.1.1** `+` — válido: `int+int`, `float+float`, `int+float`, `float+int`, `string+string`. Inválido: qualquer outra combinação (erro)
- [ ] **7.1.2** `-`, `*`, `/` — válido: `int op int`, `float op float`, `int op float`, `float op int`. Inválido: string, bool, list, etc. (erro)
- [ ] **7.1.3** `%` — válido: `int % int`. Inválido: float, string, etc. (erro)
- [ ] **7.1.4** `**` (potência) — válido: numéricos. Inválido: outros (erro)
- [ ] **7.1.5** `==`, `!=` — sempre válido (qualquer tipo pode ser comparado)
- [ ] **7.1.6** `<`, `>`, `<=`, `>=` — válido: numéricos e strings. Inválido: bool, list, object, etc. (erro)
- [ ] **7.1.7** `&&`, `||` — válido: qualquer tipo (truthy/falsy semântica)
- [ ] **7.1.8** Divisão por zero literal (`x / 0`, `x % 0`) (warning)

### 7.2 Operadores Unários

- [ ] **7.2.1** `-expr` — válido se expr é int/float. Inválido: string, bool, list, etc. (erro)
- [ ] **7.2.2** `!expr` — sempre válido (qualquer tipo tem truthiness)
- [ ] **7.2.3** `+expr` — válido se expr é int/float (erro)

### 7.3 Increment/Decrement

- [ ] **7.3.1** `++` / `--` — target deve ser lvalue (ident, dot_access, index). Já garantido pelo parser mas verificar tipo: deve ser int/float (erro quando tipo é conhecido e incompatível)

### 7.4 Compound Assignment

- [ ] **7.4.1** `+=` — mesmas regras de `+`
- [ ] **7.4.2** `-=`, `*=`, `/=` — mesmas regras de `-`, `*`, `/`
- [ ] **7.4.3** `%=` — mesmas regras de `%`

---

## Fase 8 — Validações de Controle de Fluxo

### 8.1 Já implementados ✅

- [x] **8.1.1** `break` fora de loop
- [x] **8.1.2** `continue` fora de loop

### 8.2 Novos

- [ ] **8.2.1** `return` fora de função (erro)
- [ ] **8.2.2** Código inalcançável após `return` (warning)
- [ ] **8.2.3** Código inalcançável após `break` (warning)
- [ ] **8.2.4** Código inalcançável após `continue` (warning)
- [ ] **8.2.5** Condição constante em `if`: `if (true)` ou `if (false)` (warning)
- [ ] **8.2.6** Condição constante em `while`: `while (false)` — loop nunca executa (warning)
- [ ] **8.2.7** `while (true)` sem `break` dentro do corpo (warning — possível loop infinito)
- [ ] **8.2.8** `for` com condição literal false — nunca executa (warning)

---

## Fase 9 — Validações de Match

### 9.1 Já implementados ✅

- [x] **9.1.1** match sem arms
- [x] **9.1.2** match sem wildcard `_` no último arm
- [x] **9.1.3** wildcard `_` fora da última posição
- [x] **9.1.4** padrões literais duplicados

### 9.2 Novos

- [ ] **9.2.1** Arm com corpo vazio (warning)
- [ ] **9.2.2** Subject com tipo známo mas padrões de tipo incompatível (ex: match em int com padrão string) (warning)
- [ ] **9.2.3** Todos os padrões do mesmo valor (ex: todos arms com valor `1`) (warning — redundante)

---

## Fase 10 — Validações de Async/Await/Spawn/Select

- [ ] **10.1** `await` fora de `async fn` (erro)
- [ ] **10.2** `spawn` de expressão que não é chamada de função (erro se não for call)
- [ ] **10.3** `select` fora de `async fn` (erro)
- [ ] **10.4** `select` com 0 branches (erro)
- [ ] **10.5** `select` com branch sem `await` (erro — cada branch deve ser await)

---

## Fase 11 — Validações de Literais Compostos

### 11.1 Object Literal

- [ ] **11.1.1** Chaves duplicadas em object literal (`{a: 1, a: 2}` → erro)

### 11.2 List Literal

- [ ] **11.2.1** (Sem validações adicionais necessárias — listas são heterogêneas)

---

## Fase 12 — Validações de Index e Dot Access

### 12.1 Index

- [ ] **12.1.1** Index em tipo que não suporta indexação (quando tipo é conhecido: não é list, string, object → erro)
- [ ] **12.1.2** Index com tipo de índice errado: list/string requer int, object requer string (erro)
- [ ] **12.1.3** Index negativo literal fora de range conhecido (warning — quando tamanho de lista é literal)

### 12.2 Dot Access

- [ ] **12.2.1** Dot access em tipo primitivo (int, float, bool, null → erro)
- [ ] **12.2.2** Dot access em módulo com propriedade/função inexistente (erro)
- [ ] **12.2.3** Dot access em struct com campo/método inexistente (quando tipo é rastreado → erro)

---

## Fase 13 — Validações do For-In

- [ ] **13.1** `for x in expr` onde expr tem tipo conhecido não-iterável (não é list, string, object, range → erro)
- [ ] **13.2** `for k, v in expr` — `k,v` só faz sentido para object ou enumerate. Se tipo é list/string, warning (apenas 1 variável necessária)

---

## Fase 14 — Validações de Lvalue (Alvos de Assignment)

- [ ] **14.1** `assign` onde target não é um nome válido (caso já coberto pelo parser, mas double-check)
- [ ] **14.2** `index_assign` onde objeto base tem tipo incompatível (não é list, object, instance → erro)
- [ ] **14.3** `dot_assign` onde objeto base tem tipo primitivo (int, float, bool, null → erro)

---

## Fase 15 — Detecção de Erros de Runtime (Antecipados)

Erros que hoje são runtime mas podem ser detectados estaticamente quando tipos/valores são literais:

- [ ] **15.1** Divisão por zero: `x / 0` ou `x % 0` (warning)
- [ ] **15.2** Conversão impossível: `int("abc")` (quando arg é literal string que não é numérica) (warning)
- [ ] **15.3** `range()` com step = 0: `range(1, 10, 0)` (erro — infinite loop)
- [ ] **15.4** `range()` com step na direção errada: `range(10, 1, 1)` (warning — lista vazia)
- [ ] **15.5** Operação em null literal: `null + 1`, `null.x` (erro)

---

## Fase 16 — Melhoria do Parser/Lexer (Detecção Antecipada)

Erros que o parser/lexer pode detectar diretamente, antes mesmo do checker:

- [ ] **16.1** ~~Error recovery~~ (manter first-error-stops — decisão do projeto)
- [ ] **16.2** Validar escapes em strings no lexer: `\z`, `\q`, etc. são inválidos (warning)
- [ ] **16.3** Números extremamente grandes (overflow de int64/double) (warning)
- [ ] **16.4** Detectar `===` no lexer e emitir erro: `"use '==' instead of '==='"` (erro)
- [ ] **16.5** Detectar `!==` no lexer e emitir erro: `"use '!=' instead of '!=='"` (erro)
- [ ] **16.6** Detectar `:=` no lexer e emitir erro: `"use 'let x = ...' or 'x = ...' instead of ':='"` (erro)
- [ ] **16.7** Detectar `->` em contexto de match e emitir erro: `"use '=>' instead of '->'"` (erro)
- [ ] **16.8** Detectar `&` isolado e emitir erro com sugestão: `"use '&&' for logical AND"` (erro)
- [ ] **16.9** Detectar `|` isolado e emitir erro com sugestão: `"use '||' for logical OR"` (erro)

---

## Fase 17 — Erros Estruturais e Sugestões de Sintaxe

Detecção de erros comuns de quem vem de outras linguagens (C, Python, JS, Go, Rust, etc.). O parser atualmente trata keywords desconhecidas como identificadores, gerando mensagens confusas. Essas checagens devem ocorrer no **parser** (durante o parse de statements) com mensagens claras usando `"did you mean ...?"` ou equivalente.

### 17.1 Keywords de Outras Linguagens → Sugestão FigC

Quando uma dessas palavras aparece em posição de statement (início de linha), o parser deve emitir uma mensagem sugestiva:

- [ ] **17.1.1** `var x = ...` → `"unknown keyword 'var', did you mean 'let'?"`
- [ ] **17.1.2** `const x = ...` → `"unknown keyword 'const', did you mean 'let'?"`
- [ ] **17.1.3** `func nome(...)` → `"unknown keyword 'func', did you mean 'fn'?"`
- [ ] **17.1.4** `function nome(...)` → `"unknown keyword 'function', did you mean 'fn'?"`
- [ ] **17.1.5** `def nome(...)` → `"unknown keyword 'def', did you mean 'fn'?"`
- [ ] **17.1.6** `class Nome` → `"unknown keyword 'class', did you mean 'struct'?"`
- [ ] **17.1.7** `switch (expr)` → `"unknown keyword 'switch', did you mean 'match'?"`
- [ ] **17.1.8** `import modulo` → `"unknown keyword 'import', did you mean 'use'?"`
- [ ] **17.1.9** `require("modulo")` → `"unknown keyword 'require', did you mean 'use'?"`
- [ ] **17.1.10** `foreach x in ...` → `"unknown keyword 'foreach', did you mean 'for'?"`

### 17.2 Construções Erradas com Sintaxe Próxima

- [ ] **17.2.1** `else if` em vez de `elif` → `"use 'elif' instead of 'else if'"` (detectar quando `else` é seguido de `if`)
- [ ] **17.2.2** `for (x in lista)` com parênteses → `"for-in loops don't use parentheses: 'for x in expr { }'"`
- [ ] **17.2.3** `new Struct()` → `"FigC doesn't use 'new' — call struct directly: Struct()"` (detectar `new` seguido de chamada)
- [ ] **17.2.4** `case valor:` dentro de match → `"match uses 'pattern => body', not 'case'"` (detectar `case` como ident em body de match)
- [ ] **17.2.5** `if (cond) then { }` → `"unexpected 'then' — use 'if (cond) { }'"` (detectar `then` após condição de if)

### 17.3 Pontuação Desnecessária ou Errada

- [ ] **17.3.1** `;` no final de statement → `"unnecessary ';' — FigC uses newlines as statement separators"` (warning)
- [ ] **17.3.2** Trailing comma em argumentos de chamada: `f(a, b,)` → `"trailing comma not allowed in arguments"` (erro)
- [ ] **17.3.3** Trailing comma em parâmetros de função: `fn f(a, b,)` → `"trailing comma not allowed in parameters"` (erro)
- [ ] **17.3.4** Trailing comma em list literal: `[1, 2,]` — verificar se é permitido ou não e agir de acordo
- [ ] **17.3.5** Trailing comma em object literal: `{a: 1, b: 2,}` — mesmo do anterior

---

## Resumo de Contagem

| Fase | Categoria | Itens |
|------|-----------|-------|
| 0 | Infraestrutura | 20 |
| 1 | Variáveis | 6 |
| 2 | Funções | 9 |
| 3 | Structs | 7 |
| 4 | Enums | 4 |
| 5 | Módulos | 8 |
| 6 | Builtins | 24 |
| 7 | Operadores | 14 |
| 8 | Controle de Fluxo | 8 (+ 2 existentes) |
| 9 | Match | 3 (+ 4 existentes) |
| 10 | Async/Await | 5 |
| 11 | Literais Compostos | 1 |
| 12 | Index/Dot | 6 |
| 13 | For-In | 2 |
| 14 | Lvalue | 3 |
| 15 | Detecção Antecipada de Runtime | 5 |
| 16 | Parser/Lexer | 9 |
| 17 | Erros Estruturais/Sugestões | 20 |
| **Total** | | **151 itens** (145 novos + 6 existentes) |

---

## Apêndice A — Assinaturas dos 24 Builtins

| Builtin | min argc | max argc | Tipos esperados | Retorno |
|---------|----------|----------|----------------|---------|
| `print` | 1 | ∞ | any... | null |
| `range` | 1 | 3 | int, int?, int? | list |
| `enumerate` | 1 | 1 | list | list |
| `bool` | 1 | 1 | any | bool |
| `int` | 1 | 1 | any | int |
| `float` | 1 | 1 | any | float |
| `string` | 1 | 1 | any | string |
| `str` | 1 | 1 | any | string |
| `typeof` | 1 | 1 | any | string |
| `parse_int` | 1 | 1 | string | int |
| `parse_float` | 1 | 1 | string | float |
| `parse_bool` | 1 | 1 | string | bool |
| `parse_string` | 1 | 1 | any | string |
| `is_null` | 1 | 1 | any | bool |
| `is_int` | 1 | 1 | any | bool |
| `is_float` | 1 | 1 | any | bool |
| `is_string` | 1 | 1 | any | bool |
| `is_bool` | 1 | 1 | any | bool |
| `is_array` | 1 | 1 | any | bool |
| `is_object` | 1 | 1 | any | bool |
| `is_fn` | 1 | 1 | any | bool |
| `is_struct` | 1 | 1 | any | bool |
| `default` | 2 | 2 | any, any | any |
| `panic` | 1 | 1 | string | never |
| `assert` | 1 | 2 | any, string? | null |

---

## Apêndice B — Assinaturas das Funções dos Módulos

### B.1 — arrays (39 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `arrays.len(list)` | 1 | 1 | list | int |
| `arrays.push(list, any)` | 2 | 2 | list, any | list |
| `arrays.pop(list)` | 1 | 1 | list | any |
| `arrays.shift(list)` | 1 | 1 | list | any |
| `arrays.unshift(list, any)` | 2 | 2 | list, any | list |
| `arrays.insert(list, int, any)` | 3 | 3 | list, int, any | list |
| `arrays.removeAt(list, int)` | 2 | 2 | list, int | list |
| `arrays.indexOf(list, any)` | 2 | 2 | list, any | int |
| `arrays.lastIndexOf(list, any)` | 2 | 2 | list, any | int |
| `arrays.contains(list, any)` | 2 | 2 | list, any | bool |
| `arrays.find(list, fn)` | 2 | 2 | list, fn | any |
| `arrays.findIndex(list, fn)` | 2 | 2 | list, fn | int |
| `arrays.count(list, fn)` | 2 | 2 | list, fn | int |
| `arrays.slice(list, int, int?)` | 2 | 3 | list, int, int? | list |
| `arrays.splice(list, int, int, ...any)` | 3 | ∞ | list, int, int, any... | list |
| `arrays.concat(list, list)` | 2 | 2 | list, list | list |
| `arrays.join(list, string?)` | 1 | 2 | list, string? | string |
| `arrays.reverse(list)` | 1 | 1 | list | list |
| `arrays.sort(list, fn?)` | 1 | 2 | list, fn? | list |
| `arrays.map(list, fn)` | 2 | 2 | list, fn | list |
| `arrays.filter(list, fn)` | 2 | 2 | list, fn | list |
| `arrays.reduce(list, fn, any?)` | 2 | 3 | list, fn, any? | any |
| `arrays.forEach(list, fn)` | 2 | 2 | list, fn | null |
| `arrays.every(list, fn)` | 2 | 2 | list, fn | bool |
| `arrays.some(list, fn)` | 2 | 2 | list, fn | bool |
| `arrays.flat(list, int?)` | 1 | 2 | list, int? | list |
| `arrays.flatMap(list, fn)` | 2 | 2 | list, fn | list |
| `arrays.unique(list)` | 1 | 1 | list | list |
| `arrays.fill(list, any, int?, int?)` | 2 | 4 | list, any, int?, int? | list |
| `arrays.zip(list, list)` | 2 | 2 | list, list | list |
| `arrays.unzip(list)` | 1 | 1 | list | list |
| `arrays.chunk(list, int)` | 2 | 2 | list, int | list |
| `arrays.window(list, int)` | 2 | 2 | list, int | list |
| `arrays.isEmpty(list)` | 1 | 1 | list | bool |
| `arrays.first(list)` | 1 | 1 | list | any |
| `arrays.last(list)` | 1 | 1 | list | any |
| `arrays.sample(list)` | 1 | 1 | list | any |
| `arrays.shuffle(list)` | 1 | 1 | list | list |
| `arrays.range(int, int, int?)` | 2 | 3 | int, int, int? | list |

### B.2 — strings (24 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `strings.len(string)` | 1 | 1 | string | int |
| `strings.upper(string)` | 1 | 1 | string | string |
| `strings.lower(string)` | 1 | 1 | string | string |
| `strings.trim(string)` | 1 | 1 | string | string |
| `strings.trimStart(string)` | 1 | 1 | string | string |
| `strings.trimEnd(string)` | 1 | 1 | string | string |
| `strings.startsWith(string, string)` | 2 | 2 | string, string | bool |
| `strings.endsWith(string, string)` | 2 | 2 | string, string | bool |
| `strings.contains(string, string)` | 2 | 2 | string, string | bool |
| `strings.indexOf(string, string)` | 2 | 2 | string, string | int |
| `strings.lastIndexOf(string, string)` | 2 | 2 | string, string | int |
| `strings.replace(string, string, string)` | 3 | 3 | string, string, string | string |
| `strings.replaceAll(string, string, string)` | 3 | 3 | string, string, string | string |
| `strings.split(string, string)` | 2 | 2 | string, string | list |
| `strings.join(list, string)` | 2 | 2 | list, string | string |
| `strings.repeat(string, int)` | 2 | 2 | string, int | string |
| `strings.sub(string, int, int?)` | 2 | 3 | string, int, int? | string |
| `strings.charAt(string, int)` | 2 | 2 | string, int | string |
| `strings.charCode(string)` | 1 | 1 | string | int |
| `strings.fromCharCode(int)` | 1 | 1 | int | string |
| `strings.reverse(string)` | 1 | 1 | string | string |
| `strings.pad(string, int, string?)` | 2 | 3 | string, int, string? | string |
| `strings.padEnd(string, int, string?)` | 2 | 3 | string, int, string? | string |
| `strings.format(string, ...any)` | 1 | ∞ | string, any... | string |

### B.3 — math (76 funções + 9 constantes)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `math.abs(num)` | 1 | 1 | int\|float | int\|float |
| `math.ceil(num)` | 1 | 1 | int\|float | int |
| `math.floor(num)` | 1 | 1 | int\|float | int |
| `math.round(num)` | 1 | 1 | int\|float | int |
| `math.trunc(num)` | 1 | 1 | int\|float | int |
| `math.sqrt(num)` | 1 | 1 | int\|float | float |
| `math.cbrt(num)` | 1 | 1 | int\|float | float |
| `math.pow(num, num)` | 2 | 2 | num, num | float |
| `math.exp(num)` | 1 | 1 | num | float |
| `math.log(num)` | 1 | 1 | num | float |
| `math.log2(num)` | 1 | 1 | num | float |
| `math.log10(num)` | 1 | 1 | num | float |
| `math.sin(num)` | 1 | 1 | num | float |
| `math.cos(num)` | 1 | 1 | num | float |
| `math.tan(num)` | 1 | 1 | num | float |
| `math.asin(num)` | 1 | 1 | num | float |
| `math.acos(num)` | 1 | 1 | num | float |
| `math.atan(num)` | 1 | 1 | num | float |
| `math.atan2(num, num)` | 2 | 2 | num, num | float |
| `math.sinh(num)` | 1 | 1 | num | float |
| `math.cosh(num)` | 1 | 1 | num | float |
| `math.tanh(num)` | 1 | 1 | num | float |
| `math.asinh(num)` | 1 | 1 | num | float |
| `math.acosh(num)` | 1 | 1 | num | float |
| `math.atanh(num)` | 1 | 1 | num | float |
| `math.hypot(num, num)` | 2 | 2 | num, num | float |
| `math.max(num, num)` | 2 | 2 | num, num | num |
| `math.min(num, num)` | 2 | 2 | num, num | num |
| `math.clamp(num, num, num)` | 3 | 3 | num, num, num | num |
| `math.lerp(num, num, num)` | 3 | 3 | num, num, num | float |
| `math.map(num, num, num, num, num)` | 5 | 5 | num×5 | float |
| `math.sign(num)` | 1 | 1 | num | int |
| `math.fmod(num, num)` | 2 | 2 | num, num | float |
| `math.remainder(num, num)` | 2 | 2 | num, num | float |
| `math.gcd(int, int)` | 2 | 2 | int, int | int |
| `math.lcm(int, int)` | 2 | 2 | int, int | int |
| `math.isPrime(int)` | 1 | 1 | int | bool |
| `math.factorial(int)` | 1 | 1 | int | int |
| `math.fib(int)` | 1 | 1 | int | int |
| `math.nCr(int, int)` | 2 | 2 | int, int | int |
| `math.nPr(int, int)` | 2 | 2 | int, int | int |
| `math.sum(list)` | 1 | 1 | list | num |
| `math.product(list)` | 1 | 1 | list | num |
| `math.mean(list)` | 1 | 1 | list | float |
| `math.median(list)` | 1 | 1 | list | float |
| `math.mode(list)` | 1 | 1 | list | num |
| `math.variance(list)` | 1 | 1 | list | float |
| `math.stddev(list)` | 1 | 1 | list | float |
| `math.percentile(list, num)` | 2 | 2 | list, num | float |
| `math.random()` | 0 | 0 | — | float |
| `math.randomInt(int, int)` | 2 | 2 | int, int | int |
| `math.randomFloat(num, num)` | 2 | 2 | num, num | float |
| `math.seed(int)` | 1 | 1 | int | null |
| `math.noise(num, num?)` | 1 | 2 | num, num? | float |
| `math.isNaN(num)` | 1 | 1 | num | bool |
| `math.isInf(num)` | 1 | 1 | num | bool |
| `math.isFinite(num)` | 1 | 1 | num | bool |
| `math.isEven(int)` | 1 | 1 | int | bool |
| `math.isOdd(int)` | 1 | 1 | int | bool |
| `math.isZero(num)` | 1 | 1 | num | bool |
| `math.isPositive(num)` | 1 | 1 | num | bool |
| `math.isNegative(num)` | 1 | 1 | num | bool |
| `math.toRadians(num)` | 1 | 1 | num | float |
| `math.toDegrees(num)` | 1 | 1 | num | float |
| `math.toPrecision(num, int)` | 2 | 2 | num, int | float |
| `math.toFixed(num, int)` | 2 | 2 | num, int | string |
| `math.toBin(int)` | 1 | 1 | int | string |
| `math.toOct(int)` | 1 | 1 | int | string |
| `math.toHex(int)` | 1 | 1 | int | string |
| `math.fromBin(string)` | 1 | 1 | string | int |
| `math.fromOct(string)` | 1 | 1 | string | int |
| `math.fromHex(string)` | 1 | 1 | string | int |
| `math.bitAnd(int, int)` | 2 | 2 | int, int | int |
| `math.bitOr(int, int)` | 2 | 2 | int, int | int |
| `math.bitXor(int, int)` | 2 | 2 | int, int | int |
| `math.bitNot(int)` | 1 | 1 | int | int |
| `math.bitShiftLeft(int, int)` | 2 | 2 | int, int | int |
| `math.bitShiftRight(int, int)` | 2 | 2 | int, int | int |

**Constantes**: `math.PI`, `math.E`, `math.TAU`, `math.PHI`, `math.SQRT2`, `math.LN2`, `math.LN10`, `math.INF`, `math.NAN`

### B.4 — crypto (16 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `crypto.md5(string)` | 1 | 1 | string | string |
| `crypto.sha1(string)` | 1 | 1 | string | string |
| `crypto.sha256(string)` | 1 | 1 | string | string |
| `crypto.sha512(string)` | 1 | 1 | string | string |
| `crypto.hmac(string, string, string)` | 3 | 3 | string, string, string | string |
| `crypto.base64Encode(string)` | 1 | 1 | string | string |
| `crypto.base64Decode(string)` | 1 | 1 | string | string |
| `crypto.hexEncode(string)` | 1 | 1 | string | string |
| `crypto.hexDecode(string)` | 1 | 1 | string | string |
| `crypto.randomBytes(int)` | 1 | 1 | int | string |
| `crypto.randomInt(int, int)` | 2 | 2 | int, int | int |
| `crypto.uuid()` | 0 | 0 | — | string |
| `crypto.constantTimeEqual(string, string)` | 2 | 2 | string, string | bool |
| `crypto.pbkdf2(string, string, int, int, string?)` | 4 | 5 | string, string, int, int, string? | string |
| `crypto.crc32(string)` | 1 | 1 | string | int |

**Nota**: O agente listou 16 mas `crypto.crc32` é a 15ª, totalizando 15 funções (uuid é a 12ª). Conferir implementação. Seguir o que estiver registrado em `fmodlib_crypto.c`.

### B.5 — date (25 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `date.now()` | 0 | 0 | — | int |
| `date.nowMs()` | 0 | 0 | — | int |
| `date.today()` | 0 | 0 | — | string |
| `date.clock()` | 0 | 0 | — | string |
| `date.year(int?)` | 0 | 1 | int? | int |
| `date.month(int?)` | 0 | 1 | int? | int |
| `date.day(int?)` | 0 | 1 | int? | int |
| `date.hour(int?)` | 0 | 1 | int? | int |
| `date.minute(int?)` | 0 | 1 | int? | int |
| `date.second(int?)` | 0 | 1 | int? | int |
| `date.weekday(int?)` | 0 | 1 | int? | int |
| `date.yearday(int?)` | 0 | 1 | int? | int |
| `date.make(int, int, int, int?, int?, int?)` | 3 | 6 | int... | int |
| `date.format(int, string)` | 2 | 2 | int, string | string |
| `date.parse(string, string)` | 2 | 2 | string, string | int |
| `date.addSeconds(int, int)` | 2 | 2 | int, int | int |
| `date.addMinutes(int, int)` | 2 | 2 | int, int | int |
| `date.addHours(int, int)` | 2 | 2 | int, int | int |
| `date.addDays(int, int)` | 2 | 2 | int, int | int |
| `date.diff(int, int)` | 2 | 2 | int, int | int |
| `date.diffDays(int, int)` | 2 | 2 | int, int | int |
| `date.isLeapYear(int)` | 1 | 1 | int | bool |
| `date.daysInMonth(int, int)` | 2 | 2 | int, int | int |
| `date.toUTC(int)` | 1 | 1 | int | int |
| `date.toLocal(int)` | 1 | 1 | int | int |

### B.6 — debug (21 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `debug.inspect(any)` | 1 | 1 | any | string |
| `debug.dump(...any)` | 1 | ∞ | any... | null |
| `debug.keys(object\|instance)` | 1 | 1 | object\|instance | list |
| `debug.values(object\|instance)` | 1 | 1 | object\|instance | list |
| `debug.size(any)` | 1 | 1 | any | int |
| `debug.timerStart(string?)` | 0 | 1 | string? | string |
| `debug.timerStop(string?)` | 0 | 1 | string? | float |
| `debug.elapsed(string?)` | 0 | 1 | string? | float |
| `debug.sleep(int)` | 1 | 1 | int | null |
| `debug.log(string, ...)` | 1 | ∞ | string, any... | null |
| `debug.info(...)` | 1 | ∞ | any... | null |
| `debug.warn(...)` | 1 | ∞ | any... | null |
| `debug.error(...)` | 1 | ∞ | any... | null |
| `debug.trace(...)` | 1 | ∞ | any... | null |
| `debug.setLevel(string)` | 1 | 1 | string | null |
| `debug.snapshot(string, any)` | 2 | 2 | string, any | null |
| `debug.snapshots()` | 0 | 0 | — | list |
| `debug.clearSnapshots()` | 0 | 0 | — | null |
| `debug.count(string?)` | 0 | 1 | string? | int |
| `debug.countGet(string?)` | 0 | 1 | string? | int |
| `debug.countReset(string?)` | 0 | 1 | string? | null |

### B.7 — http (17 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `http.get(string, object?)` | 1 | 2 | string, object? | object |
| `http.post(string, string, object?)` | 2 | 3 | string, string, object? | object |
| `http.put(string, string, object?)` | 2 | 3 | string, string, object? | object |
| `http.patch(string, string, object?)` | 2 | 3 | string, string, object? | object |
| `http.delete(string, object?)` | 1 | 2 | string, object? | object |
| `http.head(string, object?)` | 1 | 2 | string, object? | object |
| `http.setTimeout(int)` | 1 | 1 | int | null |
| `http.setBaseURL(string)` | 1 | 1 | string | null |
| `http.setHeader(string, string)` | 2 | 2 | string, string | null |
| `http.clearHeaders()` | 0 | 0 | — | null |
| `http.urlEncode(string)` | 1 | 1 | string | string |
| `http.urlDecode(string)` | 1 | 1 | string | string |
| `http.buildURL(string, object)` | 2 | 2 | string, object | string |
| `http.parseURL(string)` | 1 | 1 | string | object |
| `http.parseQuery(string)` | 1 | 1 | string | object |
| `http.jsonEncode(any)` | 1 | 1 | any | string |
| `http.jsonDecode(string)` | 1 | 1 | string | any |

### B.8 — io (27 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `io.readFile(string)` | 1 | 1 | string | string\|null |
| `io.readLines(string)` | 1 | 1 | string | list\|null |
| `io.readBytes(string)` | 1 | 1 | string | list\|null |
| `io.writeFile(string, string)` | 2 | 2 | string, string | bool |
| `io.appendFile(string, string)` | 2 | 2 | string, string | bool |
| `io.writeLines(string, list)` | 2 | 2 | string, list | bool |
| `io.writeBytes(string, list)` | 2 | 2 | string, list | bool |
| `io.exists(string)` | 1 | 1 | string | bool |
| `io.isFile(string)` | 1 | 1 | string | bool |
| `io.isDir(string)` | 1 | 1 | string | bool |
| `io.fileSize(string)` | 1 | 1 | string | int |
| `io.stat(string)` | 1 | 1 | string | object\|null |
| `io.rename(string, string)` | 2 | 2 | string, string | bool |
| `io.copy(string, string)` | 2 | 2 | string, string | bool |
| `io.remove(string)` | 1 | 1 | string | bool |
| `io.mkdir(string)` | 1 | 1 | string | bool |
| `io.rmdir(string)` | 1 | 1 | string | bool |
| `io.listDir(string)` | 1 | 1 | string | list\|null |
| `io.glob(string)` | 1 | 1 | string | list |
| `io.absPath(string)` | 1 | 1 | string | string |
| `io.baseName(string)` | 1 | 1 | string | string |
| `io.dirName(string)` | 1 | 1 | string | string |
| `io.extension(string)` | 1 | 1 | string | string |
| `io.join(...string)` | 1 | ∞ | string... | string |
| `io.input(string?)` | 0 | 1 | string? | string |
| `io.tempDir()` | 0 | 0 | — | string |
| `io.tempFile(string?)` | 0 | 1 | string? | string |

### B.9 — objects (37 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `objects.keys(object)` | 1 | 1 | object | list |
| `objects.values(object)` | 1 | 1 | object | list |
| `objects.entries(object)` | 1 | 1 | object | list |
| `objects.len(object)` | 1 | 1 | object | int |
| `objects.has(object, string)` | 2 | 2 | object, string | bool |
| `objects.get(object, string, any?)` | 2 | 3 | object, string, any? | any |
| `objects.isEmpty(object)` | 1 | 1 | object | bool |
| `objects.set(object, string, any)` | 3 | 3 | object, string, any | object |
| `objects.remove(object, string)` | 2 | 2 | object, string | object |
| `objects.clear(object)` | 1 | 1 | object | object |
| `objects.merge(object, object)` | 2 | 2 | object, object | object |
| `objects.pick(object, list)` | 2 | 2 | object, list | object |
| `objects.omit(object, list)` | 2 | 2 | object, list | object |
| `objects.map(object, fn)` | 2 | 2 | object, fn | object |
| `objects.filter(object, fn)` | 2 | 2 | object, fn | object |
| `objects.forEach(object, fn)` | 2 | 2 | object, fn | null |
| `objects.reduce(object, fn, any)` | 3 | 3 | object, fn, any | any |
| `objects.mapKeys(object, fn)` | 2 | 2 | object, fn | object |
| `objects.fromEntries(list)` | 1 | 1 | list | object |
| `objects.toList(object)` | 1 | 1 | object | list |
| `objects.toString(object)` | 1 | 1 | object | string |
| `objects.equals(object, object)` | 2 | 2 | object, object | bool |
| `objects.contains(object, any)` | 2 | 2 | object, any | bool |
| `objects.isObject(any)` | 1 | 1 | any | bool |
| `objects.copy(object)` | 1 | 1 | object | object |
| `objects.deepCopy(object)` | 1 | 1 | object | object |
| `objects.find(object, fn)` | 2 | 2 | object, fn | list\|null |
| `objects.every(object, fn)` | 2 | 2 | object, fn | bool |
| `objects.some(object, fn)` | 2 | 2 | object, fn | bool |
| `objects.count(object, fn)` | 2 | 2 | object, fn | int |
| `objects.freeze(object)` | 1 | 1 | object | object |
| `objects.assign(object, ...object)` | 1 | ∞ | object... | object |
| `objects.defaults(object, object)` | 2 | 2 | object, object | object |
| `objects.invert(object)` | 1 | 1 | object | object |
| `objects.groupBy(list, fn)` | 2 | 2 | list, fn | object |
| `objects.zip(list, list)` | 2 | 2 | list, list | object |

### B.10 — path (25 funções + 2 propriedades)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `path.basename(string)` | 1 | 1 | string | string |
| `path.dirname(string)` | 1 | 1 | string | string |
| `path.extname(string)` | 1 | 1 | string | string |
| `path.stem(string)` | 1 | 1 | string | string |
| `path.parse(string)` | 1 | 1 | string | object |
| `path.format(object)` | 1 | 1 | object | string |
| `path.segments(string)` | 1 | 1 | string | list |
| `path.join(...string)` | 1 | ∞ | string... | string |
| `path.normalize(string)` | 1 | 1 | string | string |
| `path.resolve(...string)` | 1 | ∞ | string... | string |
| `path.relative(string, string)` | 2 | 2 | string, string | string |
| `path.isAbsolute(string)` | 1 | 1 | string | bool |
| `path.isRelative(string)` | 1 | 1 | string | bool |
| `path.hasExt(string, string?)` | 1 | 2 | string, string? | bool |
| `path.changeExt(string, string)` | 2 | 2 | string, string | string |
| `path.removeExt(string)` | 1 | 1 | string | string |
| `path.expand(string)` | 1 | 1 | string | string |
| `path.addSep(string)` | 1 | 1 | string | string |
| `path.removeSep(string)` | 1 | 1 | string | string |
| `path.cwd()` | 0 | 0 | — | string |
| `path.home()` | 0 | 0 | — | string |
| `path.commonPrefix(...string)` | 1 | ∞ | string... | string |
| `path.glob(string, string)` | 2 | 2 | string, string | bool |
| `path.tempDir()` | 0 | 0 | — | string |

**Propriedades**: `path.sep` (string), `path.delimiter` (string)

### B.11 — regex (11 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `regex.test(string, string)` | 2 | 2 | string, string | bool |
| `regex.find(string, string)` | 2 | 2 | string, string | string\|null |
| `regex.findAll(string, string)` | 2 | 2 | string, string | list |
| `regex.findIndex(string, string)` | 2 | 2 | string, string | int |
| `regex.findGroups(string, string)` | 2 | 2 | string, string | list\|null |
| `regex.replace(string, string, string)` | 3 | 3 | string, string, string | string |
| `regex.replaceAll(string, string, string)` | 3 | 3 | string, string, string | string |
| `regex.split(string, string)` | 2 | 2 | string, string | list |
| `regex.isMatch(string, string)` | 2 | 2 | string, string | bool |
| `regex.count(string, string)` | 2 | 2 | string, string | int |
| `regex.escape(string)` | 1 | 1 | string | string |

### B.12 — runtime (12 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `runtime.type(any)` | 1 | 1 | any | string |
| `runtime.version()` | 0 | 0 | — | string |
| `runtime.platform()` | 0 | 0 | — | string |
| `runtime.arch()` | 0 | 0 | — | string |
| `runtime.exit(int?)` | 0 | 1 | int? | never |
| `runtime.env(string)` | 1 | 1 | string | string\|null |
| `runtime.setEnv(string, string)` | 2 | 2 | string, string | null |
| `runtime.pid()` | 0 | 0 | — | int |
| `runtime.cwd()` | 0 | 0 | — | string |
| `runtime.hostname()` | 0 | 0 | — | string |
| `runtime.clock()` | 0 | 0 | — | float |
| `runtime.sleep(int)` | 1 | 1 | int | null |

### B.13 — system (16 funções + 1 propriedade)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `system.exec(string)` | 1 | 1 | string | string |
| `system.execAll(string)` | 1 | 1 | string | object |
| `system.which(string)` | 1 | 1 | string | string\|null |
| `system.user()` | 0 | 0 | — | string |
| `system.uid()` | 0 | 0 | — | int |
| `system.gid()` | 0 | 0 | — | int |
| `system.shell()` | 0 | 0 | — | string\|null |
| `system.isRoot()` | 0 | 0 | — | bool |
| `system.cpuCount()` | 0 | 0 | — | int |
| `system.totalMem()` | 0 | 0 | — | float |
| `system.freeMem()` | 0 | 0 | — | float |
| `system.uptime()` | 0 | 0 | — | int |
| `system.loadAvg()` | 0 | 0 | — | list |
| `system.locale()` | 0 | 0 | — | string |
| `system.kill(int, int)` | 2 | 2 | int, int | bool |
| `system.open(string)` | 1 | 1 | string | bool |

**Propriedade**: `system.args` (list)

### B.14 — term (71 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `term.startRaw()` | 0 | 0 | — | null |
| `term.stopRaw()` | 0 | 0 | — | null |
| `term.isRaw()` | 0 | 0 | — | bool |
| `term.write(string)` | 1 | 1 | string | null |
| `term.writeln(string)` | 1 | 1 | string | null |
| `term.writeAt(int, int, string)` | 3 | 3 | int, int, string | null |
| `term.flush()` | 0 | 0 | — | null |
| `term.refresh()` | 0 | 0 | — | null |
| `term.fg(string)` | 1 | 1 | string | null |
| `term.bg(string)` | 1 | 1 | string | null |
| `term.bold()` | 0 | 0 | — | null |
| `term.underline()` | 0 | 0 | — | null |
| `term.invert()` | 0 | 0 | — | null |
| `term.resetStyle()` | 0 | 0 | — | null |
| `term.style(string, ...string)` | 2 | ∞ | string, string... | string |
| `term.rgb(string, int, int, int)` | 4 | 4 | string, int, int, int | string |
| `term.bgRgb(string, int, int, int)` | 4 | 4 | string, int, int, int | string |
| `term.color256(string, int)` | 2 | 2 | string, int | string |
| `term.bgColor256(string, int)` | 2 | 2 | string, int | string |
| `term.strip(string)` | 1 | 1 | string | string |
| `term.move(int, int)` | 2 | 2 | int, int | null |
| `term.moveUp(int?)` | 0 | 1 | int? | null |
| `term.moveDown(int?)` | 0 | 1 | int? | null |
| `term.moveLeft(int?)` | 0 | 1 | int? | null |
| `term.moveRight(int?)` | 0 | 1 | int? | null |
| `term.moveToCol(int)` | 1 | 1 | int | null |
| `term.saveCursor()` | 0 | 0 | — | null |
| `term.restoreCursor()` | 0 | 0 | — | null |
| `term.cursorPos()` | 0 | 0 | — | object |
| `term.hideCursor()` | 0 | 0 | — | null |
| `term.showCursor()` | 0 | 0 | — | null |
| `term.clear()` | 0 | 0 | — | null |
| `term.clearLine()` | 0 | 0 | — | null |
| `term.clearDown()` | 0 | 0 | — | null |
| `term.clearUp()` | 0 | 0 | — | null |
| `term.clearLineRight()` | 0 | 0 | — | null |
| `term.clearLineLeft()` | 0 | 0 | — | null |
| `term.scrollUp(int?)` | 0 | 1 | int? | null |
| `term.scrollDown(int?)` | 0 | 1 | int? | null |
| `term.enterAltScreen()` | 0 | 0 | — | null |
| `term.exitAltScreen()` | 0 | 0 | — | null |
| `term.size()` | 0 | 0 | — | object |
| `term.rows()` | 0 | 0 | — | int |
| `term.cols()` | 0 | 0 | — | int |
| `term.fillRow(int, string)` | 2 | 2 | int, string | null |
| `term.fillCol(int, string, int, int)` | 4 | 4 | int, string, int, int | null |
| `term.fillRect(int, int, int, int, string)` | 5 | 5 | int, int, int, int, string | null |
| `term.box(int, int, int, int)` | 4 | 4 | int, int, int, int | null |
| `term.createBuffer(int, int)` | 2 | 2 | int, int | object |
| `term.drawBuffer(object, int, int)` | 3 | 3 | object, int, int | null |
| `term.readKey()` | 0 | 0 | — | string |
| `term.readKeyBlocking()` | 0 | 0 | — | string |
| `term.pollKey()` | 0 | 0 | — | string\|null |
| `term.keyPressed()` | 0 | 0 | — | bool |
| `term.insertLines(int?)` | 0 | 1 | int? | null |
| `term.deleteLines(int?)` | 0 | 1 | int? | null |
| `term.insertChars(int?)` | 0 | 1 | int? | null |
| `term.deleteChars(int?)` | 0 | 1 | int? | null |
| `term.mouseEnable()` | 0 | 0 | — | null |
| `term.mouseDisable()` | 0 | 0 | — | null |
| `term.onKey(fn)` | 1 | 1 | fn | null |
| `term.onResize(fn)` | 1 | 1 | fn | null |
| `term.sleep(int\|float)` | 1 | 1 | int\|float | null |
| `term.now()` | 0 | 0 | — | float |
| `term.frameLimit(int\|float)` | 1 | 1 | int\|float | null |
| `term.setTitle(string)` | 1 | 1 | string | null |
| `term.bell()` | 0 | 0 | — | null |
| `term.isatty()` | 0 | 0 | — | bool |
| `term.supportsColor()` | 0 | 0 | — | bool |
| `term.supportsTrueColor()` | 0 | 0 | — | bool |
| `term.envTerm()` | 0 | 0 | — | string |

### B.15 — figtest (23 funções)

| Função | min | max | Tipos | Retorno |
|--------|-----|-----|-------|---------|
| `figtest.test(string, fn)` | 2 | 2 | string, fn | null |
| `figtest.describe(string, fn)` | 2 | 2 | string, fn | null |
| `figtest.skip(string, fn)` | 2 | 2 | string, fn | null |
| `figtest.only(string, fn)` | 2 | 2 | string, fn | null |
| `figtest.assert(any, string?)` | 1 | 2 | any, string? | null |
| `figtest.assertEq(any, any, string?)` | 2 | 3 | any, any, string? | null |
| `figtest.assertNeq(any, any, string?)` | 2 | 3 | any, any, string? | null |
| `figtest.assertError(fn, string?)` | 1 | 2 | fn, string? | null |
| `figtest.assertNoError(fn, string?)` | 1 | 2 | fn, string? | null |
| `figtest.assertNear(num, num, num, string?)` | 3 | 4 | num, num, num, string? | null |
| `figtest.assertContains(list\|string, any, string?)` | 2 | 3 | list\|string, any, string? | null |
| `figtest.assertType(any, string, string?)` | 2 | 3 | any, string, string? | null |
| `figtest.assertLength(list\|string\|object, int, string?)` | 2 | 3 | list\|string\|object, int, string? | null |
| `figtest.beforeEach(fn)` | 1 | 1 | fn | null |
| `figtest.afterEach(fn)` | 1 | 1 | fn | null |
| `figtest.beforeAll(fn)` | 1 | 1 | fn | null |
| `figtest.afterAll(fn)` | 1 | 1 | fn | null |
| `figtest.summary()` | 0 | 0 | — | null |
| `figtest.reset()` | 0 | 0 | — | null |
| `figtest.count()` | 0 | 0 | — | int |
| `figtest.passed()` | 0 | 0 | — | int |
| `figtest.failed()` | 0 | 0 | — | int |
| `figtest.skipped()` | 0 | 0 | — | int |

---

## Apêndice C — Classificação dos 54 Erros de Runtime

### C.1 — Detectáveis Estaticamente (com tabela de símbolos)

| # | Erro | Localização em fvm.c |
|---|------|---------------------|
| 1 | Variável não declarada | `eval_ident` |
| 2 | Função não declarada | `eval_call` |
| 3 | Módulo não importado | `eval_dot_access` / `eval_method_call` |
| 4 | Função de módulo inexistente | `eval_method_call` |
| 5 | `break` fora de loop | `eval_break` |
| 6 | `continue` fora de loop | `eval_continue` |
| 7 | `return` fora de função | `eval_return` |
| 8 | Número de args errado (funções do usuário) | `call_function` |
| 9 | Número de args errado (builtins) | `expect_argc` / `expect_argc_range` |
| 10 | Número de args errado (módulos) | cada `fmodlib_*.c` |
| 11 | `await` fora de async | `eval_await` |

### C.2 — Detectáveis com Inferência de Tipos

| # | Erro | Localização em fvm.c |
|---|------|---------------------|
| 12 | Operador binário em tipo incompatível | `eval_binary` |
| 13 | Operador unário em tipo incompatível | `eval_unary` |
| 14 | Index em tipo não-indexável | `eval_index` |
| 15 | Dot em tipo primitivo | `eval_dot_access` |
| 16 | Chamada a não-função | `eval_call` |
| 17 | For-in em tipo não-iterável | `eval_for_in` |
| 18 | Increment/decrement em não-numérico | `eval_incdec` |
| 19 | Compound assignment em tipo incompatível | `eval_assign` |
| 20 | Tipo de arg errado em builtins | `fbaselib.c` |
| 21 | Tipo de arg errado em módulos | `fmodlib_*.c` |

### C.3 — Detectáveis Apenas em Runtime

| # | Erro | Razão |
|---|------|-------|
| 22 | Index out of bounds | Valor do índice é dinâmico |
| 23 | Divisão por zero (valor dinâmico) | Divisor é resultado de computação |
| 24 | Stack overflow | Depende de profundidade de recursão |
| 25 | Campo inexistente em struct (dinâmico) | Nome do campo pode ser variável |
| 26 | Conversão inválida (`int("abc")` com arg dinâmico) | Valor é resultado de computação |
| 27 | Key inexistente em object | Chave é dinâmica |
| 28 | File not found, network errors, etc. | Estado externo |
| 29 | Async: await em future já resolvido | Estado do runtime |
| 30 | Regex inválido | Padrão pode ser dinâmico |

---

## Apêndice D — Nós AST e como o Checker os Trata

| Nó | Ação do Checker |
|----|-----------------|
| `NODE_PROGRAM` | Iterar stmts, escopo global |
| `NODE_LET` | Declarar variável + inferir tipo do init |
| `NODE_ASSIGN` | Verificar variável existe + verificar tipo compatível |
| `NODE_INCDEC` | Verificar target é lvalue + tipo numérico |
| `NODE_CALL` | Verificar função existe + argc + tipos |
| `NODE_BINARY` | Verificar tipos compatíveis com operador |
| `NODE_UNARY` | Verificar tipo compatível com operador |
| `NODE_INT_LIT` | Tipo: int |
| `NODE_FLOAT_LIT` | Tipo: float |
| `NODE_STRING_LIT` | Tipo: string |
| `NODE_BOOL_LIT` | Tipo: bool |
| `NODE_NULL_LIT` | Tipo: null |
| `NODE_LIST_LIT` | Tipo: list + verificar chaves duplicadas |
| `NODE_OBJECT_LIT` | Tipo: object + verificar chaves duplicadas |
| `NODE_INDEX` | Verificar base é indexável + tipo de índice |
| `NODE_INDEX_ASSIGN` | Verificar base é indexável + tipo compatível |
| `NODE_DOT_ACCESS` | Verificar base suporta dot + campo/módulo existente |
| `NODE_DOT_ASSIGN` | Verificar base suporta dot + tipo |
| `NODE_IDENT` | Verificar variável existe, marcar como usada |
| `NODE_IF` | Verificar condição constante (warning) |
| `NODE_BLOCK` | Push escopo, iterar, pop escopo |
| `NODE_TERNARY` | Verificar condição constante (warning) |
| `NODE_WHILE` / `NODE_DO_WHILE` | Track in_loop, verificar condição constante |
| `NODE_BREAK` | Verificar in_loop |
| `NODE_CONTINUE` | Verificar in_loop |
| `NODE_FOR` | Push escopo, track in_loop |
| `NODE_FOR_IN` | Verificar iterável + push escopo |
| `NODE_MATCH` | Validações existentes + novas |
| `NODE_FN_DECL` / `NODE_FN_EXPR` | Push escopo, registrar params, track in_function |
| `NODE_RETURN` | Verificar in_function |
| `NODE_STRUCT_DECL` | Verificar campos/métodos duplicados, registrar tipo |
| `NODE_METHOD_CALL` | Verificar módulo/struct + função/método + argc + tipos |
| `NODE_ENUM_DECL` | Verificar variantes duplicadas, registrar tipo |
| `NODE_USE` | Verificar módulo válido, registrar no escopo |
| `NODE_ASYNC_FN` | Track in_async + todas as verificações de fn |
| `NODE_AWAIT` | Verificar in_async |
| `NODE_SPAWN` | Verificar expr é chamada |
| `NODE_SELECT` | Verificar in_async + branches válidos |

---

## Arquivos Envolvidos na Implementação

| Arquivo | Papel |
|---------|-------|
| `fcheck.c` | **Principal**: todo o checker expandido (~2000+ linhas previstas) |
| `fcheck.h` | **Header**: structs `CheckCtx`, `SymTable`, `SymEntry`, `FnSignature`, `FigType` |
| `fctype.c` | **Novo**: sistema de tipos (inferência, compatibilidade) — ATUALMENTE VAZIO |
| `fctype.h` | **Novo**: header do sistema de tipos — ATUALMENTE VAZIO |
| `ferror.c/h` | **Extender**: adicionar `fig_warning_report()` |
| `fig.c` | **Ajuste mínimo**: chamar checker atualizado, exibir warnings |
| `Makefile` | **Ajuste**: incluir `fctype.c` na compilação |

---

## Ordem de Implementação Sugerida

1. **Fase 0** — Infraestrutura (tabela de símbolos, tipos, warnings, assinaturas)
2. **Fase 1** — Variáveis (depende de escopo)
3. **Fase 2** — Funções (depende de escopo + assinaturas)
4. **Fase 5** — Módulos (depende de assinaturas)
5. **Fase 6** — Builtins (depende de assinaturas)
6. **Fase 3** — Structs (depende de escopo)
7. **Fase 4** — Enums (depende de escopo)
8. **Fase 8** — Controle de fluxo (depende de escopo)
9. **Fase 10** — Async/Await (depende de contexto)
10. **Fase 7** — Operadores (depende de inferência de tipos)
11. **Fase 12** — Index/Dot (depende de inferência)
12. **Fase 9** — Match extra (opcional)
13. **Fase 11** — Literais compostos
14. **Fase 13** — For-In
15. **Fase 14** — Lvalue
16. **Fase 15** — Detecção antecipada de runtime
17. **Fase 16** — Parser/Lexer improvements
18. **Fase 17** — Erros estruturais e sugestões de sintaxe
