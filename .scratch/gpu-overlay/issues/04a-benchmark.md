# Нагрузочный замер общего мира и GPU-отрисовки
Status: ready-for-agent
Blocked by: 01, 02, 03a

Spec: ../spec.md

Независимая часть 04, готовая после слияния компонентов, параллельно интеграции контроллера. Добавить tests/performance_benchmark.cpp (консольная утилита, не unit-test жёстких временных порогов) и docs/performance.md с методикой и реальными результатами. Не менять root CMake/CI/controller/README — сейчас это владение03, интеграция build target будет в04.

Использовать настоящие FishWorld, SpriteRenderer, OverlayHost через их публичные интерфейсы на частном Windows desktop без SwitchDesktop/autostart/видимых окон на пользовательском экране. Один заранее созданный overlay-target 1920x1080 и один renderer, число HWND не растёт при переходе100/300/1000/5000 рыб; deterministic seed, реальные встроенные кадры, движение dt=1/60. Измерять median/p95 Update CPU, подготовку render list, CPU render submission включая Present, суммарный CPU interval. Прогрев исключён. Обычный render без enableReadback и без диагностического GPU→CPU копирования на кадр. Не называть полученные CPU интервалы GPU time или экранным FPS. Hardware по умолчанию, --warp только явный и помеченный режим, отсутствие hardware — понятная ошибка. Вывод CSV или JSON с количеством рыб, разрешением, числом окон, адаптером/режимом, renderer diagnostics (atlasUploads/deviceGeneration) и условиями. CLI выбирать samples/warmup для воспроизводимости. Не тестировать стену времени как pass/fail; проверять корректное количество окон/кадров/ресурсов. Запуск hardware и отдельный WARP correctness sample если применимо. Строго ограничить время отдельного вызова/тулоожидания и сообщать прогресс. Для private desktop закрыть HWND и восстановить thread desktop перед CloseDesktop.

TDD через ранее согласованные публичные seams: сначала минимальный проверяемый benchmark harness, который падает на неверных аргументах/нарушении постоянного числа окон, затем реализация. Не сочинять измерения. В docs указать Release/O2, CPU/Windows/разрешение, реальные sample counts и пределы. В конце Status resolved, reproducible commands/results, commit, merge latest gpu-overlay. Никаких внешних публикаций.
