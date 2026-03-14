# use crypto — Biblioteca de Criptografia

Módulo builtin para hashing, encoding e geração de dados aleatórios seguros em FigC.

```fig
use crypto
```

---

## Hashing

### crypto.md5(data) → string
Retorna o hash MD5 em hexadecimal.
```fig
crypto.md5("hello")          # "5d41402abc4b2a76b9719d911017c592"
```

### crypto.sha1(data) → string
Retorna o hash SHA-1 em hexadecimal.
```fig
crypto.sha1("hello")         # "aaf4c61ddcc5e8a2dabede0f3b482cd9aea9434d"
```

### crypto.sha256(data) → string
Retorna o hash SHA-256 em hexadecimal.
```fig
crypto.sha256("hello")       # "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e..."
```

### crypto.sha512(data) → string
Retorna o hash SHA-512 em hexadecimal.
```fig
crypto.sha512("hello")       # "9b71d224bd62f3785d96d46ad3ea3d73319bfbc..."
```

### crypto.hmac(algorithm, key, data) → string
Retorna o HMAC em hexadecimal. `algorithm` pode ser `"sha256"` ou `"sha512"`.
```fig
crypto.hmac("sha256", "secret", "message")
# "8b5f48702995c1598c573db1e21866a9b825d4a794d169d7060a03605796360b"
```

---

## Encoding / Decoding

### crypto.base64Encode(data) → string
Codifica string em Base64.
```fig
crypto.base64Encode("Hello, world!")   # "SGVsbG8sIHdvcmxkIQ=="
```

### crypto.base64Decode(encoded) → string
Decodifica string de Base64.
```fig
crypto.base64Decode("SGVsbG8sIHdvcmxkIQ==")   # "Hello, world!"
```

### crypto.hexEncode(data) → string
Codifica string em hexadecimal.
```fig
crypto.hexEncode("ABC")     # "414243"
```

### crypto.hexDecode(hex) → string
Decodifica string hexadecimal.
```fig
crypto.hexDecode("414243")  # "ABC"
```

---

## Geração Aleatória

### crypto.randomBytes(n) → string
Gera `n` bytes aleatórios criptograficamente seguros, retornados como string hexadecimal.
```fig
crypto.randomBytes(16)       # "a3f1c9e8b7d24601..."  (32 chars hex)
```

### crypto.randomInt(min, max) → int
Gera um inteiro aleatório seguro no intervalo `[min, max]` (inclusivo).
```fig
crypto.randomInt(1, 100)     # 42
```

### crypto.uuid() → string
Gera um UUID v4 aleatório.
```fig
crypto.uuid()                # "550e8400-e29b-41d4-a716-446655440000"
```

---

## Comparação Segura

### crypto.constantTimeEqual(a, b) → bool
Comparação de strings em tempo constante (previne timing attacks).
```fig
let hash = crypto.sha256("password")
crypto.constantTimeEqual(hash, expected)   # true ou false
```

---

## Derivação de Chaves

### crypto.pbkdf2(password, salt, iterations, keyLength, algorithm?) → string
Deriva uma chave usando PBKDF2. Retorna em hexadecimal. `algorithm` padrão é `"sha256"`.
```fig
let salt = crypto.randomBytes(16)
let key = crypto.pbkdf2("mypassword", salt, 10000, 32)
print(key)   # "e3a1b2c3d4..."
```

---

## CRC

### crypto.crc32(data) → int
Calcula o CRC-32 de uma string.
```fig
crypto.crc32("hello")       # 907060870
```

---

## Resumo

| Categoria         | Funções |
|-------------------|---------|
| Hashing           | `md5`, `sha1`, `sha256`, `sha512`, `hmac` |
| Encoding/Decoding | `base64Encode`, `base64Decode`, `hexEncode`, `hexDecode` |
| Geração Aleatória | `randomBytes`, `randomInt`, `uuid` |
| Comparação        | `constantTimeEqual` |
| Derivação         | `pbkdf2` |
| CRC               | `crc32` |

**Total: 16 funções**
