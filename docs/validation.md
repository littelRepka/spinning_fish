# Проверка GPU overlay

Проверено 7 декабря 2026 на Windows 10 Pro 10.0.19045,
AMD Ryzen 5 3600, Radeon RX 6700 XT (driver 32.0.21045.29003),
MSVC 19.42 / v143 14.42 и Windows SDK 10.0.26100.0.

## Автоматические проверки

Сборка из корня checkout:

```powershell
cmake -S . -B work/build-x64 -G "Visual Studio 17 2022" -A x64 -DBUILD_BENCHMARK=ON
cmake --build work/build-x64 --config Release --parallel
ctest --test-dir work/build-x64 -C Release --output-on-failure
cmake -S . -B work/build-x86 -G "Visual Studio 17 2022" -A Win32 -DBUILD_BENCHMARK=ON
cmake --build work/build-x86 --config Release --parallel
ctest --test-dir work/build-x86 -C Release --output-on-failure
```

Обе Release-сборки завершились без предупреждений, **5/5 CTest passed**
на x64 и x86. `dumpbin /dependents` у обоих GUI EXE показывает только
системные DLL: d3d11, d2d1, dcomp, ole32, USER32, SHELL32, ADVAPI32 и
KERNEL32. Импортов VCRUNTIME/MSVCP/UCRT DLL нет. Размеры EXE:
x64 — 482304 bytes, x86 — 421888 bytes. Кадры и значок встроены в `.rsrc`.

CTest проверяет публичные границы модели, renderer, host и Application.
Native-сценарии создают частный Windows desktop до создания HWND;
`SwitchDesktop` и `SendInput` не вызываются. Application запускается с
`tray=false`, `autostart=false`, WARP и управляемой конфигурацией мониторов.
Его тесты закрывают окна, восстанавливают desktop потока и закрывают HDESK.
Renderer readback включается только в проверках пикселей и восстановления.

| Проверка | Подтверждённое поведение |
| --- | --- |
| `fish_world_behaviour` | Время движения/анимации, режимы, границы и размещение через FishWorld |
| `renderer_native_smoke` | Все 24 embedded PNG, premultiplied alpha, отражение и порядок спрайтов, стык экранов, resize, скрытие, GPU rebuild, пакет из 2048 спрайтов |
| `overlay_host_native` | Стили и постоянные HWND мониторов, native capture/отмена размещения, отрицательные координаты и DPI/topology |
| `application_native_smoke` | Startup/shutdown/restart/failed init, все команды через Execute, native close/drag/Escape/DPI/display callbacks, idle120, отсутствие draw/Present у скрытой или неизменной сцены, monitor removal и GPU recovery |
| `benchmark_cli` | `--help` exit0; нулевой samples, нечисловой warmup, переполнение seed, отсутствующее значение и неизвестный флаг exit2 до native setup |

В Application скрытый мир расширяется с 1 до **1001 рыбы**: draw/Present
не меняются, сохраняются HWND, число всех окон процесса на desktop,
USER/GDI objects, загрузки атласа и device generation. Показ отправляет
ровно 1001 спрайт одним актуальным кадром, без проигрывания скрытых кадров.
Удаление до одной рыбы сохраняет исходную. Это проверка постоянных native
ресурсов и общего атласа; память массива рыб и размер batch растут с их числом.

Управляемая topology включает два монитора с отрицательным origin и разным DPI,
изменение размеров, WM_DPICHANGED, неизменный WM_DISPLAYCHANGE и отключение
монитора. Отключение отменяет drag до проекции баз, отсоединяет DComp перед
уничтожением target и оставляет рыбу целиком на доступном экране. Полный GPU
rebuild повышает generation и сохраняет readback текущей сцены. Скрытый rebuild
и удаление монитора не рисуют; последующий показ рисует один кадр.

Состояния проверяются через `Application::Snapshot`, `Readback` и публичные
команды; native HWND/USER/GDI считаются средствами Windows. Тесты не читают
частную реализацию. Native меню трея и реальная маршрутизация ввода требуют
отдельного видимого запуска.

## Видимая проверка компонентов

На активном desktop отдельно проверена объединённая производственная пара
`OverlayHost` + `SpriteRenderer` с hardware renderer и alpha255.
Прозрачный участок сохранил цвет окна под ним RGB(25,60,90), непрозрачный
пиксель рыбы дал ожидаемый RGB(86,62,40). Скриншот показывал рыбу поверх
синего фона. Клик, колесо и drag прошли к окну **другого процесса**:
Clicks=2, Wheels=1, Drags=3. Все собственные окна и процессы проверки закрыты;
автозагрузка не изменялась.

Это компонентная проверка композиции и ввода на данной Windows/AMD
конфигурации. Она не является проверкой финального обычного Application
или меню трея. Локальный исходный протокол находится в chat workspace
`work/visual-probe/result.txt` (в репозиторий не входит).

## Производительность и пределы

Независимый [benchmark компонентов](performance.md) измерил 300 warmup +
2400 samples для 100/300/1000/5000 рыб на одном private target 1920×1080.
При 5000 рыб aggregate CPU interval median/p95 составил 0.612700/0.672700 ms;
overlay HWND=1, process desktop HWND=2 (включая служебный IME), atlasUploads=1.
Эти интервалы включают submission/Present, не измеряют завершение GPU и не
подтверждают экранные 60 FPS. CTest не запускает этот замер и не сравнивает
wall-clock время с порогами.

Минимальная ОС по используемым API — Windows 10 1703 (PMv2 DPI).
Прогон на Windows 11, старой версии Windows 10, нескольких физических
мониторах, нескольких GPU и настоящий device removal не выполнялся.
Проверен публичный полный GPU rebuild; естественная ветка device removal
не была искусственно вызвана. Длительный soak, GPU completion timing и
фактическая частота кадров видимого приложения не измерялись.
