# FishWorld и время
Status: resolved
Blocked by: none

Spec: ../spec.md

Чистая C++17 модель без Win32: состояния в vector, стабильные ID, три вида анимаций, update(dt), отражение от границ доступных мониторов (включая отрицательные координаты и gaps), смена мониторов, команды паузы/полёта/неактивности/оставить одну, выбор и перетаскивание базовой позиции. Скорость не зависит от числа вызовов. Пауза анимации не останавливает движение. Ограниченная работа при большом dt, без бесконечной догонки. Сохранить ping-pong/зеркалирование соответствующих анимаций.

Результат
- Реализован независимый от Win32/GDI/GPU модуль src/fish_world.h/.cpp, данные хранятся в vector<FishState> в порядке рисования.
- Начальная рыба NewYear; доступны Walk, Idle и NewYear. По умолчанию 60x120, 6/12/6 кадров (Walk/Idle/NewYear), 10 FPS, Walk/NewYear ping-pong с зеркалированием после четырёх разворотов, Idle — цикл. Определения кадров/размеров/частоты задаются конструктору.
- Движение использует px/s и фактический dt. Вычисляется доступная область прямоугольника спрайта внутри объединения мониторов: общие границы проходимы, gaps отражают движение, смещённые соседние экраны допускают диагональный переход в течение кадра.
- Неактивность >=120 секунд разрешает полёт; ввод возвращает выбранный пользователем режим. Пауза останавливает только анимацию. Скрытый мир может обновляться, видимость предоставляет контроллеру флаг для пропуска отрисовки.
- Выбирается последняя нарисованная рыба; перетаскивание сохраняет смещение курсора и меняет только её позицию/базу. Завершение фиксирует базу, отмена восстанавливает исходное состояние. Скрытие, смена экранов и LeaveOne отменяют размещение.
- Корневой CMake, контроллер, рендерер и ресурсы не изменены. tests/CMakeLists.txt собирается автономно и экспортирует fish_world_model / world_tests.

Публичный интерфейс для интегратора
- namespace fish. FishWorld(monitors = {}, animations = DefaultAnimations()). WorldRect{left, top, right, bottom} и Point{x, y} — физические координаты рабочего стола; правый/нижний край мониторного прямоугольника исключены.
- Fish() -> const vector<FishState>&: id, position, velocity, base, animation, animationTime, frame, facingLeft. animationTime — фаза полного повторения кадров/зеркалирования в секундах. Идентификаторы стабильны; ссылки на элементы могут потерять силу при add/remove.
- AddFish(FishSpawn{animation, optional position, optional base, velocity}) -> FishId; LeaveOne() сохраняет первую рыбу и не переиспользует ID. Случайные тип/базу/скорость выбирает контроллер и передаёт как обычные значения.
- SetMonitors(vector<WorldRect>), SetFlying(bool), SetInactivity(idleSeconds), SetAnimationPaused(bool), SetHidden(bool), Update(seconds). Flying() возвращает эффективный полёт (выбранный режим ИЛИ неактивность), AnimationPaused()/Hidden() возвращают свои флаги. Для текста команды меню контроллер хранит выбранный пользователем режим.
- HitTest(Point) -> optional<FishId>; BeginPlacement(), BeginDrag(Point) -> bool, DragTo(Point), EndPlacement(commit = true), PlacementMode(), SelectedFish(). После EndPlacement режим уже выключен. Для отмены использовать EndPlacement(false).
- AnimationDefinitions = array<AnimationDefinition,3> в порядке Walk/Idle/NewYear. Поля определения: frameCount, fps, pingPong, width, height. Пустая анимация, неверный размер/частота и нечисловые параметры добавляемой рыбы вызывают invalid_argument.

TDD / RED → GREEN
Подтверждённый seam: публичный FishWorld. Каждый следующий срез добавлялся после предыдущего GREEN; тесты не обращаются к внутренним деталям.

Одна команда компиляции после каждого среза:
`g++ -std=c++17 -Wall -Wextra -Wpedantic -Isrc tests/world_tests.cpp src/fish_world.cpp -o work/world_tests.exe`
Затем: `./work/world_tests.exe`.

Наблюдавшиеся RED:
- Первый тест времени: компиляция не находила fish_world.h/.cpp; после добавления модели — 1 passed.
- Отражение отрицательных границ: `right edge reflects overshoot`.
- Объединение экранов: `adjacent screens share a movement area`.
- Анимация, команды и размещение: новые публичные методы/поля отсутствовали; после реализации каждого среза предыдущие проверки оставались GREEN.
- Диагональный переход между смещёнными экранами: `diagonal flight reaches the shared area before the seam`.
- Размер спрайта равен ширине монитора: `constrained horizontal travel does not block vertical motion`.
- Невалидная скорость: `non-finite velocity is rejected at the public seam`.
- Очень высокая конечная частота: `whole large-rate mirror periods preserve direction`; фаза теперь ограничена периодом, без переполнения общего счётчика.

- После слияния renderer fix с 12 Idle-кадрами: default idle includes frame ten; DefaultAnimations синхронизирован с 6/12/6 кадрами.

Итоговый GREEN
- `g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -Isrc tests/world_tests.cpp src/fish_world.cpp -o work/world_tests.exe` и запуск: `world_tests: 13 passed`.
- `cmake -S tests -B work/world-msvc -G "Visual Studio 17 2022" -A x64`.
- `cmake --build work/world-msvc --config Release`: MSVC 19.42, Windows SDK 10.0.26100.0, без предупреждений.
- `ctest --test-dir work/world-msvc -C Release --output-on-failure`: 1/1 тест, внутри 13 поведенческих сценариев.
- `git diff --check`: чисто.

Ограничения / договорённости
- Один Update принимает не более одной секунды; лишний dt отбрасывается. На одну рыбу допускается не более 32 столкновений за вызов, оставшийся путь при патологической скорости отбрасывается. Работа не растёт неограниченно с длиной задержки.
- При отсутствии мониторов движение заморожено. Если спрайт не помещается ни в один доступный участок, его левый верхний угол остаётся на мониторе; полное размещение физически невозможно. Некорректные мониторные прямоугольники игнорируются.
- HitTest использует прямоугольник спрайта. Эти тесты не доказывают пиксельный результат, DPI, Windows input pass-through или работу GPU: это задачи интеграции.
- Необязательная попытка UBSan в установленном MinGW не связалась: отсутствует libubsan; обычные проверки g++ и MSVC завершились успешно.
- Начальная база после merge gpu-overlay: 47d1fe6. Перед передачей выполнено повторное слияние актуальной gpu-overlay; push не выполнялся.
