# Контроллер, окна и команды
Status: resolved
Owner: codex/gpu-controller
Blocked by: none

Spec: ../spec.md

Объединить FishWorld и SpriteRenderer: одно стационарное прозрачное окно на монитор, PMv2 DPI, смена экранов, проход кликов в другой процесс, режим drag placement. Все команды трея и правило неактивности сохранены. Централизованное планирование кадров с dt и без очереди догоняющих работ; скрытие останавливает отрисовку, статичная пауза снижает работу. Сохранить русские названия. Отключаемая для тестов автозагрузка. Удалить действующую старую архитектуру (Fish HWND, DesktopRat), отдельно реализовать stb loader при необходимости. Явные CMake источники, необходимые библиотеки и MSVC Windows SDK, x64/x86 CI. Проверки через публичное приложение/renderer.

## Результат

- `src/application.h/.cpp` — единый UI-thread владелец FishWorld, SpriteRenderer,
  OverlayHost, невидимого controller HWND и значка трея. Новая рыба не создаёт HWND,
  bitmap, texture или atlas. Вектор RenderSprite сохраняет ёмкость между кадрами.
- Все команды используют один Execute: пауза, выбранный полёт/угол, скрыть/показать,
  место, добавить, оставить одну, выход. Сохранены русские названия трея и три
  набора анимаций, запуск с одной NewYear. Метаданные размеров/кадров берутся
  из renderer; selectedFlying отделён от effectiveFlying после 120 секунд без ввода.
- Native drag использует тот же FishWorld: отказ выбора пустого места без capture,
  выбранный спрайт со смещением курсора, однократный commit, откат при Escape,
  hide/leave-one/topology. HWND монитора при этом не перемещается.
- TargetsChanging отсоединяет DComp до native resize/destroy; TargetsChanged
  обновляет monitors мира, подключает GPU targets и рисует актуальное состояние.
  Первый draw предшествует SetVisible(true). Shutdown отсоединяет GPU, уничтожает
  host/controller HWND, затем освобождает renderer/COM и world. Повторный запуск
  того же Application поддержан; ошибки initialization очищают частичные ресурсы.
- Один steady_clock loop, не более 64 сообщений или 2ms draining между проверками
  времени, ожидание MsgWaitForMultipleObjectsEx. Кадры не ставятся в catch-up очередь.
  Cadence: flight 16ms, animation-only 100ms, hidden 250ms, static paused 1000ms.
  World ограничивает один dt одной секундой. Неизменные кадры пропускают draw/Present;
  скрытый мир не рисуется, включая rollback активного drag при скрытии.
- Win32 callbacks ловят исключения и сохраняют failure; Run/публичный вызов сообщает
  его после выхода из callback. main выполняет контролируемое завершение и выводит
  понятную ошибку, C++ исключение не покидает WndProc.
- CLI `--no-autostart` исключает registry operations. `--no-tray` и `--warp` также
  доступны для диагностики. Обычный запуск сохраняет HKCU Run `SpiningFish`:
  существующее значение не перезаписывается; отсутствующее создаётся с quoted path.
- Старые controler/Fish/Frame/DesktopRat window и stb_image удалены. Активная цепочка
  использует WIC и только явные CMake sources, без GDI sprites или окон на рыбу.
- MSVC + Windows SDK, static CRT, `/W4 /permissive- /utf-8`, embedded RC assets,
  GUI и BUILD_CONSOLE. Минимум приложения Windows 10 1703 из-за PMv2 DPI.
  CTest включает model, renderer, host и Application. Необязательный
  `-DBUILD_BENCHMARK=ON` собирает отдельный performance_benchmark из задачи 04a.
- CI заменён на VS2022/windows-2022, x64/Win32 Release + CTest и standalone EXE
  artifacts; запускается на всех push (включая gpu-overlay), PR и вручную.
  При тегах v* сохранено прикрепление бинарников к Release.

## Публичный seam для задачи 04

`fish::Application` на одном UI-потоке:

- `Initialize(HINSTANCE, ApplicationOptions)`. В options: tray/autostart (обычно true),
  RendererOptions {useWarp, enableReadback}, optional monitor overrides.
  Автотестам явно передавать tray=false, autostart=false и создавать private desktop
  до Initialize. API сам не переключает desktop.
- `Execute(ApplicationCommand)` — те же команды, что в меню и native controller.
- `Tick(elapsedSeconds, idleSeconds)` — один update + условный draw; Run берёт idle
  из GetLastInputInfo, тест задаёт его явно. Finite non-negative seconds обязательны.
- `Run()` — настоящий message/pacing loop, прекращается Exit, WM_CLOSE controller,
  WM_QUIT либо ошибкой. Controller HWND опубликован в snapshot для native lifecycle.
- `ReconcileMonitors(optional<vector<OverlayMonitor>>)` — тот же путь, что native
  display/DPI messages; nullopt возвращает реальное перечисление экранов.
- `Snapshot()` — copied fish states, borrowed targets/controller HWND, initialized,
  visible, animationPaused, selectedFlying/effectiveFlying, placement/dragging/running,
  RendererDiagnostics. Не двигать/не уничтожать заимствованные HWND.
- `RebuildDevice()` — полный GPU rebuild + условная перерисовка текущего мира.
  `Readback(target)` требует enableReadback; это синхронная диагностика, не benchmark.
- `Shutdown()` noexcept/idempotent; освобождает все принадлежащие приложению окна
  и GPU/COM до уничтожения его зависимостей.

## TDD: RED → GREEN

Согласованный seam — публичное Application из spec. Последовательные вертикальные
срезы в tests/application_smoke.cpp, без доступа к private implementation:

1. Startup/lifecycle: RED compile `application.h: No such file or directory`.
   После минимального Initialize/Snapshot/Shutdown — GREEN.
2. Commands/real-time: RED compile missing Execute/Tick/ApplicationCommand.
   GREEN: pause сохраняет frame при движении; idle120 включает effective flight,
   ввод возвращает selected mode; add/remove не меняют HWND/atlas; hidden не Present;
   Show рисует только последнее состояние, Exit останавливает loop.
3. Native placement: RED runtime `Place must arm world selection and native input together`.
   GREEN: выбор/отказ capture, grab offset, однократный release, Escape rollback,
   восстановление WS_EX_TRANSPARENT и сохранение monitor HWND.
4. Topology/GPU lifecycle: RED compile missing ReconcileMonitors/RebuildDevice/Readback.
   GREEN: cancel до projection, reused HWND, физические 320x320 при DPI144/192,
   native WM_DPICHANGED, deviceGeneration+1 и идентичный readback, shutdown/restart,
   invalid-monitor initialization не оставляет частичных targets.
5. Настоящий loop: RED compile missing Run. GREEN: собственный controller, фактическое
   время анимации/Present за 240ms на private desktop, WM_CLOSE и освобождение controller.
6. Дополнительный последовательный regression slice: RED runtime
   `hiding a selected drag must cancel placement without drawing the rollback`.
   GREEN после установки hidden мира до отмены native drag; скрытие не делает Present.

## Проверки и воспроизведение

Windows 10 Pro 19045, VS2022 Enterprise, MSVC 19.42/14.42, SDK10.0.26100.0:

```powershell
cmake -S . -B work/build-x64 -G "Visual Studio 17 2022" -A x64 -DBUILD_BENCHMARK=ON
cmake --build work/build-x64 --config Release --parallel
ctest --test-dir work/build-x64 -C Release --output-on-failure
cmake -S . -B work/build-x86 -G "Visual Studio 17 2022" -A Win32
cmake --build work/build-x86 --config Release --parallel
ctest --test-dir work/build-x86 -C Release --output-on-failure
cmake -S . -B work/build-console -G "Visual Studio 17 2022" -A x64 -DBUILD_CONSOLE=ON -DBUILD_TESTING=OFF
cmake --build work/build-console --config Release --parallel
```

- x64 и x86: 4/4 CTest passed, включая пять Application scenarios и regression slice.
  Все сборки без предупреждений. GUI/console и optional benchmark собраны.
- `dumpbin /dependents work/build-x64/Release/spining-fish.exe`: только OS DLLs,
  без VCRUNTIME/MSVCP/UCRT runtime DLL dependencies; x64 EXE 482304 bytes.
- Application tests создают окна только в CreateDesktop/SetThreadDesktop worker,
  без SwitchDesktop/SendInput, tray и autostart выключены; окна/desktops освобождены.
- `git diff --check` чисто. Изменения renderer/world/host для интеграции не потребовались.
- Начальная база f70fc35. Перед передачей merge latest gpu-overlay: 34edb2b,
  включая готовую задачу 04a и её performance evidence. Push не выполнялся.

Ограничения evidence: Application smoke использует WARP/private desktop и проверяет
native lifecycle, состояние и GPU readback, а не физически видимые compositor pixels,
фактический screen FPS или настоящий device removal. Root отдельно сообщил успешную
active-desktop проверку merged host+renderer на hardware с отдельным процессом ввода.
Финальная проверка обычного Application, README и итоговые замеры остаются задачей 04.
