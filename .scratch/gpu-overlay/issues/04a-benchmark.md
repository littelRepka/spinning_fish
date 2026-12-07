# Нагрузочный замер общего мира и GPU-отрисовки
Status: resolved
Owner: codex/gpu-benchmark
Integration base: d1a6977 (gpu-overlay; components 01/02/03a resolved)
Blocked by: 01, 02, 03a

Spec: ../spec.md

Независимая часть 04, готовая после слияния компонентов, параллельно интеграции контроллера. Добавить tests/performance_benchmark.cpp (консольная утилита, не unit-test жёстких временных порогов) и docs/performance.md с методикой и реальными результатами. Не менять root CMake/CI/controller/README — сейчас это владение03, интеграция build target будет в04.

Использовать настоящие FishWorld, SpriteRenderer, OverlayHost через их публичные интерфейсы на частном Windows desktop без SwitchDesktop/autostart/видимых окон на пользовательском экране. Один заранее созданный overlay-target 1920x1080 и один renderer, число HWND не растёт при переходе100/300/1000/5000 рыб; deterministic seed, реальные встроенные кадры, движение dt=1/60. Измерять median/p95 Update CPU, подготовку render list, CPU render submission включая Present, суммарный CPU interval. Прогрев исключён. Обычный render без enableReadback и без диагностического GPU→CPU копирования на кадр. Не называть полученные CPU интервалы GPU time или экранным FPS. Hardware по умолчанию, --warp только явный и помеченный режим, отсутствие hardware — понятная ошибка. Вывод CSV или JSON с количеством рыб, разрешением, числом окон, адаптером/режимом, renderer diagnostics (atlasUploads/deviceGeneration) и условиями. CLI выбирать samples/warmup для воспроизводимости. Не тестировать стену времени как pass/fail; проверять корректное количество окон/кадров/ресурсов. Запуск hardware и отдельный WARP correctness sample если применимо. Строго ограничить время отдельного вызова/тулоожидания и сообщать прогресс. Для private desktop закрыть HWND и восстановить thread desktop перед CloseDesktop.

TDD через ранее согласованные публичные seams: сначала минимальный проверяемый benchmark harness, который падает на неверных аргументах/нарушении постоянного числа окон, затем реализация. Не сочинять измерения. В docs указать Release/O2, CPU/Windows/разрешение, реальные sample counts и пределы. В конце Status resolved, reproducible commands/results, commit, merge latest gpu-overlay. Никаких внешних публикаций.

## Результат

- Добавлены только `tests/performance_benchmark.cpp`, `docs/performance.md` и
  этот ticket. Root CMake/CI/controller/README не изменены; build target остаётся
  задачей 04. Публичные seams ранее согласованы; использован tdd skill.
- Консольная утилита использует настоящие FishWorld/OverlayHost/SpriteRenderer
  и исходные embedded resources. Один private desktop, один overlay 1920x1080,
  один renderer на нагрузки 100/300/1000/5000. HWND окна рисования сохраняется;
  все process HWND на этом desktop перечисляются до/после каждой нагрузки.
- Найдено служебное Windows окно `IME` / `Default IME`: CSV честно разделяет
  overlay_hwnds=1 и process_desktop_hwnds=2. Оба счётчика постоянны.
- Hardware по умолчанию, без fallback; `--warp` явный. Samples/warmup/seed
  задаются CLI, неверные аргументы exit 2 до native setup. Сборка /O2 /DNDEBUG,
  /W4 /WX. CSV stdout, прогресс stderr, без wall-time pass/fail.
- Прогрев исключён. Update, render-list preparation, render including Present,
  aggregate измеряются steady_clock; median и nearest-rank p95. Readback=false,
  без GPU queries/Flush/readback на timing path. Проверяются точные frame/sprite
  counts, persistent atlas/device generation и отсутствие leaked HWND.
- Все объекты освобождаются на worker thread; GPU targets detach до Destroy,
  worker восстанавливает прежний desktop, затем родитель закрывает HDESK.
  SwitchDesktop/autostart/изменения реестра/окна на input desktop отсутствуют.

## TDD / RED → GREEN

1. Начальный исполняемый CLI harness принимал `--samples 0` с exit 0:
   внешняя проверка ожидала exit 2 и упала
   `RED: --samples 0 was accepted; expected usage error exit 2`.
2. Реализован парсер. Внешние вызовы executable с нулевым/отрицательным/
   слишком большим samples, нечисловым/слишком большим warmup, переполненным
   seed, отсутствующим значением и неизвестным флагом возвращают exit 2;
   `--help` возвращает exit 0. Итог: восемь negative CLI cases GREEN.
3. До создания native host валидный `--samples 1 --warmup 0` падал
   `FAIL: benchmark requires one persistent overlay HWND` (exit 1).
4. Настоящие компоненты подключены к этому пути. Тот же executable прошёл
   все четыре нагрузки с одним и тем же overlay HWND. Native enumeration
   выявила implicit IME; общий счётчик также проверяется на постоянство.
   Пустой desktop после Destroy корректно учитывает EnumDesktopWindows FALSE
   с ERROR_SUCCESS. Restore worker desktop и CloseDesktop успешны.

## Проверки и реальные условия

Воспроизводимые MSVC/rc build и команды обоих режимов приведены в
`docs/performance.md`. Окружение: Ryzen 5 3600 (6C/12T), Windows 10 Pro
10.0.19045, Radeon RX 6700 XT driver 32.0.21045.29003, MSVC 19.42 /
SDK 10.0.26100.0, x64 `/O2 /DNDEBUG`, target 1920x1080 DPI96,
seed 1592594996, dt=1/60. Фоновая работа системы не останавливалась.

- Hardware `--samples 2400 --warmup 300 --seed 1592594996`,
  2026-12-07 22:40:18–22 MSK: exit 0. Aggregate median/p95 ms:
  100 рыб 0.168000/0.311300; 300 — 0.212950/0.387500;
  1000 — 0.218850/0.370300; 5000 — 0.612700/0.672700.
  Полные Update/Prepare/Submission/aggregate значения сохранены в docs.
- На нагрузку 2400 measured Presents, sprites 240000/720000/2400000/12000000;
  target=1, overlay HWND=1, all process desktop HWND=2, decodedFrames=24,
  atlasUploads=1, deviceGeneration=1. Warmup counts проверены отдельно.
- WARP `--warp --samples 2 --warmup 1 --seed 1592594996`, 22:40:30 MSK:
  Microsoft Basic Render Driver, exit 0, все четыре нагрузки, корректные
  2 Presents и 200/600/2000/10000 measured sprites, те же resource/window
  invariants. Это correctness sample, без выводов о производительности WARP.
- `/W4 /WX /O2` compilation и `git diff --check` прошли.

Измерены CPU-thread elapsed submission intervals, не GPU completion time,
не CPU utilization и не observed screen FPS. Private desktop не выводится
на экран; occlusion/compositor/backpressure отличаются от видимого приложения.
60 FPS не заявлены. Все пределы и целевой бюджет 16.7ms описаны в docs.

Перед передачей повторно проверена integration branch gpu-overlay: d1a6977,
включающая resolved 01/02/03a. Merge latest integration выполнен; push не делался.
