# Нагрузочный замер компонентов

`tests/performance_benchmark.cpp` измеряет интервалы на CPU для настоящих
`FishWorld`, `SpriteRenderer` и `OverlayHost`. Рост до 5000 рыб сохраняет одно
окно рисования, один renderer и одну загрузку общего атласа. Эти результаты
характеризуют отправку работы из CPU на отдельном Windows desktop; экранные
60 FPS и время выполнения GPU по ним не установлены.

## Воспроизведение

Из корня checkout, в x64 MSVC developer command prompt (VS 2022, SDK с
`d2d1_3.h`). Проверенная конфигурация: MSVC 14.42 / compiler 19.42,
Windows SDK 10.0.26100.0, x64, `/O2 /DNDEBUG`:

```bat
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.42
mkdir work\benchmark
rc /nologo /I . /I src /fo work\benchmark\resources.res src\resources.rc
cl /nologo /EHsc /std:c++17 /W4 /WX /O2 /DNDEBUG /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000001 /I src tests\performance_benchmark.cpp src\fish_world.cpp src\sprite_renderer.cpp src\overlay_host.cpp work\benchmark\resources.res /Fo:work\benchmark\ /Fe:work\benchmark\performance_benchmark.exe /link d3d11.lib dxgi.lib d2d1.lib dcomp.lib ole32.lib user32.lib windowscodecs.lib
work\benchmark\performance_benchmark.exe --samples 2400 --warmup 300 --seed 1592594996 > work\benchmark\hardware.csv
work\benchmark\performance_benchmark.exe --warp --samples 2 --warmup 1 --seed 1592594996 > work\benchmark\warp-correctness.csv
```

Утилита по умолчанию использует hardware, 240 samples, 60 warmup frames,
seed 1592594996. `--help` описывает параметры. Число samples должно быть
1..100000, warmup — 0..100000, seed — uint32. Неправильный CLI даёт exit 2
до создания desktop/окон; runtime/invariant failure — exit 1, успех — exit 0.
Ошибки и ход выполнения идут в stderr, CSV с четырьмя строками — в stdout.
Hardware failure не подменяется WARP; программный режим включается только
явным `--warp` и маркируется в каждой строке CSV.

## Методика

Рабочий поток присоединяется к новому private Windows desktop до создания
окон. `SwitchDesktop` не вызывается, пользовательский input desktop не
меняется, автозагрузка и реестр не затрагиваются. Один `OverlayHost` создаёт
один target 1920×1080 при DPI 96; один `SpriteRenderer` подключается к этому
HWND и повторно используется во всех четырёх нагрузках: 100, 300, 1000, 5000.
После detachment GPU targets HWND уничтожаются; поток восстанавливает
предыдущий desktop, завершается, затем handle desktop закрывается.

Для каждого количества создаётся мир с фиксированным seed `mt19937`. Первая
рыба — штатная NewYear, остальные последовательно используют три анимации.
Целые значения генератора задают начальные координаты внутри target и скорости;
библиотечные случайные распределения не используются. Сохраняются настоящие
24 встроенных PNG 60×120, движение и анимация обновляются на `dt=1/60 s`.
Список `RenderSprite` заранее резервирует место для 5000 элементов. Создание
мира, инициализация GPU и заданное число warmup frames исключены из samples.

`std::chrono::steady_clock` вокруг публичных вызовов измеряет:

- **Update** — `FishWorld::Update`.
- **Prepare** — преобразование состояния мира в список `RenderSprite`.
- **Submission** — `SpriteRenderer::render`, включая Direct2D и `Present(0,0)`.
- **Aggregate** — интервал от начала Update до возврата render этого же кадра.

Это elapsed intervals на вызывающем CPU-потоке, включая возможное ожидание
драйвера/планировщика; они не являются измерением CPU utilization. Часы
считываются четырежды на sample. Message pump, проверки, вывод, сохранение
samples и вычисление статистики находятся вне этих интервалов. Median для
чётного числа samples — среднее двух центральных; p95 — nearest rank
`ceil(0.95*N)`. Aggregate вычисляется из отдельных кадров, поэтому его
квантили не обязаны равняться суммам квантилей частей.

Readback отключён (`RendererOptions::enableReadback=false`): в timing path
нет staging copy GPU→CPU, `readback`, query, `Flush` или ожидания окончания GPU.
Таймер кадров и sleep отсутствуют: это ускоренная отправка кадров с заданным
логическим dt, а не работа обычного контроллера с частотой экрана.

Проверки не содержат временных pass/fail порогов. Проверяются:

- тот же HWND единственного overlay на всех samples и неизменный физический
  client size; общее число process HWND на этом desktop остаётся исходным;
- один target, 24 decoded frames, `atlasUploads=1`, `deviceGeneration=1`,
  запрошенный hardware/WARP mode на всём запуске;
- ровно один Present и один draw batch на measured frame, число submitted
  sprites равно `samples * fish`; прогрев учитывается отдельно;
- отсутствие оставшихся native окон после освобождения компонентов.

CSV публикует количество рыб, разрешение, режим, seed/dt, samples/warmup,
оба счётчика окон, diagnostics, число measured frames/sprites, median/p95,
readback=false, private desktop и build mode. Имя адаптера берётся отдельным
кратким `D3D11CreateDevice` probe до измерений с тем же hardware/WARP default
selection, которое использует renderer; колонка называется
`default_adapter_probe`. Renderer не публикует собственный adapter identity,
поэтому этот probe не устанавливает его идентичность при смене GPU в процессе.

## Фактический аппаратный результат

Запуск 7 декабря 2026, 22:40:18–22:40:22 MSK. CPU AMD Ryzen 5 3600,
6 физических / 12 логических ядер; Windows 10 Pro 10.0.19045;
AMD Radeon RX 6700 XT, driver 32.0.21045.29003. Native x64 Release `/O2`,
MSVC 19.42, SDK 10.0.26100.0. Один 1920×1080 target, DPI 96,
hardware, seed 1592594996, 300 warmup + 2400 measured frames на нагрузку.
Это обычная рабочая система: фоновые приложения и параллельная работа над
проектом не останавливались, affinity/power mode не фиксировались.

Значения в миллисекундах, в каждой ячейке **median / p95**:

| Рыб | Update | Prepare | Submission с Present | Aggregate |
| ---: | ---: | ---: | ---: | ---: |
| 100 | 0.007500 / 0.008100 | 0.000900 / 0.001000 | 0.159450 / 0.303000 | 0.168000 / 0.311300 |
| 300 | 0.021400 / 0.022900 | 0.002700 / 0.002700 | 0.188700 / 0.364400 | 0.212950 / 0.387500 |
| 1000 | 0.070500 / 0.074100 | 0.008800 / 0.009000 | 0.139150 / 0.291000 | 0.218850 / 0.370300 |
| 5000 | 0.354300 / 0.362800 | 0.044400 / 0.046800 | 0.213200 / 0.270100 | 0.612700 / 0.672700 |

Во всех строках `overlay_hwnds=1`, `process_desktop_hwnds=2`: Windows также
создала скрытое служебное окно `IME` / `Default IME`. Оба счётчика неизменны
при росте числа рыб. Diagnostics: target=1, decodedFrames=24,
atlasUploads=1, deviceGeneration=1, mode=hardware. В каждой нагрузке ровно
2400 measured Presents; submitted sprites соответственно 240000, 720000,
2400000, 12000000. Все проверки прошли, exit 0. Краткий hardware прогон
с `--samples 1 --warmup 0` также прошёл: отсутствие прогрева разрешено
явно, но в приведённую таблицу этот запуск не включён.

Отдельный WARP correctness sample 22:40:30 MSK: Microsoft Basic Render Driver,
`--warp --samples 2 --warmup 1`, все четыре нагрузки, exit 0. HWND/atlas/device
сохранены, на нагрузку ровно 2 Presents и 200/600/2000/10000 measured sprites.
Эта малая выборка подтверждает выполнение программного пути и инварианты;
она не используется для оценки или сравнения производительности.

## Пределы результата

Целевой бюджет кадра — 16.7 ms. Приведённые CPU submission intervals ниже
этого бюджета на данном оборудовании, но не определяют время завершения GPU
или частоту кадров, видимых пользователю. Private desktop не выводится на
экран: compositor, occlusion и драйвер могут обрабатывать его очередь иначе,
чем обычное видимое окно. Асинхронный Present может вернуть управление до
выполнения GPU; размер очереди и backpressure отражаются в Submission.
Перевод `1000 / Aggregate` в экранный FPS был бы неверным.

Это короткая нагрузка компонентов, а не термический/энергетический soak test,
не измерение нескольких мониторов, разных DPI или всей работы контроллера.
GPU completion timing, реальная частота обновления экрана, плавность и видимые
пиксели здесь не измерялись. Пиксельные renderer smoke и обычная визуальная
проверка приложения выполняются отдельно; readback нельзя включать в этот
замер без изменения смысла результатов.
