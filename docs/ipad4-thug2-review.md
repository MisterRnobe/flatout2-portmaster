# Что из THUG2 применимо к FlatOut 2 на iPad 4

Локальный проект [thug2-r](/Users/nikita-medvdv/IdeaProjects/thug2-r), main на 82ccff425 с локальными изменениями. Проверены исходники, отчёты и часть журналов. Ссылки ниже ведут в эту рабочую копию. Игры заново не запускались.

## Откуда взялись 15 и 58 FPS

| Измерение THUG2 | Результат | Ограничение |
|---|---|---|
| [Ранняя Барселона](/Users/nikita-medvdv/IdeaProjects/thug2-r/out/ipad4/city-summary.txt#L86) и [640×480](/Users/nikita-medvdv/IdeaProjects/thug2-r/out/ipad4/city640-summary.txt#L86) | 14,62 при 1024×768 и 15,62 при 640×480 | Два отдельных заезда, дальность 60 м |
| [Сенсорные кнопки](/Users/nikita-medvdv/IdeaProjects/thug2-r/out/ipad4/cityGLab-summary.txt#L92) | UIKit 26,21 → GLES 46,32 FPS, p95 55,78 → 29,73 мс | Два режима в Барселоне при 640×480. Пройдено 1279 и 1284 м. Число вызовов близко, 240,7 и 235,0 |
| [Кэш индексов и NEON](/Users/nikita-medvdv/IdeaProjects/thug2-r/docs/design/ipad4-experiment-audit.md#L55) | 51,99 → 53,75 FPS | Две правки вместе |
| [Битовые маски видимости](/Users/nikita-medvdv/IdeaProjects/thug2-r/out/ipad4/visibility-report.txt) | 53,90 → 56,04 FPS, CPU 15,68 → 14,89 мс | 45 участков |
| [Кэш параметров программ](/Users/nikita-medvdv/IdeaProjects/thug2-r/out/ipad4/uni-report.txt) | 56,60 → 58,17 FPS по всем кадрам при 640×480 | 15 участков в каждой из Барселоны, Бостона и Берлина. Без кадров с подробными таймерами 57,77 → 59,48 FPS |

Это разные поколения сборок и разные выборки. Вклад отдельных изменений нельзя суммировать. Для ранних промежутков 15 → 26 и 46 → 52 из этих данных нельзя выделить по одной причине. [Общий аудит](/Users/nikita-medvdv/IdeaProjects/thug2-r/docs/design/ipad4-experiment-audit.md) содержит и отрицательные результаты.

## Сопоставление архитектуры

1. [Игровая логика THUG2](/Users/nikita-medvdv/IdeaProjects/thug2-r/README.md#L66) восстановлена в C++. [Цикл](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/engine/sys/mlp.cpp#L531) ведёт расписание логики на 60 Гц и может подавить отрисовку опоздавшего кадра до четырёх раз подряд. В [эксперименте на Retina](/Users/nikita-medvdv/IdeaProjects/thug2-r/docs/design/ipad4-powervr-playbook.md#L994) перенос порога с 25 до 33,33 мс дал 52,77 → 52,54 FPS и увеличил среднее опоздание тика с 1,44 до 6,03 мс. Частоту логики сохраняли. Оснований снижать частоту физики FlatOut по этому тесту нет. У нас [шаг мира 10 мс](../runtime/guest/guest_runtime.cpp#L2522) и рекомпилированный движок.
2. [Мобильный рендер THUG2](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/render_mobile/README.md#L5) готовит статическую геометрию до первого запроса видимости, объединяет соседние диапазоны с одинаковым материалом и оставляет динамический путь для изменённых мешей. [Выдача буфера на запись](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/render_mobile/gles/gles_resources.cpp#L92) обновляет revision. [Адаптер](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/render_mobile/gles/world_adapter.cpp#L126) проверяет версии обоих буферов. В FlatOut для [реестровых буферов](../runtime/scene/live.h) это уже сделано. У гостевых потоков есть прямые записи мимо реестра. Один счётчик на lock не закроет [наши 1,72 мс](ipad4-stream-cost.md).
3. [Candidates](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/render_mobile/candidates.h#L20) ведёт бит на каждое вхождение меша, отдельно добавляет перемещённые объекты и извлекает только выставленные биты по порядку. [TrackSelection](../runtime/scene/track_selection.h#L73) у нас обходит весь массив после получения маски от дерева. Стоит проверить разреженный обход с сохранением порядка и эквивалентности видимости. Учитывать стоимость построения маски.
4. [Параметры GLES](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/render_mobile/gles/world_backend.cpp#L333) кэшируются на программу и переживают переключение шейдеров. [FlatOut](../runtime/gles2/frontend.cpp#L416) уже кэширует режим и матрицу. Остаются tint, offset, flip и alpha. Перед расширением кэша следует посчитать их повторяемость. В [тесте отключения накладок](ipad4-performance.md#L65) разница была 14,25 → 14,83 FPS при разных стартовых позициях. Это слабое основание ожидать скачка как у THUG2.

## Анимация водителей

В THUG2 [локальная палитра](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/render_mobile/gpu_skin.h) содержит до 40 аффинных матриц, по три vec4 на кость. [Вызов GLES](/Users/nikita-medvdv/IdeaProjects/thug2-r/src/render_mobile/gles/world_backend.cpp#L761) передаёт матрицы при изменении. Модели вне ограничений остаются на CPU. В [замерах](/Users/nikita-medvdv/IdeaProjects/thug2-r/docs/design/ipad4-powervr-playbook.md#L367) GPU-скиннинг сократил подготовку skin с 0,664 до 0,370 мс. Следующий тест с проверкой версии VBO и повторным использованием матриц дал 0,368 → 0,169 мс. FPS рос не во всех повторах.

На [записи Forest 1](ipad4-observe-ab.md) проверены события 17 и 18. Все 384 палитры содержали 11 матриц, все 11 костей использовались, последняя строка каждой матрицы равна (0,0,0,1). В 584 832 входных вершинах сумма двух байтов весов равна 255. Значит, для этого отрывка достаточно 33 vec4 под палитру. Совместимость с другими машинами, компиляция и скорость шейдера на SGX ещё не проверены.

Первый эксперимент — в отдельном варианте GLES2 посчитать только позиции и сохранить UV. [CPU](../runtime/scene/pose.h#L96) сейчас преобразует и нормализует нормали. [Прямой проход GLES2](../runtime/gles2/frontend.cpp#L643) подключает только позицию и UV. Перед изменением проверить остальных потребителей, сравнить позиции, UV и результат отрисовки. Второй эксперимент — статический VBO и палитра в вершинном шейдере. Для [отсечения](../runtime/scene/prepared_geometry.h#L16) потребуются корректные границы анимированной модели. Оставить CPU-путь для несовместимых мешей. В обоих случаях измерять весь кадр и время потока рендера.
