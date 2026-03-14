/*
** fstring.c — string operations
*/

#include "fstring.h"
#include "fmem.h"

char *fig_str_concat(const char *a, const char *b) {
    size_t la = strlen(a);
    size_t lb = strlen(b);
    char *r = fig_alloc(la + lb + 1);
    memcpy(r, a, la);
    memcpy(r + la, b, lb);
    r[la + lb] = '\0';
    return r;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int write_utf8(unsigned int cp, char *out) {
    /* Reject surrogates and out-of-range code points */
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        /* Replace with U+FFFD REPLACEMENT CHARACTER */
        out[0] = (char)0xEF;
        out[1] = (char)0xBF;
        out[2] = (char)0xBD;
        return 3;
    }
    if (cp <= 0x7F) {
        out[0] = (char)cp;
        return 1;
    } else if (cp <= 0x7FF) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    } else if (cp <= 0xFFFF) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    } else if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    return 0;
}

char *fig_str_unescape(const char *s, int len) {
    char *buf = fig_alloc(len * 4 + 1);  /* worst case for utf8 */
    int j = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] == '\\' && i + 1 < len) {
            i++;
            switch (s[i]) {
                case 'n': buf[j++] = '\n'; break;
                case 't': buf[j++] = '\t'; break;
                case 'r': buf[j++] = '\r'; break;
                case '\\': buf[j++] = '\\'; break;
                case '\'': buf[j++] = '\''; break;
                case '"': buf[j++] = '"'; break;
                case '0': buf[j++] = '\0'; break;
                case 'x': {
                    /* \xHH */
                    if (i + 2 < len) {
                        int h1 = hexval(s[i+1]);
                        int h2 = hexval(s[i+2]);
                        if (h1 >= 0 && h2 >= 0) {
                            buf[j++] = (char)((h1 << 4) | h2);
                            i += 2;
                        } else {
                            buf[j++] = '\\';
                            buf[j++] = 'x';
                        }
                    } else {
                        buf[j++] = '\\';
                        buf[j++] = 'x';
                    }
                    break;
                }
                case 'u': {
                    /* \uNNNN */
                    if (i + 4 < len) {
                        int h1 = hexval(s[i+1]);
                        int h2 = hexval(s[i+2]);
                        int h3 = hexval(s[i+3]);
                        int h4 = hexval(s[i+4]);
                        if (h1 >= 0 && h2 >= 0 && h3 >= 0 && h4 >= 0) {
                            unsigned int cp = (h1 << 12) | (h2 << 8) | (h3 << 4) | h4;
                            if (cp >= 0xD800 && cp <= 0xDFFF) {
                                /* Surrogate: replace with U+FFFD */
                                j += write_utf8(0xFFFD, buf + j);
                            } else {
                                j += write_utf8(cp, buf + j);
                            }
                            i += 4;
                        } else {
                            buf[j++] = '\\';
                            buf[j++] = 'u';
                        }
                    } else {
                        buf[j++] = '\\';
                        buf[j++] = 'u';
                    }
                    break;
                }
                default: {
                    /* \NNN octal */
                    if (s[i] >= '0' && s[i] <= '7') {
                        int val = s[i] - '0';
                        if (i + 1 < len && s[i+1] >= '0' && s[i+1] <= '7') {
                            val = val * 8 + (s[++i] - '0');
                            if (i + 1 < len && s[i+1] >= '0' && s[i+1] <= '7') {
                                val = val * 8 + (s[++i] - '0');
                            }
                        }
                        if (val > 255) val = 255;
                        buf[j++] = (char)val;
                    } else {
                        buf[j++] = '\\';
                        buf[j++] = s[i];
                    }
                    break;
                }
            }
        } else {
            buf[j++] = s[i];
        }
    }
    buf[j] = '\0';
    return buf;
}
