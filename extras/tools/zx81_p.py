#!/usr/bin/env python3
"""Writes a program of the ZX81 as a .p file, which the cassette player plays as SAVE would have written it.

usage: zx81_p.py LISTING.txt PROGRAM.p

The listing is BASIC as the ZX81 shows it, one numbered line each, such as

    10 PRINT "HELLO"
    20 GOTO 10

Keywords are written in capitals, and numbers get their hidden five-byte form. The file holds the system
variables from 4009h on, the program, an empty display file of 25 NEWLINEs and no variables.
"""
import sys

CHARS = ' ' + '\0' * 10 + '"£$:?()><=+-*/;,.0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ'
TOKENS = {0x40: 'RND', 0x41: 'INKEY$', 0x42: 'PI', 0xC0: '""', 0xC1: 'AT', 0xC2: 'TAB', 0xC4: 'CODE', 0xC5: 'VAL',
          0xC6: 'LEN', 0xC7: 'SIN', 0xC8: 'COS', 0xC9: 'TAN', 0xCA: 'ASN', 0xCB: 'ACS', 0xCC: 'ATN', 0xCD: 'LN',
          0xCE: 'EXP', 0xCF: 'INT', 0xD0: 'SQR', 0xD1: 'SGN', 0xD2: 'ABS', 0xD3: 'PEEK', 0xD4: 'USR', 0xD5: 'STR$',
          0xD6: 'CHR$', 0xD7: 'NOT', 0xD8: '**', 0xD9: 'OR', 0xDA: 'AND', 0xDB: '<=', 0xDC: '>=', 0xDD: '<>',
          0xDE: 'THEN', 0xDF: 'TO', 0xE0: 'STEP', 0xE1: 'LPRINT', 0xE2: 'LLIST', 0xE3: 'STOP', 0xE4: 'SLOW',
          0xE5: 'FAST', 0xE6: 'NEW', 0xE7: 'SCROLL', 0xE8: 'CONT', 0xE9: 'DIM', 0xEA: 'REM', 0xEB: 'FOR',
          0xEC: 'GOTO', 0xED: 'GOSUB', 0xEE: 'INPUT', 0xEF: 'LOAD', 0xF0: 'LIST', 0xF1: 'LET', 0xF2: 'PAUSE',
          0xF3: 'NEXT', 0xF4: 'POKE', 0xF5: 'PRINT', 0xF6: 'PLOT', 0xF7: 'RUN', 0xF8: 'SAVE', 0xF9: 'RAND',
          0xFA: 'IF', 0xFB: 'CLS', 0xFC: 'UNPLOT', 0xFD: 'CLEAR', 0xFE: 'RETURN', 0xFF: 'COPY'}
WORDS = sorted(((w, t) for t, w in TOKENS.items()), key=lambda x: -len(x[0]))
NEWLINE = 0x76


def number(text):
    """The five bytes of the floating point form of a number."""
    value = float(text)
    if value == 0:
        return bytes(5)
    exponent = 0
    while value >= 1:
        value /= 2
        exponent += 1
    while value < 0.5:
        value *= 2
        exponent -= 1
    mantissa = round(value * 2 ** 32) & 0x7FFFFFFF  # the top bit is always 1, and holds the sign instead
    return bytes([exponent + 128]) + mantissa.to_bytes(4, 'big')


def line(text):
    head, _, rest = text.strip().partition(' ')
    body, i, quoted = bytearray(), 0, False
    while i < len(rest):
        c = rest[i]
        if c == '"':
            quoted = not quoted
            body.append(CHARS.index(c))
            i += 1
        elif quoted:
            body.append(CHARS.index(c))
            i += 1
        elif c == ' ':
            i += 1
        elif c.isdigit() or (c == '.' and rest[i + 1:i + 2].isdigit()):
            j = i
            while j < len(rest) and (rest[j].isdigit() or rest[j] == '.'):
                j += 1
            body += bytes(CHARS.index(d) for d in rest[i:j]) + b'\x7e' + number(rest[i:j])
            i = j
        else:
            for word, token in WORDS:
                follows = rest[i + len(word):i + len(word) + 1]
                before = rest[i - 1:i]
                if rest.startswith(word, i) and not (word[0].isalpha() and before.isalpha()) and \
                        not (word[-1].isalpha() and follows.isalpha()):
                    body.append(token)
                    i += len(word)
                    if token == 0xEA:  # the rest of a REM is text
                        body += bytes(CHARS.index(d) for d in rest[i:].lstrip())
                        i = len(rest)
                    break
            else:
                body.append(CHARS.index(c))
                i += 1
    body.append(NEWLINE)
    n = int(head)
    return bytes([n >> 8, n & 255]) + len(body).to_bytes(2, 'little') + body


def program(listing):
    code = b''.join(line(t) for t in listing.splitlines() if t.strip())
    start = 0x407D
    d_file = start + len(code)
    variables = d_file + 25
    e_line = variables + 1

    def word(v):
        return v.to_bytes(2, 'little')

    system = (bytes([0]) + word(0) + word(d_file) + word(d_file + 1) + word(variables) + word(0) + word(e_line)
              + word(e_line + 4) + word(0) + word(e_line + 5) + word(e_line + 5) + bytes([0]) + word(0x405D)
              + bytes([0, 2]) + word(0) + word(0xFFFF) + bytes([0xFF, 55]) + word(d_file) + word(0) + bytes([0])
              + word(0) + word(0x0C8D) + word(0) + word(0xFFFF) + word(0) + bytes([0xBC, 33, 24, 0x40])
              + bytes(32) + bytes([NEWLINE]) + bytes(30) + bytes(2))
    assert len(system) == start - 0x4009
    return system + code + bytes([NEWLINE] * 25) + bytes([0x80])


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1]) as f:
        data = program(f.read())
    with open(sys.argv[2], 'wb') as f:
        f.write(data)
