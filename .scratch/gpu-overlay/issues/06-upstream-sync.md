# Синхронизация с новым main85a4d15
Status: resolved (codex/gpu-upstream)
Blocked by: 03

Spec: ../spec.md

Во время работы origin/main продвинулся с8cc2218 на85a4d156d6662bc0517252dd8976f8bed88861d0 (add sings). Нужно включить этот коммит в историю интеграционной ветки, разрешить modify/delete старых controler/Fish в пользу согласованной новой архитектуры, сохранить обновления .gitignore и новый пользовательский прототип WitcherSigns.

Сохранить src/signs.h и src/sings.cpp, адаптировав удалённую зависимость Fish* к публичному FishWorld/FishState. Оставить заготовку неактивной: upstream update_cords пустой, алгоритм знаков/управление поворотом ещё не реализован. Не изобретать новый пользовательский сценарий или алгоритм. Исправить только совместимость объявления/определения конструктора и типов, и убедиться, что заготовка компилируется с новой моделью. Корректно инициализировать поля данных. Документировать статус прототипа в комментарии/README заметке, не удалять пользовательские исходники.

Старый32мс таймер и timer_moved/SendMessage cleanup заменены уже согласованным реальным dt и завершением захвата на отпускании/отмене. Не возвращать HWND на рыбу и старый цикл ради разрешения конфликтов. Согласованная скорость187.5px/s и placement-one-shot из спецификации сохраняются; rotation в upstream нигде не получает рабочего внешнего управления, новый алгоритм не нужен. Исторический базовый diff8cc остаётся доступен; основная ветка main не меняется.

Свежий implementer на своём worktree, tdd для новых поведенческих правок; пустую заготовку не покрывать тавтологическим unit-test. Проверить compiler/linked build и существующие поведенческие проверки после слияния. Root CMake меняется только добавлением сохранённого source в уместный target/compile check, если нужно. Не менять существующие tests/docs в чужом worktree. В конце merge latestgpu-overlay, Status resolved, evidence and commit; затем merger вносит результат в integration. Перед сообщением done подтвердить origin/main85a4d15 ancestor HEAD.

## Результат и проверка

- Merge c1bb8b9 включает точный upstream 85a4d156d6662bc0517252dd8976f8bed88861d0. Modify/delete конфликты src/controler.{h,cpp} и src/fish.{h,cpp} разрешены сохранением удаления: действуют Application/FishWorld/SpriteRenderer. Конфликт .gitignore разрешён объединением: новый /AI сохранён вместе с текущими правилами.
- src/signs.h и src/sings.cpp сохранены. Конструктор WitcherSigns определён как default, все поля fish_info инициализированы. Пустой update_cords принимает const fish::FishWorld&; публичный FishWorld::Fish() предоставляет значения FishState для будущей реализации. Комментарии явно отмечают незавершённость. Вызовов из цикла кадров и алгоритма знаков/поворота нет.
- Единственное изменение root CMake: src/sings.cpp добавлен в fish_world_model. Архитектурные скорость 187.5 px/s, реальный dt и однократное размещение не изменялись. README и application tests не редактировались этой задачей.
- Merge c9122a9 включает актуальный gpu-overlay с проверками 04 (включая benchmark_cli). После него MSVC 19.42 / Windows SDK 10.0.26100.0, x64 Release: configure с BUILD_TESTING=ON и BUILD_BENCHMARK=ON, полный build (включая sings.cpp и итоговые executable) успешны без предупреждений; все 5 CTests успешны за 0.81 с: fish_world_behaviour, renderer_native_smoke, overlay_host_native, application_native_smoke, benchmark_cli. Native smoke используют частный desktop; приложение не запускалось на активном desktop и автозагрузка не включалась.
- git merge-base --is-ancestor 85a4d156d6662bc0517252dd8976f8bed88861d0 HEAD: exit 0. Проверка x86 после итогового merge остаётся у интегратора. Новых поведенческих изменений не было, поэтому тест пустой заготовки не добавлялся.
