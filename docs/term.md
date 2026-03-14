# Module: term

Terminal manipulation — raw mode, styles, colors, cursor, screen buffers, input, and game loops.

```fig
use term
```

---

## Raw Mode

### `term.startRaw()`

Enters raw mode — disables line buffering, echo, and canonical input. Required for key-by-key input.

```fig
term.startRaw()
# ... interactive loop ...
term.stopRaw()
```

---

### `term.stopRaw()`

Exits raw mode — restores the terminal to its original state.

---

### `term.isRaw() → bool`

Returns `true` if the terminal is currently in raw mode.

---

## Output

### `term.write(text)`

Writes text to the terminal. No newline appended.

```fig
term.write("Hello")
```

---

### `term.writeln(text)`

Like `write`, but adds a newline at the end.

---

### `term.writeAt(row, col, text)`

Moves to `(row, col)`, prints `text`, then restores cursor position.

```fig
term.writeAt(3, 10, "Score: 42")
```

---

### `term.flush()`

Flushes the stdout buffer. Useful in raw mode to force output immediately.

---

### `term.refresh()`

Forces a full terminal refresh — flushes output and redraws.

---

## Style (State-based)

Style functions set the active style. All subsequent `write`/`writeln` calls use the current style until `resetStyle()`.

### `term.fg(color)`

Sets the foreground color.

```fig
term.fg("red")
term.write("Error!")
term.resetStyle()
```

Available colors: `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`, `brightRed`, `brightGreen`, `brightYellow`, `brightBlue`, `brightMagenta`, `brightCyan`, `brightWhite`.

---

### `term.bg(color)`

Sets the background color. Same color names as `fg`.

```fig
term.bg("blue")
term.write(" STATUS ")
term.resetStyle()
```

---

### `term.bold()`

Enables bold text.

---

### `term.underline()`

Enables underlined text.

---

### `term.invert()`

Enables inverse video (swaps fg/bg).

---

### `term.resetStyle()`

Resets all active styles (colors, bold, underline, etc.) back to defaults.

---

## Style (Inline)

### `term.style(text, ...styles) → string`

Returns `text` wrapped in ANSI style codes. Does not print — returns the styled string.

```fig
let s = term.style("Error!", "red", "bold")
print(s)
```

Available styles: all colors from `fg`/`bg`, plus `bold`, `dim`, `italic`, `underline`, `blink`, `inverse`, `hidden`, `strikethrough`, `bgRed`, `bgGreen`, `bgBlue`, etc.

---

### `term.rgb(text, r, g, b) → string`

Returns text colored with a 24-bit RGB foreground.

```fig
let s = term.rgb("Sunset", 255, 140, 0)
```

---

### `term.bgRgb(text, r, g, b) → string`

Returns text with a 24-bit RGB background.

---

### `term.color256(text, code) → string`

Returns text colored with a 256-color palette code (0–255).

---

### `term.bgColor256(text, code) → string`

Returns text with a 256-color palette background.

---

### `term.strip(text) → string`

Strips all ANSI escape sequences from a string. Returns plain text.

```fig
let plain = term.strip(term.style("hi", "red"))
# plain == "hi"
```

---

## Cursor

### `term.move(row, col)`

Moves the cursor to an absolute position (1-based).

```fig
term.move(5, 10)
term.write("X")
```

---

### `term.moveUp(n)`

Moves cursor up `n` lines.

---

### `term.moveDown(n)`

Moves cursor down `n` lines.

---

### `term.moveLeft(n)`

Moves cursor left `n` columns.

---

### `term.moveRight(n)`

Moves cursor right `n` columns.

---

### `term.moveToCol(col)`

Moves cursor to column `col` on the current line (1-based).

---

### `term.saveCursor()`

Saves the current cursor position.

---

### `term.restoreCursor()`

Restores the previously saved cursor position.

---

### `term.cursorPos() → {row, col}`

Returns the current cursor position (1-based).

```fig
let pos = term.cursorPos()
print(pos.row, pos.col)
```

---

### `term.hideCursor()`

Hides the cursor.

---

### `term.showCursor()`

Makes the cursor visible.

---

## Screen

### `term.clear()`

Clears the entire screen and moves cursor to (1,1).

---

### `term.clearLine()`

Clears the current line.

---

### `term.clearDown()`

Clears from cursor to end of screen.

---

### `term.clearUp()`

Clears from cursor to beginning of screen.

---

### `term.clearLineRight()`

Clears from cursor to end of the current line.

---

### `term.clearLineLeft()`

Clears from cursor to beginning of the current line.

---

### `term.scrollUp(n)`

Scrolls the terminal content up by `n` lines.

---

### `term.scrollDown(n)`

Scrolls the terminal content down by `n` lines.

---

## Alt Screen

### `term.enterAltScreen()`

Switches to the alternate screen buffer (like vim, less, htop use).

```fig
term.enterAltScreen()
term.clear()
term.move(1, 1)
term.write("Full-screen app!")
# ...
term.exitAltScreen()
```

---

### `term.exitAltScreen()`

Returns to the main screen buffer. Restores previous content.

---

## Terminal Size

### `term.size() → {rows, cols}`

Returns the terminal dimensions.

```fig
let sz = term.size()
print("Terminal:", sz.cols, "x", sz.rows)
```

---

### `term.rows() → int`

Returns the number of rows.

---

### `term.cols() → int`

Returns the number of columns.

---

## Drawing

### `term.fillRow(row, char)`

Fills an entire row with a character.

```fig
term.fillRow(5, "─")
```

---

### `term.fillCol(col, char, startRow, endRow)`

Fills a column with a character, from `startRow` to `endRow`.

```fig
term.fillCol(40, "│", 1, 24)
```

---

### `term.fillRect(row, col, width, height, char)`

Fills a rectangular area with a character.

```fig
term.fillRect(2, 2, 20, 5, "░")
```

---

### `term.box(row, col, width, height)`

Draws a Unicode box (┌─┐│└─┘).

```fig
term.box(1, 1, 40, 10)
```

---

## Off-Screen Buffer

### `term.createBuffer(width, height) → buffer`

Creates an off-screen character buffer. Returns a buffer object with the following fields and methods:

- `buff.w` — width
- `buff.h` — height
- `buff.rows` — list of row strings
- `buff.set(row, col, char)` — set a single cell
- `buff.clear()` — clear the buffer (fill with spaces)
- `buff.fill(char)` — fill entire buffer with a character
- `buff.copy(srcBuff, destRow, destCol)` — copy another buffer into this one at position

```fig
let buff = term.createBuffer(40, 10)
buff.clear()
buff.set(1, 1, "X")
buff.set(1, 2, "O")
buff.fill(".")
```

---

### `term.drawBuffer(buff, row, col)`

Renders an off-screen buffer to the terminal at position `(row, col)`.

```fig
let buff = term.createBuffer(20, 5)
buff.clear()
buff.set(1, 1, "#")
term.drawBuffer(buff, 3, 10)
```

---

## Input

### `term.readKey() → string`

Reads a single keypress (non-blocking). Returns the key name, or `""` if no key available.

```fig
let key = term.readKey()
if key != "" {
    print("Pressed:", key)
}
```

---

### `term.readKeyBlocking() → string`

Reads a single keypress (blocking — waits until a key is pressed).

```fig
let key = term.readKeyBlocking()
# "a", "Enter", "Escape", "ArrowUp", "Ctrl+C", etc.
```

---

### `term.pollKey() → string | null`

Polls for a keypress. Returns the key name or `null` if nothing available. Like `readKey` but returns `null` instead of `""`.

---

### `term.keyPressed() → bool`

Returns `true` if a key is waiting in the input buffer (without consuming it).

```fig
if term.keyPressed() {
    let key = term.readKey()
}
```

---

## Line & Character Operations

### `term.insertLines(n)`

Inserts `n` blank lines at the cursor, pushing existing content down.

---

### `term.deleteLines(n)`

Deletes `n` lines at the cursor, pulling content up.

---

### `term.insertChars(n)`

Inserts `n` blank characters at cursor, pushing text right.

---

### `term.deleteChars(n)`

Deletes `n` characters at cursor, pulling text left.

---

## Mouse

### `term.mouseEnable()`

Enables mouse tracking. `readKey` / `pollKey` will return mouse events like `"Mouse(click, 10, 5)"`.

---

### `term.mouseDisable()`

Disables mouse tracking.

---

## Events

### `term.onKey(callback)`

Registers a callback that fires on every keypress. The callback receives the key name as argument.

```fig
term.onKey(fn(key) {
    if key == "q" {
        term.stopRaw()
        term.exitAltScreen()
    }
    term.writeAt(1, 1, "Key: " + key + "   ")
})
```

---

### `term.onResize(callback)`

Registers a callback that fires when the terminal is resized. The callback receives `{rows, cols}`.

```fig
term.onResize(fn(sz) {
    term.clear()
    term.writeAt(1, 1, "New size: " + sz.cols + "x" + sz.rows)
})
```

---

## Timing & Game Loop

### `term.sleep(ms)`

Sleeps for `ms` milliseconds.

---

### `term.now() → float`

Returns a high-resolution timestamp in milliseconds. Useful for delta-time calculations.

```fig
let t1 = term.now()
# ... game logic ...
let t2 = term.now()
let dt = t2 - t1
```

---

### `term.frameLimit(fps)`

Sleeps the remaining time to maintain a target frame rate. Call at the end of each loop iteration.

```fig
while true {
    let key = term.readKey()
    if key == "q" { break }

    # ... update & draw ...

    term.frameLimit(60)   # cap at 60 FPS
}
```

---

## Title & Bell

### `term.setTitle(text)`

Sets the terminal window title.

```fig
term.setTitle("My App v1.0")
```

---

### `term.bell()`

Triggers the terminal bell (audible or visual).

---

## Environment

### `term.isatty() → bool`

Returns `true` if stdout is connected to a terminal (not a pipe/file).

---

### `term.supportsColor() → bool`

Returns `true` if the terminal likely supports ANSI colors.

---

### `term.supportsTrueColor() → bool`

Returns `true` if the terminal supports 24-bit RGB colors.

---

### `term.envTerm() → string`

Returns the `TERM` environment variable.

---

## Quick Reference

| # | Função | Assinatura | Categoria |
|---|--------|-----------|-----------|
| 1 | `startRaw` | `()` | Raw Mode |
| 2 | `stopRaw` | `()` | Raw Mode |
| 3 | `isRaw` | `() → bool` | Raw Mode |
| 4 | `write` | `(text)` | Output |
| 5 | `writeln` | `(text)` | Output |
| 6 | `writeAt` | `(row, col, text)` | Output |
| 7 | `flush` | `()` | Output |
| 8 | `refresh` | `()` | Output |
| 9 | `fg` | `(color)` | Style (state) |
| 10 | `bg` | `(color)` | Style (state) |
| 11 | `bold` | `()` | Style (state) |
| 12 | `underline` | `()` | Style (state) |
| 13 | `invert` | `()` | Style (state) |
| 14 | `resetStyle` | `()` | Style (state) |
| 15 | `style` | `(text, ...styles) → string` | Style (inline) |
| 16 | `rgb` | `(text, r, g, b) → string` | Style (inline) |
| 17 | `bgRgb` | `(text, r, g, b) → string` | Style (inline) |
| 18 | `color256` | `(text, code) → string` | Style (inline) |
| 19 | `bgColor256` | `(text, code) → string` | Style (inline) |
| 20 | `strip` | `(text) → string` | Style (inline) |
| 21 | `move` | `(row, col)` | Cursor |
| 22 | `moveUp` | `(n)` | Cursor |
| 23 | `moveDown` | `(n)` | Cursor |
| 24 | `moveLeft` | `(n)` | Cursor |
| 25 | `moveRight` | `(n)` | Cursor |
| 26 | `moveToCol` | `(col)` | Cursor |
| 27 | `saveCursor` | `()` | Cursor |
| 28 | `restoreCursor` | `()` | Cursor |
| 29 | `cursorPos` | `() → {row, col}` | Cursor |
| 30 | `hideCursor` | `()` | Cursor |
| 31 | `showCursor` | `()` | Cursor |
| 32 | `clear` | `()` | Screen |
| 33 | `clearLine` | `()` | Screen |
| 34 | `clearDown` | `()` | Screen |
| 35 | `clearUp` | `()` | Screen |
| 36 | `clearLineRight` | `()` | Screen |
| 37 | `clearLineLeft` | `()` | Screen |
| 38 | `scrollUp` | `(n)` | Screen |
| 39 | `scrollDown` | `(n)` | Screen |
| 40 | `enterAltScreen` | `()` | Alt Screen |
| 41 | `exitAltScreen` | `()` | Alt Screen |
| 42 | `size` | `() → {rows, cols}` | Size |
| 43 | `rows` | `() → int` | Size |
| 44 | `cols` | `() → int` | Size |
| 45 | `fillRow` | `(row, char)` | Drawing |
| 46 | `fillCol` | `(col, char, start, end)` | Drawing |
| 47 | `fillRect` | `(row, col, w, h, char)` | Drawing |
| 48 | `box` | `(row, col, w, h)` | Drawing |
| 49 | `createBuffer` | `(w, h) → buffer` | Buffer |
| 50 | `drawBuffer` | `(buff, row, col)` | Buffer |
| 51 | `readKey` | `() → string` | Input |
| 52 | `readKeyBlocking` | `() → string` | Input |
| 53 | `pollKey` | `() → string \| null` | Input |
| 54 | `keyPressed` | `() → bool` | Input |
| 55 | `insertLines` | `(n)` | Line Ops |
| 56 | `deleteLines` | `(n)` | Line Ops |
| 57 | `insertChars` | `(n)` | Line Ops |
| 58 | `deleteChars` | `(n)` | Line Ops |
| 59 | `mouseEnable` | `()` | Mouse |
| 60 | `mouseDisable` | `()` | Mouse |
| 61 | `onKey` | `(callback)` | Events |
| 62 | `onResize` | `(callback)` | Events |
| 63 | `sleep` | `(ms)` | Timing |
| 64 | `now` | `() → float` | Timing |
| 65 | `frameLimit` | `(fps)` | Timing |
| 66 | `setTitle` | `(text)` | Title & Bell |
| 67 | `bell` | `()` | Title & Bell |
| 68 | `isatty` | `() → bool` | Environment |
| 69 | `supportsColor` | `() → bool` | Environment |
| 70 | `supportsTrueColor` | `() → bool` | Environment |
| 71 | `envTerm` | `() → string` | Environment |