# FlatOut 2 на iPad 4

1. Собрать изолированный профиль armv7 для iOS 10. Собраны SDL, статический VP3 и модуль GLES2. Для готового плеера предусмотрена отдельная проверка `ipad4-player`.
2. Подключить к игровому сеансу EAGL-контекст, RGBA-буфер кадра, D16 и показ через GLSL ES 1.00. Модуль обрабатывает нативный `ClearRegion` с отсечением по viewport. Подключение к очереди команд, pause/resume и проверка изображения на iPad ещё впереди.
3. Подключить нативные команды загрузки, буферы и текстуры. Модуль уже выделяет GL-буферы и RGBA8 level 0, включая загрузку строк с шагом. Дальше нужны мипы, поверхности, чтение и политика общего бюджета 64 МиБ. Для NPOT используем clamp-to-edge. 32-битные индексы и другие расширения включаем после проверки GPU.
4. Реализовать состояния и базовые материалы меню на GLSL ES 1.00. Сверить экран меню и игровое видео с Metal.
5. Довести простую сцену и гонку. Начать без тяжёлой постобработки, теней и AA. Измерить память и частоту кадров на iPad 4.

## Локальная пересборка

В командах используется Xcode 13.4 с SDK iPhoneOS 15.5 и Ninja.
Подготовить копии закреплённых SDL и FFmpeg в `work/ios/SDL` и
`work/ios/ffmpeg-source`. Ревизии заданы в `scripts/build_ios.py`
и `scripts/build_video_ios.py`. Для сборки библиотеки и probe
игровые данные не требуются.

```sh
export DEVELOPER_DIR="$HOME/Downloads/Xcode.app/Contents/Developer"
sdk="$DEVELOPER_DIR/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk"
tools="$DEVELOPER_DIR/Toolchains/XcodeDefault.xctoolchain/usr/bin"

cmake -S ios -B work/ios/ipad4/ninja -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$sdk" \
  -DCMAKE_OSX_ARCHITECTURES=armv7 -DCMAKE_OSX_DEPLOYMENT_TARGET=10.0 \
  -DCMAKE_C_COMPILER="$tools/clang" -DCMAKE_CXX_COMPILER="$tools/clang++" \
  -DCMAKE_OBJC_COMPILER="$tools/clang" -DCMAKE_OBJCXX_COMPILER="$tools/clang++" \
  -DCMAKE_BUILD_TYPE=Release -DFO2_IPAD4_RENDERER_ONLY=ON
cmake --build work/ios/ipad4/ninja --target fo2_ipad4_renderer
python3 -B scripts/build_video_ios.py --ipad4
python3 -B scripts/build_target_probe.py ipad4 work/ipad4-probe --developer "$DEVELOPER_DIR"
cmake -P tests/ios_profiles.cmake
```

Аудит armv7 подтвердил 32-битные указатели, динамическую адресацию
через `g_mem_base` и расчёт границ гостевых арен для виртуального окна
в 1 ГиБ. Доступность непрерывного участка и резидентная память игры
требуют замера на устройстве. Статические библиотеки и transfer probe
проверяются по отдельности. Когда появится реальный `FlatOut2.app`,
`scripts/check_target_build.py ipad4-player <build-dir>` проверит Mach-O,
импорты, зависимости компилятора, карту линковки и 43 единицы гостевого C.
