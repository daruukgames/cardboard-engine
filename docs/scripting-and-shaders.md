# Scripting and shaders

Cardboard Engine uses **Python** for scripting and **HLSL** as its primary
shading language, with plain GLSL as the secondary language and Cg accepted as
the tertiary language through the same front-end.

## Python scripting

Desktop builds that find CPython 3.14 headers and libraries (for example the
`python3-dev` package; the Makefile checks `pkg-config python3`, then falls
back to `python3-config --embed --ldflags`) compile `src/pyscript.c` with
`CE_ENABLE_PYSCRIPT` and link `libpython`. The engine's `ce_pyscript_*` API
mirrors the numeric `ce_script_*` runtime:

```c
ce_pyscript *script = ce_pyscript_create();
ce_pyscript_exec(script, "def speed(base):\n    return base * 1.5\n");
ce_pyscript_register_host(script, "native_log", my_host, user);
double value = 0.0;
ce_pyscript_call(script, "speed", (double[]){4.0}, 1, &value);
ce_pyscript_get_number(script, "some_global", &value);
ce_pyscript_set_number(script, "some_global", 3.0);
ce_pyscript_destroy(script);
```

Host functions have the signature

```c
typedef bool (*ce_pyscript_host_fn)(ce_pyscript *script, const char *name,
                                    const double *args, int arg_count,
                                    double *result, void *user);
```

and receive numeric arguments; returning `false` raises `RuntimeError` in the
script. `ce_pyscript_error_line()` and `ce_pyscript_error_message()` report the
last failure without breaking later valid calls. `ce_pyscript_available()`
tells whether the build embedded CPython.

### Sandbox

Each `ce_pyscript` runs in its own globals dictionary with a restricted
builtins table: arithmetic, containers, iteration, formatting, safe exception
types and a `print` that goes to the engine log are available, while imports,
`open`, `eval`, `exec`, `compile`, `globals`, `locals`, `vars`, `dir`,
`getattr`/`setattr`/`delattr`, `type` and class creation are not. Host
functions are the only way to reach engine state.

### Pypperoni-style ahead-of-time blobs

Upstream Pypperoni targets old Python versions and has no fork supporting
Python 3.14, so Cardboard Engine ships its own Pypperoni-style sealing layer
rather than linking the upstream project:

```sh
python3 tools/pypperoni.py gameplay.py -o gameplay.pyce
python3 tools/pypperoni.py --check gameplay.pyce
python3 tools/pypperoni.py --inspect gameplay.pyce
```

`tools/pypperoni.py` compiles the source with the running CPython 3.14 to a
marshalled code object, prefixes a `CEPYPP01` header (format version, flags,
payload length, FNV-1a 64 checksum) and XOR-obfuscates the payload with an
xorshift64* keystream. `ce_pyscript_exec_blob()` verifies the header, length
and checksum before loading and running the code object:

```c
bool ok = ce_pyscript_exec_blob(script, blob_bytes, blob_size);
```

This is an integrity/obfuscation seal, not cryptographic encryption: it
rejects corrupted or casually edited blobs, and it does not turn bytecode into
a secret. Blobs are tied to the CPython bytecode version that compiled them
(3.14); recompile them when changing Python minor versions, and rebuild with
the same Python minor version as the tool.

### Platforms without CPython (PS5)

`Makefile.ps5` does not define `CE_ENABLE_PYSCRIPT`; `src/pyscript.c` then
compiles stubs where `ce_pyscript_available()` is false and
`ce_pyscript_create()` returns an object whose operations fail with an
explanatory error message. The deterministic numeric `ce_script_*` interpreter
stays available everywhere, including PS5.

## Shaders

### HLSL-first prefab catalog

The 44 built-in shader prefabs are authored in HLSL under
`shaders/prefabs/` (`<name>.hlsl` fragments plus `post_vertex.hlsl`,
`mesh_vertex.hlsl`, `general.vertex_wave.vertex.hlsl` and the
`post_common.hlsl` / `mesh_common.hlsl` preludes). `tools/hlsl2glsl.py`
translates the supported HLSL profile to GLSL 460, and
`tools/build_shader_prefabs.py` runs that translator over every prefab and
writes the checked-in generated header `src/shader_prefabs_gen.h`.

```sh
./cebs --force build shader-prefabs           # regenerate src/shader_prefabs_gen.h
python3 tools/build_shader_prefabs.py --validate  # validate with glslangValidator
```

The generated header is checked in, so the PS5 build and ordinary desktop
builds need no Python at build time for shader prefabs. The public
`ce_shader_prefab_*` API is unchanged: vertex/fragment source accessors return
the compiled `#version 460 core` GLSL ready for `ce_shader_create()`, and
`ce_shader_prefab_source_language()` reports `CE_SHADER_LANGUAGE_HLSL` for
valid prefabs.

The translator supports the documented HLSL subset used by the prefabs:
structs with vertex/fragment semantics (`SV_Position`, `SV_Target`,
`SV_VertexID`, `POSITION`, `NORMAL`, `TEXCOORDn`, `COLORn`), `cbuffer`
blocks (flattened to uniforms), `static const` arrays, `Texture2D` /
`TextureCube` / `SamplerState` with `.Sample`, `.SampleLevel` and
`.GetDimensions`, Cg `sampler2D` / `tex2D`, `if`/`else`, loops, `return`,
`discard`, `#include`, and HLSL intrinsics mapped to GLSL (`lerp`→`mix`,
`frac`→`fract`, `saturate`, `rsqrt`, `atan2`, `fmod`, `ddx`/`ddy`, `mul`,
`mad`, `clip`, `sincos`, casts).

CLI:

```sh
python3 tools/hlsl2glsl.py shader.hlsl --stage fragment --validate -o shader.frag
```

### Loading shader files

`ce_shader_load()` and `ce_shader_load_ex()` read a GLSL vertex/fragment pair
from disk and compile it with `ce_shader_create()`:

```c
const char *include_dirs[] = {"shaders/include"};
ce_shader_load_options options = ce_shader_load_options_default();
options.include_dirs = include_dirs;
options.include_dir_count = 1;
options.language = CE_SHADER_LANGUAGE_GLSL; /* AUTO detects both stages */

ce_shader *shader = ce_shader_load_ex("shaders/water.vert",
                                      "shaders/water.frag", NULL, &options);
/* ... draw ... */
if (!ce_shader_reload(shader, "shaders/water.vert", "shaders/water.frag",
                      &options))
    CE_WARN("water shader did not recompile; keeping the old program");
ce_shader_destroy(shader);
```

The preprocessor in `src/shaderloader.c` has no OpenGL dependency and can be
used on its own to inspect or translate source pairs:

```c
ce_shader_sources sources;
if (ce_shader_sources_load("shaders/water.vert", "shaders/water.frag",
                           &options, &sources)) {
    ce_shader_language language = sources.language;
    printf("%s\n", sources.vertex);
    ce_shader_sources_free(&sources);
}
```

Behaviour:

- quoted `#include "file"` is resolved relative to the including file first,
  then each `include_dirs` entry in order; angle-bracket includes, missing
  includes, include cycles and nesting deeper than 16 levels are errors;
- `#include` text inside block comments is ignored, `#pragma once` is honored
  per stage (a header shared by the vertex and fragment stages is expanded in
  each), and UTF-8 BOMs are stripped with CRLF normalized to LF;
- `CE_SHADER_LANGUAGE_AUTO` detects each stage from the expanded source and
  rejects pairs whose stages detect as different languages; an explicit
  language skips detection and is reported as-is;
- `ce_shader_load_ex()` requires `CE_SHADER_LANGUAGE_GLSL` (explicitly or by
  detection) and rejects HLSL/Cg with a message pointing at
  `tools/hlsl2glsl.py`;
- when `debug_name` is `NULL` it is derived from the file basenames without
  extensions;
- `ce_shader_reload()` compiles the new program before swapping it in. On
  failure the old program and its uniform cache stay active; on success the
  program is replaced and the uniform cache is cleared.

### Language identifiers

`src/shaderlang.c` provides `ce_shader_language_name()`,
`ce_shader_language_from_name()`, `ce_shader_language_detect()` and
`ce_shader_language_extension()` for `CE_SHADER_LANGUAGE_HLSL` (primary),
`CE_SHADER_LANGUAGE_GLSL` (secondary), `CE_SHADER_LANGUAGE_CG` (tertiary) and
`CE_SHADER_LANGUAGE_AUTO`.

The built-in renderer's internal GLSL shaders (`src/renderer.c`,
`src/render2d.c` and the ray-tracing kernels) are not converted to HLSL yet;
the HLSL-first pipeline currently covers the prefab catalog, and
`ce_shader_create()` continues to take GLSL source strings.

### Caveat

`glslangValidator` is optional and only needed for `--validate` in
`tools/build_shader_prefabs.py`. `spirv-cross` is not used.

## Editor Python panel

Cardboard Workshop's right-hand Python tab is a scratchpad that runs snippets
through `ce_pyscript_create()` with numeric host callbacks into the scene, so
you can query entity count/positions or drive edits while the editor is open.
The panel is desktop-only like the rest of the editor UI.
