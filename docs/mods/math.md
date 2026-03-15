# use math — Biblioteca Matemática

Módulo builtin com funções matemáticas abrangentes para FigC.

```fig
use math
```

> Baseado em `<math.h>` do C. Sem dependências externas.

---

## Constantes

### math.PI → float
Pi (π ≈ 3.14159265358979).
```fig
print(math.PI)               # 3.14159265358979
let area = math.PI * r * r
```

### math.E → float
Número de Euler (e ≈ 2.71828182845905).
```fig
print(math.E)                # 2.71828182845905
```

### math.TAU → float
Tau (τ = 2π ≈ 6.28318530717959).
```fig
let circunference = math.TAU * r
```

### math.INF → float
Infinito positivo.
```fig
print(math.INF)              # inf
print(1 / 0 == math.INF)    # depende da implementação
```

### math.NAN → float
Not-a-Number.
```fig
print(math.NAN)              # nan
```

### math.MAX_INT → int
Maior valor inteiro representável.

### math.MIN_INT → int
Menor valor inteiro representável.

### math.MAX_FLOAT → float
Maior valor float representável.

### math.EPSILON → float
Menor diferença entre 1.0 e o próximo float representável.

---

## Aritmética Básica

### math.abs(x) → number
Valor absoluto.
```fig
math.abs(-42)                # 42
math.abs(3.14)               # 3.14
math.abs(-7.5)               # 7.5
```

### math.sign(x) → int
Retorna -1, 0 ou 1 conforme o sinal.
```fig
math.sign(-42)               # -1
math.sign(0)                 # 0
math.sign(99)                # 1
```

### math.max(a, b) → number
Maior entre dois valores.
```fig
math.max(3, 7)               # 7
math.max(-1, -5)             # -1
```

### math.min(a, b) → number
Menor entre dois valores.
```fig
math.min(3, 7)               # 3
math.min(-1, -5)             # -5
```

### math.clamp(x, lo, hi) → number
Limita `x` ao intervalo `[lo, hi]`.
```fig
math.clamp(15, 0, 10)       # 10
math.clamp(-5, 0, 10)       # 0
math.clamp(5, 0, 10)        # 5
```

### math.lerp(a, b, t) → float
Interpolação linear entre `a` e `b` no fator `t` (0.0 a 1.0).
```fig
math.lerp(0, 100, 0.5)      # 50.0
math.lerp(10, 20, 0.25)     # 12.5
```

### math.map(x, inMin, inMax, outMin, outMax) → float
Mapeia `x` de um intervalo para outro.
```fig
math.map(5, 0, 10, 0, 100)  # 50.0
math.map(75, 0, 100, 0, 1)  # 0.75
```

---

## Arredondamento

### math.floor(x) → int
Arredonda para baixo.
```fig
math.floor(3.7)              # 3
math.floor(-2.3)             # -3
```

### math.ceil(x) → int
Arredonda para cima.
```fig
math.ceil(3.2)               # 4
math.ceil(-2.7)              # -2
```

### math.round(x) → int
Arredonda para o inteiro mais próximo.
```fig
math.round(3.5)              # 4
math.round(3.4)              # 3
math.round(-2.5)             # -2
```

### math.trunc(x) → int
Trunca a parte decimal (arredonda em direção a zero).
```fig
math.trunc(3.9)              # 3
math.trunc(-3.9)             # -3
```

### math.fract(x) → float
Retorna a parte fracionária de um float.
```fig
math.fract(3.75)             # 0.75
math.fract(-2.3)             # -0.3
```

### math.roundTo(x, decimals) → float
Arredonda para um número específico de casas decimais.
```fig
math.roundTo(3.14159, 2)     # 3.14
math.roundTo(2.71828, 3)     # 2.718
```

---

## Potências, Raízes e Logaritmos

### math.pow(base, exp) → float
Potenciação.
```fig
math.pow(2, 10)              # 1024.0
math.pow(3, 3)               # 27.0
```

### math.sqrt(x) → float
Raiz quadrada.
```fig
math.sqrt(144)               # 12.0
math.sqrt(2)                 # 1.41421356...
```

### math.cbrt(x) → float
Raiz cúbica.
```fig
math.cbrt(27)                # 3.0
math.cbrt(8)                 # 2.0
```

### math.nroot(x, n) → float
Raiz n-ésima.
```fig
math.nroot(81, 4)            # 3.0
math.nroot(32, 5)            # 2.0
```

### math.exp(x) → float
e elevado a x.
```fig
math.exp(1)                  # 2.71828...
math.exp(0)                  # 1.0
```

### math.exp2(x) → float
2 elevado a x.
```fig
math.exp2(10)                # 1024.0
```

### math.log(x) → float
Logaritmo natural (base e).
```fig
math.log(math.E)             # 1.0
math.log(1)                  # 0.0
```

### math.log2(x) → float
Logaritmo base 2.
```fig
math.log2(1024)              # 10.0
math.log2(8)                 # 3.0
```

### math.log10(x) → float
Logaritmo base 10.
```fig
math.log10(1000)             # 3.0
math.log10(100)              # 2.0
```

### math.logBase(x, base) → float
Logaritmo em base arbitrária.
```fig
math.logBase(81, 3)          # 4.0
math.logBase(256, 2)         # 8.0
```

### math.hypot(x, y) → float
Hipotenusa: √(x² + y²).
```fig
math.hypot(3, 4)             # 5.0
math.hypot(5, 12)            # 13.0
```

---

## Trigonometria

> Todas as funções trigonométricas trabalham em **radianos**.

### math.sin(x) → float
Seno.
```fig
math.sin(0)                  # 0.0
math.sin(math.PI / 2)       # 1.0
```

### math.cos(x) → float
Cosseno.
```fig
math.cos(0)                  # 1.0
math.cos(math.PI)            # -1.0
```

### math.tan(x) → float
Tangente.
```fig
math.tan(0)                  # 0.0
math.tan(math.PI / 4)       # 1.0
```

### math.asin(x) → float
Arco-seno (retorna radianos).
```fig
math.asin(1)                 # 1.5708... (π/2)
math.asin(0)                 # 0.0
```

### math.acos(x) → float
Arco-cosseno (retorna radianos).
```fig
math.acos(1)                 # 0.0
math.acos(0)                 # 1.5708... (π/2)
```

### math.atan(x) → float
Arco-tangente (retorna radianos).
```fig
math.atan(1)                 # 0.7854... (π/4)
math.atan(0)                 # 0.0
```

### math.atan2(y, x) → float
Arco-tangente de y/x, respeitando o quadrante.
```fig
math.atan2(1, 1)             # 0.7854... (π/4)
math.atan2(-1, -1)           # -2.3562... (-3π/4)
```

### math.toRadians(degrees) → float
Converte graus para radianos.
```fig
math.toRadians(180)          # 3.14159... (π)
math.toRadians(90)           # 1.5708... (π/2)
math.toRadians(360)          # 6.2832... (2π)
```

### math.toDegrees(radians) → float
Converte radianos para graus.
```fig
math.toDegrees(math.PI)     # 180.0
math.toDegrees(math.TAU)    # 360.0
```

---

## Trigonometria Hiperbólica

### math.sinh(x) → float
Seno hiperbólico.
```fig
math.sinh(0)                 # 0.0
math.sinh(1)                 # 1.1752...
```

### math.cosh(x) → float
Cosseno hiperbólico.
```fig
math.cosh(0)                 # 1.0
```

### math.tanh(x) → float
Tangente hiperbólica.
```fig
math.tanh(0)                 # 0.0
```

### math.asinh(x) → float
Arco-seno hiperbólico.
```fig
math.asinh(0)                # 0.0
```

### math.acosh(x) → float
Arco-cosseno hiperbólico.
```fig
math.acosh(1)                # 0.0
```

### math.atanh(x) → float
Arco-tangente hiperbólica.
```fig
math.atanh(0)                # 0.0
```

---

## Divisão e Módulo

### math.mod(a, b) → number
Resto da divisão (funciona com negativos como esperado).
```fig
math.mod(10, 3)              # 1
math.mod(-10, 3)             # 2
math.mod(10.5, 3.0)          # 1.5
```

### math.div(a, b) → int
Divisão inteira (truncada em direção a menos infinito).
```fig
math.div(10, 3)              # 3
math.div(-10, 3)             # -4
```

### math.divmod(a, b) → list
Retorna `[quociente, resto]` em uma única operação.
```fig
math.divmod(10, 3)           # [3, 1]
math.divmod(17, 5)           # [3, 2]
```

### math.fmod(a, b) → float
Resto da divisão de floats (semântica C `fmod`).
```fig
math.fmod(5.5, 2.2)         # 1.1
```

---

## Comparação e Verificação

### math.isNaN(x) → bool
Verifica se é NaN.
```fig
math.isNaN(math.NAN)        # true
math.isNaN(42)               # false
```

### math.isInf(x) → bool
Verifica se é infinito (positivo ou negativo).
```fig
math.isInf(math.INF)        # true
math.isInf(42)               # false
```

### math.isFinite(x) → bool
Verifica se é um número finito (nem NaN, nem infinito).
```fig
math.isFinite(42)            # true
math.isFinite(math.INF)     # false
math.isFinite(math.NAN)     # false
```

### math.isEven(x) → bool
Verifica se inteiro é par.
```fig
math.isEven(4)               # true
math.isEven(7)               # false
```

### math.isOdd(x) → bool
Verifica se inteiro é ímpar.
```fig
math.isOdd(7)                # true
math.isOdd(4)                # false
```

### math.isPrime(x) → bool
Verifica se é primo (para inteiros positivos).
```fig
math.isPrime(7)              # true
math.isPrime(10)             # false
math.isPrime(2)              # true
math.isPrime(1)              # false
```

### math.approxEqual(a, b, epsilon?) → bool
Compara dois floats com tolerância. Epsilon padrão = `1e-9`.
```fig
math.approxEqual(0.1 + 0.2, 0.3)        # true
math.approxEqual(1.0, 1.001, 0.01)      # true
```

---

## Combinatória e Teoria dos Números

### math.factorial(n) → int
Fatorial de n (n!). Para n ≥ 0.
```fig
math.factorial(5)            # 120
math.factorial(0)            # 1
math.factorial(10)           # 3628800
```

### math.gcd(a, b) → int
Maior divisor comum.
```fig
math.gcd(12, 8)              # 4
math.gcd(54, 24)             # 6
```

### math.lcm(a, b) → int
Menor múltiplo comum.
```fig
math.lcm(4, 6)               # 12
math.lcm(3, 7)               # 21
```

### math.fib(n) → int
Retorna o n-ésimo número de Fibonacci.
```fig
math.fib(10)                 # 55
math.fib(0)                  # 0
math.fib(1)                  # 1
```

### math.comb(n, k) → int
Combinação: C(n, k) = n! / (k! × (n-k)!).
```fig
math.comb(10, 3)             # 120
math.comb(5, 2)              # 10
```

### math.perm(n, k) → int
Permutação: P(n, k) = n! / (n-k)!.
```fig
math.perm(5, 3)              # 60
math.perm(10, 2)             # 90
```

---

## Operações sobre Listas

### math.sum(list) → number
Soma todos os elementos.
```fig
math.sum([1, 2, 3, 4, 5])   # 15
math.sum([1.5, 2.5])         # 4.0
```

### math.product(list) → number
Multiplica todos os elementos.
```fig
math.product([1, 2, 3, 4])  # 24
math.product([2, 5, 10])    # 100
```

### math.mean(list) → float
Média aritmética.
```fig
math.mean([10, 20, 30])     # 20.0
math.mean([1, 2, 3, 4, 5])  # 3.0
```

### math.median(list) → float
Mediana.
```fig
math.median([3, 1, 2])      # 2.0
math.median([1, 2, 3, 4])   # 2.5
```

### math.mode(list) → value
Moda (valor mais frequente). Retorna o primeiro encontrado em caso de empate.
```fig
math.mode([1, 2, 2, 3])     # 2
math.mode([1, 1, 2, 2, 3])  # 1
```

### math.variance(list) → float
Variância (populacional).
```fig
math.variance([2, 4, 4, 4, 5, 5, 7, 9])  # 4.0
```

### math.stddev(list) → float
Desvio padrão (populacional).
```fig
math.stddev([2, 4, 4, 4, 5, 5, 7, 9])    # 2.0
```

### math.maxList(list) → number
Maior valor de uma lista.
```fig
math.maxList([3, 1, 4, 1, 5, 9])  # 9
```

### math.minList(list) → number
Menor valor de uma lista.
```fig
math.minList([3, 1, 4, 1, 5, 9])  # 1
```

---

## Aleatoriedade

### math.random() → float
Número aleatório entre 0.0 (inclusive) e 1.0 (exclusivo).
```fig
let r = math.random()       # 0.0 <= r < 1.0
```

### math.randomInt(min, max) → int
Inteiro aleatório no intervalo `[min, max]` (ambos inclusivos).
```fig
let dice = math.randomInt(1, 6)
let coin = math.randomInt(0, 1)
```

### math.randomFloat(min, max) → float
Float aleatório no intervalo `[min, max)`.
```fig
let temp = math.randomFloat(36.0, 42.0)
```

### math.randomSeed(seed) → null
Define a seed do gerador aleatório para reprodutibilidade.
```fig
math.randomSeed(42)
print(math.random())         # sempre o mesmo valor com seed 42
```

### math.shuffle(list) → list
Embaralha uma lista in-place e a retorna.
```fig
let cards = [1, 2, 3, 4, 5]
math.shuffle(cards)
print(cards)                  # ordem aleatória
```

### math.choice(list) → value
Escolhe um elemento aleatório da lista.
```fig
let color = math.choice(["red", "green", "blue"])
```

### math.sample(list, n) → list
Seleciona `n` elementos aleatórios sem repetição.
```fig
let winners = math.sample([1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 3)
```

---

## Conversão de Bases

### math.toBin(n) → string
Converte inteiro para string binária.
```fig
math.toBin(42)               # "101010"
math.toBin(255)              # "11111111"
```

### math.toOct(n) → string
Converte inteiro para string octal.
```fig
math.toOct(42)               # "52"
math.toOct(255)              # "377"
```

### math.toHex(n) → string
Converte inteiro para string hexadecimal (minúscula).
```fig
math.toHex(255)              # "ff"
math.toHex(48879)            # "beef"
```

### math.fromBin(str) → int
Converte string binária para inteiro.
```fig
math.fromBin("101010")       # 42
math.fromBin("11111111")     # 255
```

### math.fromOct(str) → int
Converte string octal para inteiro.
```fig
math.fromOct("52")           # 42
math.fromOct("377")          # 255
```

### math.fromHex(str) → int
Converte string hexadecimal para inteiro.
```fig
math.fromHex("ff")           # 255
math.fromHex("BEEF")         # 48879
```

---

## Operações Bitwise

### math.bitAnd(a, b) → int
AND bit-a-bit.
```fig
math.bitAnd(0xFF, 0x0F)     # 15
math.bitAnd(6, 3)            # 2
```

### math.bitOr(a, b) → int
OR bit-a-bit.
```fig
math.bitOr(0xF0, 0x0F)      # 255
math.bitOr(6, 3)             # 7
```

### math.bitXor(a, b) → int
XOR bit-a-bit.
```fig
math.bitXor(0xFF, 0x0F)     # 240
math.bitXor(6, 3)            # 5
```

### math.bitNot(a) → int
NOT bit-a-bit (complemento).
```fig
math.bitNot(0)               # -1
```

### math.bitShiftL(a, n) → int
Shift left por n posições.
```fig
math.bitShiftL(1, 8)         # 256
math.bitShiftL(3, 4)         # 48
```

### math.bitShiftR(a, n) → int
Shift right por n posições.
```fig
math.bitShiftR(256, 8)       # 1
math.bitShiftR(48, 4)        # 3
```

### math.popcount(n) → int
Conta o número de bits 1 (population count).
```fig
math.popcount(255)           # 8
math.popcount(7)             # 3
math.popcount(0)             # 0
```

---

## Distância e Geometria

### math.dist2D(x1, y1, x2, y2) → float
Distância euclidiana 2D entre dois pontos.
```fig
math.dist2D(0, 0, 3, 4)     # 5.0
math.dist2D(1, 1, 4, 5)     # 5.0
```

### math.dist3D(x1, y1, z1, x2, y2, z2) → float
Distância euclidiana 3D entre dois pontos.
```fig
math.dist3D(0, 0, 0, 1, 2, 2)   # 3.0
```

### math.manhattan(x1, y1, x2, y2) → number
Distância de Manhattan (taxi-cab) 2D.
```fig
math.manhattan(0, 0, 3, 4)  # 7
math.manhattan(1, 1, 4, 5)  # 7
```

---

## Resumo

| Função | Descrição |
|--------|-----------|
| **Constantes** | |
| `PI` | π ≈ 3.14159 |
| `E` | e ≈ 2.71828 |
| `TAU` | τ = 2π |
| `INF` | Infinito |
| `NAN` | Not-a-Number |
| `MAX_INT` | Maior inteiro |
| `MIN_INT` | Menor inteiro |
| `MAX_FLOAT` | Maior float |
| `EPSILON` | Precisão float |
| **Aritmética Básica** | |
| `abs(x)` | Valor absoluto |
| `sign(x)` | Sinal (-1, 0, 1) |
| `max(a, b)` | Maior valor |
| `min(a, b)` | Menor valor |
| `clamp(x, lo, hi)` | Limita ao intervalo |
| `lerp(a, b, t)` | Interpolação linear |
| `map(x, in1, in2, out1, out2)` | Mapeia intervalo |
| **Arredondamento** | |
| `floor(x)` | Arredonda para baixo |
| `ceil(x)` | Arredonda para cima |
| `round(x)` | Mais próximo |
| `trunc(x)` | Trunca |
| `fract(x)` | Parte fracionária |
| `roundTo(x, dec)` | Arredonda N casas decimais |
| **Potências e Logaritmos** | |
| `pow(b, e)` | Potência |
| `sqrt(x)` | Raiz quadrada |
| `cbrt(x)` | Raiz cúbica |
| `nroot(x, n)` | Raiz n-ésima |
| `exp(x)` | e^x |
| `exp2(x)` | 2^x |
| `log(x)` | Logaritmo natural |
| `log2(x)` | Logaritmo base 2 |
| `log10(x)` | Logaritmo base 10 |
| `logBase(x, b)` | Logaritmo base b |
| `hypot(x, y)` | Hipotenusa |
| **Trigonometria** | |
| `sin(x)` | Seno |
| `cos(x)` | Cosseno |
| `tan(x)` | Tangente |
| `asin(x)` | Arco-seno |
| `acos(x)` | Arco-cosseno |
| `atan(x)` | Arco-tangente |
| `atan2(y, x)` | Arco-tangente 2D |
| `toRadians(deg)` | Graus → radianos |
| `toDegrees(rad)` | Radianos → graus |
| **Hiperbólica** | |
| `sinh(x)` | Seno hiperbólico |
| `cosh(x)` | Cosseno hiperbólico |
| `tanh(x)` | Tangente hiperbólica |
| `asinh(x)` | Arco-seno hiperbólico |
| `acosh(x)` | Arco-cosseno hiperbólico |
| `atanh(x)` | Arco-tangente hiperbólica |
| **Divisão e Módulo** | |
| `mod(a, b)` | Resto (euclidiano) |
| `div(a, b)` | Divisão inteira |
| `divmod(a, b)` | [quociente, resto] |
| `fmod(a, b)` | Resto float |
| **Comparação** | |
| `isNaN(x)` | É NaN? |
| `isInf(x)` | É infinito? |
| `isFinite(x)` | É finito? |
| `isEven(x)` | É par? |
| `isOdd(x)` | É ímpar? |
| `isPrime(x)` | É primo? |
| `approxEqual(a, b, eps?)` | Comparação com tolerância |
| **Combinatória** | |
| `factorial(n)` | Fatorial |
| `gcd(a, b)` | MDC |
| `lcm(a, b)` | MMC |
| `fib(n)` | Fibonacci |
| `comb(n, k)` | Combinação |
| `perm(n, k)` | Permutação |
| **Operações sobre Listas** | |
| `sum(list)` | Soma |
| `product(list)` | Produto |
| `mean(list)` | Média |
| `median(list)` | Mediana |
| `mode(list)` | Moda |
| `variance(list)` | Variância |
| `stddev(list)` | Desvio padrão |
| `maxList(list)` | Maior da lista |
| `minList(list)` | Menor da lista |
| **Aleatoriedade** | |
| `random()` | Float [0, 1) |
| `randomInt(min, max)` | Int [min, max] |
| `randomFloat(min, max)` | Float [min, max) |
| `randomSeed(seed)` | Define seed |
| `shuffle(list)` | Embaralha |
| `choice(list)` | Escolhe um |
| `sample(list, n)` | Escolhe N |
| **Conversão de Bases** | |
| `toBin(n)` | Para binário |
| `toOct(n)` | Para octal |
| `toHex(n)` | Para hexadecimal |
| `fromBin(str)` | De binário |
| `fromOct(str)` | De octal |
| `fromHex(str)` | De hexadecimal |
| **Bitwise** | |
| `bitAnd(a, b)` | AND |
| `bitOr(a, b)` | OR |
| `bitXor(a, b)` | XOR |
| `bitNot(a)` | NOT |
| `bitShiftL(a, n)` | Shift left |
| `bitShiftR(a, n)` | Shift right |
| `popcount(n)` | Conta bits 1 |
| **Geometria** | |
| `dist2D(x1, y1, x2, y2)` | Distância 2D |
| `dist3D(x1..z2)` | Distância 3D |
| `manhattan(x1, y1, x2, y2)` | Distância Manhattan |

**Total: 9 constantes + 76 funções = 85 itens** em 13 categorias.
