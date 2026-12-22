/*
 * Cardboard Engine - developer console with commands, cvars and history.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>

#define CE_CONSOLE_MAX_NAME 32
#define CE_CONSOLE_MAX_COMMANDS 64
#define CE_CONSOLE_MAX_CVARS 64
#define CE_CONSOLE_MAX_LINES 256
#define CE_CONSOLE_LINE_LEN 256
#define CE_CONSOLE_MAX_HISTORY 64
#define CE_CONSOLE_MAX_TOKENS 24
#define CE_CONSOLE_TOKEN_LEN 192
#define CE_CONSOLE_STRING_LEN 256

typedef struct ce_console_command {
    bool used;
    char name[CE_CONSOLE_MAX_NAME];
    char help[128];
    ce_console_command_fn fn;
    void *user;
} ce_console_command;

typedef struct ce_console_cvar {
    bool used;
    char name[CE_CONSOLE_MAX_NAME];
    char help[96];
    ce_cvar_type type;
    bool bool_value;
    int int_value;
    float float_value;
    char string_value[CE_CONSOLE_STRING_LEN];
} ce_console_cvar;

typedef struct ce_console_line {
    ce_log_level level;
    char text[CE_CONSOLE_LINE_LEN];
} ce_console_line;

struct ce_console {
    ce_console_command commands[CE_CONSOLE_MAX_COMMANDS];
    ce_console_cvar cvars[CE_CONSOLE_MAX_CVARS];
    ce_console_line lines[CE_CONSOLE_MAX_LINES];
    int line_head;
    int line_count;
    char history[CE_CONSOLE_MAX_HISTORY][CE_CONSOLE_LINE_LEN];
    int history_count;
    int history_pos;
    char last_error[CE_CONSOLE_LINE_LEN];
};

static bool console_finite(float value)
{
    return isfinite(value);
}

static bool normalize_name(const char *input, char *out, size_t out_size)
{
    if (input == NULL || out == NULL || out_size < 2)
        return false;
    while (*input == ' ' || *input == '\t')
        ++input;
    const char *end = input + strlen(input);
    while (end > input && (end[-1] == ' ' || end[-1] == '\t'))
        --end;
    size_t length = (size_t)(end - input);
    if (length == 0 || length >= out_size)
        return false;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)input[i];
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
              c == '.'))
            return false;
        out[i] = (char)c;
    }
    out[length] = '\0';
    return true;
}

static void set_error(ce_console *console, const char *message)
{
    snprintf(console->last_error, sizeof(console->last_error), "%s", message);
}

static ce_console_command *find_command(ce_console *console, const char *name)
{
    char normalized[CE_CONSOLE_MAX_NAME];
    if (!normalize_name(name, normalized, sizeof(normalized)))
        return NULL;
    for (int i = 0; i < CE_CONSOLE_MAX_COMMANDS; ++i)
        if (console->commands[i].used && strcmp(console->commands[i].name, normalized) == 0)
            return &console->commands[i];
    return NULL;
}

static const ce_console_command *find_command_const(const ce_console *console,
                                                     const char *name)
{
    return find_command((ce_console *)console, name);
}

static ce_console_cvar *find_cvar(ce_console *console, const char *name)
{
    char normalized[CE_CONSOLE_MAX_NAME];
    if (!normalize_name(name, normalized, sizeof(normalized)))
        return NULL;
    for (int i = 0; i < CE_CONSOLE_MAX_CVARS; ++i)
        if (console->cvars[i].used && strcmp(console->cvars[i].name, normalized) == 0)
            return &console->cvars[i];
    return NULL;
}

static const ce_console_cvar *find_cvar_const(const ce_console *console, const char *name)
{
    return find_cvar((ce_console *)console, name);
}

/* --- output log ----------------------------------------------------------- */

void ce_console_print(ce_console *console, ce_log_level level, const char *text)
{
    if (console == NULL || text == NULL)
        return;
    if (level != CE_LOG_INFO && level != CE_LOG_WARN && level != CE_LOG_ERROR)
        level = CE_LOG_INFO;
    const char *cursor = text;
    for (;;) {
        const char *newline = strchr(cursor, '\n');
        size_t length = newline != NULL ? (size_t)(newline - cursor) : strlen(cursor);
        while (length > 0 && cursor[length - 1] == '\r')
            --length;
        if (length >= CE_CONSOLE_LINE_LEN)
            length = CE_CONSOLE_LINE_LEN - 1;
        int index;
        if (console->line_count < CE_CONSOLE_MAX_LINES) {
            index = (console->line_head + console->line_count) % CE_CONSOLE_MAX_LINES;
            ++console->line_count;
        } else {
            console->line_head = (console->line_head + 1) % CE_CONSOLE_MAX_LINES;
            index = (console->line_head + console->line_count - 1) % CE_CONSOLE_MAX_LINES;
        }
        ce_console_line *line = &console->lines[index];
        line->level = level;
        memcpy(line->text, cursor, length);
        line->text[length] = '\0';
        if (newline == NULL)
            break;
        cursor = newline + 1;
    }
}

int ce_console_line_count(const ce_console *console)
{
    return console != NULL ? console->line_count : 0;
}

const char *ce_console_line_at(const ce_console *console, int index)
{
    if (console == NULL || index < 0 || index >= console->line_count)
        return NULL;
    int slot = (console->line_head + index) % CE_CONSOLE_MAX_LINES;
    return console->lines[slot].text;
}

ce_log_level ce_console_line_level_at(const ce_console *console, int index)
{
    if (console == NULL || index < 0 || index >= console->line_count)
        return CE_LOG_INFO;
    int slot = (console->line_head + index) % CE_CONSOLE_MAX_LINES;
    return console->lines[slot].level;
}

void ce_console_clear_output(ce_console *console)
{
    if (console == NULL)
        return;
    console->line_head = 0;
    console->line_count = 0;
}

/* --- history -------------------------------------------------------------- */

static void record_history(ce_console *console, const char *line)
{
    const char *start = line;
    while (*start == ' ' || *start == '\t')
        ++start;
    const char *end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
        --end;
    size_t length = (size_t)(end - start);
    if (length == 0)
        return;
    if (length >= CE_CONSOLE_LINE_LEN)
        length = CE_CONSOLE_LINE_LEN - 1;
    char buffer[CE_CONSOLE_LINE_LEN];
    memcpy(buffer, start, length);
    buffer[length] = '\0';
    if (console->history_count > 0 &&
        strcmp(console->history[console->history_count - 1], buffer) == 0) {
        console->history_pos = console->history_count;
        return;
    }
    if (console->history_count == CE_CONSOLE_MAX_HISTORY) {
        memmove(console->history[0], console->history[1],
                (size_t)(CE_CONSOLE_MAX_HISTORY - 1) * CE_CONSOLE_LINE_LEN);
        console->history_count = CE_CONSOLE_MAX_HISTORY - 1;
    }
    memcpy(console->history[console->history_count], buffer, length + 1);
    ++console->history_count;
    console->history_pos = console->history_count;
}

int ce_console_history_count(const ce_console *console)
{
    return console != NULL ? console->history_count : 0;
}

const char *ce_console_history_at(const ce_console *console, int index)
{
    if (console == NULL || index < 0 || index >= console->history_count)
        return NULL;
    return console->history[index];
}

const char *ce_console_history_step(ce_console *console, int direction)
{
    if (console == NULL || console->history_count <= 0 || direction == 0)
        return NULL;
    if (console->history_pos < 0)
        console->history_pos = 0;
    if (console->history_pos > console->history_count)
        console->history_pos = console->history_count;
    int step = direction < 0 ? -1 : 1;
    int next = console->history_pos + step;
    if (next < 0 || next >= console->history_count)
        return NULL;
    console->history_pos = next;
    return console->history[next];
}

/* --- commands ------------------------------------------------------------- */

bool ce_console_register(ce_console *console, const char *name, const char *help,
                         ce_console_command_fn fn, void *user)
{
    if (console == NULL || fn == NULL)
        return false;
    char normalized[CE_CONSOLE_MAX_NAME];
    if (!normalize_name(name, normalized, sizeof(normalized)))
        return false;
    if (find_command(console, normalized) != NULL)
        return false;
    for (int i = 0; i < CE_CONSOLE_MAX_COMMANDS; ++i) {
        ce_console_command *command = &console->commands[i];
        if (command->used)
            continue;
        command->used = true;
        snprintf(command->name, sizeof(command->name), "%s", normalized);
        snprintf(command->help, sizeof(command->help), "%s", help != NULL ? help : "");
        command->fn = fn;
        command->user = user;
        return true;
    }
    return false;
}

bool ce_console_unregister(ce_console *console, const char *name)
{
    if (console == NULL)
        return false;
    ce_console_command *command = find_command(console, name);
    if (command == NULL)
        return false;
    memset(command, 0, sizeof(*command));
    return true;
}

bool ce_console_command_exists(const ce_console *console, const char *name)
{
    if (console == NULL)
        return false;
    return find_command_const(console, name) != NULL;
}

int ce_console_command_count(const ce_console *console)
{
    if (console == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < CE_CONSOLE_MAX_COMMANDS; ++i)
        if (console->commands[i].used)
            ++count;
    return count;
}

const char *ce_console_command_name_at(const ce_console *console, int index)
{
    if (console == NULL || index < 0)
        return NULL;
    int seen = 0;
    for (int i = 0; i < CE_CONSOLE_MAX_COMMANDS; ++i) {
        if (!console->commands[i].used)
            continue;
        if (seen == index)
            return console->commands[i].name;
        ++seen;
    }
    return NULL;
}

const char *ce_console_command_help(const ce_console *console, const char *name)
{
    if (console == NULL)
        return NULL;
    const ce_console_command *command = find_command_const(console, name);
    return command != NULL ? command->help : NULL;
}

/* --- cvars ---------------------------------------------------------------- */

static ce_console_cvar *register_cvar(ce_console *console, const char *name,
                                      const char *help, ce_cvar_type type)
{
    if (console == NULL)
        return NULL;
    char normalized[CE_CONSOLE_MAX_NAME];
    if (!normalize_name(name, normalized, sizeof(normalized)))
        return NULL;
    if (find_cvar(console, normalized) != NULL)
        return NULL;
    for (int i = 0; i < CE_CONSOLE_MAX_CVARS; ++i) {
        ce_console_cvar *cvar = &console->cvars[i];
        if (cvar->used)
            continue;
        memset(cvar, 0, sizeof(*cvar));
        cvar->used = true;
        snprintf(cvar->name, sizeof(cvar->name), "%s", normalized);
        snprintf(cvar->help, sizeof(cvar->help), "%s", help != NULL ? help : "");
        cvar->type = type;
        return cvar;
    }
    return NULL;
}

bool ce_console_cvar_register_bool(ce_console *console, const char *name,
                                   bool default_value, const char *help)
{
    ce_console_cvar *cvar = register_cvar(console, name, help, CE_CVAR_BOOL);
    if (cvar == NULL)
        return false;
    cvar->bool_value = default_value;
    return true;
}

bool ce_console_cvar_register_int(ce_console *console, const char *name,
                                  int default_value, const char *help)
{
    ce_console_cvar *cvar = register_cvar(console, name, help, CE_CVAR_INT);
    if (cvar == NULL)
        return false;
    cvar->int_value = default_value;
    return true;
}

bool ce_console_cvar_register_float(ce_console *console, const char *name,
                                    float default_value, const char *help)
{
    if (!console_finite(default_value))
        return false;
    ce_console_cvar *cvar = register_cvar(console, name, help, CE_CVAR_FLOAT);
    if (cvar == NULL)
        return false;
    cvar->float_value = default_value;
    return true;
}

bool ce_console_cvar_register_string(ce_console *console, const char *name,
                                     const char *default_value, const char *help)
{
    ce_console_cvar *cvar = register_cvar(console, name, help, CE_CVAR_STRING);
    if (cvar == NULL)
        return false;
    snprintf(cvar->string_value, sizeof(cvar->string_value), "%s",
             default_value != NULL ? default_value : "");
    return true;
}

bool ce_console_cvar_exists(const ce_console *console, const char *name)
{
    return console != NULL && find_cvar_const(console, name) != NULL;
}

bool ce_console_cvar_type_of(const ce_console *console, const char *name,
                             ce_cvar_type *type_out)
{
    if (console == NULL)
        return false;
    const ce_console_cvar *cvar = find_cvar_const(console, name);
    if (cvar == NULL)
        return false;
    if (type_out != NULL)
        *type_out = cvar->type;
    return true;
}

bool ce_console_cvar_get_bool(const ce_console *console, const char *name, bool *out)
{
    if (console == NULL)
        return false;
    const ce_console_cvar *cvar = find_cvar_const(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_BOOL)
        return false;
    if (out != NULL)
        *out = cvar->bool_value;
    return true;
}

bool ce_console_cvar_get_int(const ce_console *console, const char *name, int *out)
{
    if (console == NULL)
        return false;
    const ce_console_cvar *cvar = find_cvar_const(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_INT)
        return false;
    if (out != NULL)
        *out = cvar->int_value;
    return true;
}

bool ce_console_cvar_get_float(const ce_console *console, const char *name, float *out)
{
    if (console == NULL)
        return false;
    const ce_console_cvar *cvar = find_cvar_const(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_FLOAT)
        return false;
    if (out != NULL)
        *out = cvar->float_value;
    return true;
}

const char *ce_console_cvar_get_string(const ce_console *console, const char *name)
{
    if (console == NULL)
        return NULL;
    const ce_console_cvar *cvar = find_cvar_const(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_STRING)
        return NULL;
    return cvar->string_value;
}

bool ce_console_cvar_set_bool(ce_console *console, const char *name, bool value)
{
    if (console == NULL)
        return false;
    ce_console_cvar *cvar = find_cvar(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_BOOL)
        return false;
    cvar->bool_value = value;
    return true;
}

bool ce_console_cvar_set_int(ce_console *console, const char *name, int value)
{
    if (console == NULL)
        return false;
    ce_console_cvar *cvar = find_cvar(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_INT)
        return false;
    cvar->int_value = value;
    return true;
}

bool ce_console_cvar_set_float(ce_console *console, const char *name, float value)
{
    if (console == NULL || !console_finite(value))
        return false;
    ce_console_cvar *cvar = find_cvar(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_FLOAT)
        return false;
    cvar->float_value = value;
    return true;
}

bool ce_console_cvar_set_string(ce_console *console, const char *name, const char *value)
{
    if (console == NULL || value == NULL)
        return false;
    ce_console_cvar *cvar = find_cvar(console, name);
    if (cvar == NULL || cvar->type != CE_CVAR_STRING)
        return false;
    snprintf(cvar->string_value, sizeof(cvar->string_value), "%s", value);
    return true;
}

static bool case_equal(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool ce_console_cvar_parse(ce_console *console, const char *name,
                           const char *value_text)
{
    if (console == NULL || value_text == NULL) {
        if (console != NULL)
            set_error(console, "invalid cvar value");
        return false;
    }
    ce_console_cvar *cvar = find_cvar(console, name);
    if (cvar == NULL) {
        char message[CE_CONSOLE_LINE_LEN];
        snprintf(message, sizeof(message), "unknown cvar '%s'", name != NULL ? name : "");
        set_error(console, message);
        return false;
    }
    const char *start = value_text;
    while (*start == ' ' || *start == '\t')
        ++start;
    const char *end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
        --end;
    size_t length = (size_t)(end - start);
    char buffer[CE_CONSOLE_STRING_LEN];
    if (length >= sizeof(buffer))
        length = sizeof(buffer) - 1;
    memcpy(buffer, start, length);
    buffer[length] = '\0';
    bool ok = false;
    if (cvar->type == CE_CVAR_BOOL) {
        if (case_equal(buffer, "true") || case_equal(buffer, "1") ||
            case_equal(buffer, "on") || case_equal(buffer, "yes")) {
            cvar->bool_value = true;
            ok = true;
        } else if (case_equal(buffer, "false") || case_equal(buffer, "0") ||
                   case_equal(buffer, "off") || case_equal(buffer, "no")) {
            cvar->bool_value = false;
            ok = true;
        }
    } else if (cvar->type == CE_CVAR_INT) {
        if (buffer[0] != '\0') {
            char *parse_end = NULL;
            errno = 0;
            long parsed = strtol(buffer, &parse_end, 10);
            if (errno == 0 && parse_end != NULL && *parse_end == '\0' &&
                parsed >= -2147483647L && parsed <= 2147483647L) {
                cvar->int_value = (int)parsed;
                ok = true;
            }
        }
    } else if (cvar->type == CE_CVAR_FLOAT) {
        if (buffer[0] != '\0') {
            char *parse_end = NULL;
            errno = 0;
            float parsed = strtof(buffer, &parse_end);
            if (errno == 0 && parse_end != NULL && *parse_end == '\0' &&
                console_finite(parsed)) {
                cvar->float_value = parsed;
                ok = true;
            }
        }
    } else {
        snprintf(cvar->string_value, sizeof(cvar->string_value), "%s", buffer);
        ok = true;
    }
    if (!ok) {
        char message[CE_CONSOLE_LINE_LEN];
        snprintf(message, sizeof(message), "invalid value '%.60s' for '%.24s'", buffer,
                 cvar->name);
        set_error(console, message);
    }
    return ok;
}

int ce_console_cvar_count(const ce_console *console)
{
    if (console == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < CE_CONSOLE_MAX_CVARS; ++i)
        if (console->cvars[i].used)
            ++count;
    return count;
}

const char *ce_console_cvar_name_at(const ce_console *console, int index)
{
    if (console == NULL || index < 0)
        return NULL;
    int seen = 0;
    for (int i = 0; i < CE_CONSOLE_MAX_CVARS; ++i) {
        if (!console->cvars[i].used)
            continue;
        if (seen == index)
            return console->cvars[i].name;
        ++seen;
    }
    return NULL;
}

ce_cvar_type ce_console_cvar_type_at(const ce_console *console, int index)
{
    if (console == NULL || index < 0)
        return CE_CVAR_BOOL;
    int seen = 0;
    for (int i = 0; i < CE_CONSOLE_MAX_CVARS; ++i) {
        if (!console->cvars[i].used)
            continue;
        if (seen == index)
            return console->cvars[i].type;
        ++seen;
    }
    return CE_CVAR_BOOL;
}

/* --- built-in commands ---------------------------------------------------- */

static void format_cvar_value(const ce_console_cvar *cvar, char *out, size_t size)
{
    switch (cvar->type) {
    case CE_CVAR_BOOL:
        snprintf(out, size, "%s", cvar->bool_value ? "true" : "false");
        break;
    case CE_CVAR_INT:
        snprintf(out, size, "%d", cvar->int_value);
        break;
    case CE_CVAR_FLOAT:
        snprintf(out, size, "%g", (double)cvar->float_value);
        break;
    case CE_CVAR_STRING:
    default:
        snprintf(out, size, "%s", cvar->string_value);
        break;
    }
}

static void cmd_help(ce_console *console, const char *const *args, int arg_count,
                     void *user)
{
    (void)user;
    if (arg_count > 0) {
        const ce_console_command *command = find_command_const(console, args[0]);
        if (command == NULL) {
            char message[CE_CONSOLE_LINE_LEN];
            snprintf(message, sizeof(message), "unknown command '%s'", args[0]);
            set_error(console, message);
            ce_console_print(console, CE_LOG_ERROR, message);
            return;
        }
        char line[CE_CONSOLE_LINE_LEN];
        snprintf(line, sizeof(line), "%s - %s", command->name, command->help);
        ce_console_print(console, CE_LOG_INFO, line);
        return;
    }
    ce_console_print(console, CE_LOG_INFO, "commands:");
    for (int i = 0; i < CE_CONSOLE_MAX_COMMANDS; ++i) {
        const ce_console_command *command = &console->commands[i];
        if (!command->used)
            continue;
        char line[CE_CONSOLE_LINE_LEN];
        snprintf(line, sizeof(line), "  %s - %s", command->name, command->help);
        ce_console_print(console, CE_LOG_INFO, line);
    }
}

static void cmd_echo(ce_console *console, const char *const *args, int arg_count,
                     void *user)
{
    (void)user;
    char line[CE_CONSOLE_LINE_LEN];
    size_t used = 0;
    line[0] = '\0';
    for (int i = 0; i < arg_count; ++i) {
        size_t length = strlen(args[i]);
        if (used > 0 && used + 1 < sizeof(line))
            line[used++] = ' ';
        if (used < sizeof(line) - 1) {
            size_t copy = length;
            if (copy > sizeof(line) - 1 - used)
                copy = sizeof(line) - 1 - used;
            memcpy(line + used, args[i], copy);
            used += copy;
        }
        line[used] = '\0';
    }
    ce_console_print(console, CE_LOG_INFO, line);
}

static void cmd_clear(ce_console *console, const char *const *args, int arg_count,
                      void *user)
{
    (void)args;
    (void)arg_count;
    (void)user;
    ce_console_clear_output(console);
}

static void cmd_set(ce_console *console, const char *const *args, int arg_count,
                    void *user)
{
    (void)user;
    if (arg_count < 2) {
        set_error(console, "usage: set <cvar> <value>");
        ce_console_print(console, CE_LOG_ERROR, "usage: set <cvar> <value>");
        return;
    }
    if (!ce_console_cvar_parse(console, args[0], args[1])) {
        ce_console_print(console, CE_LOG_ERROR, console->last_error);
        return;
    }
    char value[CE_CONSOLE_LINE_LEN];
    const ce_console_cvar *cvar = find_cvar_const(console, args[0]);
    if (cvar != NULL)
        format_cvar_value(cvar, value, sizeof(value));
    else
        value[0] = '\0';
    char line[CE_CONSOLE_LINE_LEN];
    snprintf(line, sizeof(line), "%s = %s", cvar != NULL ? cvar->name : args[0], value);
    ce_console_print(console, CE_LOG_INFO, line);
}

static void cmd_get(ce_console *console, const char *const *args, int arg_count,
                    void *user)
{
    (void)user;
    if (arg_count < 1) {
        set_error(console, "usage: get <cvar>");
        ce_console_print(console, CE_LOG_ERROR, "usage: get <cvar>");
        return;
    }
    const ce_console_cvar *cvar = find_cvar_const(console, args[0]);
    if (cvar == NULL) {
        char message[CE_CONSOLE_LINE_LEN];
        snprintf(message, sizeof(message), "unknown cvar '%s'", args[0]);
        set_error(console, message);
        ce_console_print(console, CE_LOG_ERROR, message);
        return;
    }
    char value[CE_CONSOLE_LINE_LEN];
    format_cvar_value(cvar, value, sizeof(value));
    char line[CE_CONSOLE_LINE_LEN];
    snprintf(line, sizeof(line), "%.32s = %.200s", cvar->name, value);
    ce_console_print(console, CE_LOG_INFO, line);
}

/* --- execution ------------------------------------------------------------ */

static int tokenize_line(const char *line, char tokens[][CE_CONSOLE_TOKEN_LEN],
                         int max_tokens)
{
    int count = 0;
    const char *p = line;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            ++p;
        if (*p == '\0' || *p == '#')
            break;
        if (count >= max_tokens)
            return -2;
        size_t used = 0;
        bool in_quote = false;
        bool started = false;
        while (*p != '\0') {
            char c = *p;
            if (!in_quote && (c == ' ' || c == '\t' || c == '\r' || c == '\n'))
                break;
            if (c == '"') {
                in_quote = !in_quote;
                started = true;
                ++p;
                continue;
            }
            if (c == '\\') {
                ++p;
                if (*p == '\0')
                    return -1;
                char escaped = *p;
                if (escaped == 'n')
                    escaped = '\n';
                else if (escaped == 't')
                    escaped = '\t';
                else if (escaped == 'r')
                    escaped = '\r';
                c = escaped;
            }
            if (used + 1 < CE_CONSOLE_TOKEN_LEN)
                tokens[count][used++] = c;
            started = true;
            ++p;
        }
        if (in_quote)
            return -1;
        if (!started)
            break;
        tokens[count][used] = '\0';
        ++count;
    }
    return count;
}

bool ce_console_execute(ce_console *console, const char *line)
{
    if (console == NULL || line == NULL)
        return false;
    char tokens[CE_CONSOLE_MAX_TOKENS][CE_CONSOLE_TOKEN_LEN];
    int count = tokenize_line(line, tokens, CE_CONSOLE_MAX_TOKENS);
    if (count == 0)
        return false;
    if (count == -1) {
        set_error(console, "unterminated quote or escape");
        return false;
    }
    if (count == -2) {
        set_error(console, "too many arguments");
        return false;
    }
    record_history(console, line);
    console->last_error[0] = '\0';
    ce_console_command *command = find_command(console, tokens[0]);
    if (command == NULL) {
        char message[CE_CONSOLE_LINE_LEN];
        snprintf(message, sizeof(message), "unknown command '%s'", tokens[0]);
        set_error(console, message);
        return false;
    }
    const char *argv[CE_CONSOLE_MAX_TOKENS];
    for (int i = 1; i < count; ++i)
        argv[i - 1] = tokens[i];
    command->fn(console, argv, count - 1, command->user);
    return true;
}

const char *ce_console_last_error(const ce_console *console)
{
    return console != NULL ? console->last_error : "";
}

int ce_console_complete(const ce_console *console, const char *prefix,
                        const char **out_names, int capacity)
{
    if (console == NULL)
        return 0;
    char normalized[CE_CONSOLE_MAX_NAME];
    if (prefix == NULL || *prefix == '\0') {
        normalized[0] = '\0';
    } else if (!normalize_name(prefix, normalized, sizeof(normalized))) {
        return 0;
    }
    size_t prefix_len = strlen(normalized);
    int matches = 0;
    const char *written[CE_CONSOLE_MAX_COMMANDS * 2];
    int written_count = 0;
    if (out_names == NULL)
        capacity = 0;
    for (int pass = 0; pass < 2; ++pass) {
        int limit = pass == 0 ? CE_CONSOLE_MAX_COMMANDS : CE_CONSOLE_MAX_CVARS;
        for (int i = 0; i < limit; ++i) {
            const char *name = NULL;
            if (pass == 0) {
                if (console->commands[i].used)
                    name = console->commands[i].name;
            } else {
                if (console->cvars[i].used)
                    name = console->cvars[i].name;
            }
            if (name == NULL || strncmp(name, normalized, prefix_len) != 0)
                continue;
            bool duplicate = false;
            for (int j = 0; j < written_count; ++j) {
                if (strcmp(written[j], name) == 0) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate)
                continue;
            if (written_count < CE_CONSOLE_MAX_COMMANDS * 2)
                written[written_count++] = name;
            if (matches < capacity)
                out_names[matches] = name;
            ++matches;
        }
    }
    return matches;
}

/* --- drawing -------------------------------------------------------------- */

static ce_color console_level_color(ce_log_level level)
{
    switch (level) {
    case CE_LOG_WARN:
        return ce_color_make(1.0f, 0.82f, 0.35f, 1.0f);
    case CE_LOG_ERROR:
        return ce_color_make(1.0f, 0.45f, 0.4f, 1.0f);
    case CE_LOG_INFO:
    default:
        return ce_color_make(0.9f, 0.9f, 0.88f, 1.0f);
    }
}

float ce_console_draw(const ce_console *console, ce_batcher *batcher, float x, float y,
                      float width, const char *input, int max_lines, float pixel_size)
{
    if (console == NULL || width <= 0.0f)
        return 0.0f;
    if (!console_finite(pixel_size) || pixel_size <= 0.0f)
        pixel_size = 2.0f;
    if (max_lines <= 0)
        max_lines = 6;
    float line_height = ce_batcher_text_height(pixel_size) + pixel_size;
    float padding = 6.0f * pixel_size;
    int visible = console->line_count < max_lines ? console->line_count : max_lines;
    float height = padding * 2.0f + (float)(visible + 1) * line_height;
    if (!ce__batcher_active(batcher))
        return height;
    ce_batcher_rect(batcher, x, y, width, height, ce_color_make(0.06f, 0.06f, 0.07f, 0.82f));
    ce_batcher_rect_outline(batcher, x, y, width, height, 1.0f,
                            ce_color_make(0.55f, 0.45f, 0.35f, 0.9f));
    float cursor_y = y + padding;
    int first = console->line_count - visible;
    for (int i = 0; i < visible; ++i) {
        int index = first + i;
        int slot = (console->line_head + index) % CE_CONSOLE_MAX_LINES;
        ce_batcher_text(batcher, x + padding, cursor_y, console->lines[slot].text,
                        pixel_size, console_level_color(console->lines[slot].level));
        cursor_y += line_height;
    }
    char prompt[CE_CONSOLE_LINE_LEN];
    snprintf(prompt, sizeof(prompt), "> %s", input != NULL ? input : "");
    ce_batcher_text(batcher, x + padding, cursor_y, prompt, pixel_size,
                    ce_color_make(0.95f, 0.78f, 0.5f, 1.0f));
    return height;
}

/* --- lifecycle ------------------------------------------------------------ */

ce_console *ce_console_create(void)
{
    ce_console *console = (ce_console *)calloc(1, sizeof(*console));
    if (console == NULL)
        return NULL;
    ce_console_register(console, "help", "list commands or show help for one", cmd_help,
                        NULL);
    ce_console_register(console, "echo", "print arguments", cmd_echo, NULL);
    ce_console_register(console, "clear", "clear console output", cmd_clear, NULL);
    ce_console_register(console, "set", "set a console variable", cmd_set, NULL);
    ce_console_register(console, "get", "print a console variable", cmd_get, NULL);
    return console;
}

void ce_console_destroy(ce_console *console)
{
    if (console == NULL)
        return;
    free(console);
}
