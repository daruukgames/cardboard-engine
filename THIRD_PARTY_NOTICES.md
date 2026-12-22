# Third-party notices

The volumetric cloud density and scattering model in `src/renderer.c` is adapted
from **@takram/three-clouds**, part of
[three-geospatial](https://github.com/takram-design-engineering/three-geospatial).
Its tileable noise volumes follow **sebh/TileableVolumeNoise**.

## @takram/three-clouds

Copyright (c) 2024 Shota Matsuda

Licensed under the MIT License.

## TileableVolumeNoise

Copyright (c) 2017 Sébastien Hillaire

Licensed under the MIT License.

## CPython (system runtime, not vendored)

Desktop builds can dynamically link the system CPython 3.14 runtime to provide
the embedded Python scripting API (`src/pyscript.c`). CPython is not vendored
in this repository; install it from your operating system packages or from
python.org. CPython is Copyright (c) 2001-2026 Python Software Foundation; All
Rights Reserved, and is licensed under the PSF License Agreement Version 2
(<https://docs.python.org/3/license.html>). Builds without CPython, including
the PS5 build, compile `src/pyscript.c` as stubs and do not link or depend on
CPython.

## Dear ImGui

`third_party/imgui` vendors Dear ImGui 1.91.9b and its GLFW and OpenGL 3
backends, used by the standalone Cardboard Workshop editor
(`examples/editor/main.cpp`).

Copyright (c) 2014-2025 Omar Cornut

Licensed under the MIT License.

## MIT License

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
