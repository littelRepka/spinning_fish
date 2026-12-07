# Прозрачные окна мониторов и ввод
Status: resolved
Owner: codex/gpu-host (OverlayHost)
Blocked by: none

Spec: ../spec.md

Независимая часть 03, выделенная для параллельной проверки Windows-ввода.
Реализовать src/overlay_host.h/.cpp: RAII владелец одного WS_POPUP HWND на каждый монитор, без зависимости от world и renderer. Экспортировать targets (HWND, physical RECT bounds, dpi) и callback событий screen-point (начало/ход/конец drag, отмена). Публичные методы create/reconcile monitor topology/show-hide/set placement/targets. Реальная обычная конфигурация мониторов и тестовый override target rects для автоматизированных проверок через этот же публичный интерфейс.

Нормальные окна: WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST. Проверить SetLayeredWindowAttributes(alpha255), совместимость будет окончательно проверена с DComp в задаче03. Окна не перемещаются на тик/рыбу. Топология/DPI меняют только окна мониторов. WM_PAINT валидирует область. Destroy без PostQuitMessage для каждого overlay. Нормальный режим пропускает ввод к другому процессу; HTTRANSPARENT alone не считается достаточным. Placement включает ввод, SetCapture для выбранного drag, отмена при capture loss/escape/сворачивании режима. ESC для NOACTIVATE: предложить рабочий ограниченный временем placement механизм (например временный hotkey), а не полагаться на WM_KEYDOWN неактивного окна. Callback BeginDrag должен позволять отказаться от capture, если рыба не выбрана. Не управлять автозагрузкой, GPU и моделью.

TDD через согласованный публичный интерфейс приложения/окон, native тест на частном Windows desktop без переключения экрана. Проверить количество окон, show-hide, placement styles и lifecycle, координаты с отрицательным origin, отказ создания. tests/overlay_host_tests.cpp. Не менять корневой CMake, controller, world или renderer. Точные ABI и инструкции интегратору в этот ticket. В конце merge gpu-overlay, Status: resolved, evidence, commit.

## Реализация и интерфейс

- `OverlayHost` — RAII владелец HWND; без world/renderer/GDI-ресурсов/автозагрузки. Только один UI-поток; вызывающий код устанавливает per-monitor DPI awareness до Create. Начальное состояние скрыто, чтобы сначала подключить renderer.
- `OverlayMonitor { RECT bounds; UINT dpi=96; }`, `OverlayTarget { HWND hwnd; RECT bounds; UINT dpi; }`. RECT и POINT — физические координаты рабочего стола, отрицательные origin сохраняются. HWND заимствован: вызывающий код не перемещает и не уничтожает его.
- `bool Create(HINSTANCE, EventHandler={}, optional<vector<OverlayMonitor>>=nullopt)`. `nullopt` перечисляет реальные мониторы; override использует те же native окна и сохраняется при native display/DPI messages. Ошибка возвращает false, `LastError()` даёт Win32 error, частичные окна освобождаются. Повторный Create не дублирует окна.
- `bool ReconcileMonitors(optional<vector<OverlayMonitor>>=nullopt)`; nullopt снова включает реальные мониторы. Прежние HWND сохраняются для неизменных мониторов; движение/resize выполняются только здесь при изменении topology. WM_DISPLAYCHANGE/WM_DPICHANGED используют тот же путь. DPI suggested RECT обычного окна не заменяет физический RECT монитора.
- `void SetVisible(bool)`, `bool SetPlacementMode(bool)`, `Targets()`, `Visible()`, `PlacementMode()`, `Dragging()`, `LastError()`, `void Destroy() noexcept`. Скрытие отменяет размещение, сохраняет HWND. Destroy/деструктор освобождает окна без PostQuitMessage.
- `EventHandler = function<bool(const OverlayEvent&)>`, event содержит `type` и `POINT screenPoint`. Возврат имеет смысл только для BeginDrag: false оставляет placement включённым без capture; true разрешает capture. Drag/EndDrag сообщают screen-point; EndDrag одноразово завершает placement. CancelDrag приходит при Escape, потере capture, WM_CANCELMODE, скрытии, явном off, topology/DPI change и Destroy. Он приходит и если placement был включён, но рыба ещё не выбрана. До EndDrag/CancelDrag уже восстановлены pass-through, capture и Escape registration.
- В placement на время режима регистрируется `RegisterHotKey(Escape, MOD_NOREPEAT)` на overlay HWND; поэтому Escape работает при NOACTIVATE. Если Escape уже занят, SetPlacementMode возвращает false и сохраняет normal pass-through. Горячая клавиша освобождается на каждом выходе из placement. WM_KEYDOWN — лишь дополнительный путь, а не основной механизм.
- Normal styles: `WS_POPUP`, `WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST`; `SetLayeredWindowAttributes(hwnd,0,255,LWA_ALPHA)`. Placement убирает только WS_EX_TRANSPARENT. WM_MOUSEACTIVATE возвращает MA_NOACTIVATE; WM_PAINT валидирует область. HTTRANSPARENT не используется как замена cross-process pass-through.

## Интегратору: порядок GPU / HWND

Callback синхронный; разрешено менять модель и renderer, но нельзя повторно вызывать OverlayHost из callback. Зависимости callback должны жить до явного Destroy; обычный деструктор после Destroy безопасен.

1. После Create вызвать renderer.setTargets(convert(host.Targets())), затем SetVisible(true).
2. На `TargetsChanging` ещё доступны старые targets и старые живые HWND: вызвать renderer.setTargets({}) и освободить GPU/DComp/backbuffer targets ДО любых resize/destroy.
3. На `TargetsChanged` опубликованы новые targets (при неудачном native resize — восстановленные старые): заново подключить renderer. Новые HWND показываются после этого callback. При неизменной конфигурации событий нет. Initial Create не вызывает topology callback.
4. Topology change сначала отменяет placement (CancelDrag), затем TargetsChanging → native mutation → TargetsChanged. Destroy также посылает TargetsChanging → destroy → TargetsChanged с пустым targets. Вызывать Destroy, пока renderer и model ещё живы.
5. BeginDrag выбирает верхнюю рыбу через world и сохраняет смещение указателя; Drag/EndDrag меняют только данные выбранной рыбы, без перемещения HWND. CancelDrag откатывает/завершает выбор по правилам world.

## Проверки и evidence

TDD tracer: начальный native тест на публичном seam с двумя override-мониторами сначала упал `one native target is required per monitor`; после минимальной реализации стал green. Следующие вертикальные срезы зафиксировали red → green для show/hide, invalid creation, placement, rejection of selection, accepted capture/drag и topology reconciliation.

MSVC 19.42 / Windows SDK, C++17: `cl /nologo /std:c++17 /EHsc /W4 /WX /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /I src tests/overlay_host_tests.cpp src/overlay_host.cpp /Fe:overlay_host_tests.exe user32.lib /link /INCREMENTAL:NO`; бинарник/obj сохранены вне репозитория в work/host-build. Все 11 native сценариев прошли 2026-12-07:

- один HWND на монитор, точные отрицательные physical bounds и DPI;
- show/hide без новых HWND, явное освобождение и отсутствие WM_QUIT;
- отказ zero-width monitor без частичных targets, повтор Create без дубликатов, RAII освобождение;
- нормальные layered/transparency/noactivate styles и alpha255; placement без активации;
- BeginDrag=false без capture; BeginDrag=true с capture; screen-point за границами исходного монитора; stationary monitor HWND; EndDrag восстанавливает pass-through;
- topology add/remove/resize/DPI сохраняет подходящие HWND; invalid reconcile сохраняет прежнюю конфигурацию;
- capture loss, Escape fallback, WM_CANCELMODE, hide и explicit off отменяют ровно один раз; Escape hotkey contention безопасен, registration освобождается;
- WM_DPICHANGED подтверждает CancelDrag → TargetsChanging(old) → TargetsChanged(new DPI), сохраняет monitor RECT; unchanged WM_DISPLAYCHANGE не пересоздаёт targets;
- реальное перечисление мониторов через публичный Create;
- независимый дочерний процесс на том же частном desktop: WindowFromPoint в normal mode выбирает его HWND, в placement — overlay HWND, после off — снова HWND другого процесса.

Все окна (включая underlay другого процесса) созданы на отдельном Windows desktop; тест не вызывает SwitchDesktop, SendInput, не создаёт видимых окон на пользовательском desktop и не меняет реестр. Дочерний процесс и HWND завершены, desktop закрыт.

Ограничение evidence: native cross-process hit-testing и layered alpha255 проверены без GPU. Реальный показ DComp, прозрачные края PNG, клики/колесо/drag другого приложения и физический Escape при NOACTIVATE остаются частью интеграционной проверки задачи 03; не заявлены по offscreen/native тестам. Root CMake/controller/world/renderer не изменены.