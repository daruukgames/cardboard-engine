# CEBS — Cardboard Engine Build System

CEBS is a self-contained build system for Cardboard Engine, written in plain
Java with no third-party dependencies. It reads a declarative `cebs.toml`,
plans a task graph, builds in parallel with SHA-256 based incremental caching,
and ships an interactive terminal dashboard (TUI).

CEBS replaces the retired `Makefile` build commands: every former target in
the root `Makefile` now prints a notice pointing at CEBS (its CEBS mention is
an OSC 8 hyperlink to the `./cebs` launcher in terminals that support them),
while `make cebs`, `make cebs-test` and `make cebs-doctor` still forward to
`./cebs`. Both write the same outputs under `build/`. Nothing in the engine
sources depends on CEBS. The PS5 cross-build remains in `Makefile.ps5` and is
run directly with `make -f Makefile.ps5` (see [ps5.md](ps5.md)).

![CEBS dashboard on a 130x38 terminal](artifacts/cebs/dashboard.png)

- Launcher: `./cebs` (repository root)
- Sources: `tools/cebs/src/main/java/dev/cardboard/cebs/`
- Build file: `cebs.toml`
- State (signatures, depfiles, history): `.cebs/state/`
- CEBS's own compiled classes: `tools/cebs/out/` (generated, ignored)

## Requirements

- A JDK 17 or newer (`javac` and `java` on `PATH`, or set `JAVAC` / `JAVA`).
  The first `./cebs` run compiles the build system itself into
  `tools/cebs/out/classes` (about two seconds); later runs reuse those classes
  and recompile automatically whenever a CEBS source file changes.
- The native toolchain used by `cebs.toml`: `cc`, `c++`, `ar`, `pkg-config`,
  `python3` (for the shader generators and the script fixture), plus GLFW 3 /
  OpenAL / CPython development files for the demo, tests and scripting.

Run `./cebs doctor` to check everything CEBS needs and see the resolved flags.

## Command line

```
./cebs                         Open the interactive dashboard (TUI)
./cebs tui [target]            Open the dashboard focused on a target
./cebs build [target...]       Build targets with plain output (default: project defaults)
./cebs run [action...]         Build dependencies and run actions (default: run)
./cebs test                    Shortcut for `cebs run test`
./cebs plan [target...]        Print the ordered task graph without building
./cebs list                    List targets, groups and descriptions
./cebs clean                   Remove build/ and .cebs/state/
./cebs doctor                  Check toolchain, libraries and terminal support
./cebs version                 Print the CEBS version
./cebs help                    Show usage
```

Options:

| Option | Meaning |
| --- | --- |
| `-C, --directory DIR` | Use `DIR` as the project directory |
| `--config FILE` | Use an alternate build file (default `cebs.toml`) |
| `-j, --jobs N` | Number of parallel tasks (default: `[build].jobs`, or one per CPU) |
| `--force`, `-B` | Rebuild every cacheable task, ignoring stored signatures |
| `--verbose`, `-v` | Print every command line |
| `--plain` | Never open the TUI; use plain build output |
| `--debug` | Compile with `-O0 -g3` |
| `--release` | Compile with `-O3 -g` |
| `--no-color` | Disable ANSI colour |
| `--ascii` | ASCII-only glyphs in the TUI and plain output (also implied by a non-UTF-8 locale) |
| `--build-only` | With `clean`, keep `.cebs/state` (signatures and history) |
| `-h`, `--help`, `-V`, `--version` | Usage / version |

Names:

- **Targets** are build artifacts: `static` libraries, `exe` programs,
  `generate` code generators, and `run` actions. `all` expands to every
  non-action target. The project's `default_targets` are used when no target is
  named.
- **Actions** (targets of kind `run`) are named `run-demo`, `run-clouds`, ...,
  `test`, `capture`, etc. `./cebs run clouds` is an alias for
  `./cebs run run-clouds` whenever `clouds` is not itself an action; a bare
  `./cebs run` picks the action `run`, then `run-demo`, then the only action if
  the project defines exactly one.
- `[action.X]` and `[target.X]` cannot share a name; the config loader rejects
  the build file with an explicit error.

Typical commands:

```sh
./cebs                         # dashboard
./cebs build demo              # engine + cardboard_demo
./cebs build all               # every library, executable and generator
./cebs test                    # unit tests + render tests
./cebs run clouds              # alias for the run-clouds action
./cebs --force -j 4 build demo # full rebuild with four workers
./cebs plan test               # inspect the task graph first
```

`./cebs clean` removes `build/` and `.cebs/state/`; it refuses to delete any
path outside the project root.

## Interactive dashboard (TUI)

`./cebs` opens a full-screen dashboard when stdin/stdout is an interactive
terminal. It uses an alternate screen, raw keyboard input and a 30 fps repaint
loop, and restores the terminal on exit (including `q`, Ctrl+C, errors and
window resizes).

Layout:

- Wide terminals (at least 104 x 28 cells): **Targets** panel on the left,
  **Status** and **Recent builds** on the right, the **Tasks** board below it,
  and the **Log** at the bottom.
- Compact terminals (down to 52 x 18): target list with the selected target's
  details beside it, then the task board and log.
- Smaller terminals show a "Terminal too small" notice and wait for a resize.

Keys:

| Key | Action |
| --- | --- |
| `↑` / `↓`, `k` / `j` | Move the selection or scroll the focused pane |
| `Tab` / `Shift+Tab`, `←` / `→`, `h` / `l` | Move focus between Targets, Tasks, History (wide only) and Log |
| `PgUp` / `PgDn`, `Home` / `End`, `g` / `G` | Page, jump to the first or last item; `End` in the log resumes following output |
| `Space` | Toggle multi-select on the highlighted target |
| `Enter` or `r` | Build the highlighted target, or all multi-selected targets |
| `a` | Build every library, executable and generator |
| `x` or `Ctrl+C` | Cancel the running build (independent branches finish, dependents are skipped) |
| `c` | Clean build outputs and CEBS state (asks for `y` confirmation) |
| `?` | Help overlay (any key closes it) |
| `q` | Quit; asks for confirmation while a build is running and cancels it first |
| `Esc` | Clear multi-selection, resume log follow, or return focus to Targets |

Notes:

- The dashboard shows the live task board (progress bar, per-task spinners,
  durations, skipped/cancelled states), a follow-the-output log, and recent
  build history with durations and counts. The status line shows a toast for
  the last action.
- Clean and quit confirmations only proceed on `y` or `Y`; any other key
  cancels them.
- With `--no-color` (or `NO_COLOR=1`) the palette falls back to bold, dim and
  inverse attributes. `--ascii` (or a non-UTF-8 locale) replaces box-drawing and
  icon glyphs with ASCII equivalents. Colour depth falls back from 24-bit to
  256 colours to attributes only, depending on `TERM` and `COLORTERM`.
- If stdin/stdout is not a terminal, or `--plain` is passed, the dashboard is
  skipped: CEBS prints a one-line notice and runs a plain build of the project
  defaults.
- Actions that open a window or read the keyboard (for example `run-demo`,
  `run-arcade`, `run-editor`) are best run from the CLI, such as
  `./cebs run demo`. The dashboard captures their output instead of handing
  them the terminal, so interactive programs may fail or block there.

## `cebs.toml` reference

The file uses a small TOML subset: `[table]` headers, dotted or quoted keys,
basic strings with escapes, integers, booleans and arrays of strings. Inline
tables and arrays of tables are not supported. Unknown keys are rejected with
an error naming the section.

### Top-level sections

```toml
[project]
name = "Cardboard Engine"
version = "1.0.0-rc5"
description = "..."
default_targets = ["demo"]

[build]
build_dir = "build"          # relative to the project root
state_dir = ".cebs/state"    # signatures, depfiles, history
jobs = 0                     # 0 = one worker per available processor
max_log_lines = 5000         # in-memory log ring buffer size (100..1000000)

[vars]
ce_link_libs = "{glfw_libs} -lGL -lm {openal_libs} -pthread {pyscript_libs}"

[probes]
glfw_libs = "pkg-config --libs glfw3 2>/dev/null || printf '%s' '-lglfw'"

[toolchain]
cc = "cc"
cxx = "c++"
ar = "ar"
opt = "-O2"                  # --debug overrides with -O0, --release with -O3
debug = "-g"                 # --debug overrides with -g3, --release with -g
cflags = "-std=c11 ... {opt} {debug} {glfw_cflags} {openal_cflags} {pyscript_cflags}"
cxxflags = "-std=c++17 ... {opt} {debug}"
```

- `[probes]` entries are shell commands run from the project root; their
  trimmed stdout becomes a variable of the same name. A non-zero exit produces
  a warning and an empty value. Probes run whenever the config is loaded, so
  they should be cheap and side-effect free.
- `[vars]` are resolved in order and may reference earlier variables, probes
  and toolchain values with `{name}`.
- `[toolchain].cflags` and `cxxflags` default to `{opt} {debug}`, so `--debug`
  and `--release` work even if a project does not define them.
- Built-in placeholders: `{root}` (absolute project root), `{config}`
  (absolute build file path), `{build}` (relative build dir), `{state}`
  (relative state dir) and `{jobs}`.

### Targets

```toml
[target.cardboard]               # static library
kind = "static"
group = "Engine"
description = "Core engine static library."
output = "libcardboard.a"        # optional; default lib<name>.a, in build_dir
sources = ["src/*.c"]
exclude = ["src/platform_ps5.c"]
includes = ["include"]
cflags = ["-DFOO"]
deps = ["shader-prefabs"]

[target.demo]                    # executable
kind = "exe"
output = "cardboard_demo"        # optional; default <name>
sources = ["examples/cardboard_demo/main.c"]
deps = ["cardboard"]
libs = ["{ce_link_libs}"]
ldflags = []
linker = "cc"                    # "cc" or "cxx"; default inferred from sources

[target.shader-prefabs]          # generator
kind = "generate"
inputs = ["shaders/prefabs/a.hlsl", "tools/build_shader_prefabs.py"]
outputs = ["src/shader_prefabs_gen.h"]   # relative to the project root
command = "python3 tools/build_shader_prefabs.py"

[target.cardboard.object_deps]   # generated-header dependencies per object
shader_prefabs = ["shader-prefabs"]
raytracer = ["raytracer-kernels"]

[action.run-demo]                # action (a run target)
group = "Actions"
description = "Build and launch the diorama demo."
deps = ["demo"]
commands = ["{build}/cardboard_demo"]
```

Target keys (strict):

- `kind`: `static`, `exe`, `generate` (or `run` as a target).
- `group`, `description`: display metadata for `list` and the TUI.
- `output` (static/exe): file name inside the build directory.
- `deps`: other targets that must complete first. A `static` dependency of an
  `exe` is linked automatically.
- `sources`, `exclude`: glob patterns relative to the project root. Every
  pattern must match at least one file.
- `includes`, `cflags`, `cxxflags`, `libs`, `ldflags`, `linker`: compile/link
  options. Lists are expanded through `{placeholders}` and split with shell
  quoting rules.
- `inputs`, `outputs`, `command`: generator parameters (exactly one command).
  Outputs may name files such as checked-in generated headers.
- `object_deps`: maps a source key (its file stem such as `raytracer`, or its
  path without extension such as `src/raytracer`) to targets that the compiled
  object waits for. Use it when a source includes a generated header. Every
  key must match at least one source of the target. The compile task also
  records the generator's signature, so regenerated headers rebuild the
  objects that consume them.
- Actions (`[action.X]` or `[target.X]` with `kind = "run"`) accept only
  `group`, `description`, `deps` and `commands`.

In `cebs.toml`, `src/shader_prefabs.c` and `src/raytracer.c` include generated
headers, so they are listed under `object_deps` and wait for the
`shader-prefabs` / `raytracer-kernels` generators before compiling.

## Incremental builds

CEBS is content based rather than timestamp based.

- Before a task runs, its **signature** is a SHA-256 hash of its kind, command
  line, toolchain settings, explicit inputs and the content of compiler
  depfiles (`-MMD -MF`) from the previous successful run. If the stored
  signature for a task matches, the task is reported as `cached` and skipped.
- Compiler commands write depfiles under `.cebs/state/deps/`. Header changes
  are therefore picked up even when a source file is untouched, while
  `touch`-ing a file without changing its content rebuilds nothing.
- Signatures are stored under `.cebs/state/tasks/`. A signature is deleted
  **before** a stale command runs, so a failed or cancelled task can never be
  mistaken for fresh on the next build.
- `--force` ignores stored signatures and reruns every cacheable task.
- CEBS does not keep copies of build outputs. If an output file is deleted,
  the next build reruns the task that produces it.
- `--debug` and `--release` change the resolved flags, which changes the
  signatures, so switching between them rebuilds the affected objects.
- Build history is appended to `.cebs/state/history.tsv` and shown in the TUI
  "Recent builds" column.

Scheduling: CEBS computes the dependency graph up front, runs ready tasks on a
fixed worker pool (`-j`), and streams each process's stdout/stderr into the
log. On failure or cancellation, tasks that depend on a failed or cancelled
task are marked skipped/cancelled, while independent branches are allowed to
finish.

## Caveats and limitations

- Only the TOML subset above is supported; there is no include mechanism.
- Probes run on every invocation (they populate `[vars]`/`[toolchain]`), so
  avoid slow commands in `[probes]`.
- Interactive actions need the terminal: launch them from the CLI rather than
  from the dashboard.
- The TUI requires a terminal of at least 52 x 18 cells and a reasonably
  standard `TERM`. Very old `TERM` values fall back to attributes-only colour
  and, with `--ascii`, ASCII box drawing.
- PS5 cross-builds remain in `Makefile.ps5` (run it directly with
  `make -f Makefile.ps5`); CEBS currently targets the Linux desktop build, and
  the root `Makefile`'s former build targets only print the deprecation notice.
- The root `Makefile` notice is exported as an OSC 8 hyperlink only when
  stdout is a terminal and `CEBS_NO_HYPERLINKS` is unset; set that variable to
  force plain text. The notice exits non-zero so CI does not treat it as a
  successful build.
