# use date — Biblioteca de Data e Hora

Módulo builtin para manipulação de datas e horas em FigC.

```fig
use date
```

---

## Obtenção

### date.now() → int
Retorna o timestamp Unix atual em segundos.
```fig
date.now()                   # 1773619200
```

### date.nowMs() → int
Retorna o timestamp Unix atual em milissegundos.
```fig
date.nowMs()                 # 1773619200000
```

### date.today() → string
Retorna a data atual no formato `"YYYY-MM-DD"`.
```fig
date.today()                 # "2026-03-13"
```

### date.clock() → string
Retorna a hora atual no formato `"HH:MM:SS"`.
```fig
date.clock()                 # "14:30:05"
```

---

## Componentes

### date.year(timestamp?) → int
Retorna o ano. Sem argumento, usa o momento atual.
```fig
date.year()                  # 2026
date.year(1609459200)        # 2021
```

### date.month(timestamp?) → int
Retorna o mês (1–12).
```fig
date.month()                 # 3
```

### date.day(timestamp?) → int
Retorna o dia do mês (1–31).
```fig
date.day()                   # 13
```

### date.hour(timestamp?) → int
Retorna a hora (0–23).
```fig
date.hour()                  # 14
```

### date.minute(timestamp?) → int
Retorna o minuto (0–59).
```fig
date.minute()                # 30
```

### date.second(timestamp?) → int
Retorna o segundo (0–59).
```fig
date.second()                # 5
```

### date.weekday(timestamp?) → int
Retorna o dia da semana (0 = domingo, 6 = sábado).
```fig
date.weekday()               # 5  (sexta-feira)
```

### date.yearday(timestamp?) → int
Retorna o dia do ano (1–366).
```fig
date.yearday()               # 72
```

---

## Construção

### date.make(year, month, day, hour?, minute?, second?) → int
Cria um timestamp Unix a partir de componentes. `hour`, `minute` e `second` são opcionais (padrão 0).
```fig
date.make(2026, 3, 13)                  # 1773532800
date.make(2026, 3, 13, 14, 30, 0)       # 1773585000
```

---

## Formatação e Parsing

### date.format(timestamp, pattern) → string
Formata um timestamp usando um padrão. Suporta:
- `%Y` — ano 4 dígitos
- `%m` — mês 2 dígitos
- `%d` — dia 2 dígitos
- `%H` — hora 2 dígitos (24h)
- `%M` — minuto 2 dígitos
- `%S` — segundo 2 dígitos
- `%A` — nome do dia da semana
- `%B` — nome do mês
- `%%` — literal `%`
```fig
let ts = date.now()
date.format(ts, "%Y-%m-%d %H:%M:%S")    # "2026-03-13 14:30:05"
date.format(ts, "%d/%m/%Y")             # "13/03/2026"
```

### date.parse(dateString, pattern) → int
Converte uma string formatada em timestamp Unix. Suporta os mesmos especificadores.
```fig
date.parse("2026-03-13", "%Y-%m-%d")            # 1773532800
date.parse("13/03/2026 14:30", "%d/%m/%Y %H:%M") # 1773585000
```

---

## Aritmética

### date.addSeconds(timestamp, n) → int
Adiciona `n` segundos ao timestamp.
```fig
let ts = date.now()
date.addSeconds(ts, 3600)               # +1 hora
```

### date.addMinutes(timestamp, n) → int
Adiciona `n` minutos ao timestamp.
```fig
date.addMinutes(ts, 30)                 # +30 minutos
```

### date.addHours(timestamp, n) → int
Adiciona `n` horas ao timestamp.
```fig
date.addHours(ts, 2)                    # +2 horas
```

### date.addDays(timestamp, n) → int
Adiciona `n` dias ao timestamp.
```fig
date.addDays(ts, 7)                     # +1 semana
```

### date.diff(timestamp1, timestamp2) → int
Retorna a diferença em segundos entre dois timestamps (`timestamp1 - timestamp2`).
```fig
let a = date.make(2026, 3, 15)
let b = date.make(2026, 3, 13)
date.diff(a, b)                          # 172800  (2 dias)
```

### date.diffDays(timestamp1, timestamp2) → int
Retorna a diferença em dias inteiros (truncado).
```fig
date.diffDays(a, b)                      # 2
```

---

## Informação

### date.isLeapYear(year) → bool
Verifica se o ano é bissexto.
```fig
date.isLeapYear(2024)        # true
date.isLeapYear(2026)        # false
```

### date.daysInMonth(year, month) → int
Retorna o número de dias no mês.
```fig
date.daysInMonth(2026, 2)    # 28
date.daysInMonth(2024, 2)    # 29
date.daysInMonth(2026, 7)    # 31
```

### date.toUTC(timestamp) → int
Converte timestamp local para UTC.
```fig
date.toUTC(date.now())       # timestamp em UTC
```

### date.toLocal(timestamp) → int
Converte timestamp UTC para local.
```fig
date.toLocal(1773619200)     # timestamp local
```
