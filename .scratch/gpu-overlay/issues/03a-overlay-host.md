# Прозрачные окна мониторов и ввод
Status: in-progress
Owner: codex/gpu-host (OverlayHost)
Blocked by: none

Spec: ../spec.md

Независимая часть 03, выделенная для параллельной проверки Windows-ввода.
Реализовать src/overlay_host.h/.cpp: RAII владелец одного WS_POPUP HWND на каждый монитор, без зависимости от world и renderer. Экспортировать targets (HWND, physical RECT bounds, dpi) и callback событий screen-point (начало/ход/конец drag, отмена). Публичные методы create/reconcile monitor topology/show-hide/set placement/targets. Реальная обычная конфигурация мониторов и тестовый override target rects для автоматизированных проверок через этот же публичный интерфейс.

Нормальные окна: WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST. Проверить SetLayeredWindowAttributes(alpha255), совместимость будет окончательно проверена с DComp в задаче03. Окна не перемещаются на тик/рыбу. Топология/DPI меняют только окна мониторов. WM_PAINT валидирует область. Destroy без PostQuitMessage для каждого overlay. Нормальный режим пропускает ввод к другому процессу; HTTRANSPARENT alone не считается достаточным. Placement включает ввод, SetCapture для выбранного drag, отмена при capture loss/escape/сворачивании режима. ESC для NOACTIVATE: предложить рабочий ограниченный временем placement механизм (например временный hotkey), а не полагаться на WM_KEYDOWN неактивного окна. Callback BeginDrag должен позволять отказаться от capture, если рыба не выбрана. Не управлять автозагрузкой, GPU и моделью.

TDD через согласованный публичный интерфейс приложения/окон, native тест на частном Windows desktop без переключения экрана. Проверить количество окон, show-hide, placement styles и lifecycle, координаты с отрицательным origin, отказ создания. tests/overlay_host_tests.cpp. Не менять корневой CMake, controller, world или renderer. Точные ABI и инструкции интегратору в этот ticket. В конце merge gpu-overlay, Status: resolved, evidence, commit.
