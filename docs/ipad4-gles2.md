# FlatOut 2 на iPad 4

1. **Подготовить сборку armv7 для iOS 10.** SDL, статический VP3 и модуль GLES2 уже собираются с SDK iPhoneOS 15.5. Компиляция 43 единиц рекомпилированного движка проверена.
2. **Меню и видео на GLES2.** В сборке armv7 связаны окно SDL, игровой сеанс, очередь `runtime/render`, очистка и показ кадра. При уходе в фон модуль завершает работу GPU через `glFinish` и блокирует новые команды. После возврата пересоздаёт экранный буфер при следующем показе. На Mac проверены пауза, возврат, сброс и счётчик кадров с тестовой поверхностью. На iPad предстоит проверить видимый результат `ClearRegion` и `Present`. Реализованы загрузка строк и мипов, чтение кадра, индексная геометрия и четыре двумерных материала GLSL ES 1.00. Для выбора материалов используется общий с Metal `prepareFrontend`. На iPad предстоит проверить меню, переходы и фоновые ролики в игре.
3. **Собрать и проверить полный `FlatOut2.app`.** Проверены Mach-O armv7 для iOS 10.0, рекомпилированный движок и пакет игровых данных. Из графических API плеер использует OpenGL ES 2.0. Для iPhone 6 Lite и iPhone 15 пройдены проверки исходников, для macOS скомпилированы девять модулей Metal.
4. **Установить на iPad 4 после согласования.** Подключить iPad по USB, подобрать подпись и установить приложение с локальными игровыми данными. Проверить холодный запуск, контекст GLES2, меню, видео, управление, уход в фон и возврат. Замерить резервирование гостевого адресного окна и резидентную память.
5. **Довести первую гонку.** Подключить базовую геометрию и материалы трассы и машин. Загрузить одну трассу, проехать круг и вернуться в меню. Зафиксировать расход памяти, частоту кадров и отличия от Metal. Тяжёлую постобработку, тени и AA пока держать выключенными.

## Полный пакет для устройства

В этом worktree нужны приватные `work/gen` и `work/macos/include`, исходники
SDL из закреплённой ревизии в `work/ios/SDL` и локальный компилятор
`fo2-effects`. Путь к игре должен содержать `FlatOut2.exe`, `filesystem`
и перечисленные в нём архивы. Исходники FFmpeg берутся из
`work/ios/ffmpeg-source` или загружаются скриптом сборки видео.
Используются CMake, Ninja, Xcode с iPhoneOS SDK 15.5 и Python 3.

```sh
python3 -B scripts/build_ipad4.py \
  --developer-dir "$HOME/Downloads/Xcode.app/Contents/Developer" \
  --game "$HOME/IdeaProjects/flatout2-portmaster/gamedata" \
  --effects-compiler work/ios/ipad4/fo2-effects
python3 -B scripts/check_target_build.py ipad4-player work/ios/ipad4/player
```

Первая команда собирает неподписанный `work/ios/ipad4/player/FlatOut2.app`,
сверяет файлы игры побайтно и запускает аудит. Вторая повторяет аудит
без пересборки. В `ipad4-player-audit.json` рядом с приложением сохраняются
список зависимостей, исходники, карта входных объектов и состав ресурсов.
Для проверки нужны файлы зависимостей Ninja, поэтому при ручной пересборке
следует использовать `ninja -d keepdepfile`. Каталог содержит приватные данные.
Скрипт не меняет системный выбор Xcode, не подписывает и не устанавливает игру.

В проверенной сборке 66 исходных файлов плеера, включая 43 файла движка.
Проверены 425 объектных файлов плеера, SDL и VP3. В SDK 15.5 UIKit через
CoreVideo и QuartzCore подключает объявления `MTLPixelFormat`, `MTLDefines`
и `MTLDrawable`. Аудит отдельно фиксирует эти заголовки и проверяет
отсутствие импортов Metal, MetalFX, Vulkan и старых графических интерфейсов.
Архивы игры читаются из пакета. Для VP3 на iPad 4 выбран режим ARM,
чтобы метки в ассемблерном коде NEON были выровнены по четырём байтам.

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
проверяются по отдельности. Аудит полного пакета проверяет Mach-O,
импорты, зависимости компилятора, карту линковки и 43 единицы гостевого C.
