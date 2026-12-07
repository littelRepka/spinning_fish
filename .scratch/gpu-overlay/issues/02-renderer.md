# Пакетный GPU renderer
Status: resolved
Owner: codex/gpu-renderer
Blocked by: none

Spec: ../spec.md

Реализовать src/sprite_renderer.h/.cpp и нужные собственные вспомогательные файлы: D3D11 с BGRA, Direct2D ID2D1DeviceContext3/ID2D1SpriteBatch, общий атлас встроенных PNG (stb_image отдельная единица реализации или WIC), premultiplied BGRA, прозрачный DXGI swapchain + DComp target на каждый входящий HWND. Все спрайты рисуются пакетами с сохранением порядка и зеркалированием. На кадр не создавать DC/кисти/текстуры/окна. Владение COM RAII, загрузка ресурсов с проверкой ошибок, rebuild targets и восстановление устройства. Исправить дубликаты ID кадров в resources.h/.rc. Основная сборка MSVC с установленным SDK.

Независимый интерфейс: RenderSprite содержит мировые x/y,width/height, unsigned animation (0 walk/1 idle/2 newyear), frame, mirror. Renderer принимает HINSTANCE и vector RenderTarget (HWND, bounds в физических координатах, dpi), не создаёт/владеет HWND. Контроллер владеет окнами. Возвращать метаданные анимаций и доступную диагностическую статистику. Поддержать WARP для тестов и прозрачный readback либо проверяемую публичную seam для render smoke; корректные Present и потеря устройства.

TDD на подтверждённом публичном renderer: meaningful native smoke/pixel check до implementation. Test host на отдельном Windows desktop, не переключать пользовательский экран, без autostart. Не менять корневой CMake, контроллер и fish_world. tests/renderer_smoke.cpp можно компилировать отдельно. Описать native styles, нужные controller, в issue. В конце Status: resolved, RED/GREEN команды/результаты; merge integration tip в свою ветку.

Результат
- `src/sprite_renderer.h/.cpp`: независимый pimpl renderer; D3D11 BGRA, WIC PBGRA,
  один CPU/GPU атлас 372x488 с gutters, ID2D1DeviceContext3/ID2D1SpriteBatch,
  flip-sequential premultiplied composition swapchain и DComp visual на каждый HWND.
- Исходные PNG 60x120 сохранены. `resources.h` задаёт уникальные последовательные
  ID 201..212 вместо повторного 999; существующий `resources.rc` теперь включает
  все 12 кадров второй анимации. Метаданные последовательностей: 6/12/6.
- Порядок входного списка сохраняется, отражение выполняется вокруг центра
  спрайта, спрайт на границе рисуется во всех пересекаемых targets. Batch и GPU
  ресурсы повторно используются; кадр не создаёт HWND/DC/кисти/текстуры.
- `render(sprites, false)` пропускает drawing и Present. `setTargets` пересоздаёт
  targets, `rebuildDevice` пересоздаёт всё GPU-состояние из сохранённого CPU atlas.
  EndDraw/Present проверяются; device removed/reset/hung и D2D recreate-target
  вызывают один полный rebuild/retry, повторная ошибка передаётся контроллеру.
- COM принадлежит RAII; readback включается только явно. Его staging texture
  создаётся один раз на target, кадр копируется перед Present, чтение выполняется
  через публичный `readback` и синхронизирует CPU/GPU.

Контракт интеграции
- `initialize(HINSTANCE, vector<RenderTarget>, RendererOptions)`; options:
  `useWarp=false`, `enableReadback=false`. `RenderTarget`: borrowed HWND `window`,
  RECT `bounds`, float `dpi`. `RenderSprite`: float x/y/width/height,
  unsigned animation/frame, bool mirror. Animation 0=walk, 1=idle, 2=newyear;
  frame должен быть меньше опубликованного frameCount. Ошибки бросают exception.
- Все операции, включая destruction, выполняются на одном потоке. Инициализация
  балансирует собственный CoInitializeEx; существующая STA также поддерживается.
- bounds и размеры спрайтов — физические desktop pixels, включая отрицательные
  координаты. D2D использует pixel unit mode и DPI96, dpi target не меняет размер.
  Контроллер должен привести HWND position/client size в соответствие с bounds;
  renderer не создаёт, не перемещает, не меняет стили и не уничтожает HWND.
- Перед DestroyWindow сначала исключить HWND через setTargets. Пустой список
  освобождает все targets; atlas/device остаются общими. Invalid input сохраняет
  targets; graphics failure оставляет targets отсоединёнными и требует сообщения
  и завершения/явного восстановления со стороны контроллера.
- Нативный host smoke: WS_POPUP; extended LAYERED | TRANSPARENT |
  NOREDIRECTIONBITMAP | NOACTIVATE | TOOLWINDOW, ShowWindow(SW_SHOWNOACTIVATE),
  без SetLayeredWindowAttributes/colorkey/GDI. Для обычного overlay контроллер
  также задаёт TOPMOST. DComp принимает эту комбинацию на отдельном desktop.
  Видимость композиции и фактический пропуск ввода к другому процессу в этой
  комбинации НЕ доказаны readback и остаются gate интеграции 03/03a/04. Renderer
  не требует HTTRANSPARENT и не навязывает способ native input transparency.
- Основной frame path: Present(0,0), без собственного таймера/ожидания vblank.
  Контроллер задаёт cadence и hidden state; readback не включать в performance run.
- Сборка требует MSVC/SDK с d2d1_3.h и Windows 10 1511+ для SpriteBatch.
  Для renderer добавить d3d11, dxgi, d2d1, dcomp, ole32, windowscodecs, user32.
  Корневой CMake и контроллер в этой задаче не менялись.

RED/GREEN evidence (Windows 10 Pro 19045, MSVC 14.42, SDK 10.0.26100.0, x64/O2)
1. До implementation `tests/renderer_smoke.cpp` и stub renderer собраны командами
   ниже; запуск на private desktop завершился exit 1, `FAIL: renderer not implemented`.
   Seam: initialize/render/readback; буквальные PNG samples, прозрачный фон,
   отрицательный origin и физический размер при DPI144.
2. Реализация загрузки/atlas/SpriteBatch/DComp: тот же native test exit 0.
3. До отражения добавлен следующий slice: native test exit 1,
   `mirror must reflect around sprite center channel 0: got 249, expected 36`.
   После добавления batch transforms: exit 0; дополнительно проверен сброс
   отражения и порядок перекрытия walk/idle.
4. Итоговый native smoke exit 0 и с WARP, и с `--hardware`. Проверяет все 24 кадра,
   отдельный пиксель newyear hat, alpha99 edge, monitor-spanning clipping,
   hidden без drawing/Present, очистку после удаления, resize/removal targets,
   публичный полный device rebuild, 2048 спрайтов в одном batch и уменьшение
   batch без старых спрайтов. HWND остаются собственностью host. Worker создаёт
   окна только после SetThreadDesktop на CreateDesktop, не SwitchDesktop;
   все HWND/desktops освобождаются, registry/autostart не затрагивается.
5. Проверяется реальный D3D11/D2D/DComp setup и успешный Present, но readback
   сделан до Present: это НЕ доказательство видимых compositor pixels, desktop
   alpha blending/input routing, refresh/FPS или multi-GPU работы. Принудительный
   естественный device removal не воспроизводился; проверен тот же полный
   rebuild, который вызывается обработчиком соответствующих HRESULT.

Воспроизводимые команды из корня checkout, в x64 MSVC developer command prompt:
```bat
mkdir work\renderer
rc /nologo /I . /I src /fo work\renderer\resources.res src\resources.rc
cl /nologo /EHsc /std:c++17 /W4 /O2 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000001 /I src tests\renderer_smoke.cpp src\sprite_renderer.cpp work\renderer\resources.res /Fo:work\renderer\ /Fe:work\renderer\renderer_smoke.exe /link d3d11.lib dxgi.lib d2d1.lib dcomp.lib ole32.lib user32.lib windowscodecs.lib
work\renderer\renderer_smoke.exe
work\renderer\renderer_smoke.exe --hardware
```
MSVC environment: `C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat -vcvars_ver=14.42`.
Оба последних запуска: `PASS: renderer pixels, animations, reflection, order, hidden, topology and device rebuild on private desktop (...)`.
`git diff --check` — чисто. Перед завершением merged integration tip gpu-overlay.

