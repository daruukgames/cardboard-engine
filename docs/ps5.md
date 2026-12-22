# PlayStation 5 build and packaging

Cardboard Engine targets PS5 homebrew through the public
[ps5-opengl](https://github.com/blackbearreloaded/ps5-opengl) SDK. The backend
lives in `src/platform_ps5.c` and is selected by `-DCE_PLATFORM_PS5`.

> The PS5 backend has been type-checked against the host EGL/GL headers, but
> the full cross-link and console execution have not been run in this
> repository. PS5 OpenGL is experimental and not Khronos-certified. Use a
> console you own, in an environment already configured for homebrew.

## Prerequisites

1. **PS5 payload SDK** with the Prospero toolchain, e.g. at
   `/opt/ps5-payload-sdk` (override with `PS5_PAYLOAD_SDK`). It provides
   `prospero-clang`, the target sysroot, and the ScePad/SceUserService imports.
2. **A built ps5-opengl SDK** from
   [ps5-opengl](https://github.com/blackbearreloaded/ps5-opengl/releases) or
   `make sdk-gl46` in that project. The prefix must contain:
   - `include/EGL`, `include/GL`, `include/KHR`
   - `lib/libPS5OpenGL*.a` and the related static archives
   - `share/ps5-opengl/ps5-opengl.mk`
3. **The native app boilerplate** for turning the linked application object
   into a `/data/homebrew/<TITLE_ID>` folder (the boilerplate supplies
   `param.json`, `sce_sys`, the app heap and the CRT/import glue). See
   [ps5-native-app-boilerplate](https://github.com/blackbearreloaded/ps5-native-app-boilerplate).
4. A PS5 on firmware that already supports native homebrew folder apps, and a
   way to upload files to it (FTP or the boilerplate's deploy tooling).

## Build

PS5 cross-compilation is not part of CEBS yet and the root `Makefile`'s former
`make ps5*` commands now print a deprecation notice. Invoke `Makefile.ps5`
directly:

```sh
make -f Makefile.ps5 PS5_OPENGL_PREFIX=/path/to/ps5-opengl-gl46
# link the inspection ELF as well:
make -f Makefile.ps5 PS5_OPENGL_PREFIX=/path/to/ps5-opengl-gl46 elf
# optionally:
make -f Makefile.ps5 PS5_OPENGL_PREFIX=... PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
```

Output: `build/ps5/cardboard_demo.o`, a relocatable object containing the
engine and demo. The `elf` target additionally links an inspection ELF; that
ELF is not a deployable folder app.

The build compiles every engine source except `platform_glfw.c` with position-
independent, sectioned objects, then combines them into one relocatable object
with the PS5 C++ driver. The native boilerplate performs the final link because
it must add its CRT, the app-owned heap, runtime shims and the wrap set that
ps5-opengl requires.

If the SDK path is wrong, the build stops with a message. To type-check the
PS5 backend against host EGL/GL headers (a fast syntax check, not an ABI
check), compile it directly:

```sh
cc -std=c11 -Wall -Wextra -Iinclude -DCE_PLATFORM_PS5 -fsyntax-only src/platform_ps5.c
```

## What the backend does

- `eglGetDisplay(EGL_DEFAULT_DISPLAY)` and `eglInitialize`, then
  `eglBindAPI(EGL_OPENGL_API)`.
- Chooses an RGBA8/depth-24 window config and creates the fullscreen window
  surface with native window handle `0`, as ps5-opengl requires.
- Creates an OpenGL **4.6 core** context and queries the surface size. The
  default ps5-opengl display mode is 1080p at 60 Hz. The engine does not change
  the display mode; 1440p/4K and 120 Hz need `eglSetDisplayModePS5` /
  `eglSetDisplayRefreshPS5` plus the matching `attribute3` bits in
  `param.json` (see the ps5-opengl documentation).
- Opens the initial user's DualSense with `sceUserServiceInitialize`,
  `sceUserServiceGetInitialUser`, `scePadInit` and `scePadOpen`, and samples the
  native 120-byte `ScePadData` record once per frame. Button masks, sticks and
  analog triggers are mapped to the engine's unified input.
- Presents with `eglSwapBuffers`. A swap failure is logged and ends the frame
  loop.

There is no keyboard or mouse input on PS5. `Esc`/`Options` exits; the demo also
supports the right stick (orbit), left stick (pan) and L2/R2 (zoom).

## Packaging

The relocatable object is not a launchable application by itself, and it should
not be sent to `elfldr`. Package it through the native app boilerplate, which
supplies the CRT, `native-app/app_heap.c`, `runtime_shims.c`, the app-owned heap
and the complete linker wrap set (`--wrap=malloc` through
`--wrap=malloc_usable_size`). Partial wrapping is unsafe.

1. Prepare the boilerplate and its payload SDK as described in its README.
2. Copy `build/ps5/cardboard_demo.o` into the boilerplate's application
   directory and make its link include the object (the reference flow places
   the application object in the linker script group with the ps5-opengl
   archives).
3. Also link the ps5-opengl archives, `-lScePad -lSceUserService` and `-lm`;
   the reference native build supplies the remaining PS5 runtime archives.
4. Use `ps5/param.json` as the metadata template (or the boilerplate's), adjust
   the title ID, content ID and name, then build and verify the folder with the
   boilerplate's tooling.
5. Upload the resulting folder to `/data/homebrew/<TITLE_ID>` and launch its
   registered title.

The exact boilerplate file layout changes between its releases. The canonical
reference is `tools/build-native-test-app.sh` in ps5-opengl, which stages an
application object, adds `src/app_heap.c` and `src/runtime_shims.c`, injects the
wrap flags into `tools/build.sh`, and runs the boilerplate's `app` target. Use
that flow with this engine's object in place of the gate object.

`ps5/param.json` is a template adapted from the ps5-opengl native-app
metadata. Change at least:

- `titleId` and `contentId` (keep a unique value for your build),
- `localizedParameters.en-US.titleName`,
- `contentVersion` for each release.

The 1080p/60 Hz profile needs no special `attribute3` bits. Do not enable the
high-refresh bits unless you also request the mode from ps5-opengl.

## Deploy loop

`sh tools/ps5_deploy.sh` builds `build/ps5/cardboard_demo.o`,
invoke an optional native-boilerplate packaging hook (`PS5_PACKAGE_CMD`, with
`CE_APP_OBJECT` pointing at the built object), upload `PS5_PACKAGE_DIR` over FTP
or SSH/SCP, optionally run `PS5_LAUNCH_CMD`, and optionally run
`PS5_CAPTURE_CMD`. When `PS5_REFERENCE_CAPTURE` is also set, the script builds
`cardboard_image_diff` and compares the console capture against the desktop
reference with `ce_parity_report_*`.

Required configuration is documented in the script header: `PS5_OPENGL_PREFIX`
(unless `PS5_SKIP_BUILD=1`), `PS5_HOST`, and either `PS5_PACKAGE_CMD` or an
already packaged `PS5_PACKAGE_DIR` containing `eboot.bin` and `param.json`.
Typical optional variables are `PS5_TITLE_ID`, `PS5_REMOTE_DIR`,
`PS5_PACKAGE_DIR`, `PS5_USER`, `PS5_PORT`, `PS5_TRANSPORT=ftp|ssh`,
`PS5_CAPTURE_PATH`, `PS5_DIFF_REPORT` and `PS5_LAUNCH_CMD`.

The script passes host shell syntax checks, but a complete package/upload/launch/
capture cycle has **not** been run against a real console in this repository.
FTP upload uses `lftp` when available and falls back to `curl`; SSH transport uses
`scp`.

## Controller feedback hooks

The unified input action map supports bound haptic and adaptive-trigger effects.
`ce_input_map_feedback()` merges the active actions and
`ce_platform_apply_feedback()` dispatches them to the platform backend. On PS5
the backend validates and retains the requested feedback state and returns true
while a DualSense is connected; it does **not** issue hardware vibration or
trigger-zone writes because the payload SDK setter bindings vary between
releases. The desktop GLFW backend returns false. DualSense hardware output is
therefore **unvalidated** and currently a state hook only.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| `PS5_OPENGL_PREFIX` error | Point it at the directory containing `share/ps5-opengl/ps5-opengl.mk` |
| Missing `GL/gl.h` | The ps5-opengl SDK's `include` directory is not on the include path |
| Missing `EGL/egl.h` | Same; the payload SDK alone does not ship the GL/EGL headers |
| Undefined `scePad*` | Add `-lScePad -lSceUserService` to the boilerplate's final link |
| Undefined GL entry points | Put the object in the ps5-opengl `PS5_OPENGL_LDLIBS` link group |
| Black screen | Confirm the installed folder's `param.json`, title registration and ps5-opengl log |
| Controller not detected | Check the logged `scePadOpen` handle; the user must be signed in |

## Licence

Linking ps5-opengl makes the combined work GPL-3.0-or-later. Keep the licences
and source of ps5-opengl, the payload SDK, and any boilerplate you distribute
with the application.
