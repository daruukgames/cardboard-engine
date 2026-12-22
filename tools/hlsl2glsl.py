#!/usr/bin/env python3
"""Cardboard Engine shader language front-end.

Translates the documented HLSL subset used by Cardboard Engine shaders into
OpenGL 4.6 GLSL. Cardboard Engine treats HLSL as the primary shading language,
plain GLSL as the secondary language (passed through untouched) and Cg as the
tertiary language (accepted by the same front-end with the Cg spelling of
entry point parameters and samplers).

Usage:
    python3 tools/hlsl2glsl.py --stage vertex shader.hlsl -o out.vert
    python3 tools/hlsl2glsl.py --stage fragment shader.cg -o out.frag
    python3 tools/hlsl2glsl.py --stage fragment --emit-c shader.frag.gen.h shader.hlsl
    python3 tools/hlsl2glsl.py --validate --stage fragment shader.hlsl

Supported HLSL subset (Cardboard profile):
  * entry point `main`; vertex input/output and fragment input structs whose
    fields carry semantics: SV_Position, SV_Target/SV_TargetN, SV_VertexID,
    SV_InstanceID, POSITION, NORMAL, TEXCOORDn, COLORn, BLENDINDICES,
    BLENDWEIGHT. Vertex attributes map to fixed locations:
      POSITION -> 0, NORMAL -> 1, TEXCOORD0 -> 2, TEXCOORD1 -> 3, COLOR0 -> 4.
    Struct field names become the GLSL varying names, so a vertex output
    field `float2 v_uv : TEXCOORD0` links to a fragment input field
    `float2 v_uv : TEXCOORD0`.
  * `cbuffer Name : register(bN) { ... }` members become standalone GLSL
    uniforms; `static const` globals and arrays become GLSL consts.
  * `Texture2D`, `Texture2DArray`, `TextureCube`, `SamplerState` declarations
    with `: register(tN)` / `: register(sN)`. `tex.Sample(s, uv)` becomes
    `texture(tex, uv)`, `tex.SampleLevel(s, uv, lod)` becomes
    `textureLod(tex, uv, lod)`, `tex.GetDimensions(w, h)` becomes two
    `textureSize()` assignments. Cg `sampler2D`/`tex2D` is accepted.
  * scalar/vector/matrix types (`float2..4`, `float2x2..4x4`, `int2..4`,
    `uint2..4`, `bool2..4`, `half`), constructors, swizzles, arrays,
    `if`/`else`, `for`, `while`, `do`, `return`, `discard`, `break`,
    `continue`, `?:`, compound assignments and casts.
  * intrinsic mapping: lerp->mix, frac->fract, saturate->clamp(0,1),
    rsqrt->inversesqrt, atan2->atan, fmod->mod, ddx->dFdx, ddy->dFdy,
    mul(a,b)->a*b, clip(x)->discard when negative, mad->a*b+c, tex2D->
    texture. Common GLSL intrinsics keep their names.

The output starts with `#version 460 core`. Errors are reported as
`file:line: message` on stderr with exit status 1.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional

GLSL_HEADER = "#version 460 core\n"

# ---------------------------------------------------------------------------
# Errors


class ShaderError(Exception):
    def __init__(self, message: str, line: int = 0, origin: str = ""):
        super().__init__(message)
        self.message = message
        self.line = line
        self.origin = origin

    def __str__(self) -> str:
        loc = self.origin or "<input>"
        if self.line:
            loc += f":{self.line}"
        return f"{loc}: {self.message}"


# ---------------------------------------------------------------------------
# Source loading / #include

_INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"\s*$')


def preprocess(text: str, base_dir: Path, origin: str, include_dirs: list[Path],
               depth: int = 0) -> tuple[str, list[str]]:
    """Recursively inline #include "file" directives.

    Returns the expanded text and a list of (origin, first_line) blocks so
    diagnostics keep a useful line mapping. Other preprocessor directives are
    rejected except #pragma once / #pragma pack (ignored).
    """
    if depth > 16:
        raise ShaderError("#include nested too deeply", 0, origin)
    out_lines: list[str] = []
    origins: list[tuple[str, int]] = []
    for lineno, raw in enumerate(text.splitlines(), 1):
        m = _INCLUDE_RE.match(raw)
        if m:
            name = m.group(1)
            candidates = [base_dir / name] + [d / name for d in include_dirs]
            found = next((p for p in candidates if p.is_file()), None)
            if found is None:
                raise ShaderError(f'cannot find include "{name}"', lineno, origin)
            inc_text = found.read_text(encoding="utf-8")
            expanded, inc_origins = preprocess(inc_text, found.parent, str(found),
                                               include_dirs, depth + 1)
            for line in expanded.splitlines():
                out_lines.append(line)
                origins.append((str(found), 0))
            # Keep the mapping simple for included blocks.
            if inc_origins:
                origins[len(origins) - len(expanded.splitlines())] = inc_origins[0]
            continue
        stripped = raw.lstrip()
        if stripped.startswith("#"):
            if stripped.startswith("#pragma"):
                continue
            raise ShaderError(
                f"unsupported preprocessor directive: {stripped.split()[0]}",
                lineno, origin)
        out_lines.append(raw)
        origins.append((origin, lineno))
    return "\n".join(out_lines) + "\n", origins  # type: ignore[return-value]


# ---------------------------------------------------------------------------
# Tokenizer

_NUMBER_RE = r"(?:\d+\.\d*|\.\d+|\d+)(?:[eE][+-]?\d+)?(?:[fFhHuUlL]+)?|0[xX][0-9a-fA-F]+[uUlL]*"
_IDENT_RE = r"[A-Za-z_][A-Za-z0-9_]*"
_STRING_RE = r'"(?:\\.|[^"\\])*"'
_OP_RE = (r"<<=|>>=|::|<=|>=|==|!=|&&|\|\||\+\+|--|\+=|-=|\*=|/=|%=|&=|\|=|\^=|"
          r"<<|>>|[-+*/%&|^~!<>=?:;,.(){}\[\]]")
_TOKEN_RE = re.compile(rf"""
    (?P<ws>\s+)
  | (?P<comment>//[^\n]*|/\*.*?\*/)
  | (?P<number>{_NUMBER_RE})
  | (?P<ident>{_IDENT_RE})
  | (?P<string>{_STRING_RE})
  | (?P<op>{_OP_RE})
""", re.S | re.X)


@dataclass
class Token:
    kind: str
    text: str
    line: int


def tokenize(text: str, origin: str) -> list[Token]:
    tokens: list[Token] = []
    pos = 0
    line = 1
    while pos < len(text):
        m = _TOKEN_RE.match(text, pos)
        if not m:
            snippet = text[pos:pos + 24].splitlines()[0] if text[pos:pos + 24] else ""
            raise ShaderError(f"unexpected character near {snippet!r}", line, origin)
        kind = m.lastgroup or ""
        value = m.group(0)
        if kind == "ws" or kind == "comment":
            line += value.count("\n")
        else:
            tokens.append(Token(kind, value, line))
            line += value.count("\n")
        pos = m.end()
    tokens.append(Token("eof", "", line))
    return tokens


# ---------------------------------------------------------------------------
# Types

SCALAR_TYPES = {
    "float": "float", "half": "float", "min16float": "float",
    "min10float": "float", "fixed": "float", "double": "double",
    "int": "int", "uint": "uint", "unsigned": "uint", "dword": "uint",
    "bool": "bool",
}
VEC_RE = re.compile(r"^(float|half|min16float|fixed|double|int|uint|bool|dword)([1-4])(?:x([1-4]))?$")
TEXTURE_TYPES = {
    "Texture2D": "sampler2D", "Texture2DArray": "sampler2DArray",
    "TextureCube": "samplerCube", "Texture3D": "sampler3D",
    "sampler2D": "sampler2D", "samplerCube": "samplerCube",
    "sampler3D": "sampler3D", "sampler": "sampler2D",
}
SAMPLER_OBJECT_TYPES = {"SamplerState", "SamplerComparisonState"}
QUALIFIERS = {
    "const", "static", "uniform", "extern", "precise", "volatile", "shared",
    "groupshared", "inline", "row_major", "column_major", "snorm", "unorm",
    "nointerpolation", "linear", "centroid", "noperspective", "sample",
    "in", "out", "inout",
}
TYPE_KEYWORDS = set(SCALAR_TYPES) | set(TEXTURE_TYPES) | SAMPLER_OBJECT_TYPES | {
    "void", "vector", "matrix", "line", "point", "triangle", "unsigned",
}


def is_type_token(text: str) -> bool:
    return text in TYPE_KEYWORDS or bool(VEC_RE.match(text))


def glsl_type(name: str, struct_names: Optional[set[str]] = None) -> str:
    if name in SCALAR_TYPES:
        return SCALAR_TYPES[name]
    m = VEC_RE.match(name)
    if m:
        base = SCALAR_TYPES[m.group(1)]
        count = int(m.group(2))
        rows = m.group(3)
        if rows:
            # HLSL floatRxC is row-major RxC; GLSL matCxR has C columns, R rows.
            r, c = count, int(rows)
            return f"{base}mat{c}x{r}" if base == "double" else f"mat{c}x{r}"
        prefix = {"float": "", "double": "d", "int": "i", "uint": "u", "bool": "b"}[base]
        return f"{prefix}vec{count}" if count > 1 else base
    if name in TEXTURE_TYPES:
        return TEXTURE_TYPES[name]
    if name == "void":
        return "void"
    return name


def vector_info(hlsl_type: str) -> tuple[str, int]:
    """Return (scalar base in HLSL spelling category, component count)."""
    if hlsl_type in SCALAR_TYPES:
        base = SCALAR_TYPES[hlsl_type]
        return base, 1
    m = VEC_RE.match(hlsl_type)
    if m and not m.group(3):
        return SCALAR_TYPES[m.group(1)], int(m.group(2))
    return "float", 1


# ---------------------------------------------------------------------------
# AST helpers


@dataclass
class StructField:
    type: str
    name: str
    semantic: str = ""
    dims: list[str] = field(default_factory=list)


@dataclass
class StructDef:
    name: str
    fields: list[StructField]

    @property
    def has_semantics(self) -> bool:
        return any(f.semantic for f in self.fields)


@dataclass
class Param:
    type: str
    name: str
    semantic: str = ""
    direction: str = ""
    dims: list[str] = field(default_factory=list)


@dataclass
class FunctionDef:
    return_type: str
    name: str
    params: list[Param]
    return_semantic: str
    body: Optional[list] = None


@dataclass
class GlobalVar:
    qualifiers: list[str]
    type: str
    name: str
    dims: list[str]
    init: Optional[tuple]
    semantic: str = ""


@dataclass
class CBuffer:
    name: str
    members: list[GlobalVar]


# ---------------------------------------------------------------------------
# Parser


class Parser:
    def __init__(self, tokens: list[Token], origin: str):
        self.toks = tokens
        self.pos = 0
        self.origin = origin
        self.structs: dict[str, StructDef] = {}
        self.functions: dict[str, FunctionDef] = {}
        self.globals: list = []  # GlobalVar | CBuffer
        self.struct_names: set[str] = set()

    # -- token helpers ------------------------------------------------------
    def cur(self) -> Token:
        return self.toks[self.pos]

    def peek(self, k: int = 0) -> Token:
        idx = min(self.pos + k, len(self.toks) - 1)
        return self.toks[idx]

    def at(self, text: str) -> bool:
        t = self.cur()
        return t.text == text and t.kind in ("op", "ident")

    def accept(self, text: str) -> bool:
        if self.at(text):
            self.pos += 1
            return True
        return False

    def expect(self, text: str) -> Token:
        if not self.at(text):
            t = self.cur()
            raise ShaderError(f"expected '{text}' but found '{t.text or 'end of file'}'",
                              t.line, self.origin)
        t = self.cur()
        self.pos += 1
        return t

    def error(self, message: str, tok: Optional[Token] = None) -> ShaderError:
        t = tok or self.cur()
        return ShaderError(message, t.line, self.origin)

    def expect_ident(self) -> str:
        t = self.cur()
        if t.kind != "ident":
            raise self.error(f"expected identifier but found '{t.text or 'end of file'}'")
        self.pos += 1
        return t.text

    def skip_attribute(self) -> None:
        while self.at("[") and self.peek(1).kind == "ident" and self.peek(2).text == "]":
            self.pos += 3

    # -- top level ----------------------------------------------------------
    def parse(self):
        while self.cur().kind != "eof":
            self.skip_attribute()
            if self.cur().kind == "eof":
                break
            if self.at("struct") and self.peek(1).kind == "ident" and self.peek(2).text == "{":
                self.parse_struct()
            elif self.at("cbuffer") or (self.at("tbuffer")):
                self.parse_cbuffer()
            elif self.at("typedef"):
                self.parse_typedef()
            else:
                self.parse_global_or_function()
        return self

    def parse_typedef(self) -> None:
        self.expect("typedef")
        type_name = self.parse_type()
        alias = self.expect_ident()
        if self.at("["):
            self.parse_dims()
        self.expect(";")
        # Alias behaves like the underlying type.
        self._typedefs[alias] = type_name  # type: ignore[attr-defined]

    def parse_struct(self) -> None:
        self.expect("struct")
        name = self.expect_ident()
        self.expect("{")
        fields: list[StructField] = []
        while not self.at("}"):
            self.skip_attribute()
            base = self.parse_type()
            while True:
                fname = self.expect_ident()
                sem = self.parse_semantic() if self.accept(":") else ""
                dims = self.parse_dims() if self.at("[") else []
                fields.append(StructField(base, fname, sem, dims))
                if not self.accept(","):
                    break
            self.expect(";")
        self.expect("}")
        self.accept(";")
        self.structs[name] = StructDef(name, fields)
        self.struct_names.add(name)

    def parse_cbuffer(self) -> None:
        self.expect("cbuffer")
        name = self.expect_ident()
        if self.accept(":"):
            self.parse_semantic()
        self.expect("{")
        members: list[GlobalVar] = []
        while not self.at("}"):
            self.skip_attribute()
            qualifiers = self.parse_qualifiers()
            base = self.parse_type()
            while True:
                vname = self.expect_ident()
                dims = self.parse_dims() if self.at("[") else []
                sem = self.parse_semantic() if self.at(":") else ""
                init = self.parse_initializer() if self.accept("=") else None
                members.append(GlobalVar(qualifiers, base, vname, dims, init, sem))
                if not self.accept(","):
                    break
            self.expect(";")
        self.expect("}")
        self.accept(";")
        self.globals.append(CBuffer(name, members))

    def parse_qualifiers(self) -> list[str]:
        quals: list[str] = []
        while self.cur().kind == "ident" and self.cur().text in QUALIFIERS:
            # "in"/"out"/"inout" may also be part of idents, but here they are
            # followed by a type.
            if self.cur().text in ("in", "out", "inout") and not (
                    self.peek(1).kind == "ident" and
                    (is_type_token(self.peek(1).text) or self.peek(1).text in self.struct_names)):
                break
            quals.append(self.cur().text)
            self.pos += 1
        return quals

    def parse_type(self) -> str:
        t = self.cur()
        if t.kind != "ident":
            raise self.error(f"expected type but found '{t.text or 'end of file'}'")
        name = t.text
        if name == "unsigned":
            self.pos += 1
            if self.cur().kind == "ident" and self.cur().text in ("int", "short", "char"):
                self.pos += 1
            return "uint"
        if name == "vector":
            # vector<float, 4>
            self.pos += 1
            self.expect("<")
            base = self.expect_ident()
            self.expect(",")
            n = self.expect_ident()
            self.expect(">")
            return f"{base}{n}"
        if name == "matrix":
            self.pos += 1
            self.expect("<")
            base = self.expect_ident()
            self.expect(",")
            rows = self.expect_ident()
            self.expect(",")
            cols = self.expect_ident()
            self.expect(">")
            return f"{base}{rows}x{cols}"
        if not (is_type_token(name) or name in self.struct_names):
            raise self.error(f"unknown type '{name}'", t)
        self.pos += 1
        return name

    def parse_semantic(self) -> str:
        """Parses ': SEMANTIC' or ': register(tN)' after a colon was consumed."""
        if self.cur().kind != "ident":
            raise self.error("expected semantic or register binding")
        name = self.expect_ident()
        if self.at("("):
            depth = 0
            while True:
                tok = self.cur()
                if tok.kind == "eof":
                    raise self.error("unterminated register(...) annotation")
                self.pos += 1
                if tok.text == "(":
                    depth += 1
                elif tok.text == ")":
                    depth -= 1
                    if depth == 0:
                        break
        if name.lower() == "register":
            return ""
        # SV_VertexID etc may be followed by an argument list in some profiles.
        if self.at("("):
            depth = 0
            while True:
                tok = self.cur()
                if tok.kind == "eof":
                    break
                self.pos += 1
                if tok.text == "(":
                    depth += 1
                elif tok.text == ")":
                    depth -= 1
                    if depth == 0:
                        break
        return name

    def parse_dims(self) -> list[str]:
        dims: list[str] = []
        while self.accept("["):
            if self.at("]"):
                dims.append("")
            else:
                dims.append(self.expr_text_until("]"))
            self.expect("]")
        return dims

    def expr_text_until(self, closing: str) -> str:
        parts: list[str] = []
        depth = 0
        while True:
            t = self.cur()
            if t.kind == "eof":
                raise self.error(f"expected '{closing}'")
            if t.text == closing and depth == 0:
                break
            if t.text in ("(", "[", "{"):
                depth += 1
            elif t.text in (")", "]", "}"):
                depth -= 1
            parts.append(t.text)
            self.pos += 1
        return " ".join(parts)

    def parse_initializer(self) -> tuple:
        if self.accept("{"):
            items = []
            while not self.at("}"):
                items.append(self.parse_initializer() if self.at("{") else self.parse_assignment())
                if not self.accept(","):
                    break
            self.expect("}")
            return ("init", items)
        return self.parse_assignment()

    def parse_global_or_function(self) -> None:
        start_line = self.cur().line
        qualifiers = self.parse_qualifiers()
        base = self.parse_type()
        name = self.expect_ident()
        if self.at("("):
            self.pos += 1
            params = self.parse_params()
            self.expect(")")
            ret_sem = ""
            if self.accept(":"):
                ret_sem = self.parse_semantic()
            if self.accept(";"):
                fn = FunctionDef(base, name, params, ret_sem, None)
                self.functions[name] = fn
                return
            body = self.parse_block()
            fn = FunctionDef(base, name, params, ret_sem, body)
            if name in self.functions and self.functions[name].body is not None:
                raise self.error(f"duplicate function '{name}'")
            self.functions[name] = fn
            return
        # global variable declaration (possibly several declarators)
        decls: list[GlobalVar] = []
        first = True
        while True:
            if not first:
                name = self.expect_ident()
            first = False
            dims = self.parse_dims() if self.at("[") else []
            sem = self.parse_semantic() if self.accept(":") else ""
            init = self.parse_initializer() if self.accept("=") else None
            decls.append(GlobalVar(qualifiers, base, name, dims, init, sem))
            if not self.accept(","):
                break
        self.expect(";")
        self.globals.extend(decls)
        _ = start_line

    def parse_params(self) -> list[Param]:
        params: list[Param] = []
        if self.at(")"):
            return params
        while True:
            quals = self.parse_qualifiers()
            direction = next((q for q in quals if q in ("in", "out", "inout")), "")
            base = self.parse_type()
            pname = ""
            if self.cur().kind == "ident" and self.cur().text not in ("in", "out", "inout") \
                    and not self.at(",") and not self.at(")"):
                pname = self.expect_ident()
            dims = self.parse_dims() if self.at("[") else []
            sem = self.parse_semantic() if self.accept(":") else ""
            if self.accept("="):
                # Default parameter values are not supported in GLSL; skip.
                self.parse_assignment()
            params.append(Param(base, pname, sem, direction, dims))
            if not self.accept(","):
                break
        return params

    # -- statements ---------------------------------------------------------
    def parse_block(self) -> list:
        self.expect("{")
        stmts = []
        while not self.at("}"):
            if self.cur().kind == "eof":
                raise self.error("unterminated block")
            stmts.append(self.parse_statement())
        self.expect("}")
        return stmts

    def looks_like_decl(self) -> bool:
        k = 0
        # qualifiers
        while self.peek(k).kind == "ident" and self.peek(k).text in QUALIFIERS:
            k += 1
        tok = self.peek(k)
        if tok.kind != "ident":
            return False
        if not (is_type_token(tok.text) or tok.text in self.struct_names):
            return False
        # next must be an identifier (declarator) or '[' (array after type? no)
        nxt = self.peek(k + 1)
        return nxt.kind == "ident"

    def parse_statement(self):
        self.skip_attribute()
        tok = self.cur()
        if tok.text == "{" and tok.kind == "op":
            return ("block", self.parse_block())
        if tok.text == "if" and tok.kind == "ident":
            self.pos += 1
            self.expect("(")
            cond = self.parse_expression()
            self.expect(")")
            then = self.parse_statement()
            els = None
            if self.cur().kind == "ident" and self.cur().text == "else":
                self.pos += 1
                els = self.parse_statement()
            return ("if", cond, then, els)
        if tok.text == "for" and tok.kind == "ident":
            self.pos += 1
            self.expect("(")
            if self.accept(";"):
                init = None
            elif self.looks_like_decl():
                init = self.parse_vdecl()
            else:
                init = ("expr", self.parse_expression())
                self.expect(";")
            cond = None if self.at(";") else self.parse_expression()
            self.expect(";")
            step = None if self.at(")") else self.parse_expression()
            self.expect(")")
            body = self.parse_statement()
            return ("for", init, cond, step, body)
        if tok.text == "while" and tok.kind == "ident":
            self.pos += 1
            self.expect("(")
            cond = self.parse_expression()
            self.expect(")")
            return ("while", cond, self.parse_statement())
        if tok.text == "do" and tok.kind == "ident":
            self.pos += 1
            body = self.parse_statement()
            if not (self.cur().kind == "ident" and self.cur().text == "while"):
                raise self.error("expected 'while' after do body")
            self.pos += 1
            self.expect("(")
            cond = self.parse_expression()
            self.expect(")")
            self.expect(";")
            return ("do", body, cond)
        if tok.text == "return" and tok.kind == "ident":
            self.pos += 1
            if self.accept(";"):
                return ("return", None)
            expr = self.parse_expression()
            self.expect(";")
            return ("return", expr)
        if tok.text in ("break", "continue", "discard") and tok.kind == "ident":
            self.pos += 1
            self.expect(";")
            return (tok.text,)
        if tok.text == ";" and tok.kind == "op":
            self.pos += 1
            return ("empty",)
        if self.looks_like_decl():
            return self.parse_vdecl()
        expr = self.parse_expression()
        self.expect(";")
        return ("expr", expr)

    def parse_vdecl(self):
        quals = self.parse_qualifiers()
        base = self.parse_type()
        decls = []
        while True:
            name = self.expect_ident()
            dims = self.parse_dims() if self.at("[") else []
            init = self.parse_initializer() if self.accept("=") else None
            decls.append((name, dims, init))
            if not self.accept(","):
                break
        self.expect(";")
        return ("vdecl", quals, base, decls)

    # -- expressions --------------------------------------------------------
    def parse_expression(self):
        expr = self.parse_assignment()
        # comma operator
        while self.accept(","):
            rhs = self.parse_assignment()
            expr = ("comma", expr, rhs)
        return expr

    ASSIGN_OPS = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="}

    def parse_assignment(self):
        lhs = self.parse_ternary()
        if self.cur().kind == "op" and self.cur().text in self.ASSIGN_OPS:
            op = self.cur().text
            self.pos += 1
            rhs = self.parse_assignment()
            return ("assign", op, lhs, rhs)
        return lhs

    def parse_ternary(self):
        cond = self.parse_binary(1)
        if self.accept("?"):
            a = self.parse_assignment()
            self.expect(":")
            b = self.parse_ternary()
            return ("ternary", cond, a, b)
        return cond

    BINARY_PRECEDENCE = [
        ("||",), ("&&",), ("|",), ("^",), ("&",),
        ("==", "!="), ("<", ">", "<=", ">="),
        ("<<", ">>"), ("+", "-"), ("*", "/", "%"),
    ]

    def parse_binary(self, level: int):
        if level > len(self.BINARY_PRECEDENCE):
            return self.parse_unary()
        ops = self.BINARY_PRECEDENCE[level - 1]
        left = self.parse_binary(level + 1)
        while self.cur().kind == "op" and self.cur().text in ops:
            op = self.cur().text
            self.pos += 1
            right = self.parse_binary(level + 1)
            left = ("binary", op, left, right)
        return left

    def parse_unary(self):
        tok = self.cur()
        if tok.kind == "op" and tok.text in ("!", "~", "-", "+", "++", "--"):
            self.pos += 1
            return ("unary", tok.text, self.parse_unary())
        if tok.kind == "op" and tok.text == "(" and self.looks_like_cast():
            self.pos += 1  # consume (
            base = self.parse_type()
            dims = self.parse_dims() if self.at("[") else []
            self.expect(")")
            typ = base + ("".join(f"[{d}]" for d in dims) if dims else "")
            operand = self.parse_unary()
            return ("cast", typ, operand)
        return self.parse_postfix()

    def looks_like_cast(self) -> bool:
        k = 1
        tok = self.peek(k)
        if tok.kind != "ident":
            return False
        if not (is_type_token(tok.text) or tok.text in self.struct_names):
            return False
        k += 1
        # optional array dims
        while self.peek(k).text == "[":
            depth = 0
            while True:
                t = self.peek(k)
                if t.kind == "eof":
                    return False
                k += 1
                if t.text == "[":
                    depth += 1
                elif t.text == "]":
                    depth -= 1
                    if depth == 0:
                        break
        if self.peek(k).text != ")":
            return False
        nxt = self.peek(k + 1)
        if nxt.kind in ("ident", "number"):
            return True
        return nxt.kind == "op" and nxt.text in ("(", "-", "+", "!", "~", "++", "--")

    def parse_postfix(self):
        expr = self.parse_primary()
        while True:
            if self.accept("("):
                args = []
                if not self.at(")"):
                    while True:
                        args.append(self.parse_assignment())
                        if not self.accept(","):
                            break
                self.expect(")")
                expr = ("call", expr, args)
            elif self.accept("["):
                idx = self.parse_expression()
                self.expect("]")
                expr = ("index", expr, idx)
            elif self.accept("."):
                name = self.expect_ident()
                expr = ("member", expr, name)
            elif self.cur().kind == "op" and self.cur().text in ("++", "--"):
                op = self.cur().text
                self.pos += 1
                expr = ("postfix", op, expr)
            else:
                break
        return expr

    def parse_primary(self):
        tok = self.cur()
        if tok.kind == "number":
            self.pos += 1
            return ("num", tok.text)
        if tok.kind == "string":
            self.pos += 1
            return ("string", tok.text)
        if tok.kind == "ident":
            self.pos += 1
            return ("ident", tok.text)
        if tok.text == "(" and tok.kind == "op":
            self.pos += 1
            expr = self.parse_expression()
            self.expect(")")
            return expr
        if tok.text == "{" and tok.kind == "op":
            self.pos += 1
            items = []
            while not self.at("}"):
                items.append(self.parse_assignment())
                if not self.accept(","):
                    break
            self.expect("}")
            return ("init", items)
        if tok.kind == "op" and tok.text in ("true", "false"):
            self.pos += 1
            return ("bool", tok.text)
        raise self.error(f"unexpected token '{tok.text or 'end of file'}' in expression")


# ---------------------------------------------------------------------------
# Translator


INTRINSIC_RENAMES = {
    "lerp": "mix",
    "frac": "fract",
    "rsqrt": "inversesqrt",
    "atan2": "atan",
    "fmod": "mod",
    "ddx": "dFdx",
    "ddy": "dFdy",
    "tex2D": "texture",
    "tex2Dlod": "textureLod",
    "texCUBE": "texture",
    "tex2Dgrad": "textureGrad",
    "tex2Dproj": "textureProj",
    "saturate": None,  # special-cased
    "clip": None,
    "mul": None,
    "mad": None,
    "sincos": None,
    "countbits": "bitCount",
    "firstbithigh": "findMSB",
    "firstbitlow": "findLSB",
    "asfloat": None,
    "asuint": None,
    "asint": None,
}

GLSL_BUILTIN_KEEP = {
    "abs", "acos", "all", "any", "asin", "atan", "ceil", "clamp", "cos",
    "cross", "degrees", "determinant", "distance", "dot", "equal", "exp",
    "exp2", "faceforward", "floor", "fract", "greaterThan",
    "greaterThanEqual", "inverse", "inversesqrt", "isinf", "isnan", "length",
    "lessThan", "lessThanEqual", "log", "log2", "matrixCompMult", "max", "min",
    "mix", "mod", "modf", "normalize", "notEqual", "pow", "radians", "reflect",
    "refract", "round", "roundEven", "sign", "sin", "smoothstep", "sqrt",
    "step", "tan", "texture", "textureGrad", "textureLod", "textureOffset",
    "textureProj", "textureSize", "texelFetch", "transpose", "trunc",
    "dFdx", "dFdy", "fwidth", "isnan", "isinf",
}

ATTRIBUTE_LOCATION = {
    "POSITION": 0, "NORMAL": 1, "TEXCOORD0": 2, "TEXCOORD1": 3,
    "COLOR0": 4, "COLOR": 4, "TANGENT": 5, "BINORMAL": 6,
    "BLENDINDICES": 7, "BLENDWEIGHT": 8,
}


@dataclass
class EntryIO:
    param_aliases: dict[str, Optional[dict[str, str]]]  # name -> fieldmap or None
    ident_rewrites: dict[str, str]
    return_mode: str  # "none" | "position" | "target" | "struct"
    return_alias: Optional[dict[str, str]] = None


class Translator:
    def __init__(self, parser: Parser, stage: str, origin: str):
        self.p = parser
        self.stage = stage
        self.origin = origin
        self.lines: list[str] = []
        self.uniform_lines: list[str] = []
        self.const_lines: list[str] = []
        self.input_lines: list[str] = []
        self.output_lines: list[str] = []
        self.struct_lines: list[str] = []
        self.sampler_objects: set[str] = set()
        self.textures: dict[str, str] = {}  # name -> glsl type
        self.globals: dict[str, str] = {}   # name -> hlsl type
        self.const_names: set[str] = set()
        self.functions = parser.functions
        self.uses_clip = False
        self.uses_helper_ce_clip_bool = False
        # For entry function scoping
        self.scopes: list[dict[str, str]] = []
        self.aliases: list[dict[str, dict[str, str]]] = []
        self.in_entry = False
        self.entry: Optional[EntryIO] = None

    # -- symbol helpers -----------------------------------------------------
    def lookup_type(self, name: str) -> Optional[str]:
        for scope in reversed(self.scopes):
            if name in scope:
                return scope[name]
        return self.globals.get(name)

    def lookup_alias(self, name: str) -> Optional[dict[str, str]]:
        for scope in reversed(self.aliases):
            if name in scope:
                return scope[name]
        return None

    # -- entry point analysis ----------------------------------------------
    def analyse_entry(self) -> EntryIO:
        if "main" not in self.functions:
            raise ShaderError("shader has no 'main' entry point", 0, self.origin)
        fn = self.functions["main"]
        param_aliases: dict[str, Optional[dict[str, str]]] = {}
        ident_rewrites: dict[str, str] = {}
        for param in fn.params:
            if param.direction in ("out", "inout"):
                raise ShaderError("out/inout entry point parameters are not supported",
                                  self._line_of_main(), self.origin)
            sdef = self.p.structs.get(param.type)
            if sdef is not None:
                fmap = self._declare_io_struct(sdef, "in", param.name)
                param_aliases[param.name] = fmap
                continue
            sem = param.semantic.upper()
            if sem == "SV_VERTEXID":
                ident_rewrites[param.name] = "gl_VertexID"
                continue
            if sem == "SV_INSTANCEID":
                ident_rewrites[param.name] = "gl_InstanceID"
                continue
            if sem == "SV_POSITION" and self.stage == "fragment":
                ident_rewrites[param.name] = "gl_FragCoord"
                continue
            if not sem:
                raise ShaderError(
                    f"entry point parameter '{param.name}' has no semantic", 0, self.origin)
            glsl = glsl_type(param.type)
            decl = f"in {glsl} {param.name};"
            if self.stage == "vertex":
                loc = ATTRIBUTE_LOCATION.get(sem)
                if loc is None:
                    m = re.fullmatch(r"TEXCOORD(\d+)", sem)
                    if m:
                        loc = 2 + int(m.group(1))
                if loc is not None:
                    decl = f"layout(location={loc}) in {glsl} {param.name};"
            self.input_lines.append(decl)
            ident_rewrites[param.name] = param.name
            param_aliases[param.name] = None

        ret_glsl = glsl_type(fn.return_type)
        rsem = fn.return_semantic.upper()
        sdef = self.p.structs.get(fn.return_type)
        return_alias: Optional[dict[str, str]] = None
        if sdef is not None:
            return_mode = "struct"
            return_alias = {}
            for f in sdef.fields:
                fsem = f.semantic.upper()
                if self.stage == "vertex" and fsem == "SV_POSITION":
                    return_alias[f.name] = "gl_Position"
                elif self.stage == "fragment" and fsem.startswith("SV_TARGET"):
                    self.output_lines.append(f"out {glsl_type(f.type)} frag_color;")
                    return_alias[f.name] = "frag_color"
                elif self.stage == "vertex":
                    self.output_lines.append(f"out {glsl_type(f.type)} {f.name};")
                    return_alias[f.name] = f.name
                else:
                    self.output_lines.append(f"in {glsl_type(f.type)} {f.name};")
                    return_alias[f.name] = f.name
        elif self.stage == "vertex" and rsem in ("SV_POSITION", "POSITION"):
            return_mode = "position"
        elif self.stage == "fragment" and rsem.startswith("SV_TARGET"):
            return_mode = "target"
            self.output_lines.append(f"out {ret_glsl} frag_color;")
        elif rsem.startswith("SV_TARGET"):
            return_mode = "target"
            self.output_lines.append(f"out {ret_glsl} frag_color;")
        else:
            return_mode = "none"
        return EntryIO(param_aliases, ident_rewrites, return_mode, return_alias)

    def _line_of_main(self) -> int:
        return 0

    def _declare_io_struct(self, sdef: StructDef, direction: str, prefix: str) -> dict[str, str]:
        fmap: dict[str, str] = {}
        for f in sdef.fields:
            sem = f.semantic.upper()
            glsl = glsl_type(f.type)
            if self.stage == "vertex" and direction == "in":
                if sem == "SV_VERTEXID":
                    fmap[f.name] = "gl_VertexID"
                    continue
                loc = ATTRIBUTE_LOCATION.get(sem)
                if loc is None:
                    m = re.fullmatch(r"TEXCOORD(\d+)", sem)
                    if m:
                        loc = 2 + int(m.group(1))
                if loc is None:
                    raise ShaderError(
                        f"unknown vertex input semantic '{f.semantic}' on field '{f.name}'",
                        0, self.origin)
                self.input_lines.append(f"layout(location={loc}) in {glsl} {f.name};")
                fmap[f.name] = f.name
            elif self.stage == "fragment" and direction == "in":
                if sem == "SV_POSITION":
                    fmap[f.name] = "gl_FragCoord"
                    continue
                self.input_lines.append(f"in {glsl} {f.name};")
                fmap[f.name] = f.name
            else:
                # Vertex output used as a local variable struct.
                if sem == "SV_POSITION":
                    fmap[f.name] = "gl_Position"
                elif sem.startswith("SV_TARGET"):
                    self.output_lines.append(f"out {glsl} frag_color;")
                    fmap[f.name] = "frag_color"
                else:
                    self.output_lines.append(f"out {glsl} {f.name};")
                    fmap[f.name] = f.name
        _ = prefix
        return fmap

    # -- top level generation ----------------------------------------------
    def translate(self) -> str:
        for item in self.p.globals:
            if isinstance(item, CBuffer):
                for var in item.members:
                    self.emit_global_var(var, in_cbuffer=True)
            elif isinstance(item, GlobalVar):
                self.emit_global_var(item, in_cbuffer=False)
        self.emit_structs()

        self.entry = self.analyse_entry()

        # Emit helper function prototypes and definitions.
        helper_defs: list[str] = []
        helper_protos: list[str] = []
        for name, fn in self.functions.items():
            if name == "main":
                continue
            if fn.body is None:
                continue
            proto = self.func_signature(fn)
            helper_protos.append(proto + ";")
            helper_defs.append(self.emit_function(fn, is_entry=False))

        entry_fn = self.functions["main"]
        entry_code = self.emit_function(entry_fn, is_entry=True)

        parts: list[str] = [GLSL_HEADER.rstrip("\n") + "\n"]
        if self.input_lines:
            parts.append("\n".join(self.input_lines) + "\n")
        if self.uniform_lines:
            parts.append("\n".join(dict.fromkeys(self.uniform_lines)) + "\n")
        if self.output_lines:
            parts.append("\n".join(dict.fromkeys(self.output_lines)) + "\n")
        if self.const_lines:
            parts.append("\n".join(self.const_lines) + "\n")
        if self.struct_lines:
            parts.append("\n".join(self.struct_lines) + "\n")
        if helper_protos:
            parts.append("\n".join(helper_protos) + "\n")
        if self.uses_clip:
            parts.append(
                "bool ce_clip(float v) { return v < 0.0; }\n"
                "bool ce_clip(vec2 v) { return any(lessThan(v, vec2(0.0))); }\n"
                "bool ce_clip(vec3 v) { return any(lessThan(v, vec3(0.0))); }\n"
                "bool ce_clip(vec4 v) { return any(lessThan(v, vec4(0.0))); }\n")
        for code in helper_defs:
            parts.append(code)
        parts.append(entry_code)
        return "".join(parts)

    def emit_global_var(self, var: GlobalVar, in_cbuffer: bool) -> None:
        quals = set(var.qualifiers)
        if var.type in SAMPLER_OBJECT_TYPES:
            self.sampler_objects.add(var.name)
            return
        if var.type in TEXTURE_TYPES:
            if "static" in quals:
                return
            glsl = glsl_type(var.type)
            self.uniform_lines.append(f"uniform {glsl} {var.name};")
            self.textures[var.name] = glsl
            self.globals[var.name] = "texture"
            return
        if "static" in quals or "const" in quals or var.init is not None:
            # Compile-time constant / array initializer.
            glsl = glsl_type(var.type, self.p.struct_names)
            dims = "".join(f"[{self.fmt_dim(d)}]" for d in var.dims)
            self.globals[var.name] = var.type
            self.const_names.add(var.name)
            if var.init is None:
                return  # static without initializer, unsupported; ignore
            init = self.emit_const_initializer(var.init, var.type, len(var.dims))
            self.const_lines.append(f"const {glsl} {var.name}{dims} = {init};")
            return
        # Uniform
        glsl = glsl_type(var.type, self.p.struct_names)
        dims = "".join(f"[{self.fmt_dim(d)}]" for d in var.dims)
        self.uniform_lines.append(f"uniform {glsl} {var.name}{dims};")
        self.globals[var.name] = var.type
        _ = in_cbuffer

    def emit_const_initializer(self, init: tuple, hlsl_type: str, depth: int) -> str:
        if init[0] == "init":
            items = init[1]
            if depth > 0:
                # Brace initializer for an array -> GLSL array constructor.
                glsl = glsl_type(hlsl_type, self.p.struct_names)
                # Element type: strip vector? Arrays here are scalar arrays.
                elem = glsl
                inner = ", ".join(self.emit_const_scalar(it, hlsl_type) for it in items)
                return f"{elem}[{len(items)}]({inner})"
            return ", ".join(self.emit_expr(it) for it in items)
        return self.emit_expr(init)

    def emit_const_scalar(self, node: tuple, hlsl_type: str) -> str:
        if node[0] == "init":
            return self.emit_const_initializer(node, hlsl_type, 1)
        return self.emit_expr(node)

    def fmt_dim(self, dim: str) -> str:
        return dim

    def emit_structs(self) -> None:
        for name, sdef in self.p.structs.items():
            if sdef.has_semantics:
                continue
            fields = []
            for f in sdef.fields:
                glsl = glsl_type(f.type, self.p.struct_names)
                dims = "".join(f"[{d}]" for d in f.dims)
                fields.append(f"  {glsl} {f.name}{dims};")
            self.struct_lines.append(f"struct {name} {{\n" + "\n".join(fields) + "\n};")

    def func_signature(self, fn: FunctionDef) -> str:
        params = []
        for param in fn.params:
            glsl = glsl_type(param.type, self.p.struct_names)
            dims = "".join(f"[{d}]" for d in param.dims)
            direction = param.direction if param.direction in ("out", "inout") else ""
            if param.direction == "in":
                direction = ""
            pname = param.name or f"p{len(params)}"
            prefix = f"{direction} " if direction else ""
            params.append(f"{prefix}{glsl} {pname}{dims}")
        return f"{glsl_type(fn.return_type, self.p.struct_names)} {fn.name}({', '.join(params)})"

    def emit_function(self, fn: FunctionDef, is_entry: bool) -> str:
        self.in_entry = is_entry
        self.scopes.append({})
        self.aliases.append({})
        # Register parameters.
        for param in fn.params:
            self.scopes[-1][param.name] = param.type
            if is_entry and self.entry is not None:
                alias = self.entry.param_aliases.get(param.name)
                if alias is not None:
                    self.aliases[-1][param.name] = alias
        self.lines = []
        self._indent = 0
        sig = self.func_signature(fn) if not is_entry else "void main()"
        self.lines.append(sig + " {")
        self._indent += 1
        assert fn.body is not None
        for stmt in fn.body:
            self.emit_stmt(stmt)
        if is_entry and self.entry is not None and self.entry.return_mode == "struct":
            # Fields were assigned directly through the struct alias.
            pass
        self._indent -= 1
        self.lines.append("}")
        self.scopes.pop()
        self.aliases.pop()
        self.in_entry = False
        return "\n".join(self.lines) + "\n"

    # -- statements ---------------------------------------------------------
    def emit_line(self, text: str) -> None:
        self.lines.append("  " * self._indent + text)

    def emit_stmt(self, stmt, inline: bool = False) -> None:
        kind = stmt[0]
        if kind == "block":
            if inline:
                self.emit_inline_block(stmt[1])
                return
            self.emit_line("{")
            self.scopes.append({})
            self.aliases.append({})
            self._indent += 1
            for s in stmt[1]:
                self.emit_stmt(s)
            self._indent -= 1
            self.scopes.pop()
            self.aliases.pop()
            self.emit_line("}")
            return
        if kind == "empty":
            if not inline:
                self.emit_line(";")
            return
        if kind == "vdecl":
            self.emit_vdecl(stmt, inline=inline)
            return
        if kind == "expr":
            text = self.emit_expr_stmt(stmt[1])
            if text is not None:
                self.emit_inline_or_line(text, inline)
            return
        if inline:
            # Wrap non-block compound statements in a block for inline contexts.
            self.lines.append("  " * self._indent + "{")
            self._indent += 1
            self.scopes.append({})
            self.aliases.append({})
            self.emit_stmt(stmt)
            self.scopes.pop()
            self.aliases.pop()
            self._indent -= 1
            self.lines.append("  " * self._indent + "}")
            return
        if kind == "if":
            cond = self.emit_paren_expr(stmt[1])
            self.emit_line(f"if {cond} {{")
            then = stmt[2]
            self.emit_block_body(then[1] if then[0] == "block" else [then])
            self.emit_else_chain(stmt[3])
            return
        if kind == "for":
            _, init, cond, step, body = stmt
            self.scopes.append({})
            self.aliases.append({})
            parts = ["", "", ""]
            pushed_scope = True
            init_code = ""
            if init is not None:
                if init[0] == "vdecl":
                    init_code = self.render_vdecl_inline(init)
                elif init[0] == "expr":
                    init_code = self.emit_expr(init[1])
            cond_code = self.emit_expr(cond) if cond is not None else ""
            step_code = self.emit_expr(step) if step is not None else ""
            hdr = f"for ({init_code}; {cond_code}; {step_code}) {{"
            self.lines.append("  " * self._indent + hdr)
            if body[0] == "block":
                self.emit_block_body(body[1])
            else:
                self.emit_block_body([body])
            self.lines.append("  " * self._indent + "}")
            self.scopes.pop()
            self.aliases.pop()
            _ = parts, pushed_scope
            return
        if kind == "while":
            cond = self.emit_paren_expr(stmt[1])
            body = stmt[2]
            self.lines.append("  " * self._indent + f"while {cond} {{")
            if body[0] == "block":
                self.emit_block_body(body[1])
            else:
                self.emit_block_body([body])
            self.lines.append("  " * self._indent + "}")
            return
        if kind == "do":
            body, cond = stmt[1], stmt[2]
            cond_code = self.emit_expr(cond)
            self.lines.append("  " * self._indent + "do {")
            if body[0] == "block":
                self.emit_block_body(body[1])
            else:
                self.emit_block_body([body])
            self.lines.append("  " * self._indent + f"}} while ({cond_code});")
            return
        if kind == "return":
            expr = stmt[1]
            self.emit_return(expr)
            return
        if kind == "break":
            self.emit_line("break;")
            return
        if kind == "continue":
            self.emit_line("continue;")
            return
        if kind == "discard":
            self.emit_line("discard;")
            return
        raise ShaderError(f"unsupported statement '{kind}'", 0, self.origin)

    def emit_else_chain(self, els) -> None:
        if els is None:
            self.emit_line("}")
            return
        if els[0] == "if":
            cond = self.emit_paren_expr(els[1])
            self.emit_line(f"}} else if {cond} {{")
            then = els[2]
            self.emit_block_body(then[1] if then[0] == "block" else [then])
            self.emit_else_chain(els[3])
            return
        self.emit_line("} else {")
        if els[0] == "block":
            self.emit_block_body(els[1])
        else:
            self.emit_block_body([els])
        self.emit_line("}")

    def emit_block_body(self, stmts: list) -> None:
        self.scopes.append({})
        self.aliases.append({})
        self._indent += 1
        for s in stmts:
            self.emit_stmt(s)
        self._indent -= 1
        self.scopes.pop()
        self.aliases.pop()

    def emit_inline_block(self, stmts: list) -> None:
        self.emit_line("{")
        self.emit_block_body(stmts)
        self.emit_line("}")

    def emit_inline_or_line(self, text: str, inline: bool) -> None:
        if inline:
            self.lines.append(text)
        else:
            self.emit_line(text + ("" if text.endswith(";") or text == "discard;" else ";"))

    def emit_expr_stmt(self, expr) -> Optional[str]:
        # clip(x); -> if (ce_clip(x)) discard;
        if expr[0] == "call" and expr[1][0] == "ident":
            name = expr[1][1]
            args = expr[2]
            if name == "clip":
                if len(args) != 1:
                    raise ShaderError("clip() takes one argument", 0, self.origin)
                self.uses_clip = True
                return f"if (ce_clip({self.emit_expr(args[0])})) discard;"
            if name in ("sincos",):
                if len(args) != 3:
                    raise ShaderError("sincos() takes three arguments", 0, self.origin)
                x = self.emit_expr(args[0])
                s = self.emit_lvalue(args[1])
                c = self.emit_lvalue(args[2])
                return f"{s} = sin({x}); {c} = cos({x});"
            if name in ("asfloat", "asint", "asuint"):
                if len(args) != 1:
                    raise ShaderError(f"{name}() takes one argument", 0, self.origin)
                target = {"asfloat": "float", "asint": "int", "asuint": "uint"}[name]
                return f"{target}BitsToFloat" if False else self._bitcast(name, args[0])
        if expr[0] == "expr":
            return self.emit_expr(expr[1])
        return self.emit_expr(expr)

    def _bitcast(self, name: str, arg) -> str:
        atype = self.infer_type(arg)
        base, count = vector_info(atype) if atype else ("float", 1)
        tgt = {"asfloat": "float", "asint": "int", "asuint": "uint"}[name]
        src_t = {"float": "floatBitsToInt", "int": "intBitsToFloat",
                 "uint": "uintBitsToFloat"}[base] if base != tgt else None
        if base == tgt:
            return self.emit_expr(arg)
        # GLSL bitcast functions work on int/uint; float<->int only scalar/vec.
        if tgt == "float":
            fn = "intBitsToFloat" if base == "int" else "uintBitsToFloat"
        elif base == "float":
            fn = "floatBitsToInt" if tgt == "int" else "floatBitsToUint"
        else:
            return f"{tgt}({self.emit_expr(arg)})"
        return f"{fn}({self.emit_expr(arg)})"

    def emit_return(self, expr) -> None:
        if not self.in_entry or self.entry is None:
            if expr is None:
                self.emit_line("return;")
            else:
                self.emit_line(f"return {self.emit_expr(expr)};")
            return
        mode = self.entry.return_mode
        if mode == "position":
            if expr is None:
                self.emit_line("return;")
            else:
                self.emit_line(f"gl_Position = {self.emit_expr(expr)};")
                self.emit_line("return;")
            return
        if mode == "target":
            if expr is None:
                self.emit_line("return;")
            else:
                self.emit_line(f"frag_color = {self.emit_expr(expr)};")
                self.emit_line("return;")
            return
        if mode == "struct":
            # Fields were already written through the struct alias; a return of
            # a local struct variable needs no copy.
            if expr is not None and expr[0] == "ident":
                alias = self.lookup_alias(expr[1])
                if alias is not None:
                    self.emit_line("return;")
                    return
            if expr is None:
                self.emit_line("return;")
                return
            # Support returning an inline struct constructed via initializer.
            if expr[0] == "init" and self.entry.return_alias is not None:
                sdef = self.p.structs.get(self.functions["main"].return_type)
                assert sdef is not None
                mapper = self.entry.return_alias
                for f, item in zip(sdef.fields, expr[1]):
                    target = mapper.get(f.name)
                    if target:
                        self.emit_line(f"{target} = {self.emit_expr(item)};")
                self.emit_line("return;")
                return
            self.emit_line("return;")
            return
        # mode none: entry returns nothing usable in GLSL
        if expr is None:
            self.emit_line("return;")
        else:
            self.emit_line(f"{self.emit_expr(expr)};")

    def render_vdecl_inline(self, stmt) -> str:
        _, quals, base, decls = stmt
        parts = []
        for name, dims, init in decls:
            typ = glsl_type(base, self.p.struct_names)
            dim_part = "".join(f"[{d}]" for d in dims)
            if init is not None:
                parts.append(f"{typ} {name}{dim_part} = {self.emit_initializer(init, base)}")
            else:
                parts.append(f"{typ} {name}{dim_part}")
            self.scopes[-1][name] = base
        return ", ".join(parts)

    def emit_vdecl(self, stmt, inline: bool = False) -> None:
        _, quals, base, decls = stmt
        sdef = self.p.structs.get(base)
        if sdef is not None and sdef.has_semantics:
            # Struct alias declaration: no GLSL variable, just a field map.
            for name, dims, init in decls:
                if self.in_entry and self.entry is not None:
                    fmap = self._alias_for_entry_struct(sdef)
                else:
                    fmap = {}
                self.aliases[-1][name] = fmap
                self.scopes[-1][name] = base
            return
        for name, dims, init in decls:
            typ = glsl_type(base, self.p.struct_names)
            dim_part = "".join(f"[{d}]" for d in dims)
            const_kw = "const " if "const" in quals else ""
            if init is not None:
                init_text = self.emit_initializer(init, base, len(dims))
                text = f"{const_kw}{typ} {name}{dim_part} = {init_text};"
            else:
                text = f"{const_kw}{typ} {name}{dim_part};"
            self.scopes[-1][name] = base
            if inline:
                self.lines.append(text)
            else:
                self.emit_line(text)

    def _alias_for_entry_struct(self, sdef: StructDef) -> dict[str, str]:
        fmap: dict[str, str] = {}
        for f in sdef.fields:
            sem = f.semantic.upper()
            glsl = glsl_type(f.type)
            if self.stage == "vertex" and sem == "SV_POSITION":
                fmap[f.name] = "gl_Position"
            elif sem.startswith("SV_TARGET"):
                self.output_lines.append(f"out {glsl} frag_color;")
                fmap[f.name] = "frag_color"
            else:
                self.output_lines.append(f"out {glsl} {f.name};")
                fmap[f.name] = f.name
        return fmap

    def emit_initializer(self, init, hlsl_type: str, depth: int = 0) -> str:
        if init[0] == "init":
            items = init[1]
            if depth > 0:
                elem = glsl_type(hlsl_type, self.p.struct_names)
                inner = ", ".join(self.emit_expr(it) for it in items)
                return f"{elem}[{len(items)}]({inner})"
            inner = ", ".join(self.emit_expr(it) for it in items)
            return f"{glsl_type(hlsl_type, self.p.struct_names)}({inner})"
        return self.emit_expr(init)

    # -- expressions --------------------------------------------------------
    def emit_paren_expr(self, expr) -> str:
        return f"({self.emit_expr(expr)})"

    def emit_lvalue(self, node) -> str:
        if node[0] == "member":
            base, name = node[1], node[2]
            if base[0] == "ident":
                alias = self.lookup_alias(base[1])
                if alias is not None and name in alias:
                    return alias[name]
        if node[0] == "ident":
            if self.in_entry and self.entry is not None:
                rw = self.entry.ident_rewrites.get(node[1])
                if rw:
                    return rw
        return self.emit_expr(node)

    def emit_expr(self, node) -> str:
        kind = node[0]
        if kind == "num":
            return self.normalize_number(node[1])
        if kind == "bool":
            return "true" if node[1] == "true" else "false"
        if kind == "string":
            return node[1]
        if kind == "ident":
            name = node[1]
            if self.in_entry and self.entry is not None:
                rw = self.entry.ident_rewrites.get(name)
                if rw:
                    return rw
            return name
        if kind == "unary":
            return f"{node[1]}{self.emit_expr(node[2])}"
        if kind == "postfix":
            return f"{self.emit_expr(node[2])}{node[1]}"
        if kind == "binary":
            op = node[1]
            l = self.emit_expr(node[2])
            r = self.emit_expr(node[3])
            if op in ("&&", "||"):
                return f"({l} {op} {r})"
            return f"({l} {op} {r})"
        if kind == "assign":
            op = node[1]
            lhs = self.emit_lvalue(node[2])
            rhs = self.emit_expr(node[3])
            return f"{lhs} {op} {rhs}"
        if kind == "ternary":
            c = self.emit_expr(node[1])
            a = self.emit_expr(node[2])
            b = self.emit_expr(node[3])
            return f"(({c}) ? ({a}) : ({b}))"
        if kind == "comma":
            return f"{self.emit_expr(node[1])}, {self.emit_expr(node[2])}"
        if kind == "cast":
            typ = self.parse_cast_type(node[1])
            return f"{typ}({self.emit_expr(node[2])})"
        if kind == "index":
            return f"{self.emit_expr(node[1])}[{self.emit_expr(node[2])}]"
        if kind == "member":
            return self.emit_member(node)
        if kind == "init":
            return "{" + ", ".join(self.emit_expr(x) for x in node[1]) + "}"
        if kind == "call":
            return self.emit_call(node)
        raise ShaderError(f"unsupported expression '{kind}'", 0, self.origin)

    def parse_cast_type(self, text: str) -> str:
        base, _, dims = text.partition("[")
        result = glsl_type(base, self.p.struct_names)
        if dims:
            # e.g. "float[4]" -> use float[4](x) constructor form.
            dims = "[" + dims
            if base == "float":
                result = "float" + dims
            else:
                result = glsl_type(base) + dims
        return result

    def normalize_number(self, text: str) -> str:
        t = text
        if t.lower().startswith("0x"):
            t = t.rstrip("uUlL")
            return t
        t = t.rstrip("fFhHuUlL")
        if t.endswith("."):
            t += "0"
        if t.startswith("."):
            t = "0" + t
        # GLSL ES? 460 supports float suffix but plain literals are float.
        return t

    def emit_member(self, node) -> str:
        base, name = node[1], node[2]
        if base[0] == "ident":
            alias = self.lookup_alias(base[1])
            if alias is not None and name in alias:
                return alias[name]
        # Texture sample method handling is done in emit_call for calls; a bare
        # member such as .rgb stays a swizzle.
        return f"{self.emit_expr(base)}.{name}"

    def emit_call(self, node) -> str:
        callee, args = node[1], node[2]
        # Method calls on textures: tex.Sample(sampler, uv), .SampleLevel,
        # .GetDimensions, .Load.
        if callee[0] == "member":
            base, method = callee[1], callee[2]
            if method in ("Sample", "SampleLevel", "SampleBias", "SampleGrad", "Load"):
                tex = self.emit_expr(base)
                if method == "Sample" and len(args) == 2:
                    return f"texture({tex}, {self.emit_expr(args[1])})"
                if method == "SampleLevel" and len(args) == 3:
                    return (f"textureLod({tex}, {self.emit_expr(args[1])}, "
                            f"{self.emit_expr(args[2])})")
                if method == "SampleBias" and len(args) == 3:
                    return (f"texture({tex}, {self.emit_expr(args[1])}, "
                            f"{self.emit_expr(args[2])})")
                if method == "SampleGrad" and len(args) == 4:
                    return (f"textureGrad({tex}, {self.emit_expr(args[1])}, "
                            f"{self.emit_expr(args[2])}, {self.emit_expr(args[3])})")
                if method == "Load" and len(args) == 2:
                    loc = self.emit_expr(args[1])
                    return f"texelFetch({tex}, ivec2(({loc}).xy), int(({loc}).z))"
                raise ShaderError(f"unsupported texture method '{method}' with "
                                  f"{len(args)} arguments", 0, self.origin)
            if method == "GetDimensions":
                tex = self.emit_expr(base)
                if len(args) == 2:
                    w = self.emit_lvalue(args[0])
                    h = self.emit_lvalue(args[1])
                    wt = self.lvalue_cast_type(args[0])
                    ht = self.lvalue_cast_type(args[1])
                    return (f"{w} = {wt}(textureSize({tex}, 0).x); "
                            f"{h} = {ht}(textureSize({tex}, 0).y)")
                if len(args) == 3:
                    w = self.emit_lvalue(args[0])
                    h = self.emit_lvalue(args[1])
                    m = self.emit_lvalue(args[2])
                    wt = self.lvalue_cast_type(args[0])
                    ht = self.lvalue_cast_type(args[1])
                    mt = self.lvalue_cast_type(args[2])
                    return (f"{w} = {wt}(textureSize({tex}, 0).x); "
                            f"{h} = {ht}(textureSize({tex}, 0).y); "
                            f"{m} = {mt}(textureSize({tex}, 0).z)")
                raise ShaderError("GetDimensions expects 2 or 3 arguments", 0, self.origin)
            # Struct field that is a function pointer is not supported; ordinary
            # member calls are rare in the subset.
            raise ShaderError(f"unsupported method call '.{method}()'", 0, self.origin)

        if callee[0] == "ident":
            name = callee[1]
            # Type constructors (including casts spelled like calls).
            if is_type_token(name) or name in self.p.struct_names:
                glsl = glsl_type(name, self.p.struct_names)
                return f"{glsl}({', '.join(self.emit_expr(a) for a in args)})"
            if name == "mul":
                if len(args) != 2:
                    raise ShaderError("mul() takes two arguments", 0, self.origin)
                return f"(({self.emit_expr(args[0])}) * ({self.emit_expr(args[1])}))"
            if name == "mad":
                if len(args) != 3:
                    raise ShaderError("mad() takes three arguments", 0, self.origin)
                return (f"(({self.emit_expr(args[0])}) * ({self.emit_expr(args[1])}) + "
                        f"({self.emit_expr(args[2])}))")
            if name == "saturate":
                if len(args) != 1:
                    raise ShaderError("saturate() takes one argument", 0, self.origin)
                return f"clamp({self.emit_expr(args[0])}, 0.0, 1.0)"
            if name == "clip":
                self.uses_clip = True
                if len(args) != 1:
                    raise ShaderError("clip() takes one argument", 0, self.origin)
                return f"ce_clip({self.emit_expr(args[0])})"
            if name in ("asfloat", "asint", "asuint"):
                if len(args) != 1:
                    raise ShaderError(f"{name}() takes one argument", 0, self.origin)
                return self._bitcast(name, args[0])
            if name == "sincos":
                raise ShaderError("sincos() is only supported as a statement", 0, self.origin)
            if name in INTRINSIC_RENAMES and INTRINSIC_RENAMES[name]:
                name = INTRINSIC_RENAMES[name]  # type: ignore[assignment]
            return f"{name}({', '.join(self.emit_expr(a) for a in args)})"
        return f"{self.emit_expr(callee)}({', '.join(self.emit_expr(a) for a in args)})"

    def lvalue_cast_type(self, node) -> str:
        typ = self.infer_type(node)
        if typ is None:
            return "int"
        return glsl_type(typ)

    # -- light type inference ----------------------------------------------
    def infer_type(self, node) -> Optional[str]:
        kind = node[0]
        if kind == "num":
            t = node[1]
            if t.lower().startswith("0x"):
                return "uint" if "u" in t.lower() else "int"
            low = t.lower()
            if low.endswith("u"):
                return "uint"
            if any(c in low for c in ".e") or low.endswith("f") or low.endswith("h"):
                return "float"
            return "int"
        if kind == "bool":
            return "bool"
        if kind == "ident":
            return self.lookup_type(node[1])
        if kind == "unary":
            return self.infer_type(node[2])
        if kind == "postfix":
            return self.infer_type(node[2])
        if kind == "cast":
            return node[1].split("[")[0]
        if kind == "assign":
            return self.infer_type(node[2])
        if kind == "ternary":
            return self.infer_type(node[2]) or self.infer_type(node[3])
        if kind == "comma":
            return self.infer_type(node[2])
        if kind == "binary":
            op = node[1]
            if op in ("==", "!=", "<", ">", "<=", ">=", "&&", "||"):
                lt = self.infer_type(node[2])
                if lt and vector_info(lt)[1] > 1:
                    base, count = vector_info(lt)
                    return f"{'bool' if base == 'bool' else base}{count}"
                return "bool"
            lt = self.infer_type(node[2]) or "float"
            rt = self.infer_type(node[3]) or "float"
            return self.promote_types(lt, rt)
        if kind == "index":
            bt = self.infer_type(node[1])
            if bt is None:
                return None
            m = VEC_RE.match(bt)
            if m and not m.group(3):
                return ("float" if m.group(1) in ("float", "half", "min16float", "fixed")
                        else SCALAR_TYPES.get(m.group(1), "float"))
            if bt in SCALAR_TYPES or bt in ("float", "int", "uint", "bool"):
                return bt
            return None
        if kind == "member":
            base, name = node[1], node[2]
            if base[0] == "ident":
                alias = self.lookup_alias(base[1])
                if alias is not None:
                    sdef = self.p.structs.get(self.lookup_type(base[1]) or "")
                    if sdef:
                        for f in sdef.fields:
                            if f.name == name:
                                return f.type
            bt = self.infer_type(base)
            if bt:
                m = VEC_RE.match(bt)
                if m:
                    count = len(name)
                    if set(name) <= set("xyzwrgba") and count in (1, 2, 3, 4):
                        base_name = m.group(1)
                        return base_name if count == 1 else f"{base_name}{count}"
            return None
        if kind == "call":
            callee, args = node[1], node[2]
            if callee[0] == "member":
                method = callee[2]
                if method in ("Sample", "SampleLevel", "SampleBias", "SampleGrad", "Load"):
                    return "float4"
                return None
            if callee[0] == "ident":
                name = callee[1]
                if is_type_token(name):
                    return name
                if name in self.p.struct_names:
                    return name
                if name in self.functions:
                    return self.functions[name].return_type
                if name in ("dot", "length", "distance", "determinant"):
                    return "float"
                if name in ("normalize", "reflect", "refract", "cross", "lerp", "mix",
                            "saturate", "clamp", "min", "max", "abs", "floor", "ceil",
                            "frac", "fract", "sqrt", "rsqrt", "inversesqrt", "pow",
                            "sin", "cos", "tan", "asin", "acos", "atan", "atan2",
                            "exp", "exp2", "log", "log2", "step", "smoothstep", "sign",
                            "round", "trunc", "fmod", "mod", "frac", "fmod", "mad",
                            "ddx", "ddy", "fwidth", "degrees", "radians", "transpose",
                            "inverse", "mul"):
                    if name in ("dot", "length", "distance", "determinant"):
                        return "float"
                    if name == "mul" and len(args) == 2:
                        return self.promote_types(self.infer_type(args[0]) or "float",
                                                  self.infer_type(args[1]) or "float")
                    if name == "saturate" or name == "clamp":
                        return self.infer_type(args[0]) if args else "float"
                    if name == "mad" and len(args) == 3:
                        return self.promote_types(self.infer_type(args[0]) or "float",
                                                  self.infer_type(args[1]) or "float")
                    if len(args) >= 2 and name in ("lerp", "mix", "min", "max", "fmod",
                                                   "mod", "step", "pow", "atan2"):
                        return self.promote_types(self.infer_type(args[0]) or "float",
                                                  self.infer_type(args[1]) or "float")
                    if args:
                        return self.infer_type(args[0])
                    return "float"
                if name in ("tex2D", "tex2Dlod", "texCUBE", "tex2Dgrad", "tex2Dproj"):
                    return "float4"
                if name in ("all", "any", "isnan", "isinf"):
                    return "bool"
                if name in ("equal", "notEqual", "lessThan", "greaterThan",
                            "lessThanEqual", "greaterThanEqual"):
                    return "bool4"
                if name == "textureSize":
                    return "int2"
                if name.startswith("floatBitsTo") or name.startswith("intBitsTo") or \
                        name.startswith("uintBitsTo"):
                    return "float" if name.endswith("Float") else "int"
                return None
        return None

    def promote_types(self, a: str, b: str) -> str:
        ba, ca = vector_info(a)
        bb, cb = vector_info(b)
        count = max(ca, cb)
        base = ba
        order = ["bool", "int", "uint", "float", "double"]
        if bb in order and ba in order:
            base = bb if order.index(bb) > order.index(ba) else ba
        # Preserve the HLSL spelling basis for future vector_info lookups.
        if base == "float":
            base_name = "float"
        elif base == "int":
            base_name = "int"
        elif base == "uint":
            base_name = "uint"
        elif base == "bool":
            base_name = "bool"
        elif base == "double":
            base_name = "double"
        else:
            base_name = "float"
        return base_name if count == 1 else f"{base_name}{count}"


# ---------------------------------------------------------------------------
# Cg front-end (tertiary)

_CG_PREAMBLE_RE = re.compile(r"\bsampler2D\s+(\w+)\s*;")


def cg_to_hlsl(text: str) -> str:
    """Rewrite the small set of Cg spellings Cardboard Engine accepts.

    Cg shaders written for the HLSL profile mostly work unchanged; this helper
    maps Cg's `sampler2D`/`samplerCUBE` declarations, `tex2D`/`texCUBE` sampling
    and Cg `in`/`out`/`uniform` parameter qualifiers that HLSL does not use.
    """
    lines = []
    for line in text.splitlines():
        stripped = line.strip()
        if re.match(r"^(uniform\s+)?sampler(2D|CUBE|3D)\s+\w+\s*(:.*)?;$", stripped):
            m = re.match(r"^(?:uniform\s+)?sampler(2D|CUBE|3D)\s+(\w+)", stripped)
            assert m
            kind = {"2D": "Texture2D", "CUBE": "TextureCube", "3D": "Texture3D"}[m.group(1)]
            lines.append(f"{kind} {m.group(2)} : register(t0);")
            continue
        lines.append(line)
    out = "\n".join(lines) + "\n"
    # Cg tex2D(name, uv) already renamed by the intrinsic table; the first
    # argument is the texture name directly, which matches GLSL texture().
    return out


# ---------------------------------------------------------------------------
# Public API used by the build tool


def is_glsl_source(text: str) -> bool:
    for line in text.splitlines()[:5]:
        if line.strip().startswith("#version"):
            return True
    return False


def detect_language(path: Optional[str], text: str) -> str:
    if path:
        suffix = Path(path).suffix.lower()
        if suffix in (".glsl", ".vert", ".frag", ".geom", ".comp", ".tesc", ".tese"):
            return "glsl"
        if suffix in (".cg", ".cgfx", ".cginc"):
            return "cg"
        if suffix in (".hlsl", ".fx", ".fxh"):
            return "hlsl"
    return "glsl" if is_glsl_source(text) else "hlsl"


def translate_source(source: str, stage: str, origin: str = "<string>",
                     language: Optional[str] = None,
                     include_dirs: Optional[list[Path]] = None) -> str:
    """Translate one shader source to GLSL 460.

    `language` may be "hlsl", "cg", "glsl" or None (auto-detect).
    GLSL sources are returned unchanged.
    """
    if stage not in ("vertex", "fragment"):
        raise ValueError("stage must be 'vertex' or 'fragment'")
    if language is None:
        language = detect_language(origin if origin != "<string>" else None, source)
    language = language.lower()
    if language in ("glsl", "glsl460"):
        return source if source.endswith("\n") else source + "\n"
    if language in ("cg", "cgfx"):
        source = cg_to_hlsl(source)
    elif language not in ("hlsl", "fx"):
        raise ShaderError(f"unknown shader language '{language}'", 0, origin)
    base_dir = Path(origin).parent if origin and origin != "<string>" else Path.cwd()
    expanded, _ = preprocess(source, base_dir, origin, include_dirs or [])
    tokens = tokenize(expanded, origin)
    parser = Parser(tokens, origin)
    parser._typedefs = {}  # type: ignore[attr-defined]
    parser.parse()
    translator = Translator(parser, stage, origin)
    return translator.translate()


def translate_file(path: Path, stage: str, language: Optional[str] = None,
                   include_dirs: Optional[list[Path]] = None) -> str:
    text = path.read_text(encoding="utf-8")
    if language is None:
        language = detect_language(str(path), text)
    if language == "glsl":
        return text if text.endswith("\n") else text + "\n"
    return translate_source(text, stage, str(path), language, include_dirs)


def c_string_literal(text: str) -> str:
    out = []
    for line in text.splitlines():
        escaped = line.replace("\\", "\\\\").replace('"', '\\"')
        out.append(f'    "{escaped}\\n"')
    if not out:
        return '    ""'
    return "\n".join(out)


def validate_glsl(source: str, stage: str, tool: str = "glslangValidator") -> None:
    suffix = ".vert" if stage == "vertex" else ".frag"
    with tempfile.TemporaryDirectory() as td:
        path = Path(td) / ("shader" + suffix)
        path.write_text(source, encoding="utf-8")
        result = subprocess.run([tool, str(path)], capture_output=True, text=True)
        if result.returncode != 0:
            raise ShaderError(
                f"generated GLSL failed {tool} validation ({stage}):\n"
                f"{result.stdout}{result.stderr}", 0, "")


def main(argv: Optional[list[str]] = None) -> int:
    ap = argparse.ArgumentParser(
        description="Translate Cardboard Engine HLSL/Cg shaders to GLSL 460 "
                    "(GLSL inputs pass through).")
    ap.add_argument("input", help="shader source file (.hlsl, .cg or .glsl)")
    ap.add_argument("--stage", choices=("vertex", "fragment"), required=True,
                    help="shader stage")
    ap.add_argument("--language", choices=("auto", "hlsl", "cg", "glsl"),
                    default="auto", help="source language (default: by extension)")
    ap.add_argument("-I", "--include-dir", action="append", default=[],
                    help="extra directory for #include \"file\" (repeatable)")
    ap.add_argument("-o", "--output", help="write GLSL to this file")
    ap.add_argument("--emit-c", metavar="HEADER",
                    help="write a C header defining the GLSL string symbols")
    ap.add_argument("--symbol-prefix", default="ce_shader", help=argparse.SUPPRESS)
    ap.add_argument("--validate", action="store_true",
                    help="validate the generated GLSL with glslangValidator")
    args = ap.parse_args(argv)

    path = Path(args.input)
    if not path.is_file():
        print(f"hlsl2glsl: no such file: {path}", file=sys.stderr)
        return 2
    lang = None if args.language == "auto" else args.language
    include_dirs = [Path(d) for d in args.include_dir]
    try:
        glsl = translate_file(path, args.stage, lang, include_dirs)
        if args.validate:
            validate_glsl(glsl, args.stage)
    except ShaderError as exc:
        print(f"hlsl2glsl: {exc}", file=sys.stderr)
        return 1

    if args.output:
        Path(args.output).write_text(glsl, encoding="utf-8")
    if args.emit_c:
        stem = re.sub(r"[^A-Za-z0-9]+", "_", path.stem).strip("_").lower()
        stage = "vs" if args.stage == "vertex" else "fs"
        symbol = f"{args.symbol_prefix}_{stage}_{stem}"
        header = (
            f"/* Generated by tools/hlsl2glsl.py from {path.name}. Do not edit. */\n"
            f"#ifndef {symbol.upper()}_H\n#define {symbol.upper()}_H\n"
            f"static const char {symbol}[] =\n{c_string_literal(glsl)};\n"
            f"#endif\n"
        )
        Path(args.emit_c).write_text(header, encoding="utf-8")
    if not args.output and not args.emit_c:
        sys.stdout.write(glsl)
    return 0


if __name__ == "__main__":
    sys.exit(main())
