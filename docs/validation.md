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
x64 — 483328 bytes, x86 — 423424 bytes. Кадры и значок встроены в `.rsrc`.

CTest проверяет публичные границы модели, renderer, host и Application.
Native-сценарии создают частный Windows desktop до создания HWND;
`SwitchDesktop` и `SendInput` не вызываются. Application запускается с
`tray=false`, `autostart=false`, WARP и управляемой конфигурацией мониторов.
Общий test-support runner создаёт desktop/поток, восстанавливает desktop
потока и проверяет закрытие HDESK у renderer, host, Application и benchmark.
Каждый сценарий отдельно владеет своими окнами и освобождает их.
Renderer readback включается только в проверках пикселей и восстановления.

| Проверка | Подтверждённое поведение |
| --- | --- |
| `fish_world_behaviour` | Время движения/анимации, режимы, границы и размещение через FishWorld |
| `renderer_native_smoke` | Все 24 embedded PNG, premultiplied alpha, отражение и порядок спрайтов, стык экранов, resize, скрытие, GPU rebuild, пакет из 2048 спрайтов |
| `overlay_host_native` | Стили и постоянные HWND мониторов, native capture/отмена размещения, отрицательные координаты и DPI/topology |
| `application_native_smoke` | Startup/shutdown/restart/failed init, все команды через Execute, native close/drag/Escape/DPI/display callbacks, idle120, отсутствие draw/Present у скрытой или неизменной сцены, monitor removal, GPU recovery, продвижение анимации внутри настоящего native menu loop |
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
`setTargets` также распознаёт device-loss HRESULT, пересоздаёт устройство и
один раз повторяет новую topology. Тестируется реальный полный rebuild после
смены target, но естественный сбой внутри `createTargets` не инжектировался;
автоматического покрытия именно этого catch-path нет.

Состояния проверяются через `Application::Snapshot`, `Readback` и публичные
команды; native HWND/USER/GDI считаются средствами Windows. Тесты не читают
частную реализацию. `ShowTrayMenu(POINT)` открывает тот же русский Win32 menu,
что и callback значка трея, с заданной физической точкой экрана. На private
desktop `EndMenu` по отдельному таймеру закрывает его через 350 ms; до возврата
проверяются продвижение animationTime и новые Present. До исправления этот
тест падал: внешний `Run` не исполнялся внутри `TrackPopupMenu`. Временный
контроллерный таймер теперь использует общий с `Run` монотонный отсчёт времени,
поэтому после закрытия меню прошедшее время не учитывается повторно. Таймер
удаляется и при ошибке; исключения не выходят из Win32 callback.
Клик по настоящему значку трея требует отдельного видимого запуска.

## Видимая проверка компонентов

На активном desktop отдельно проверена объединённая производственная пара
`OverlayHost` + `SpriteRenderer` с hardware renderer и alpha255.
Прозрачный участок сохранил цвет окна под ним RGB(25,60,90), непрозрачный
пиксель рыбы дал ожидаемый RGB(86,62,40). Скриншот показывал рыбу поверх
синего фона. Клик, колесо и drag прошли к окну **другого процесса**:
Clicks=2, Wheels=1, Drags=3. Все собственные окна и процессы проверки закрыты;
автозагрузка не изменялась.

Это компонентная проверка композиции и ввода на данной Windows/AMD
конфигурации. Локальный исходный протокол находится в chat workspace
`work/visual-probe/result.txt` (в репозиторий не входит).

Отдельно запущен собранный GUI `spining-fish.exe --no-autostart` с аппаратной
графикой поверх собственного синего окна. На скриншотах видна новогодняя рыба
в разных позах, без непрозрачного полноэкранного фона. Инициализация значка
трея завершилась без сообщения об ошибке. Существующее значение Run/SpiningFish
совпало до и после запуска; автозагрузка не изменялась. Все собственные процессы
проверки закрыты. Клик по меню настоящего значка не выполнен: инструмент не
предоставил этот HWND. Попытка клика после автоматического закрытия синего
receiver не подтверждает доставку ввода. Протокол обычного GUI:
`work/visual-probe/application-result.txt` в chat workspace. Проверка проведена
до исправлений обзора; финальные menu/timer исправления проверены native-тестами.

## Производительность и пределы

Независимый [benchmark компонентов](performance.md) измерил 300 warmup +
2400 samples для 100/300/1000/5000 рыб на одном private target 1920×1080.
При 5000 рыб aggregate CPU interval median/p95 составил 0.612700/0.672700 ms;
overlay HWND=1, process desktop HWND=2 (включая служебный IME), atlasUploads=1.
Эти интервалы включают submission/Present, не измеряют завершение GPU и не
подтверждают экранные 60 FPS. CTest не запускает этот замер и не сравнивает
wall-clock время с порогами.

Внешний native probe измерил cadence `Application::Run` при одном WARP-спрайте
на private target 400×300, выбранном полёте и `WM_CLOSE` через 2500 ms.
Исходный timeout `MsgWaitForMultipleObjectsEx` дал **35.880 submissions/s**
(27.871 ms в среднем); только диагностический `timeBeginPeriod(1)` повысил
результат до 59.586/s, что указало на округление timeout Windows.
Производственный цикл теперь владеет одноразовым high-resolution waitable
timer и ждёт его либо сообщения. Он не меняет системный timer period.
Повтор с исправлением **без** `timeBeginPeriod` дал 149 отправок за 2.5158 s:
**59.225 submissions/s**, 16.885 ms в среднем. Это диагностический замер
отправок, без GPU readback; он не измеряет экранные FPS и не задаёт порога CI.
На Windows 10 1703, не поддерживающей high-resolution flag, используется
обычный одноразовый waitable timer с возможным округлением срока ОС. Этот
fallback не проверялся на старой Windows. Оба пути обрабатывают один актуальный
кадр, без очереди догоняющих обновлений.

Минимальная ОС по используемым API — Windows 10 1703 (PMv2 DPI).
Прогон на Windows 11, старой версии Windows 10, нескольких физических
мониторах, нескольких GPU и настоящий device removal не выполнялся.
Проверен публичный полный GPU rebuild; естественная ветка device removal
не была искусственно вызвана. Длительный soak, GPU completion timing и
фактическая частота кадров видимого приложения не измерялись.
