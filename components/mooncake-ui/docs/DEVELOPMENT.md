# Development, simulation, and flashing guide

This guide covers native unit tests, the WebAssembly build preset, optional Docker cross-compilation for ESP-IDF and PlatformIO, and host-side flashing. For standalone desktop, browser, and board examples, see [`examples/README.md`](../examples/README.md).

## 1. Build and run native unit tests

Run these commands from the repository root with no external dependencies:

```sh
cmake --preset headless
cmake --build --preset headless --clean-first
ctest --preset headless --output-on-failure
```

To also build and test the optional L1 extension modules (all `OFF` by default), pass the corresponding flags at configure time—for example:

```sh
cmake --preset headless \
  -DMCUI_RENDER_VECTOR=ON \
  -DMCUI_RENDER_EFFECTS=ON \
  -DMCUI_RENDER_TTF=ON \
  -DMCUI_RENDER_CODEC_QOI=ON \
  -DMCUI_RENDER_CODEC_PNG=ON \
  -DMCUI_RENDER_CODEC_JPEG=ON \
  -DMCUI_RENDER_CODEC_GIF=ON
cmake --build --preset headless
ctest --preset headless --output-on-failure
```

## 2. Build the WebAssembly backend preset

The setup script installs Emscripten inside the repository at `.tools/emsdk/` without modifying your global environment:

```sh
./tools/setup_emsdk.sh
source .tools/emsdk/emsdk_env.sh
cmake --preset wasm
cmake --build --preset wasm
```

This builds `mcui_wasm` and the core libraries for WebAssembly. To build and run the interactive browser example, see [`examples/platforms/wasm/README.md`](../examples/platforms/wasm/README.md).

## 3. Cross-compile with the Docker toolchain (optional)

The repository provides a Docker image bundling ESP-IDF v5.4 alongside PlatformIO (`/opt/pio-venv`). Build the container image once from the repository root:

```sh
docker compose -f docker/compose.yml build dev
```

Run commands inside the container with `./tools/dev_shell.sh` (or run it with no arguments to open an interactive shell). For example, to build an ESP-IDF platform host:

```sh
./tools/dev_shell.sh idf.py -C examples/platforms/m5stack_stopwatch_c152 \
  -B /workspace/build/examples/m5stack_stopwatch_c152 \
  -DSDKCONFIG=/workspace/build/examples/m5stack_stopwatch_c152/sdkconfig \
  -DMCUI_EXAMPLE_APP=l1_benchmark build
```

If you use a non-default Docker context, set `DOCKER_CONTEXT` in your shell before invoking `docker compose` or `./tools/dev_shell.sh`. If you already have ESP-IDF installed locally, run `idf.py` directly on the host as documented in each platform's `README.md`.

## 4. Flash hardware from the host

When building inside Docker, you can flash the generated build directory directly from the host using `esptool` (`python3 -m pip install 'esptool>=4.8,<5'`) and `./tools/flash_host.sh`. Both ESP-IDF (`--idf`) and PlatformIO (`--pio`) build directories containing `flash_args` are supported.

Replace `<PORT>` with your device's serial port:

```sh
./tools/flash_host.sh --idf build/examples/m5stack_stopwatch_c152 --port <PORT> --chip esp32s3
./tools/flash_host.sh --idf build/examples/m5stack_tab5_esp32p4 --port <PORT> --chip esp32p4
```

For container-based flashing or serial monitoring over TCP, you can optionally forward the host serial port with `esp_rfc2217_server.py` (see the [ESP-IDF Docker serial guide](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-guides/tools/idf-docker-image.html)) and pass `rfc2217://host.docker.internal:4000?ign_set_control` to `idf.py -p ... flash monitor` inside `./tools/dev_shell.sh`.
