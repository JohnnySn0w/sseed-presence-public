# Third-party notices

sseed-presence-public is released under the MIT licence (see LICENSE), Copyright (c) SSEED Presence contributors. It builds on, links against or reproduces the third-party components below. Licences were read from each component's own package metadata, licence file or registry record at the versions shown; the machine-readable table is `licences.csv` / `licences.json`. A row marked `no` in the last column is not part of this repository: it is installed or fetched by the user or by CI.

Licence texts for components shipped in this repository: the Apache-2.0 licence and Waveshare notice in `firmware/muse-185b/LICENSE.waveshare`, the Meta Platforms Apache-2.0 header in the source files that carry it, and the SIL Open Font License 1.1 texts beside each font (`Inter-OFL.txt`, `Outfit-OFL.txt`).

| Component | Version | Kind | Licence | Source | Shipped in this repo |
|---|---|---|---|---|---|
| Inter variable font (mic-publisher app) | - | asset/font | OFL-1.1 | https://github.com/rsms/inter | yes: carthing/apps/mic-publisher/src/fonts/Inter-Variable.ttf |
| Inter variable font (presence app) | - | asset/font | OFL-1.1 | https://github.com/rsms/inter | yes: carthing/apps/presence/src/fonts/Inter-Variable.ttf |
| Outfit variable font (mic-publisher app) | - | asset/font | OFL-1.1 | https://github.com/Outfitio/Outfit-Fonts | yes: carthing/apps/mic-publisher/src/fonts/Outfit-Variable.ttf |
| Outfit variable font (presence app) | - | asset/font | OFL-1.1 | https://github.com/Outfitio/Outfit-Fonts | yes: carthing/apps/presence/src/fonts/Outfit-Variable.ttf |
| ESP-IDF (pinned toolchain image espressif/idf:v6.0.1) | v6.0.1 | build-toolchain | Apache-2.0 | https://github.com/espressif/esp-idf | no (container image pulled by CI) |
| Raspberry Pi Pico SDK (to build tools/jl-handshaker) | 2.2.0 | build-toolchain | BSD-3-Clause | https://github.com/raspberrypi/pico-sdk | no (user-installed) |
| jumpingmushroom/e87_badge (pip git dependency of tools/badge) | v0.1.14 | git-dependency | MIT | https://github.com/jumpingmushroom/e87_badge | no (installed by the user) |
| actions/checkout | 11d5960a3267 (v4) | github-action | MIT | https://github.com/actions/checkout | no (fetched by CI at run time) |
| actions/setup-python | 6d4fd22b2046 (v7.1.0) | github-action | MIT | https://github.com/actions/setup-python | no (fetched by CI at run time) |
| actions/upload-artifact | ea165f8d65b6 (v4.6.2) | github-action | MIT | https://github.com/actions/upload-artifact | no (fetched by CI at run time) |
| espressif/button | 4.2.3 | idf-component | Apache-2.0 | git://github.com/espressif/esp-iot-solution.git | no (resolved by the IDF component manager at build time) |
| espressif/cjson | 1.7.19~2 | idf-component | MIT | git://github.com/espressif/idf-extra-components.git | no (resolved by the IDF component manager at build time) |
| espressif/cmake_utilities | 0.5.3 | idf-component | Apache-2.0 | https://components.espressif.com/components/espressif/cmake_utilities | no (resolved by the IDF component manager at build time) |
| espressif/dl_fft | 0.8.0 | idf-component | MIT | git://github.com/espressif/esp-dl.git | no (resolved by the IDF component manager at build time) |
| espressif/esp-dl | 3.3.15 | idf-component | MIT | git://github.com/espressif/esp-dl.git | no (resolved by the IDF component manager at build time) |
| espressif/esp-sr | 2.6.1 | idf-component | LicenseRef-Espressif-MIT | git://github.com/espressif/esp-sr.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_codec_dev | 1.5.11 | idf-component | Apache-2.0 | git://github.com/espressif/esp-adf.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_lcd_st77916 | 2.0.2 | idf-component | Apache-2.0 | git://github.com/espressif/esp-iot-solution.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_lcd_touch | 1.2.1 | idf-component | Apache-2.0 | git://github.com/espressif/esp-bsp.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_lcd_touch_cst816s | 1.1.2 | idf-component | Apache-2.0 | git://github.com/espressif/esp-bsp.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_lv_decoder | 0.5.1 | idf-component | Apache-2.0 | git://github.com/espressif/esp-iot-solution.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_lv_fs | 1.0.1 | idf-component | Apache-2.0 | git://github.com/espressif/esp-iot-solution.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_lvgl_adapter | 0.6.4 | idf-component | Apache-2.0 | git://github.com/espressif/esp-iot-solution.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_mmap_assets | 2.0.1 | idf-component | Apache-2.0 | git://github.com/espressif/esp-iot-solution.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_new_jpeg | 1.0.2 | idf-component | LicenseRef-Espressif-MIT | git://github.com/espressif/esp-adf-libs.git | no (resolved by the IDF component manager at build time) |
| espressif/esp_websocket_client | 1.2.3 | idf-component | Apache-2.0 | git://github.com/espressif/esp-protocols.git | no (resolved by the IDF component manager at build time) |
| espressif/freetype | 2.15.0 | idf-component | FTL OR GPL-2.0-only | git://github.com/espressif/idf-extra-components.git | no (resolved by the IDF component manager at build time) |
| espressif/knob | 1.1.0 | idf-component | Apache-2.0 | git://github.com/espressif/esp-iot-solution.git | no (resolved by the IDF component manager at build time) |
| espressif/led_strip | 3.0.3 | idf-component | Apache-2.0 | git://github.com/espressif/idf-extra-components.git | no (resolved by the IDF component manager at build time) |
| espressif/libpng | 1.6.59~1 | idf-component | libpng-2.0 | git://github.com/espressif/idf-extra-components.git | no (resolved by the IDF component manager at build time) |
| espressif/mqtt | 1.1.0 | idf-component | Apache-2.0 | git://github.com/espressif/esp-mqtt.git | no (resolved by the IDF component manager at build time) |
| espressif/qoi | 0.20260529.0 | idf-component | MIT | git://github.com/espressif/idf-extra-components.git | no (resolved by the IDF component manager at build time) |
| espressif/zlib | 1.4.0 | idf-component | Zlib | git://github.com/espressif/idf-extra-components.git | no (resolved by the IDF component manager at build time) |
| lvgl/lvgl | 9.5.0 | idf-component | MIT | git://github.com/lvgl/lvgl.git | no (resolved by the IDF component manager at build time) |
| @babel/code-frame | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/compat-data | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/core | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/generator | 7.29.8 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-annotate-as-pure | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-compilation-targets | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-globals | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-module-imports | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-module-transforms | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-plugin-utils | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-string-parser | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-validator-identifier | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helper-validator-option | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/helpers | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/parser | 7.29.8 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/plugin-syntax-jsx | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/plugin-transform-react-jsx | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/plugin-transform-react-jsx-development | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/runtime | 7.29.7 | npm | MIT | https://www.npmjs.com/package/@babel/runtime/v/7.29.7 | no (installed at build time, not in this repo) |
| @babel/template | 7.29.7 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/traverse | 7.29.8 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @babel/types | 7.29.8 | npm | MIT | https://github.com/babel/babel.git | no (installed at build time, not in this repo) |
| @bridgething/catalog | 0.12.1 | npm | MIT | git+https://github.com/JoeyEamigh/bridgething.git | no (installed at build time, not in this repo) |
| @bridgething/client | 0.12.1 | npm | MIT | git+https://github.com/JoeyEamigh/bridgething.git | no (installed at build time, not in this repo) |
| @bridgething/extension | 0.12.1 | npm | MIT | https://www.npmjs.com/package/@bridgething/extension/v/0.12.1 | no (installed at build time, not in this repo) |
| @bridgething/lib | 0.12.1 | npm | MIT | git+https://github.com/JoeyEamigh/bridgething.git | no (installed at build time, not in this repo) |
| @bridgething/source | 0.12.1 | npm | MIT | git+https://github.com/JoeyEamigh/bridgething.git | no (installed at build time, not in this repo) |
| @deno/darwin-arm64 | 2.9.6 | npm | MIT | https://www.npmjs.com/package/@deno/darwin-arm64/v/2.9.6 | no (installed at build time, not in this repo) |
| @deno/darwin-x64 | 2.9.6 | npm | MIT | https://www.npmjs.com/package/@deno/darwin-x64/v/2.9.6 | no (installed at build time, not in this repo) |
| @deno/linux-arm64-glibc | 2.9.6 | npm | MIT | https://www.npmjs.com/package/@deno/linux-arm64-glibc/v/2.9.6 | no (installed at build time, not in this repo) |
| @deno/linux-x64-glibc | 2.9.6 | npm | MIT | https://www.npmjs.com/package/@deno/linux-x64-glibc/v/2.9.6 | no (installed at build time, not in this repo) |
| @deno/win32-arm64 | 2.9.6 | npm | MIT | https://www.npmjs.com/package/@deno/win32-arm64/v/2.9.6 | no (installed at build time, not in this repo) |
| @deno/win32-x64 | 2.9.6 | npm | MIT | https://www.npmjs.com/package/@deno/win32-x64/v/2.9.6 | no (installed at build time, not in this repo) |
| @emnapi/core | 1.11.3 | npm | MIT | https://www.npmjs.com/package/@emnapi/core/v/1.11.3 | no (installed at build time, not in this repo) |
| @emnapi/runtime | 1.11.3 | npm | MIT | https://www.npmjs.com/package/@emnapi/runtime/v/1.11.3 | no (installed at build time, not in this repo) |
| @emnapi/wasi-threads | 1.2.3 | npm | MIT | https://www.npmjs.com/package/@emnapi/wasi-threads/v/1.2.3 | no (installed at build time, not in this repo) |
| @esbuild/aix-ppc64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/aix-ppc64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/android-arm | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/android-arm/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/android-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/android-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/android-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/android-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/darwin-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/darwin-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/darwin-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/darwin-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/freebsd-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/freebsd-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/freebsd-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/freebsd-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-arm | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-arm/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-ia32 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-ia32/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-loong64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-loong64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-mips64el | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-mips64el/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-ppc64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-ppc64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-riscv64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-riscv64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-s390x | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-s390x/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/linux-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/linux-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/netbsd-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/netbsd-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/netbsd-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/netbsd-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/openbsd-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/openbsd-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/openbsd-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/openbsd-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/openharmony-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/openharmony-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/sunos-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/sunos-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/win32-arm64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/win32-arm64/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/win32-ia32 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/win32-ia32/v/0.28.2 | no (installed at build time, not in this repo) |
| @esbuild/win32-x64 | 0.28.2 | npm | MIT | https://www.npmjs.com/package/@esbuild/win32-x64/v/0.28.2 | no (installed at build time, not in this repo) |
| @jridgewell/gen-mapping | 0.3.13 | npm | MIT | git+https://github.com/jridgewell/sourcemaps.git | no (installed at build time, not in this repo) |
| @jridgewell/remapping | 2.3.5 | npm | MIT | git+https://github.com/jridgewell/sourcemaps.git | no (installed at build time, not in this repo) |
| @jridgewell/resolve-uri | 3.1.2 | npm | MIT | https://github.com/jridgewell/resolve-uri | no (installed at build time, not in this repo) |
| @jridgewell/sourcemap-codec | 1.6.0 | npm | MIT | git+https://github.com/jridgewell/sourcemaps.git | no (installed at build time, not in this repo) |
| @jridgewell/trace-mapping | 0.3.31 | npm | MIT | git+https://github.com/jridgewell/sourcemaps.git | no (installed at build time, not in this repo) |
| @msgpack/msgpack | 3.1.3 | npm | ISC | https://github.com/msgpack/msgpack-javascript.git | no (installed at build time, not in this repo) |
| @napi-rs/wasm-runtime | 1.2.4 | npm | MIT | https://www.npmjs.com/package/@napi-rs/wasm-runtime/v/1.2.4 | no (installed at build time, not in this repo) |
| @oxc-project/types | 0.149.0 | npm | MIT | git+https://github.com/oxc-project/oxc.git | no (installed at build time, not in this repo) |
| @preact/preset-vite | 2.10.6 | npm | MIT | git+https://github.com/preactjs/preset-vite.git | no (installed at build time, not in this repo) |
| @prefresh/babel-plugin | 0.5.3 | npm | MIT | git+https://github.com/preactjs/prefresh.git | no (installed at build time, not in this repo) |
| @prefresh/core | 1.5.11 | npm | MIT | git+https://github.com/preactjs/prefresh.git | no (installed at build time, not in this repo) |
| @prefresh/utils | 1.2.1 | npm | MIT | git+https://github.com/preactjs/prefresh.git | no (installed at build time, not in this repo) |
| @prefresh/vite | 2.4.12 | npm | MIT | git+https://github.com/preactjs/prefresh.git | no (installed at build time, not in this repo) |
| @rolldown/binding-android-arm-eabi | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-android-arm-eabi/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-android-arm64 | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-android-arm64/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-darwin-arm64 | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-darwin-arm64/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-darwin-x64 | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-darwin-x64/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-freebsd-x64 | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-freebsd-x64/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-linux-arm-gnueabihf | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-linux-arm-gnueabihf/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-linux-arm64-gnu | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-linux-arm64-gnu/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-linux-arm64-musl | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-linux-arm64-musl/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-linux-ppc64-gnu | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-linux-ppc64-gnu/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-linux-s390x-gnu | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-linux-s390x-gnu/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-linux-x64-gnu | 1.2.8 | npm | MIT | git+https://github.com/rolldown/rolldown.git | no (installed at build time, not in this repo) |
| @rolldown/binding-linux-x64-musl | 1.2.8 | npm | MIT | git+https://github.com/rolldown/rolldown.git | no (installed at build time, not in this repo) |
| @rolldown/binding-openharmony-arm64 | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-openharmony-arm64/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-win32-arm64-msvc | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-win32-arm64-msvc/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/binding-win32-x64-msvc | 1.2.8 | npm | MIT | https://www.npmjs.com/package/@rolldown/binding-win32-x64-msvc/v/1.2.8 | no (installed at build time, not in this repo) |
| @rolldown/pluginutils | 1.0.1 | npm | MIT | git+https://github.com/rolldown/plugins.git | no (installed at build time, not in this repo) |
| @rollup/pluginutils | 4.2.1 | npm | MIT | rollup/plugins | no (installed at build time, not in this repo) |
| @rollup/pluginutils | 5.4.0 | npm | MIT | rollup/plugins | no (installed at build time, not in this repo) |
| @tailwindcss/node | 4.3.3 | npm | MIT | https://github.com/tailwindlabs/tailwindcss.git | no (installed at build time, not in this repo) |
| @tailwindcss/oxide | 4.3.3 | npm | MIT | git+https://github.com/tailwindlabs/tailwindcss.git | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-android-arm64 | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-android-arm64/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-darwin-arm64 | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-darwin-arm64/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-darwin-x64 | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-darwin-x64/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-freebsd-x64 | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-freebsd-x64/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-linux-arm-gnueabihf | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-linux-arm-gnueabihf/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-linux-arm64-gnu | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-linux-arm64-gnu/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-linux-arm64-musl | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-linux-arm64-musl/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-linux-x64-gnu | 4.3.3 | npm | MIT | git+https://github.com/tailwindlabs/tailwindcss.git | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-linux-x64-musl | 4.3.3 | npm | MIT | git+https://github.com/tailwindlabs/tailwindcss.git | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-wasm32-wasi | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-wasm32-wasi/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-win32-arm64-msvc | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-win32-arm64-msvc/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/oxide-win32-x64-msvc | 4.3.3 | npm | MIT | https://www.npmjs.com/package/@tailwindcss/oxide-win32-x64-msvc/v/4.3.3 | no (installed at build time, not in this repo) |
| @tailwindcss/vite | 4.3.3 | npm | MIT | https://github.com/tailwindlabs/tailwindcss.git | no (installed at build time, not in this repo) |
| @tybys/wasm-util | 0.10.3 | npm | MIT | https://www.npmjs.com/package/@tybys/wasm-util/v/0.10.3 | no (installed at build time, not in this repo) |
| @types/estree | 1.0.9 | npm | MIT | https://github.com/DefinitelyTyped/DefinitelyTyped.git | no (installed at build time, not in this repo) |
| @types/node | 22.20.2 | npm | MIT | https://github.com/DefinitelyTyped/DefinitelyTyped.git | no (installed at build time, not in this repo) |
| @types/node | 26.5.1 | npm | MIT | https://github.com/DefinitelyTyped/DefinitelyTyped.git | no (installed at build time, not in this repo) |
| @types/react | 19.3.0 | npm | MIT | https://github.com/DefinitelyTyped/DefinitelyTyped.git | no (installed at build time, not in this repo) |
| @types/react-dom | 19.3.0 | npm | MIT | https://github.com/DefinitelyTyped/DefinitelyTyped.git | no (installed at build time, not in this repo) |
| @types/readable-stream | 4.0.24 | npm | MIT | https://www.npmjs.com/package/@types/readable-stream/v/4.0.24 | no (installed at build time, not in this repo) |
| @types/ws | 8.18.1 | npm | MIT | https://www.npmjs.com/package/@types/ws/v/8.18.1 | no (installed at build time, not in this repo) |
| @vitejs/plugin-react | 6.1.1 | npm | MIT | git+https://github.com/vitejs/vite-plugin-react.git | no (installed at build time, not in this repo) |
| abort-controller | 3.0.0 | npm | MIT | https://www.npmjs.com/package/abort-controller/v/3.0.0 | no (installed at build time, not in this repo) |
| babel-plugin-transform-hook-names | 1.0.2 | npm | MIT | https://github.com/preactjs/babel-plugin-transform-hook-names.git | no (installed at build time, not in this repo) |
| base64-js | 1.5.1 | npm | MIT | https://www.npmjs.com/package/base64-js/v/1.5.1 | no (installed at build time, not in this repo) |
| baseline-browser-mapping | 2.11.23 | npm | Apache-2.0 | git+https://github.com/web-platform-dx/baseline-browser-mapping.git | no (installed at build time, not in this repo) |
| bl | 6.1.6 | npm | MIT | https://www.npmjs.com/package/bl/v/6.1.6 | no (installed at build time, not in this repo) |
| boolbase | 1.0.0 | npm | ISC | https://github.com/fb55/boolbase | no (installed at build time, not in this repo) |
| braces | 3.0.3 | npm | MIT | micromatch/braces | no (installed at build time, not in this repo) |
| broker-factory | 3.1.15 | npm | MIT | https://www.npmjs.com/package/broker-factory/v/3.1.15 | no (installed at build time, not in this repo) |
| browserslist | 4.28.9 | npm | MIT | browserslist/browserslist | no (installed at build time, not in this repo) |
| buffer | 6.0.3 | npm | MIT | https://www.npmjs.com/package/buffer/v/6.0.3 | no (installed at build time, not in this repo) |
| buffer-from | 1.1.2 | npm | MIT | https://www.npmjs.com/package/buffer-from/v/1.1.2 | no (installed at build time, not in this repo) |
| bun-types | 1.4.2 | npm | MIT | https://github.com/oven-sh/bun | no (installed at build time, not in this repo) |
| caniuse-lite | 1.0.30001810 | npm | CC-BY-4.0 | browserslist/caniuse-lite | no (installed at build time, not in this repo) |
| commist | 3.2.0 | npm | MIT | https://www.npmjs.com/package/commist/v/3.2.0 | no (installed at build time, not in this repo) |
| concat-stream | 2.0.0 | npm | MIT | https://www.npmjs.com/package/concat-stream/v/2.0.0 | no (installed at build time, not in this repo) |
| convert-source-map | 2.0.0 | npm | MIT | git://github.com/thlorenz/convert-source-map.git | no (installed at build time, not in this repo) |
| css-select | 5.2.2 | npm | BSD-2-Clause | git://github.com/fb55/css-select.git | no (installed at build time, not in this repo) |
| css-what | 6.2.2 | npm | BSD-2-Clause | https://github.com/fb55/css-what | no (installed at build time, not in this repo) |
| csstype | 3.2.3 | npm | MIT | https://github.com/frenic/csstype | no (installed at build time, not in this repo) |
| debug | 4.4.3 | npm | MIT | git://github.com/debug-js/debug.git | no (installed at build time, not in this repo) |
| deno | 2.9.6 | npm | MIT | https://www.npmjs.com/package/deno/v/2.9.6 | no (installed at build time, not in this repo) |
| detect-libc | 2.1.2 | npm | Apache-2.0 | git://github.com/lovell/detect-libc.git | no (installed at build time, not in this repo) |
| dom-serializer | 2.0.0 | npm | MIT | git://github.com/cheeriojs/dom-serializer.git | no (installed at build time, not in this repo) |
| domelementtype | 2.3.0 | npm | BSD-2-Clause | git://github.com/fb55/domelementtype.git | no (installed at build time, not in this repo) |
| domhandler | 5.0.3 | npm | BSD-2-Clause | git://github.com/fb55/domhandler.git | no (installed at build time, not in this repo) |
| domutils | 3.2.2 | npm | BSD-2-Clause | git://github.com/fb55/domutils.git | no (installed at build time, not in this repo) |
| electron-to-chromium | 1.5.427 | npm | ISC | git+https://github.com/Kilian/electron-to-chromium.git | no (installed at build time, not in this repo) |
| enhanced-resolve | 5.25.0 | npm | MIT | git+https://github.com/webpack/enhanced-resolve.git | no (installed at build time, not in this repo) |
| entities | 4.5.0 | npm | BSD-2-Clause | git://github.com/fb55/entities.git | no (installed at build time, not in this repo) |
| esbuild | 0.28.2 | npm | MIT | https://www.npmjs.com/package/esbuild/v/0.28.2 | no (installed at build time, not in this repo) |
| escalade | 3.2.0 | npm | MIT | lukeed/escalade | no (installed at build time, not in this repo) |
| estree-walker | 2.0.2 | npm | MIT | https://github.com/Rich-Harris/estree-walker | no (installed at build time, not in this repo) |
| event-target-shim | 5.0.1 | npm | MIT | https://www.npmjs.com/package/event-target-shim/v/5.0.1 | no (installed at build time, not in this repo) |
| events | 3.3.0 | npm | MIT | https://www.npmjs.com/package/events/v/3.3.0 | no (installed at build time, not in this repo) |
| fast-unique-numbers | 9.0.27 | npm | MIT | https://www.npmjs.com/package/fast-unique-numbers/v/9.0.27 | no (installed at build time, not in this repo) |
| fdir | 6.5.0 | npm | MIT | git+https://github.com/thecodrr/fdir.git | no (installed at build time, not in this repo) |
| fflate | 0.8.3 | npm | MIT | https://github.com/101arrowz/fflate | no (installed at build time, not in this repo) |
| fill-range | 7.1.1 | npm | MIT | jonschlinkert/fill-range | no (installed at build time, not in this repo) |
| fsevents | 2.3.3 | npm | MIT | https://www.npmjs.com/package/fsevents/v/2.3.3 | no (installed at build time, not in this repo) |
| gensync | 1.0.0-beta.2 | npm | MIT | https://github.com/loganfsmyth/gensync.git | no (installed at build time, not in this repo) |
| graceful-fs | 4.2.11 | npm | ISC | https://github.com/isaacs/node-graceful-fs | no (installed at build time, not in this repo) |
| he | 1.2.0 | npm | MIT | https://github.com/mathiasbynens/he.git | no (installed at build time, not in this repo) |
| help-me | 5.0.0 | npm | MIT | https://www.npmjs.com/package/help-me/v/5.0.0 | no (installed at build time, not in this repo) |
| ieee754 | 1.2.1 | npm | BSD-3-Clause | https://www.npmjs.com/package/ieee754/v/1.2.1 | no (installed at build time, not in this repo) |
| inherits | 2.0.4 | npm | ISC | https://www.npmjs.com/package/inherits/v/2.0.4 | no (installed at build time, not in this repo) |
| ip-address | 10.7.0 | npm | MIT | https://www.npmjs.com/package/ip-address/v/10.7.0 | no (installed at build time, not in this repo) |
| is-number | 7.0.0 | npm | MIT | jonschlinkert/is-number | no (installed at build time, not in this repo) |
| jiti | 2.7.0 | npm | MIT | unjs/jiti | no (installed at build time, not in this repo) |
| js-sdsl | 4.3.0 | npm | MIT | https://www.npmjs.com/package/js-sdsl/v/4.3.0 | no (installed at build time, not in this repo) |
| js-tokens | 4.0.0 | npm | MIT | lydell/js-tokens | no (installed at build time, not in this repo) |
| jsesc | 3.1.0 | npm | MIT | https://github.com/mathiasbynens/jsesc.git | no (installed at build time, not in this repo) |
| json5 | 2.2.3 | npm | MIT | git+https://github.com/json5/json5.git | no (installed at build time, not in this repo) |
| kolorist | 1.8.0 | npm | MIT | https://github.com/marvinhagemeister/kolorist.git | no (installed at build time, not in this repo) |
| lightningcss | 1.32.0 | npm | MPL-2.0 | https://github.com/parcel-bundler/lightningcss.git | no (installed at build time, not in this repo) |
| lightningcss | 1.33.0 | npm | MPL-2.0 | https://github.com/parcel-bundler/lightningcss.git | no (installed at build time, not in this repo) |
| lightningcss-android-arm64 | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-android-arm64/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-android-arm64 | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-android-arm64/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-darwin-arm64 | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-darwin-arm64/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-darwin-arm64 | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-darwin-arm64/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-darwin-x64 | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-darwin-x64/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-darwin-x64 | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-darwin-x64/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-freebsd-x64 | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-freebsd-x64/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-freebsd-x64 | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-freebsd-x64/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-linux-arm-gnueabihf | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-linux-arm-gnueabihf/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-linux-arm-gnueabihf | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-linux-arm-gnueabihf/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-linux-arm64-gnu | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-linux-arm64-gnu/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-linux-arm64-gnu | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-linux-arm64-gnu/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-linux-arm64-musl | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-linux-arm64-musl/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-linux-arm64-musl | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-linux-arm64-musl/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-linux-x64-gnu | 1.32.0 | npm | MPL-2.0 | https://github.com/parcel-bundler/lightningcss.git | no (installed at build time, not in this repo) |
| lightningcss-linux-x64-gnu | 1.33.0 | npm | MPL-2.0 | https://github.com/parcel-bundler/lightningcss.git | no (installed at build time, not in this repo) |
| lightningcss-linux-x64-musl | 1.32.0 | npm | MPL-2.0 | https://github.com/parcel-bundler/lightningcss.git | no (installed at build time, not in this repo) |
| lightningcss-linux-x64-musl | 1.33.0 | npm | MPL-2.0 | https://github.com/parcel-bundler/lightningcss.git | no (installed at build time, not in this repo) |
| lightningcss-win32-arm64-msvc | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-win32-arm64-msvc/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-win32-arm64-msvc | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-win32-arm64-msvc/v/1.33.0 | no (installed at build time, not in this repo) |
| lightningcss-win32-x64-msvc | 1.32.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-win32-x64-msvc/v/1.32.0 | no (installed at build time, not in this repo) |
| lightningcss-win32-x64-msvc | 1.33.0 | npm | MPL-2.0 | https://www.npmjs.com/package/lightningcss-win32-x64-msvc/v/1.33.0 | no (installed at build time, not in this repo) |
| lru-cache | 10.4.3 | npm | ISC | https://www.npmjs.com/package/lru-cache/v/10.4.3 | no (installed at build time, not in this repo) |
| lru-cache | 5.1.1 | npm | ISC | git://github.com/isaacs/node-lru-cache.git | no (installed at build time, not in this repo) |
| magic-string | 0.30.21 | npm | MIT | git+https://github.com/Rich-Harris/magic-string.git | no (installed at build time, not in this repo) |
| micromatch | 4.0.8 | npm | MIT | micromatch/micromatch | no (installed at build time, not in this repo) |
| minimist | 1.2.8 | npm | MIT | https://www.npmjs.com/package/minimist/v/1.2.8 | no (installed at build time, not in this repo) |
| mqtt | 5.15.2 | npm | MIT | https://www.npmjs.com/package/mqtt/v/5.15.2 | no (installed at build time, not in this repo) |
| mqtt-packet | 9.0.2 | npm | MIT | https://www.npmjs.com/package/mqtt-packet/v/9.0.2 | no (installed at build time, not in this repo) |
| ms | 2.1.3 | npm | MIT | vercel/ms | no (installed at build time, not in this repo) |
| nanoid | 3.3.19 | npm | MIT | ai/nanoid | no (installed at build time, not in this repo) |
| node-html-parser | 6.1.13 | npm | MIT | https://github.com/taoqf/node-fast-html-parser.git | no (installed at build time, not in this repo) |
| node-releases | 2.0.55 | npm | MIT | https://github.com/chicoxyzzy/node-releases.git | no (installed at build time, not in this repo) |
| nth-check | 2.1.1 | npm | BSD-2-Clause | https://github.com/fb55/nth-check | no (installed at build time, not in this repo) |
| number-allocator | 1.0.14 | npm | MIT | https://www.npmjs.com/package/number-allocator/v/1.0.14 | no (installed at build time, not in this repo) |
| picocolors | 1.1.1 | npm | ISC | alexeyraspopov/picocolors | no (installed at build time, not in this repo) |
| picomatch | 2.3.2 | npm | MIT | micromatch/picomatch | no (installed at build time, not in this repo) |
| picomatch | 4.0.7 | npm | MIT | micromatch/picomatch | no (installed at build time, not in this repo) |
| postcss | 8.5.28 | npm | MIT | postcss/postcss | no (installed at build time, not in this repo) |
| preact | 10.29.8 | npm | MIT | preactjs/preact | no (installed at build time, not in this repo) |
| prettier | 3.9.6 | npm | MIT | prettier/prettier | no (installed at build time, not in this repo) |
| process | 0.11.10 | npm | MIT | https://www.npmjs.com/package/process/v/0.11.10 | no (installed at build time, not in this repo) |
| process-nextick-args | 2.0.1 | npm | MIT | https://www.npmjs.com/package/process-nextick-args/v/2.0.1 | no (installed at build time, not in this repo) |
| react | 19.3.0 | npm | MIT | https://github.com/react/react.git | no (installed at build time, not in this repo) |
| react-dom | 19.3.0 | npm | MIT | https://github.com/react/react.git | no (installed at build time, not in this repo) |
| readable-stream | 3.6.2 | npm | MIT | https://www.npmjs.com/package/readable-stream/v/3.6.2 | no (installed at build time, not in this repo) |
| readable-stream | 4.7.0 | npm | MIT | https://www.npmjs.com/package/readable-stream/v/4.7.0 | no (installed at build time, not in this repo) |
| rfdc | 1.4.1 | npm | MIT | https://www.npmjs.com/package/rfdc/v/1.4.1 | no (installed at build time, not in this repo) |
| rolldown | 1.2.8 | npm | MIT | git+https://github.com/rolldown/rolldown.git | no (installed at build time, not in this repo) |
| safe-buffer | 5.2.1 | npm | MIT | https://www.npmjs.com/package/safe-buffer/v/5.2.1 | no (installed at build time, not in this repo) |
| scheduler | 0.28.0 | npm | MIT | https://github.com/react/react.git | no (installed at build time, not in this repo) |
| semver | 6.3.1 | npm | ISC | https://github.com/npm/node-semver.git | no (installed at build time, not in this repo) |
| simple-code-frame | 1.3.0 | npm | MIT | https://github.com/marvinhagemeister/simple-code-frame.git | no (installed at build time, not in this repo) |
| smart-buffer | 4.2.0 | npm | MIT | https://www.npmjs.com/package/smart-buffer/v/4.2.0 | no (installed at build time, not in this repo) |
| socks | 2.8.10 | npm | MIT | https://www.npmjs.com/package/socks/v/2.8.10 | no (installed at build time, not in this repo) |
| source-map | 0.7.6 | npm | BSD-3-Clause | http://github.com/mozilla/source-map.git | no (installed at build time, not in this repo) |
| source-map-js | 1.2.1 | npm | BSD-3-Clause | 7rulnik/source-map-js | no (installed at build time, not in this repo) |
| split2 | 4.2.0 | npm | ISC | https://www.npmjs.com/package/split2/v/4.2.0 | no (installed at build time, not in this repo) |
| stack-trace | 1.0.0 | npm | MIT | git://github.com/felixge/node-stack-trace.git | no (installed at build time, not in this repo) |
| string_decoder | 1.3.0 | npm | MIT | https://www.npmjs.com/package/string_decoder/v/1.3.0 | no (installed at build time, not in this repo) |
| tailwindcss | 4.3.3 | npm | MIT | https://github.com/tailwindlabs/tailwindcss.git | no (installed at build time, not in this repo) |
| tapable | 2.3.3 | npm | MIT | http://github.com/webpack/tapable.git | no (installed at build time, not in this repo) |
| tinyglobby | 0.2.17 | npm | MIT | git+https://github.com/SuperchupuDev/tinyglobby.git | no (installed at build time, not in this repo) |
| to-regex-range | 5.0.1 | npm | MIT | micromatch/to-regex-range | no (installed at build time, not in this repo) |
| tslib | 2.8.1 | npm | 0BSD | https://www.npmjs.com/package/tslib/v/2.8.1 | no (installed at build time, not in this repo) |
| typedarray | 0.0.6 | npm | MIT | https://www.npmjs.com/package/typedarray/v/0.0.6 | no (installed at build time, not in this repo) |
| typescript | 6.0.3 | npm | Apache-2.0 | https://github.com/microsoft/TypeScript.git | no (installed at build time, not in this repo) |
| undici-types | 6.21.0 | npm | MIT | git+https://github.com/nodejs/undici.git | no (installed at build time, not in this repo) |
| undici-types | 8.9.0 | npm | MIT | git+https://github.com/nodejs/undici.git | no (installed at build time, not in this repo) |
| update-browserslist-db | 1.3.3 | npm | MIT | browserslist/update-db | no (installed at build time, not in this repo) |
| util-deprecate | 1.0.2 | npm | MIT | https://www.npmjs.com/package/util-deprecate/v/1.0.2 | no (installed at build time, not in this repo) |
| uuid | 14.0.2 | npm | MIT | https://github.com/uuidjs/uuid.git | no (installed at build time, not in this repo) |
| vite | 8.3.0 | npm | MIT | git+https://github.com/vitejs/vite.git | no (installed at build time, not in this repo) |
| vite-plugin-singlefile | 2.3.3 | npm | MIT | https://github.com/richardtallent/vite-plugin-singlefile | no (installed at build time, not in this repo) |
| vite-prerender-plugin | 0.5.13 | npm | MIT | git+https://github.com/preactjs/vite-prerender-plugin.git | no (installed at build time, not in this repo) |
| worker-factory | 7.0.50 | npm | MIT | https://www.npmjs.com/package/worker-factory/v/7.0.50 | no (installed at build time, not in this repo) |
| worker-timers | 8.0.34 | npm | MIT | https://www.npmjs.com/package/worker-timers/v/8.0.34 | no (installed at build time, not in this repo) |
| worker-timers-broker | 8.0.18 | npm | MIT | https://www.npmjs.com/package/worker-timers-broker/v/8.0.18 | no (installed at build time, not in this repo) |
| worker-timers-worker | 9.0.15 | npm | MIT | https://www.npmjs.com/package/worker-timers-worker/v/9.0.15 | no (installed at build time, not in this repo) |
| ws | 8.21.3 | npm | MIT | https://www.npmjs.com/package/ws/v/8.21.3 | no (installed at build time, not in this repo) |
| yallist | 3.1.1 | npm | ISC | git+https://github.com/isaacs/yallist.git | no (installed at build time, not in this repo) |
| zimmerframe | 1.1.5 | npm | MIT | https://github.com/sveltejs/zimmerframe | no (installed at build time, not in this repo) |
| Pygments | 2.21.0 | pypi | BSD-2-Clause | https://pypi.org/project/Pygments/ | no (installed at test time, not in this repo) |
| bleak | 3.1.0 | pypi | MIT | https://pypi.org/project/bleak/ | no (installed at test time, not in this repo) |
| dbus-fast | 5.2.0 | pypi | MIT | https://pypi.org/project/dbus-fast/ | no (installed at test time, not in this repo) |
| iniconfig | 2.3.1 | pypi | MIT | https://pypi.org/project/iniconfig/ | no (installed at test time, not in this repo) |
| numpy | 2.5.5 | pypi | BSD-3-Clause AND 0BSD AND MIT AND Zlib AND CC0-1.0 | https://pypi.org/project/numpy/ | no (installed at test time, not in this repo) |
| packaging | 26.4 | pypi | Apache-2.0 OR BSD-2-Clause | https://pypi.org/project/packaging/ | no (installed at test time, not in this repo) |
| paho-mqtt | 2.2.0 | pypi | EPL-2.0 OR BSD-3-Clause | https://pypi.org/project/paho-mqtt/ | no (installed at test time, not in this repo) |
| pillow | 13.0.0 | pypi | MIT-CMU | https://pypi.org/project/pillow/ | no (installed at test time, not in this repo) |
| pip | 24.0 | pypi | MIT | https://pypi.org/project/pip/ | no (installed at test time, not in this repo) |
| pluggy | 1.7.0 | pypi | MIT | https://pypi.org/project/pluggy/ | no (installed at test time, not in this repo) |
| pytest | 9.2.0 | pypi | MIT | https://pypi.org/project/pytest/ | no (installed at test time, not in this repo) |
| pytest-asyncio | 1.5.0 | pypi | Apache-2.0 | https://pypi.org/project/pytest-asyncio/ | no (installed at test time, not in this repo) |
| typing_extensions | 4.16.0 | pypi | PSF-2.0 | https://pypi.org/project/typing_extensions/ | no (installed at test time, not in this repo) |
| websockets | 17.1 | pypi | BSD-3-Clause | https://pypi.org/project/websockets/ | no (installed at test time, not in this repo) |
| jl-uboot-tool (kagaimiq upstream; the ElectronicCats fork named in the README could not be located, so its licence is not independently verified) | main | referenced-tool | MIT | https://github.com/kagaimiq/jl-uboot-tool | no (fetched by the user) |
| facebookincubator/muse-gadget-sdk | 1b894f551e64 (external checkout) | source-checkout | Apache-2.0 | https://github.com/facebookincubator/muse-gadget-sdk | no (fetched by CI at run time) |
| Espressif esp-bsp esp_lvgl_port SIMD assembly lv_color_blend_to_rgb565_swapped_esp32s3.S (modified copy) | - | vendored-code | Apache-2.0 | https://github.com/espressif/esp-bsp | yes: firmware/muse-185b/lv_color_blend_to_rgb565_swapped_esp32s3.S |
| Espressif esp-bsp esp_lvgl_port SIMD assembly lv_macro_memcpy.S (unmodified copy) | - | vendored-code | Apache-2.0 | https://github.com/espressif/esp-bsp | yes: firmware/muse-185b/lv_macro_memcpy.S |
| Espressif esp-bsp esp_lvgl_port SIMD assembly lv_rgb565_blend_normal_to_rgb565_esp32s3.S (unmodified copy) | - | vendored-code | Apache-2.0 | https://github.com/espressif/esp-bsp | yes: firmware/muse-185b/lv_rgb565_blend_normal_to_rgb565_esp32s3.S |
| Meta Muse Gadget SDK board overlay (derived source files) | - | vendored-code | Apache-2.0 | https://github.com/facebookincubator/muse-gadget-sdk | yes: firmware/muse-185b/ (files carrying the Meta Platforms Apache-2.0 header) |
| Waveshare ST77916 panel init tables (copied verbatim) | - | vendored-code | Apache-2.0 | https://github.com/waveshareteam | yes: firmware/muse-185b/st77916_init_185b.h |

## Not included

Firmware images, vendor documents and third-party photographs are not part of this repository. Where a note credits third-party material, only a link and credit are given.
