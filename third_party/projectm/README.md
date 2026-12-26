
# libprojectM (bundled)

This directory contains the pre-built binaries (Windows x64 + macOS Universal)
and public C headers of [libprojectM 4](https://github.com/projectM-visualizer/projectm),
used by the `MilkdropModule` in Y2KMeter to render Milkdrop-style audio visualizations.

## Contents

| Path | Origin |
|---|---|
| `bin/projectM-4.dll` | Built from [projectM commit `349b7cc2`](https://github.com/projectM-visualizer/projectm/commit/349b7cc2db312d47cef6be24c6856ced6643a385) (`4.2.0`, x64 Release, MSVC `v142` toolset + `_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR`, embedded GLAD + vendored `projectm-eval`). |
| `bin/projectM-4-playlist.dll` | Built from the same `349b7cc2` (`4.2.0`) revision. Y2KMeter walks the preset folder directly and leaves this library out of runtime packages. |
| `bin/glew32.dll` | Retained for `ProjectMApi::initGlew()` and offline capture tooling compatibility. |
| `bin/macos/libprojectM-4.dylib` | Universal binary. Both `x86_64` and `arm64` slices report projectM `4.2.0` at commit `349b7cc2`. The bundle build sets its install name to `@rpath/libprojectM-4.dylib`. |
| `include/projectM-4/*.h` | Public C API declarations used by the dynamic loader. |
| `include/projectM-4/projectM_export.h` | Hand-written stub replacing the CMake-generated export macros (see comment in file). |
| `include/projectM-4/version.h` | Hand-written to match `version.h.in`. |

## Linking model

Y2KMeter does **not** link against `projectM-4.lib` / `libprojectM-4.dylib` at
build time. The loader uses the following platform APIs.

- **Windows** uses `LoadLibraryExW()` and `GetProcAddress()`.
- **macOS** uses `dlopen()` and `dlsym()`.

See [ProjectMApi.cpp](../../source/ui/modules/ProjectMApi.cpp) for details. This keeps the build
toolchain free of any link-time dependency on projectM and allows users to swap
in a newer/self-built library without rebuilding Y2KMeter.

## License

libprojectM is released under **LGPL-2.1-or-later**. See
[projectM/LICENSE.txt](https://github.com/projectM-visualizer/projectm/blob/master/LICENSE.txt).

The [project README](../../README.md) lists the bundled dependencies.

## Refreshing the bundled version

Start each platform build in `third_party/projectm` with a fresh checkout of
the pinned source and its submodules.

```sh
git clone https://github.com/projectM-visualizer/projectm.git _projectm
cd _projectm
git checkout 349b7cc2db312d47cef6be24c6856ced6643a385
git submodule update --init --recursive
```

### Windows binaries (DLLs — aligned to exact commit `349b7cc2`)

```powershell
cmake -S . -B _build -G "Visual Studio 18 2026" -A x64 -T v142 `
  -DBUILD_SHARED_LIBS=ON `
  -DENABLE_SYSTEM_PROJECTM_EVAL=OFF `
  -DENABLE_SYSTEM_GLM=OFF `
  -DENABLE_PLAYLIST=ON `
  -DENABLE_SDL_UI=OFF `
  -DBUILD_TESTING=OFF `
  -DBUILD_DOCS=OFF `
  -DCMAKE_CXX_FLAGS="/DWIN32 /D_WINDOWS /EHsc /D_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR /FIiterator" `
  -DCMAKE_INSTALL_PREFIX="_install"
cmake --build _build --config Release --parallel 8
cmake --install _build --config Release
Copy-Item _install\bin\projectM-4.dll,_install\bin\projectM-4-playlist.dll ..\bin\
```

### macOS dylib (Universal Binary x86_64 + arm64)

Run these commands in `_projectm` with CMake and Xcode Command Line Tools.

```bash
cmake -S . -B _build \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=ON \
  -DCMAKE_INSTALL_PREFIX="$PWD/_install" \
  -DENABLE_SYSTEM_PROJECTM_EVAL=OFF \
  -DENABLE_SYSTEM_GLM=OFF \
  -DENABLE_PLAYLIST=OFF \
  -DBUILD_TESTING=OFF \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=12.3 \
  -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"
cmake --build _build --parallel 4
cmake --install _build
lipo _install/lib/libprojectM-4.dylib -verify_arch x86_64 arm64
cp -L _install/lib/libprojectM-4.dylib ../bin/macos/libprojectM-4.dylib
```

### Public headers (both platforms)

Compare `_install/include/projectM-4/` with `../include/projectM-4/` in the
same checkout. Keep the local `projectM_export.h` stub and update `version.h`
to match the runtime version and commit.
