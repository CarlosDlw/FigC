# use ffi — Foreign Function Interface

Módulo builtin para chamar funções de bibliotecas nativas C diretamente do FigC usando `dlopen` e `libffi`.

```fig
use ffi
```

> Requer `libffi` (`-lffi`) e `libdl` (`-ldl`) instalados no sistema. Apenas Linux/POSIX.

---

## Tipos Suportados

String de tipo usada nos argumentos de `ffi.func`, `ffi.callback`, `ffi.defstruct`, etc:

| Tipo     | Equivalente C           | Tamanho  |
|----------|-------------------------|----------|
| `"void"` | `void`                  | —        |
| `"int"`  | `int32_t`               | 4 bytes  |
| `"uint"` | `uint32_t`              | 4 bytes  |
| `"long"` | `int64_t`               | 8 bytes  |
| `"ulong"`| `uint64_t`              | 8 bytes  |
| `"short"`| `int16_t`               | 2 bytes  |
| `"ushort"`| `uint16_t`             | 2 bytes  |
| `"char"` | `int8_t`                | 1 byte   |
| `"uchar"`| `uint8_t`               | 1 byte   |
| `"float"`| `float`                 | 4 bytes  |
| `"double"`| `double`               | 8 bytes  |
| `"string"`| `char *`               | ponteiro |
| `"ptr"`  | `void *`                | ponteiro |
| `"bool"` | `int32_t` (0 ou 1)      | 4 bytes  |
| `"size_t"`| `size_t` (uint64)      | 8 bytes  |

---

## Carregamento de Bibliotecas

### ffi.open(path) → object
Abre uma biblioteca compartilhada (`.so`, `.dylib`). Retorna um objeto representando o handle, ou `null` em falha.

Se o caminho não tiver extensão de biblioteca compartilhada (`.so`, `.dylib`, `.dll`), a extensão correta para a plataforma é adicionada automaticamente. Isso permite escrever código portável:

```fig
let lib = ffi.open("./mylib")    // tenta ./mylib, depois ./mylib.so (Linux) ou ./mylib.dylib (macOS)
let libc = ffi.open("libc.so.6") // extensão explícita, usado diretamente
```

### ffi.close(lib) → null
Fecha uma biblioteca previamente aberta.
```fig
ffi.close(libc)
ffi.close(libm)
```

### ffi.symbol(lib, name) → ptr
Busca um símbolo (função ou variável global) na biblioteca, sem informação de tipo. Retorna um ponteiro cru.
```fig
let sym = ffi.symbol(libc, "printf")
```

### ffi.dlerror() → string | null
Retorna a última mensagem de erro do `dlopen`/`dlsym`, ou `null` se não houver erro.
```fig
let lib = ffi.open("libinexistente.so")
if lib == null {
    print(ffi.dlerror())
}
```

---

## Vinculação de Funções

### ffi.func(lib, name, ret_type, [arg_types]) → callable
Busca uma função C na biblioteca e retorna um callable FigC. O valor retornado pode ser chamado diretamente como uma função.

- `lib` — objeto retornado por `ffi.open`
- `name` — nome do símbolo na biblioteca
- `ret_type` — string de tipo do retorno
- `[arg_types]` — lista de strings de tipo dos argumentos

```fig
let strlen = ffi.func(libc, "strlen", "int", ["string"])
print(strlen("hello"))      # 5

let abs = ffi.func(libc, "abs", "int", ["int"])
print(abs(-42))             # 42

let sqrt = ffi.func(libm, "sqrt", "double", ["double"])
print(sqrt(144.0))          # 12.0
```

#### Funções Variádicas

Para funções variádicas (como `printf`), adicione `"..."` como último elemento da lista de tipos. Os argumentos fixos devem ser declarados normalmente; os variádicos são inferidos automaticamente pelo tipo FigC.

```fig
let printf = ffi.func(libc, "printf", "int", ["string", "..."])
printf("Nome: %s, Idade: %d\n", "Carlos", 30)
printf("Pi: %.4f\n", 3.14159)
```

---

## Memória

### ffi.alloc(size) → ptr
Aloca `size` bytes de memória (inicializada com zeros via `calloc`). Retorna um ponteiro.
```fig
let buf = ffi.alloc(256)
```

### ffi.free(ptr) → null
Libera memória previamente alocada com `ffi.alloc`.
```fig
ffi.free(buf)
```

### ffi.offset(ptr, bytes) → ptr
Retorna um novo ponteiro deslocado em `bytes` a partir de `ptr`. Útil para navegar em buffers e arrays.
```fig
let base = ffi.alloc(64)
let second = ffi.offset(base, 4)    # deslocamento de 4 bytes
```

### ffi.memcpy(dest, src, n) → null
Copia `n` bytes de `src` para `dest`.
```fig
let a = ffi.alloc(32)
let b = ffi.alloc(32)
ffi.write_string(a, "hello")
ffi.memcpy(b, a, 6)
print(ffi.read_string(b))   # "hello"
```

### ffi.memset(ptr, value, n) → null
Preenche `n` bytes de memória com o valor `value`.
```fig
let buf = ffi.alloc(16)
ffi.memset(buf, 0, 16)      # zera o buffer
```

---

## Leitura e Escrita

Funções para ler/escrever valores primitivos diretamente na memória.

### ffi.write_int(ptr, value) → null
Escreve um `int32_t` no endereço `ptr`.
```fig
let buf = ffi.alloc(4)
ffi.write_int(buf, 42)
```

### ffi.read_int(ptr) → int
Lê um `int32_t` do endereço `ptr`.
```fig
let val = ffi.read_int(buf)
print(val)                   # 42
```

### ffi.write_long(ptr, value) → null
Escreve um `int64_t` no endereço `ptr`.
```fig
let buf = ffi.alloc(8)
ffi.write_long(buf, 1234567890123)
```

### ffi.read_long(ptr) → int
Lê um `int64_t` do endereço `ptr`.
```fig
print(ffi.read_long(buf))   # 1234567890123
```

### ffi.write_double(ptr, value) → null
Escreve um `double` no endereço `ptr`.
```fig
let buf = ffi.alloc(8)
ffi.write_double(buf, 3.14159)
```

### ffi.read_double(ptr) → float
Lê um `double` do endereço `ptr`.
```fig
print(ffi.read_double(buf)) # 3.14159
```

### ffi.write_float(ptr, value) → null
Escreve um `float` (32 bits) no endereço `ptr`.
```fig
let buf = ffi.alloc(4)
ffi.write_float(buf, 2.5)
```

### ffi.read_float(ptr) → float
Lê um `float` (32 bits) do endereço `ptr`.
```fig
print(ffi.read_float(buf))  # 2.5
```

### ffi.write_byte(ptr, value) → null
Escreve um `uint8_t` no endereço `ptr`.
```fig
let buf = ffi.alloc(1)
ffi.write_byte(buf, 255)
```

### ffi.read_byte(ptr) → int
Lê um `uint8_t` do endereço `ptr`.
```fig
print(ffi.read_byte(buf))   # 255
```

### ffi.write_string(ptr, str) → null
Copia uma string FigC (com `\0` final) para o endereço `ptr`. O buffer deve ter espaço suficiente.
```fig
let buf = ffi.alloc(64)
ffi.write_string(buf, "hello world")
```

### ffi.read_string(ptr) → string
Lê uma string C (terminada em `\0`) a partir do endereço `ptr`.
```fig
print(ffi.read_string(buf)) # "hello world"
```

### ffi.write_ptr(ptr, target_ptr) → null
Escreve um ponteiro (`void *`) no endereço `ptr`.
```fig
let storage = ffi.alloc(8)
let data = ffi.alloc(32)
ffi.write_ptr(storage, data)
```

### ffi.read_ptr(ptr) → ptr
Lê um ponteiro (`void *`) do endereço `ptr`.
```fig
let recovered = ffi.read_ptr(storage)
```

---

## Arrays C

### ffi.int_array(list) → ptr
Converte uma lista FigC em um array C de `int32_t`. Retorna um ponteiro para a memória alocada (deve ser liberada com `ffi.free`).
```fig
let arr = ffi.int_array([9, 3, 1, 5, 8, 2])
# arr agora aponta para int32_t[6] na memória
ffi.free(arr)
```

### ffi.double_array(list) → ptr
Converte uma lista FigC em um array C de `double`.
```fig
let arr = ffi.double_array([1.1, 2.2, 3.3])
ffi.free(arr)
```

### ffi.float_array(list) → ptr
Converte uma lista FigC em um array C de `float`.
```fig
let arr = ffi.float_array([1.0, 2.0, 3.0])
ffi.free(arr)
```

### ffi.to_list(ptr, type, count) → list
Converte um array C de volta para uma lista FigC. Tipos aceitos: `"int"`, `"long"`, `"double"`, `"float"`, `"byte"`, `"uchar"`, `"string"`, `"ptr"`.
```fig
let arr = ffi.int_array([10, 20, 30])
let list = ffi.to_list(arr, "int", 3)
print(list)                  # [10, 20, 30]
ffi.free(arr)
```

---

## Structs

### ffi.defstruct(schema) → object
Define uma struct C a partir de um schema `{ campo: "tipo", ... }`. Retorna um objeto com:

- `.new(...)` — cria uma instância com valores iniciais (na ordem dos campos)
- `.size` — tamanho total da struct em bytes (com alinhamento)
- `.alignment` — alinhamento da struct

Cada instância criada com `.new()` possui:
- `.get(campo)` — lê o valor de um campo
- `.set(campo, valor)` — define o valor de um campo
- `.ptr` — ponteiro para a memória da struct (para passar a funções C)
- Propriedades diretas com os nomes dos campos (somente leitura, refletem valores iniciais)

```fig
let Point = ffi.defstruct({
    x: "double",
    y: "double"
})
print(Point.size)            # 16

let p = Point.new(10.5, 20.3)
print(p.get("x"))           # 10.5
print(p.get("y"))           # 20.3

p.set("x", 99.9)
print(p.get("x"))           # 99.9
```

#### Exemplo com função C

```fig
let Person = ffi.defstruct({
    name: "string",
    age: "int",
    score: "double"
})

let person = Person.new("Carlos", 30, 9.5)
# person.ptr pode ser passado a qualquer função C que espere um ponteiro para struct
```

---

## Callbacks

### ffi.callback(ret_type, [arg_types], fn) → object
Cria um callback: encapsula uma função FigC para ser chamada por código C. Retorna um objeto cujo `.ptr` interno pode ser passado como ponteiro de função para bibliotecas C.

- `ret_type` — tipo de retorno do callback
- `[arg_types]` — lista de tipos dos argumentos
- `fn` — função FigC a ser chamada

```fig
# Callback de comparação para qsort
let compare = ffi.callback("int", ["ptr", "ptr"], fn(a, b) {
    let va = ffi.read_int(a)
    let vb = ffi.read_int(b)
    return va - vb
})

let arr = ffi.int_array([9, 3, 1, 5, 8, 2])
let qsort = ffi.func(libc, "qsort", "void", ["ptr", "size_t", "size_t", "ptr"])
qsort(arr, 6, ffi.sizeof_type("int"), compare)

let sorted = ffi.to_list(arr, "int", 6)
print(sorted)                # [1, 2, 3, 5, 8, 9]
```

### ffi.free_callback(cb) → null
Libera os recursos associados a um callback (closure + contexto). Deve ser chamado quando o callback não for mais necessário.
```fig
ffi.free_callback(compare)
```

---

## Utilitários

### ffi.sizeof_type(type_name) → int
Retorna o tamanho em bytes de um tipo C.
```fig
print(ffi.sizeof_type("int"))     # 4
print(ffi.sizeof_type("double"))  # 8
print(ffi.sizeof_type("ptr"))     # 8
```

### ffi.errno() → int
Retorna o valor atual de `errno` (código de erro C).
```fig
let strerror = ffi.func(libc, "strerror", "string", ["int"])
print(strerror(ffi.errno()))
```

### ffi.nullptr() → null
Retorna `null`, representando um ponteiro nulo. Útil para clareza semântica.
```fig
let nulo = ffi.nullptr()
```

### ffi.addr_of(ptr) → int
Retorna o endereço numérico de um ponteiro como inteiro.
```fig
let buf = ffi.alloc(32)
print(ffi.addr_of(buf))     # endereço numérico
```

### ffi.is_null(val) → bool
Verifica se um valor é um ponteiro nulo.
```fig
let buf = ffi.alloc(16)
print(ffi.is_null(buf))     # false
print(ffi.is_null(null))    # true
```

### ffi.string_to_ptr(str) → ptr
Retorna um ponteiro para os dados internos da string FigC (sem cópia). A string precisa continuar viva enquanto o ponteiro for usado.
```fig
let ptr = ffi.string_to_ptr("hello")
```

---

## Conversão de Tipos

### ffi.cast_int(val) → int
Converte um valor para inteiro. Aceita `int`, `float` ou ponteiro.
```fig
print(ffi.cast_int(3.7))    # 3
```

### ffi.cast_double(val) → float
Converte um valor para float. Aceita `int` ou `float`.
```fig
print(ffi.cast_double(42))  # 42.0
```

### ffi.cast_string(ptr) → string
Lê uma string C a partir de um ponteiro. Se o argumento já for uma string, retorna uma cópia.
```fig
let ptr = ffi.string_to_ptr("hello")
print(ffi.cast_string(ptr)) # "hello"
```

---

## Exemplo Completo

```fig
use ffi

# Abrir bibliotecas
let libc = ffi.open("libc.so.6")
let libm = ffi.open("libm.so.6")

# Funções básicas
let puts = ffi.func(libc, "puts", "int", ["string"])
let strlen = ffi.func(libc, "strlen", "int", ["string"])
let sqrt = ffi.func(libm, "sqrt", "double", ["double"])

puts("Hello from C!")
print("strlen:", strlen("FigC FFI"))
print("sqrt(144):", sqrt(144.0))

# Memória
let buf = ffi.alloc(64)
ffi.write_string(buf, "buffer test")
print(ffi.read_string(buf))
ffi.free(buf)

# Struct
let Point = ffi.defstruct({ x: "double", y: "double" })
let p = Point.new(3.0, 4.0)
print("x:", p.get("x"), "y:", p.get("y"))

# Callback com qsort
let compare = ffi.callback("int", ["ptr", "ptr"], fn(a, b) {
    return ffi.read_int(a) - ffi.read_int(b)
})
let arr = ffi.int_array([5, 2, 8, 1, 9, 3])
let qsort = ffi.func(libc, "qsort", "void", ["ptr", "size_t", "size_t", "ptr"])
qsort(arr, 6, ffi.sizeof_type("int"), compare)
print(ffi.to_list(arr, "int", 6))  # [1, 2, 3, 5, 8, 9]

# Limpeza
ffi.free_callback(compare)
ffi.free(arr)
ffi.close(libm)
ffi.close(libc)
```

---

## Resumo

| Categoria | Funções |
|-----------|---------|
| Carregamento de Bibliotecas | `open`, `close`, `symbol`, `dlerror` |
| Vinculação de Funções | `func` |
| Memória | `alloc`, `free`, `offset`, `memcpy`, `memset` |
| Leitura e Escrita | `write_int`, `read_int`, `write_long`, `read_long`, `write_double`, `read_double`, `write_float`, `read_float`, `write_byte`, `read_byte`, `write_string`, `read_string`, `write_ptr`, `read_ptr` |
| Arrays C | `int_array`, `double_array`, `float_array`, `to_list` |
| Structs | `defstruct` |
| Callbacks | `callback`, `free_callback` |
| Utilitários | `sizeof_type`, `errno`, `nullptr`, `addr_of`, `is_null`, `string_to_ptr` |
| Conversão de Tipos | `cast_int`, `cast_double`, `cast_string` |

**Total: 40 funções** em 9 categorias.
