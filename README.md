# Breaking Walls

Breaking Walls is a 3D climbing game with voxel-engine-like features. It requires the C++20 standard and uses SDL3 and OpenGL on desktop; the web build targets WebGL 2 with translation done by Emscripten. See [Configure and build](#configure-and-build) for more info.

## Gameplay

### World Navigation

Voxel edits and signs are saved separately for each heightmap. Existing edits from databases created before world-specific saves are assigned to the most recently saved heightmap; if none exists, they are retained until the first heightmap is created. Older versions cannot safely use the migrated database.

New maze worlds also save their layout, so their paths and physics are restored on reload. Older saves contain no maze layout and cannot recover their original maze physics; generate a new maze world to use it.

### Scoring and Obstacles

### Penalties

## Configure and build

The CMake presets use Ninja Multi-Config for desktop and web builds. CMake fetches SDL3, SFML, MazeBuilder, and Box3D during configuration, so the first configure needs network access.

### Desktop

```sh
cmake --preset build-ninja
cmake --build build-ninja --config Debug
```

Run `Breaking_Walls_App` from the matching configuration output directory under `build-ninja/Voxels/` so the copied `Shaders`, `Textures`, and `SoundFX` assets are available.

### Diagnostics

Application sources use compiler warnings; set `BREAKING_WALLS_WARNINGS_AS_ERRORS=ON` to make them errors. Separate native GCC/Clang Debug builds can enable `BREAKING_WALLS_SANITIZE=ON` (ASan/UBSan) or `BREAKING_WALLS_THREAD_SANITIZE=ON` (TSan). `BREAKING_WALLS_COVERAGE=ON` enables GCC coverage instrumentation. These modes are mutually exclusive and instrument the executable's sources, not separately built dependencies.

CI builds these configurations on an advisory basis only. To run the headless desktop tests after building, use:

```sh
ctest --test-dir build-ninja -C Debug --output-on-failure
```

Set `BUILD_TESTING=OFF` to omit the test targets. Sanitizer findings and coverage data also require running the application, and no coverage threshold is enforced.

The project version is set by `BREAKING_WALLS_VERSION` in the root CMake file; CI checks version tags against it. MazeBuilder is pinned in `Voxels/CMakeLists.txt`; its generated `mazes::buildinfo` provides the version shown by `Voxels/craft.cpp`. Upgrades should re-check the WebAssembly thread behavior, since MazeBuilder disables its own threads under Emscripten.

### WebAssembly

The `build-wasmjs` preset expects Emscripten at `../emsdk` relative to the repository.

```sh
cmake --preset build-wasmjs
cmake --build build-wasmjs --config Release
```

Serve the generated files over HTTP rather than opening the HTML file directly. Run the copied `secure_http_server.py` from the app's output directory and open `http://localhost:8000`. The server sets the cross-origin isolation headers required by the web build's pthreads.

The `build-msvc` configure/build presets are also provided for Visual Studio 2022.

