# projectM for iOS (as used by Wavecore)

Wavecore's visualizer renders MilkDrop presets with [libprojectM](https://github.com/projectM-visualizer/projectm),
licensed under the GNU Lesser General Public License, version 2.1. Wavecore uses a slightly modified build of
the library. This folder holds that modification and the script that builds it, so anyone can rebuild the
library, change it, and use their build with Wavecore.

## Upstream source

- Repository: https://github.com/projectM-visualizer/projectm
- Version: **v4.1.8**, commit `4967dc003e5206d7df3ff447287f7609c47d2343`
- Submodule `vendor/projectm-eval`: commit `e8c311e86f4d8c082e96e02b6a33525034eee6d4`

## Files

| File | Content |
| --- | --- |
| [`ios-opengles3.patch`](ios-opengles3.patch) | every change made to the upstream source |
| [`build-projectm.sh`](build-projectm.sh) | fetches the pinned source, applies the patch, builds `projectM.xcframework` |

## What the patch changes

1. **CMake (`CMakeLists.txt`):** `ENABLE_GLES` is allowed when building for iOS (upstream accepts it only on
   Linux and Android). On iOS the `OpenGL::GLES3` target is an imported interface target that links
   `OpenGLES.framework`, because CMake's `FindOpenGL` does not know it; `GLES_SILENCE_DEPRECATION` is defined.
2. **GL headers (`src/libprojectM/projectM-opengl.h`, `vendor/SOIL2/SOIL2.c`):** on iOS the OpenGL ES 3 headers
   come from `<OpenGLES/ES3/gl.h>` and `<OpenGLES/ES3/glext.h>` instead of `<OpenGL/gl3.h>` / `<GLES3/gl3.h>`.
3. **Output framebuffer (`src/libprojectM/ProjectM.cpp`):** `ProjectM::RenderFrame()` reads the draw framebuffer
   the caller has bound and renders the final frame into it, instead of always binding framebuffer 0. iOS has no
   default framebuffer, so the app renders into its own framebuffer object. For a framebuffer object the draw
   buffer is `GL_COLOR_ATTACHMENT0`; with framebuffer 0 the upstream behaviour (`GL_BACK`) is unchanged.

Nothing else in the library is modified.

## Rebuilding the framework

Requirements: macOS with Xcode, `git`, and CMake 3.21 or later (Ninja is used when it is installed).

The script is a verbatim copy from the Wavecore repository, where it lives at `Scripts/build-projectm.sh` and
reads the patch from `Vendor/projectM/patches/ios-opengles3.patch`. Recreate that layout and run it:

```bash
mkdir -p projectm-build/Scripts projectm-build/Vendor/projectM/patches
cp build-projectm.sh projectm-build/Scripts/
cp ios-opengles3.patch projectm-build/Vendor/projectM/patches/
projectm-build/Scripts/build-projectm.sh
```

The script clones v4.1.8, checks both pinned commits, applies the patch, builds libprojectM as a **dynamic**
library for iOS arm64 (device) and arm64 (simulator) with a deployment target of iOS 18.0, and writes
`projectm-build/Vendor/projectM/projectM.xcframework`. `PROJECTM_CMAKE=/path/to/cmake` selects a specific
CMake; `--work-dir DIR` keeps the intermediate build files in `DIR`.

Wavecore links `projectM.framework` dynamically and embeds it in the app bundle; it is never linked statically.
A rebuilt or modified `projectM.framework` with the same public C API can replace the one inside the app.

## License

libprojectM is free software; you can redistribute it and/or modify it under the terms of the GNU Lesser General
Public License as published by the Free Software Foundation; either version 2.1 of the License, or (at your
option) any later version.

libprojectM is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License for
more details: https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html. The full license text is also in the
upstream repository's `LICENSE.txt`.

The patch in this folder is a modification of libprojectM and is distributed under the same license.
