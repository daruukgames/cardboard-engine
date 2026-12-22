/*
 * Cardboard Engine - embedded Python scripting and Pypperoni-style sealed
 * ahead-of-time script blobs.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Python is the engine's high-level scripting language. When the build links
 * CPython (CE_ENABLE_PYSCRIPT) scripts run inside a restricted namespace with
 * no imports, file access or eval/exec. PS5 builds have no CPython and fall
 * back to stubs; the numeric ce_script_* runtime remains available there.
 */
#include "internal.h"

#if defined(CE_ENABLE_PYSCRIPT)

#include <Python.h>
#include <marshal.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PYSCRIPT_ERROR_MAX 512
#define PYSCRIPT_MAX_ARGS 16
#define PYSCRIPT_BLOB_HEADER 32
#define PYSCRIPT_BLOB_MAX (64u * 1024u * 1024u)

/* Must match tools/pypperoni.py. */
#define PYSCRIPT_BLOB_MAGIC "CEPYPP01"
#define PYSCRIPT_BLOB_VERSION 1u
#define PYSCRIPT_STREAM_KEY UINT64_C(0x43417264626F6172) /* "Cardboard" */
#define PYSCRIPT_FNV_OFFSET UINT64_C(0xCBF29CE484222325)
#define PYSCRIPT_FNV_PRIME UINT64_C(0x100000001B3)
#define PYSCRIPT_HOST_CAPSULE "cardboard.pyscript.host"

typedef struct pyscript_host_entry {
    char *name;
    ce_pyscript_host_fn fn;
    void *user;
    PyMethodDef def;
} pyscript_host_entry;

typedef struct pyscript_host_ctx {
    ce_pyscript *script;
    pyscript_host_entry *entry;
} pyscript_host_ctx;

struct ce_pyscript {
    PyObject *globals;
    PyObject *builtins;
    pyscript_host_entry **hosts;
    int host_count;
    int host_cap;
    char error_message[PYSCRIPT_ERROR_MAX];
    int error_line;
};

static int g_python_refs = 0;
static bool g_python_owned = false;

static void pyscript_clear_error(ce_pyscript *script)
{
    script->error_line = 0;
    script->error_message[0] = '\0';
}

static void pyscript_set_error(ce_pyscript *script, const char *message)
{
    snprintf(script->error_message, sizeof(script->error_message), "%s",
             message != NULL ? message : "unknown error");
}

static bool pyscript_python_acquire(void)
{
    if (g_python_refs == 0) {
        if (!Py_IsInitialized()) {
            Py_InitializeEx(0);
            if (!Py_IsInitialized())
                return false;
            g_python_owned = true;
        } else {
            g_python_owned = false;
        }
    }
    ++g_python_refs;
    return true;
}

static void pyscript_python_release(void)
{
    if (g_python_refs > 0)
        --g_python_refs;
    if (g_python_refs == 0 && g_python_owned) {
        Py_FinalizeEx();
        g_python_owned = false;
    }
}

/* Records the active Python exception into the script's error fields and
 * clears it. Never leaves PyErr_Occurred() set. */
static void pyscript_capture_error(ce_pyscript *script)
{
    PyObject *exc = PyErr_GetRaisedException();
    int line = 0;
    char message[PYSCRIPT_ERROR_MAX];
    message[0] = '\0';
    if (exc == NULL) {
        snprintf(script->error_message, sizeof(script->error_message),
                 "python error");
        script->error_line = 0;
        return;
    }

    const char *type_name = Py_TYPE(exc)->tp_name;
    if (type_name == NULL)
        type_name = "Error";

    PyObject *lineno = PyObject_GetAttrString(exc, "lineno");
    if (lineno != NULL) {
        long value = PyLong_AsLong(lineno);
        if (value == -1 && PyErr_Occurred())
            PyErr_Clear();
        else
            line = (int)value;
        Py_DECREF(lineno);
    } else {
        PyErr_Clear();
    }

    if (line <= 0) {
        PyObject *tb = PyException_GetTraceback(exc);
        if (tb != NULL) {
            if (PyTraceBack_Check(tb)) {
                PyTracebackObject *cursor = (PyTracebackObject *)tb;
                while (cursor != NULL) {
                    int tb_line = cursor->tb_lineno;
                    if (tb_line <= 0 && cursor->tb_frame != NULL)
                        tb_line = PyFrame_GetLineNumber(cursor->tb_frame);
                    if (tb_line > 0)
                        line = tb_line;
                    cursor = cursor->tb_next;
                }
            }
            Py_DECREF(tb);
        } else {
            PyErr_Clear();
        }
    }

    PyObject *text = PyObject_Str(exc);
    const char *text_utf8 = NULL;
    if (text != NULL)
        text_utf8 = PyUnicode_AsUTF8(text);
    if (text_utf8 == NULL) {
        PyErr_Clear();
        text_utf8 = "";
    }
    snprintf(message, sizeof(message), "%s: %s", type_name, text_utf8);
    Py_XDECREF(text);
    Py_DECREF(exc);

    snprintf(script->error_message, sizeof(script->error_message), "%s",
             message);
    script->error_line = line;
}

static PyObject *pyscript_builtin_print(PyObject *self, PyObject *args)
{
    (void)self;
    char buffer[PYSCRIPT_ERROR_MAX];
    size_t used = 0;
    Py_ssize_t count = PyTuple_GET_SIZE(args);
    buffer[0] = '\0';
    for (Py_ssize_t i = 0; i < count; ++i) {
        if (i > 0 && used + 1 < sizeof(buffer))
            buffer[used++] = ' ';
        PyObject *text = PyObject_Str(PyTuple_GET_ITEM(args, i));
        const char *utf8 = text != NULL ? PyUnicode_AsUTF8(text) : NULL;
        if (utf8 == NULL) {
            Py_XDECREF(text);
            PyErr_Clear();
            utf8 = "<unprintable>";
        }
        size_t len = strlen(utf8);
        if (used + len >= sizeof(buffer))
            len = sizeof(buffer) - 1 - used;
        memcpy(buffer + used, utf8, len);
        used += len;
        buffer[used] = '\0';
        Py_XDECREF(text);
    }
    ce_log_message(CE_LOG_INFO, "%s", buffer);
    Py_RETURN_NONE;
}

static PyMethodDef pyscript_print_def = {
    "print", pyscript_builtin_print, METH_VARARGS,
    "Print a message to the Cardboard Engine log."
};

static PyObject *pyscript_make_builtins(void)
{
    static const char *const safe_names[] = {
        "abs", "all", "any", "ascii", "bin", "bool", "bytearray", "bytes",
        "callable", "chr", "complex", "dict", "divmod", "enumerate", "filter",
        "float", "format", "frozenset", "hash", "hex", "id", "int",
        "isinstance", "issubclass", "iter", "len", "list", "map", "max", "min",
        "next", "oct", "ord", "pow", "range", "repr", "reversed", "round",
        "set", "slice", "sorted", "str", "sum", "tuple", "zip",
        "True", "False", "None", "Ellipsis", "NotImplemented",
        "Exception", "BaseException", "ValueError", "TypeError",
        "RuntimeError", "ZeroDivisionError", "IndexError", "KeyError",
        "NameError", "StopIteration", "AssertionError", "ArithmeticError",
        "OverflowError", "LookupError", "KeyboardInterrupt", "SystemExit",
        "BufferError", "EOFError", "MemoryError", "NotImplementedError",
        "OSError", "AttributeError", "UnicodeError", "ImportError"
    };
    PyObject *real = PyEval_GetBuiltins();
    PyObject *builtins = PyDict_New();
    if (builtins == NULL)
        return NULL;
    if (real != NULL && PyDict_Check(real)) {
        for (size_t i = 0; i < sizeof(safe_names) / sizeof(safe_names[0]); ++i) {
            PyObject *value = PyDict_GetItemString(real, safe_names[i]);
            if (value != NULL &&
                PyDict_SetItemString(builtins, safe_names[i], value) != 0) {
                Py_DECREF(builtins);
                return NULL;
            }
        }
    }
    PyObject *print_fn = PyCFunction_NewEx(&pyscript_print_def, NULL, NULL);
    if (print_fn == NULL) {
        Py_DECREF(builtins);
        return NULL;
    }
    if (PyDict_SetItemString(builtins, "print", print_fn) != 0) {
        Py_DECREF(print_fn);
        Py_DECREF(builtins);
        return NULL;
    }
    Py_DECREF(print_fn);
    return builtins;
}

static void pyscript_host_ctx_free(PyObject *capsule)
{
    void *raw = PyCapsule_GetPointer(capsule, PYSCRIPT_HOST_CAPSULE);
    if (raw != NULL) {
        free(raw);
    } else {
        PyErr_Clear();
    }
}

static PyObject *pyscript_host_trampoline(PyObject *self, PyObject *args)
{
    pyscript_host_ctx *ctx = PyCapsule_GetPointer(self, PYSCRIPT_HOST_CAPSULE);
    if (ctx == NULL)
        return NULL;
    pyscript_host_entry *entry = ctx->entry;
    ce_pyscript *script = ctx->script;
    if (script == NULL || entry == NULL || entry->fn == NULL) {
        PyErr_SetString(PyExc_RuntimeError, "host function is no longer valid");
        return NULL;
    }
    Py_ssize_t count = PyTuple_GET_SIZE(args);
    if (count > PYSCRIPT_MAX_ARGS) {
        PyErr_Format(PyExc_TypeError, "%s takes at most %d arguments",
                     entry->name, PYSCRIPT_MAX_ARGS);
        return NULL;
    }
    double argv[PYSCRIPT_MAX_ARGS];
    for (Py_ssize_t i = 0; i < count; ++i) {
        double value = PyFloat_AsDouble(PyTuple_GET_ITEM(args, i));
        if (value == -1.0 && PyErr_Occurred())
            return NULL;
        argv[i] = value;
    }
    double result = 0.0;
    if (!entry->fn(script, entry->name, argv, (int)count, &result,
                   entry->user)) {
        PyErr_Format(PyExc_RuntimeError, "host function '%s' failed",
                     entry->name);
        return NULL;
    }
    return PyFloat_FromDouble(result);
}

bool ce_pyscript_available(void)
{
    return true;
}

ce_pyscript *ce_pyscript_create(void)
{
    if (!pyscript_python_acquire())
        return NULL;
    ce_pyscript *script = (ce_pyscript *)calloc(1, sizeof(*script));
    if (script == NULL) {
        pyscript_python_release();
        return NULL;
    }
    script->globals = PyDict_New();
    script->builtins = pyscript_make_builtins();
    if (script->globals == NULL || script->builtins == NULL) {
        Py_CLEAR(script->globals);
        Py_CLEAR(script->builtins);
        free(script);
        pyscript_python_release();
        return NULL;
    }
    PyObject *name = PyUnicode_FromString("__main__");
    bool ok = name != NULL &&
              PyDict_SetItemString(script->globals, "__builtins__",
                                   script->builtins) == 0 &&
              PyDict_SetItemString(script->globals, "__name__", name) == 0;
    Py_XDECREF(name);
    if (ok && (PyDict_SetItemString(script->globals, "__package__", Py_None) != 0 ||
               PyDict_SetItemString(script->globals, "__doc__", Py_None) != 0))
        ok = false;
    if (!ok) {
        ce_pyscript_destroy(script);
        return NULL;
    }
    return script;
}

void ce_pyscript_destroy(ce_pyscript *script)
{
    if (script == NULL)
        return;
    for (int i = 0; i < script->host_count; ++i) {
        pyscript_host_entry *entry = script->hosts[i];
        if (entry != NULL) {
            free(entry->name);
            free(entry);
        }
    }
    free(script->hosts);
    Py_CLEAR(script->globals);
    Py_CLEAR(script->builtins);
    free(script);
    pyscript_python_release();
}

static bool pyscript_ascii_identifier(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return false;
    unsigned char first = (unsigned char)name[0];
    if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') ||
          first == '_'))
        return false;
    for (const char *p = name + 1; *p != '\0'; ++p) {
        unsigned char c = (unsigned char)*p;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_'))
            return false;
    }
    return true;
}

bool ce_pyscript_register_host(ce_pyscript *script, const char *name,
                               ce_pyscript_host_fn fn, void *user)
{
    if (script == NULL || script->globals == NULL)
        return false;
    if (!pyscript_ascii_identifier(name) || fn == NULL)
        return false;
    if (PyDict_GetItemString(script->builtins, name) != NULL) {
        pyscript_set_error(script, "cannot replace a builtin");
        PyErr_Clear();
        return false;
    }
    if (PyDict_GetItemString(script->globals, name) != NULL) {
        pyscript_set_error(script, "name is already defined");
        PyErr_Clear();
        return false;
    }
    if (script->host_count >= 64) {
        pyscript_set_error(script, "too many host functions");
        return false;
    }
    if (script->host_count == script->host_cap) {
        int new_cap = script->host_cap == 0 ? 8 : script->host_cap * 2;
        pyscript_host_entry **grown = (pyscript_host_entry **)realloc(
            script->hosts, (size_t)new_cap * sizeof(*grown));
        if (grown == NULL)
            return false;
        script->hosts = grown;
        script->host_cap = new_cap;
    }
    pyscript_host_entry *entry =
        (pyscript_host_entry *)calloc(1, sizeof(*entry));
    pyscript_host_ctx *ctx = (pyscript_host_ctx *)calloc(1, sizeof(*ctx));
    char *name_copy = strdup(name);
    if (entry == NULL || ctx == NULL || name_copy == NULL) {
        free(entry);
        free(ctx);
        free(name_copy);
        return false;
    }
    entry->name = name_copy;
    entry->fn = fn;
    entry->user = user;
    entry->def.ml_name = entry->name;
    entry->def.ml_meth =
        (PyCFunction)(void (*)(void))pyscript_host_trampoline;
    entry->def.ml_flags = METH_VARARGS;
    entry->def.ml_doc = NULL;
    ctx->script = script;
    ctx->entry = entry;
    PyObject *capsule =
        PyCapsule_New(ctx, PYSCRIPT_HOST_CAPSULE, pyscript_host_ctx_free);
    if (capsule == NULL) {
        PyErr_Clear();
        free(entry->name);
        free(entry);
        free(ctx);
        return false;
    }
    PyObject *function = PyCFunction_NewEx(&entry->def, capsule, NULL);
    Py_DECREF(capsule);
    if (function == NULL) {
        PyErr_Clear();
        free(entry->name);
        free(entry);
        return false;
    }
    int rc = PyDict_SetItemString(script->globals, name, function);
    Py_DECREF(function);
    if (rc != 0) {
        PyErr_Clear();
        free(entry->name);
        free(entry);
        return false;
    }
    script->hosts[script->host_count++] = entry;
    return true;
}

static bool pyscript_eval_code(ce_pyscript *script, PyObject *code)
{
    if (code == NULL) {
        pyscript_capture_error(script);
        return false;
    }
    PyObject *result = PyEval_EvalCode(code, script->globals, script->globals);
    if (result == NULL) {
        pyscript_capture_error(script);
        return false;
    }
    Py_DECREF(result);
    return true;
}

bool ce_pyscript_exec(ce_pyscript *script, const char *source)
{
    if (script == NULL || script->globals == NULL || source == NULL)
        return false;
    pyscript_clear_error(script);
    PyObject *code = Py_CompileString(source, "<script>", Py_file_input);
    if (code == NULL) {
        pyscript_capture_error(script);
        return false;
    }
    bool ok = pyscript_eval_code(script, code);
    Py_DECREF(code);
    return ok;
}

static uint32_t blob_read_u32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t blob_read_u64(const unsigned char *p)
{
    return (uint64_t)blob_read_u32(p) |
           ((uint64_t)blob_read_u32(p + 4) << 32);
}

static uint64_t blob_fnv1a64(const unsigned char *data, size_t size)
{
    uint64_t hash = PYSCRIPT_FNV_OFFSET;
    for (size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= PYSCRIPT_FNV_PRIME;
    }
    return hash;
}

static void blob_unseal(const unsigned char *stored, unsigned char *out,
                        size_t size)
{
    uint64_t state = PYSCRIPT_STREAM_KEY ^ UINT64_C(0x9E3779B97F4A7C15);
    for (size_t i = 0; i < size; ++i) {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        uint64_t mixed = state * UINT64_C(0x2545F4914F6CDD1D);
        out[i] = (unsigned char)(stored[i] ^ (unsigned char)(mixed >> 56));
    }
}

bool ce_pyscript_exec_blob(ce_pyscript *script, const void *data, size_t size)
{
    if (script == NULL || script->globals == NULL)
        return false;
    pyscript_clear_error(script);
    if (data == NULL || size < PYSCRIPT_BLOB_HEADER) {
        pyscript_set_error(script, "pypperoni: blob is too small");
        return false;
    }
    const unsigned char *bytes = (const unsigned char *)data;
    if (memcmp(bytes, PYSCRIPT_BLOB_MAGIC, 8) != 0) {
        pyscript_set_error(script, "pypperoni: bad blob magic");
        return false;
    }
    uint32_t version = blob_read_u32(bytes + 8);
    uint32_t flags = blob_read_u32(bytes + 12);
    uint32_t plain_len = blob_read_u32(bytes + 16);
    uint32_t stored_len = blob_read_u32(bytes + 20);
    uint64_t checksum = blob_read_u64(bytes + 24);
    if (version != PYSCRIPT_BLOB_VERSION) {
        pyscript_set_error(script, "pypperoni: unsupported blob version");
        return false;
    }
    if (flags != 0u) {
        pyscript_set_error(script, "pypperoni: unsupported blob flags");
        return false;
    }
    if (plain_len != stored_len || plain_len == 0u ||
        plain_len > PYSCRIPT_BLOB_MAX ||
        size != (size_t)PYSCRIPT_BLOB_HEADER + (size_t)stored_len) {
        pyscript_set_error(script, "pypperoni: invalid blob length");
        return false;
    }
    unsigned char *payload = (unsigned char *)malloc(plain_len);
    if (payload == NULL) {
        pyscript_set_error(script, "pypperoni: out of memory");
        return false;
    }
    blob_unseal(bytes + PYSCRIPT_BLOB_HEADER, payload, plain_len);
    if (blob_fnv1a64(payload, plain_len) != checksum) {
        free(payload);
        pyscript_set_error(script, "pypperoni: blob checksum mismatch");
        return false;
    }
    PyObject *code = PyMarshal_ReadObjectFromString((const char *)payload,
                                                    (Py_ssize_t)plain_len);
    free(payload);
    if (code == NULL) {
        if (PyErr_Occurred())
            pyscript_capture_error(script);
        else
            pyscript_set_error(script, "pypperoni: invalid bytecode payload");
        return false;
    }
    if (!PyCode_Check(code)) {
        Py_DECREF(code);
        pyscript_set_error(script, "pypperoni: payload is not compiled code");
        return false;
    }
    bool ok = pyscript_eval_code(script, code);
    Py_DECREF(code);
    return ok;
}

bool ce_pyscript_call(ce_pyscript *script, const char *function,
                      const double *args, int arg_count, double *result_out)
{
    if (script == NULL || script->globals == NULL || function == NULL ||
        arg_count < 0 || (arg_count > 0 && args == NULL))
        return false;
    pyscript_clear_error(script);
    PyObject *callable = PyDict_GetItemString(script->globals, function);
    if (callable == NULL) {
        PyErr_Clear();
        snprintf(script->error_message, sizeof(script->error_message),
                 "undefined function '%s'", function);
        return false;
    }
    if (!PyCallable_Check(callable)) {
        snprintf(script->error_message, sizeof(script->error_message),
                 "'%s' is not callable", function);
        return false;
    }
    PyObject *tuple = PyTuple_New((Py_ssize_t)arg_count);
    if (tuple == NULL) {
        pyscript_capture_error(script);
        return false;
    }
    for (int i = 0; i < arg_count; ++i) {
        PyObject *value = PyFloat_FromDouble(args[i]);
        if (value == NULL) {
            Py_DECREF(tuple);
            pyscript_capture_error(script);
            return false;
        }
        PyTuple_SET_ITEM(tuple, (Py_ssize_t)i, value);
    }
    PyObject *result = PyObject_CallObject(callable, tuple);
    Py_DECREF(tuple);
    if (result == NULL) {
        pyscript_capture_error(script);
        return false;
    }
    if (result_out != NULL) {
        double value = PyFloat_AsDouble(result);
        if (value == -1.0 && PyErr_Occurred()) {
            Py_DECREF(result);
            pyscript_capture_error(script);
            return false;
        }
        *result_out = value;
    }
    Py_DECREF(result);
    return true;
}

bool ce_pyscript_get_number(const ce_pyscript *script, const char *name,
                            double *out)
{
    if (script == NULL || script->globals == NULL || name == NULL ||
        out == NULL)
        return false;
    PyObject *value = PyDict_GetItemString(script->globals, name);
    if (value == NULL) {
        PyErr_Clear();
        return false;
    }
    if (PyBool_Check(value) || PyUnicode_Check(value) ||
        PyBytes_Check(value) || PyList_Check(value) || PyTuple_Check(value) ||
        PyDict_Check(value) || PySet_Check(value))
        return false;
    if (value == Py_None)
        return false;
    double number = PyFloat_AsDouble(value);
    if (number == -1.0 && PyErr_Occurred()) {
        PyErr_Clear();
        return false;
    }
    *out = number;
    return true;
}

bool ce_pyscript_set_number(ce_pyscript *script, const char *name, double value)
{
    if (script == NULL || script->globals == NULL || name == NULL)
        return false;
    PyObject *number = PyFloat_FromDouble(value);
    if (number == NULL) {
        PyErr_Clear();
        return false;
    }
    int rc = PyDict_SetItemString(script->globals, name, number);
    Py_DECREF(number);
    if (rc != 0) {
        PyErr_Clear();
        return false;
    }
    return true;
}

int ce_pyscript_error_line(const ce_pyscript *script)
{
    return script != NULL ? script->error_line : 0;
}

const char *ce_pyscript_error_message(const ce_pyscript *script)
{
    if (script == NULL)
        return "";
    return script->error_message;
}

#else /* !CE_ENABLE_PYSCRIPT */

struct ce_pyscript {
    char error_message[256];
    int error_line;
};

static void pyscript_unavailable(ce_pyscript *script)
{
    if (script != NULL && script->error_message[0] == '\0')
        snprintf(script->error_message, sizeof(script->error_message),
                 "Python scripting is not available in this build "
                 "(CE_ENABLE_PYSCRIPT is not enabled)");
}

bool ce_pyscript_available(void)
{
    return false;
}

ce_pyscript *ce_pyscript_create(void)
{
    ce_pyscript *script = (ce_pyscript *)calloc(1, sizeof(*script));
    if (script != NULL)
        pyscript_unavailable(script);
    return script;
}

void ce_pyscript_destroy(ce_pyscript *script)
{
    free(script);
}

bool ce_pyscript_register_host(ce_pyscript *script, const char *name,
                               ce_pyscript_host_fn fn, void *user)
{
    (void)name;
    (void)fn;
    (void)user;
    pyscript_unavailable(script);
    return false;
}

bool ce_pyscript_exec(ce_pyscript *script, const char *source)
{
    (void)source;
    pyscript_unavailable(script);
    return false;
}

bool ce_pyscript_exec_blob(ce_pyscript *script, const void *data, size_t size)
{
    (void)data;
    (void)size;
    pyscript_unavailable(script);
    return false;
}

bool ce_pyscript_call(ce_pyscript *script, const char *function,
                      const double *args, int arg_count, double *result_out)
{
    (void)function;
    (void)args;
    (void)arg_count;
    (void)result_out;
    pyscript_unavailable(script);
    return false;
}

bool ce_pyscript_get_number(const ce_pyscript *script, const char *name,
                            double *out)
{
    (void)script;
    (void)name;
    (void)out;
    return false;
}

bool ce_pyscript_set_number(ce_pyscript *script, const char *name, double value)
{
    (void)script;
    (void)name;
    (void)value;
    return false;
}

int ce_pyscript_error_line(const ce_pyscript *script)
{
    return script != NULL ? script->error_line : 0;
}

const char *ce_pyscript_error_message(const ce_pyscript *script)
{
    if (script == NULL)
        return "";
    return script->error_message;
}

#endif /* CE_ENABLE_PYSCRIPT */
