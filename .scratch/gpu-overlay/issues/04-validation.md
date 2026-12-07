# Сборка, интеграционные и нагрузочные проверки
Status: resolved
Owner: codex/gpu-validation
Integration base: 6597c9f0e6b1abbacd45104f85fea056504367c0 (gpu-overlay; 03/04a resolved)
Blocked by: none

Spec: ../spec.md

Проверить Release x64/x86, CTest, реальную прозрачность и mouse pass-through к другому процессу, команды, отсутствие роста числа HWND с числом рыб, смену экранов через управляемую seam, GPU recreation, alpha/mirroring. Нагрузочный benchmark 100/300/1000+ рыб: dt/update CPU, Render/Present, постоянное число окон, без записи автозагрузки. Визуальный запуск безопасно без регистрации в автозагрузку, закрыть свои окна. Документировать сборку, архитектуру, ограничения и измерения в README. Не приписывать CPU submission времени фактический экранный FPS. В конце Status: resolved и указатели на evidence.

## Результат

- Добавлены русский `README.md` и `docs/validation.md`: архитектура, все команды,
  Windows 10 1703+, MSVC/SDK, x64/x86 build/test, standalone static-CRT EXE,
  embedded assets, `--no-autostart`, границы доказательств и ссылка на реальные
  измерения `docs/performance.md`. Обычный запуск регистрирует отсутствующее
  HKCU Run значение; тестовый запуск не выполняет registry operations.
- Расширен существующий публичный Application smoke без production-изменений:
  hidden add1000 → 1001 fish, ноль draw/Present; Show отправляет ровно 1001
  спрайт одним актуальным кадром. Overlay HWND, полный process HWND count
  на private desktop, GetGuiResources USER/GDI counts, atlasUploads и
  deviceGeneration остаются постоянными. После LeaveOne сохраняется первая рыба.
- Добавлены native WM_DISPLAYCHANGE unchanged/no redraw, hidden GPU rebuild,
  удаление монитора с уничтожением старого HWND и сохранением подходящего HWND,
  сохранение всей рыбы в физических границах оставшегося экрана и один Present
  после Show. Уже существующие сценарии проверяют restart/failed init,
  native Run/WM_CLOSE, drag/offset/release/Escape/hide rollback, DPI, idle120,
  неподвижную паузу и идентичный GPU readback после полного rebuild.
- Private desktop Application worker теперь явно восстанавливается после
  проверок; проверяются отсутствие process HWND и успешное закрытие HDESK.
  Значок трея и автозагрузка выключены. Видимых окон на input desktop,
  SwitchDesktop и изменений реестра эта задача не выполняла.
- В optional BUILD_BENCHMARK добавлен CTest `benchmark_cli`: help exit0,
  пять invalid CLI cases exit2 с текстом ошибки. CMake запускает только CLI,
  никаких timing samples/порогов. CI x64/x86 включает optional benchmark для
  сборки и этой проверки; длительная нагрузка автоматически не запускается.
- Существующие renderer tests подтвердили premultiplied alpha, все 24 кадра,
  отражение, painter order, стык экранов, скрытие, device recreation и большой batch.
  Поиск активных src подтвердил CreateWindow только у monitor OverlayHost и
  controller, SetWindowPos только при topology; per-fish HWND/GDI отсутствуют.

## TDD и область проверок

Применён tdd skill, публичные seams ранее согласованы в spec и пользователем.
Один новый integration slice — регистрация короткого benchmark CLI в CTest:
RED после configure/build `ctest -N -R benchmark_cli` дал `Total Tests: 0`,
внешняя проверка упала с `RED: optional benchmark build has no registered CLI contract check`.
После минимального CMake/test-script добавления GREEN: один CTest, шесть
CLI вызовов (help + пять invalid), exit/output проверены. Уточнена проверка
текста ошибки согласно существующему CLI: `Usage error:`, а help — `Usage:`.
Расширенные Application сценарии сразу GREEN на уже реализованном публичном
поведении; искусственный RED удалением исправного production-кода не создавался.
Новых production behavior gaps/fixes не обнаружено.

## Проверки и evidence

Команды воспроизведения приведены в `docs/validation.md` и README.
Windows 10 Pro 19045, VS2022/MSVC 19.42, SDK10.0.26100.0:

- `cmake -S . -B work/build-x64 -G "Visual Studio 17 2022" -A x64 -DBUILD_BENCHMARK=ON`;
  Release build без warnings, CTest **5/5 passed** (0.80s итоговый прогон).
- Та же конфигурация `work/build-x86 -A Win32`: Release build без warnings,
  CTest **5/5 passed** (0.90s). `LastTest.log` обоих прогонов сохранён под
  `work/build-*/Testing/Temporary/` до уборки worktree.
- `dumpbin /dependents` x64/x86 GUI EXE: только d3d11, d2d1, dcomp, ole32,
  USER32, SHELL32, ADVAPI32, KERNEL32; VCRUNTIME/MSVCP/UCRT DLL imports отсутствуют.
  EXE соответственно 482304 и 421888 bytes, `.rsrc` содержит исходные assets.
- Component visual/input evidence предоставлено root и прочитано:
  chat workspace `work/visual-probe/result.txt`. Merged OverlayHost+SpriteRenderer,
  hardware alpha255; clear RGB25,60,90 и opaque RGB86,62,40 совпали;
  отдельный receiver process получил clicks2/wheels1/drags3. Все окна закрыты.
  Это проверка компонентов, не финального main Application/tray. Root выполняет
  финальную видимую проверку отдельно и обновит общий результат при необходимости.
- Нагрузку повторно не запускали: resolved04a `docs/performance.md` уже содержит
  300 warmup + 2400 samples для100/300/1000/5000, hardware и WARP correctness.
  5000 fish aggregate CPU median0.612700ms/p950.672700ms; один overlay и атлас.
  Это CPU submission intervals; GPU completion time/screen FPS не заявляются.

Ограничения: native private desktop tests не подтверждают видимые compositor
pixels или физическую смену мониторов; проверка controlled topology и публичного
полного GPU rebuild не является естественным device removal. Windows11,
multi-GPU, длительный soak и реальные экранные60FPS не проверены.
Финальная проверка main/tray и независимый обзор05 координируются root.
Перед передачей выполнен `git merge gpu-overlay`: Already up to date,
integration6597c9f0e6b1abbacd45104f85fea056504367c0. Push не выполнялся.

