/* A small BASIC with integers of 32 bits, that keeps its programs as text and saves them on the card.

   Statements: PRINT (or ?), LET, INPUT, IF ... THEN, GOTO, GOSUB, RETURN, FOR ... TO ... STEP, NEXT, DIM,
   POKE, REM (or '), END, STOP, and several on a line with ':'. Commands: RUN, LIST, NEW, SAVE "NAME", LOAD "NAME",
   DIR, DEL "NAME", FORMAT and BYE, which goes back to the monitor. Variables are A to Z; DIM gives each an array
   too. Functions: ABS, RND, PEEK, CHR$ (in PRINT) and TICKS, the hundredths of a second since the reset.
   Operators: + - * / MOD, = <> < > <= >=, AND OR NOT. Control-C stops a program. */
#ifndef BASIC_H
#define BASIC_H

#include "fat.h"

#define PROGRAM_SIZE 16384
#define ARRAY_SIZE 4096
#define NOINIT __attribute__((section(".noinit")))

static NOINIT u8 program[PROGRAM_SIZE]; /* lines: number (2 bytes), length (1), text */
static u32 program_end;
static long vars[26];
static NOINIT long array_cells[ARRAY_SIZE];
static long *arrays[26];
static u16 array_length[26];
static u32 array_used;
static u32 seed = 12345;

static const char *p;   /* where the interpreter reads */
static u32 line_at;     /* offset of the line running, or ~0 for a direct command */
static int error;       /* set by an error: the statement stops */
static int running;
static int jumped;      /* a statement went to the start of another line */
static const char *error_text;

struct loop { int var; long limit, step; u32 line; const char *at; };
static struct loop loops[16];
static int loop_depth;
static struct { u32 line; const char *at; } returns[32];
static int return_depth;

static void fail(const char *what) {
    if (!error)
        error = 1, error_text = what;
}

static void skip(void) {
    while (*p == ' ')
        p++;
}

/* The keyword at p, which is then passed. */
static int word(const char *w) {
    skip();
    int n = 0;
    while (w[n] && p[n] == w[n])
        n++;
    if (w[n])
        return 0;
    p += n;
    return 1;
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_letter(char c) { return c >= 'A' && c <= 'Z'; }

/* ---- expressions */
static long expression(void);

static long *variable(void) {
    skip();
    if (!is_letter(*p)) {
        fail("SYNTAX");
        return &vars[0];
    }
    int v = *p++ - 'A';
    while (is_letter(*p) || is_digit(*p)) /* longer names are their first letter */
        p++;
    skip();
    if (*p == '(') {
        p++;
        long i = expression();
        if (!word(")"))
            fail("SYNTAX");
        if (!arrays[v] || i < 0 || i >= array_length[v]) {
            fail("SUBSCRIPT");
            return &vars[0];
        }
        return &arrays[v][i];
    }
    return &vars[v];
}

static long factor(void) {
    skip();
    if (*p == '(') {
        p++;
        long v = expression();
        if (!word(")"))
            fail("SYNTAX");
        return v;
    }
    if (is_digit(*p)) {
        long v = 0;
        while (is_digit(*p))
            v = v * 10 + (*p++ - '0');
        return v;
    }
    if (*p == '&' && p[1] == 'H') {
        long v = 0;
        for (p += 2;; p++) {
            int d = is_digit(*p) ? *p - '0' : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
            if (d < 0)
                break;
            v = v * 16 + d;
        }
        return v;
    }
    if (word("-"))
        return -factor();
    if (word("NOT"))
        return factor() ? 0 : -1;
    if (word("ABS(")) {
        long v = expression();
        word(")");
        return v < 0 ? -v : v;
    }
    if (word("RND(")) {
        long n = expression();
        word(")");
        seed = seed * 1103515245 + 12345;
        return n > 0 ? (long)((seed >> 8) % (u32)n) + 1 : 0;
    }
    if (word("PEEK(")) {
        long a = expression();
        word(")");
        return *(volatile u8 *)a;
    }
    if (word("TICKS"))
        return ticks;
    return *variable();
}

static long term(void) {
    long v = factor();
    for (;;) {
        if (word("*"))
            v *= factor();
        else if (word("/") || word("MOD")) {
            int mod = p[-1] == 'D';
            long d = factor();
            if (!d) {
                fail("DIVISION BY ZERO");
                return 0;
            }
            v = mod ? v % d : v / d;
        } else
            return v;
    }
}

static long sum(void) {
    long v = term();
    for (;;) {
        if (word("+"))
            v += term();
        else if (word("-"))
            v -= term();
        else
            return v;
    }
}

static long comparison(void) {
    long v = sum();
    for (;;) {
        if (word("<>"))
            v = v != sum() ? -1 : 0;
        else if (word("<="))
            v = v <= sum() ? -1 : 0;
        else if (word(">="))
            v = v >= sum() ? -1 : 0;
        else if (word("<"))
            v = v < sum() ? -1 : 0;
        else if (word(">"))
            v = v > sum() ? -1 : 0;
        else if (word("="))
            v = v == sum() ? -1 : 0;
        else
            return v;
    }
}

static long conjunction(void) {
    long v = comparison();
    while (word("AND"))
        v &= comparison();
    return v;
}

static long expression(void) {
    long v = conjunction();
    while (word("OR"))
        v |= conjunction();
    return v;
}

/* ---- the program */
static u16 line_number(u32 at) { return program[at] << 8 | program[at + 1]; }
static u32 next_line(u32 at) { return at + 3 + program[at + 2]; }

static u32 find_line(u16 n) {
    u32 at = 0;
    while (at < program_end && line_number(at) < n)
        at = next_line(at);
    return at;
}

/* Puts a line in its place, replacing the one with its number; a number alone deletes it. */
static void enter_line(u16 n, const char *text) {
    while (*text == ' ')
        text++;
    u32 at = find_line(n);
    if (at < program_end && line_number(at) == n) {
        u32 next = next_line(at);
        memcpy(program + at, program + next, program_end - next);
        program_end -= next - at;
    }
    u32 length = 0;
    while (text[length])
        length++;
    if (!length)
        return;
    if (length > 255 || program_end + length + 3 > PROGRAM_SIZE) {
        puts_("?OUT OF MEMORY\r\n");
        return;
    }
    for (u32 i = program_end; i > at; i--)
        program[i - 1 + length + 3] = program[i - 1];
    program[at] = n >> 8, program[at + 1] = n, program[at + 2] = length;
    memcpy(program + at + 3, text, length);
    program_end += length + 3;
}

static void clear_variables(void) {
    memset(vars, 0, sizeof vars);
    memset(arrays, 0, sizeof arrays);
    array_used = 0;
    loop_depth = return_depth = 0;
}

/* The text of the program as LIST shows it, and as SAVE writes it. */
static u32 program_text(char *out, u32 room) {
    u32 n = 0;
    for (u32 at = 0; at < program_end; at = next_line(at)) {
        char digits[8];
        int k = 0;
        for (u16 v = line_number(at); v || !k; v /= 10)
            digits[k++] = '0' + v % 10;
        if (n + k + program[at + 2] + 3 > room)
            break;
        while (k)
            out[n++] = digits[--k];
        out[n++] = ' ';
        memcpy(out + n, program + at + 3, program[at + 2]);
        n += program[at + 2];
        out[n++] = '\r', out[n++] = '\n';
    }
    return n;
}

static void list(u16 from, u16 to) {
    for (u32 at = find_line(from); at < program_end && line_number(at) <= to; at = next_line(at)) {
        put_number(line_number(at));
        putch(' ');
        for (int i = 0; i < program[at + 2]; i++)
            putch(program[at + 3 + i]);
        puts_("\r\n");
        if (stopped())
            break;
    }
}

/* The text of the line at `at`, ended by its length: copied, so that it ends in a zero. */
static NOINIT char line_buffer[260];
static void enter_text(u32 at) {
    memcpy(line_buffer, program + at + 3, program[at + 2]);
    line_buffer[program[at + 2]] = 0;
    p = line_buffer;
    line_at = at;
}

static void go_to(u16 n) {
    u32 at = find_line(n);
    if (at >= program_end || line_number(at) != n) {
        fail("UNDEFINED LINE");
        return;
    }
    enter_text(at);
    running = jumped = 1;
}

/* A file name in quotes, copied to `name`. */
static int file_name(char *name) {
    skip();
    if (*p != '"')
        return 0;
    p++;
    int n = 0;
    while (*p && *p != '"' && n < 12)
        name[n++] = *p++;
    name[n] = 0;
    if (*p == '"')
        p++;
    return n > 0;
}

static NOINIT char text_buffer[PROGRAM_SIZE + 2048];

static void load(const char *name) {
    long n = load_file(name, (u8 *)text_buffer, sizeof text_buffer - 1);
    if (n < 0) {
        fail("FILE NOT FOUND");
        return;
    }
    text_buffer[n] = 0;
    program_end = 0;
    clear_variables();
    for (char *s = text_buffer; *s;) {
        char *e = s;
        while (*e && *e != '\r' && *e != '\n')
            e++;
        char end = *e;
        *e = 0;
        u16 number = 0;
        char *t = s;
        while (is_digit(*t))
            number = number * 10 + (*t++ - '0');
        if (t != s)
            enter_line(number, t);
        s = end ? e + 1 : e;
    }
}

static int need_card(void) {
    if (!mounted && !mount()) {
        fail("NO FILE SYSTEM: FORMAT THE CARD");
        return 0;
    }
    return 1;
}

/* ---- statements */
static int quit;

static void print(void) {
    int newline = 1;
    for (;;) {
        skip();
        if (!*p || *p == ':' || (p[0] == 'E' && p[1] == 'L' && p[2] == 'S' && p[3] == 'E'))
            break;
        newline = 1;
        if (*p == '"') {
            for (p++; *p && *p != '"'; p++)
                putch(*p);
            if (*p)
                p++;
        } else {
            const int character = word("CHR$(");
            const long v = expression();
            if (character && !word(")"))
                fail("SYNTAX");
            if (error)
                return;
            if (character)
                putch(v);
            else
                put_number(v);
        }
        if (word(";"))
            newline = 0;
        else if (word(",")) {
            putch('\t');
            newline = 0;
        } else
            break;
    }
    if (newline)
        puts_("\r\n");
}

static void read_line(char *buf, int room);

static void input(void) {
    skip();
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++)
            putch(*p);
        if (*p)
            p++;
        word(";");
    }
    do {
        long *v = variable();
        if (error)
            return;
        char buf[40];
        puts_("? ");
        read_line(buf, sizeof buf);
        const char *s = buf;
        int negative = *s == '-';
        if (negative)
            s++;
        long n = 0;
        while (is_digit(*s))
            n = n * 10 + (*s++ - '0');
        *v = negative ? -n : n;
    } while (word(","));
}

static void statement(void);

static void statement(void) {
    skip();
    if (word("PRINT") || word("?"))
        print();
    else if (word("REM") || word("'"))
        while (*p)
            p++;
    else if (word("IF")) {
        long v = expression();
        if (!word("THEN"))
            fail("SYNTAX");
        if (error)
            return;
        if (v) {
            skip();
            if (is_digit(*p))
                go_to(expression());
            else
                statement();
        } else
            while (*p)
                p++;
    } else if (word("GOTO"))
        go_to(expression());
    else if (word("GOSUB")) {
        long n = expression();
        if (return_depth == 32) {
            fail("TOO MANY GOSUBS");
            return;
        }
        returns[return_depth].line = line_at, returns[return_depth].at = p;
        return_depth++;
        go_to(n);
    } else if (word("RETURN")) {
        if (!return_depth) {
            fail("RETURN WITHOUT GOSUB");
            return;
        }
        return_depth--;
        enter_text(returns[return_depth].line);
        p = line_buffer + (returns[return_depth].at - line_buffer);
    } else if (word("FORMAT")) {
        if (!format())
            fail("NO CARD");
    } else if (word("FOR")) { /* after FORMAT, which begins with FOR */
        skip();
        int var = *p - 'A';
        long *v = variable();
        if (!word("="))
            fail("SYNTAX");
        *v = expression();
        if (!word("TO"))
            fail("SYNTAX");
        long limit = expression(), step = word("STEP") ? expression() : 1;
        if (error)
            return;
        if (loop_depth == 16) {
            fail("TOO MANY FORS");
            return;
        }
        loops[loop_depth++] = (struct loop){var, limit, step, line_at, p};
    } else if (word("NEXT")) {
        skip();
        if (is_letter(*p)) {
            int var = *p++ - 'A';
            while (loop_depth && loops[loop_depth - 1].var != var)
                loop_depth--;
        }
        if (!loop_depth) {
            fail("NEXT WITHOUT FOR");
            return;
        }
        struct loop *l = &loops[loop_depth - 1];
        vars[l->var] += l->step;
        if (l->step >= 0 ? vars[l->var] <= l->limit : vars[l->var] >= l->limit) {
            if (l->line != line_at)
                enter_text(l->line);
            p = line_buffer + (l->at - line_buffer);
        } else
            loop_depth--;
    } else if (word("DIM")) {
        do {
            skip();
            if (!is_letter(*p)) {
                fail("SYNTAX");
                return;
            }
            int v = *p++ - 'A';
            if (!word("("))
                fail("SYNTAX");
            long n = expression() + 1;
            word(")");
            if (error)
                return;
            if (n < 1 || array_used + n > ARRAY_SIZE) {
                fail("OUT OF MEMORY");
                return;
            }
            arrays[v] = array_cells + array_used;
            array_length[v] = n;
            memset(arrays[v], 0, n * sizeof(long));
            array_used += n;
        } while (word(","));
    } else if (word("POKE")) {
        long a = expression();
        if (!word(","))
            fail("SYNTAX");
        long v = expression();
        if (!error)
            *(volatile u8 *)a = v;
    } else if (word("INPUT"))
        input();
    else if (word("END") || word("STOP"))
        running = 0, line_at = ~0UL, p = "";
    else if (word("RUN")) {
        clear_variables();
        if (program_end) {
            enter_text(0);
            running = jumped = 1;
        }
    } else if (word("LIST")) {
        long from = 0, to = 65535;
        skip();
        if (is_digit(*p))
            from = to = expression();
        if (word("-"))
            to = is_digit(*p) ? expression() : 65535;
        list(from, to);
    } else if (word("NEW")) {
        program_end = 0;
        clear_variables();
    } else if (word("SAVE")) {
        char name[13];
        if (!file_name(name))
            fail("SYNTAX");
        else if (need_card() && !save_file(name, (u8 *)text_buffer, program_text(text_buffer, sizeof text_buffer)))
            fail("DISK FULL");
    } else if (word("LOAD")) {
        char name[13];
        if (!file_name(name))
            fail("SYNTAX");
        else if (need_card())
            load(name);
    } else if (word("DIR")) {
        if (need_card())
            list_files();
    } else if (word("DEL")) {
        char name[13];
        if (!file_name(name))
            fail("SYNTAX");
        else if (need_card() && !delete_file(name))
            fail("FILE NOT FOUND");
    } else if (word("BYE"))
        quit = 1;
    else {
        word("LET");
        long *v = variable();
        if (!word("="))
            fail("SYNTAX");
        long n = expression();
        if (!error)
            *v = n;
    }
}

/* Runs a line typed, then the program when it was RUN, until its end, an error or control-C. */
static void execute(const char *text) {
    error = 0;
    running = 0;
    line_at = ~0UL;
    p = text;
    for (;;) {
        jumped = 0;
        statement();
        if (error || quit)
            break;
        if (jumped)
            continue;
        skip();
        if (*p == ':') {
            p++;
            continue;
        }
        if (*p) {
            fail("SYNTAX");
            break;
        }
        if (!running || line_at == ~0UL)
            break;
        if (stopped()) {
            puts_("BREAK IN ");
            put_number(line_number(line_at));
            puts_("\r\n");
            return;
        }
        u32 next = next_line(line_at);
        if (next >= program_end)
            break;
        enter_text(next);
    }
    if (error) {
        puts_("?");
        puts_(error_text);
        if (running && line_at != ~0UL) {
            puts_(" IN ");
            put_number(line_number(line_at));
        }
        puts_("\r\n");
    }
}

static void basic(void) {
    static char line[256];
    puts_("BASIC: integers, A to Z. SAVE, LOAD, DIR and FORMAT use the card. BYE ends.\r\n");
    mount();
    quit = 0;
    puts_("OK\r\n");
    while (!quit) {
        read_line(line, sizeof line);
        /* capitals, outside quotes */
        for (int i = 0, quoted = 0; line[i]; i++) {
            if (line[i] == '"')
                quoted = !quoted;
            else if (!quoted && line[i] >= 'a' && line[i] <= 'z')
                line[i] -= 32;
        }
        const char *s = line;
        while (*s == ' ')
            s++;
        if (is_digit(*s)) {
            u16 n = 0;
            while (is_digit(*s))
                n = n * 10 + (*s++ - '0');
            enter_line(n, s);
            continue;
        }
        if (*s) {
            execute(s);
            if (!quit)
                puts_("OK\r\n");
        }
    }
}

#endif
