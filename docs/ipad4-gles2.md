# FlatOut 2 на iPad 4

1. **Подготовить сборку armv7 для iOS 10.** SDL, статический VP3 и модуль GLES2 уже собираются с SDK iPhoneOS 15.5. Компиляция 43 единиц рекомпилированного движка проверена.
2. **Подключить GLES2 к движку.** В сборке armv7 связаны окно SDL, игровой сеанс, очередь `runtime/render`, очистка и показ кадра. При уходе в фон модуль завершает работу GPU через `glFinish` и блокирует новые команды. После возврата пересоздаёт экранный буфер при следующем показе. На Mac проверены пауза, возврат, сброс и счётчик кадров с тестовой поверхностью. На iPad предстоит проверить видимый результат `ClearRegion` и `Present`.
3. **Довести ресурсы и меню.** Реализованы загрузка строк и мипов, чтение кадра, индексная геометрия и четыре двумерных материала GLSL ES 1.00. Для выбора материалов используется общий с Metal `prepareFrontend`. На iPad предстоит проверить меню, переходы и фоновые ролики в игре.
4. **Собрать и проверить настоящий `FlatOut2.app`.** Проверка `ipad4-player` должна подтвердить armv7, iOS 10, наличие рекомпилированного движка и отсутствие зависимостей от Metal, MetalFX, Vulkan, D3D9/D3DX и Windows-графического ABI. Повторить проверки сборки Metal для iPhone 6 Lite, iPhone 15 и macOS.
5. **Установить на iPad 4 после согласования.** Подключить iPad по USB, подобрать подпись и установить приложение с локальными игровыми данными. Проверить холодный запуск, контекст GLES2, меню, видео, управление, уход в фон и возврат. Замерить резервирование гостевого адресного окна и резидентную память.
6. **Довести первую гонку.** Подключить базовую геометрию и материалы трассы и машин. Загрузить одну трассу, проехать круг и вернуться в меню. Зафиксировать расход памяти, частоту кадров и отличия от Metal. Тяжёлую постобработку, тени и AA пока держать выключенными.

## Проверка меню и видео

На Mac через ANGLE проверены Color, Modulate, Masked, Flare, альфа-тест,
смешивание и отсечение. В локальном тесте декодер VP3 обработал 120 кадров
320×240. Тест развернул порядок строк BGR и записал текстуру BGRX с отступами
между строками и сравнил 16×16 пикселей каждого кадра после отрисовки
с исходными значениями. Совпали все 30 720 отсчётов. Игровая процедура
копирования видео и вывод EAGL требуют отдельной проверки.

Кэш текстур GPU ограничен 64 МиБ. Память CPU для исходных и декодированных
текстур учитывается отдельно при замерах на устройстве. Текстуры NPOT
используют clamp-to-edge и основной уровень. Для 32-битных индексов
поддерживаются диапазоны до 65 536 вершин на вызов. Внеэкранные проходы
и трёхмерные материалы гаража пока не реализованы.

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
python3 -B -m unittest tests.test_session_lifecycle
```

Аудит armv7 подтвердил 32-битные указатели, динамическую адресацию
через `g_mem_base` и расчёт границ гостевых арен для виртуального окна
в 1 ГиБ. Доступность непрерывного участка и резидентная память игры
требуют замера на устройстве. Статические библиотеки и transfer probe
проверяются по отдельности. Когда появится реальный `FlatOut2.app`,
`scripts/check_target_build.py ipad4-player <build-dir>` проверит Mach-O,
импорты, зависимости компилятора, карту линковки и 43 единицы гостевого C.
