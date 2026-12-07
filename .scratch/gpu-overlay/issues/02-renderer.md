# Пакетный GPU renderer
Status: ready-for-agent
Blocked by: none

Spec: ../spec.md

Реализовать src/sprite_renderer.h/.cpp и нужные собственные вспомогательные файлы: D3D11 с BGRA, Direct2D ID2D1DeviceContext3/ID2D1SpriteBatch, общий атлас встроенных PNG (stb_image отдельная единица реализации или WIC), premultiplied BGRA, прозрачный DXGI swapchain + DComp target на каждый входящий HWND. Все спрайты рисуются пакетами с сохранением порядка и зеркалированием. На кадр не создавать DC/кисти/текстуры/окна. Владение COM RAII, загрузка ресурсов с проверкой ошибок, rebuild targets и восстановление устройства. Исправить дубликаты ID кадров в resources.h/.rc. Основная сборка MSVC с установленным SDK.

Независимый интерфейс: RenderSprite содержит мировые x/y,width/height, unsigned animation (0 walk/1 idle/2 newyear), frame, mirror. Renderer принимает HINSTANCE и vector RenderTarget (HWND, bounds в физических координатах, dpi), не создаёт/владеет HWND. Контроллер владеет окнами. Возвращать метаданные анимаций и доступную диагностическую статистику. Поддержать WARP для тестов и прозрачный readback либо проверяемую публичную seam для render smoke; корректные Present и потеря устройства.

TDD на подтверждённом публичном renderer: meaningful native smoke/pixel check до implementation. Test host на отдельном Windows desktop, не переключать пользовательский экран, без autostart. Не менять корневой CMake, контроллер и fish_world. tests/renderer_smoke.cpp можно компилировать отдельно. Описать native styles, нужные controller, в issue. В конце Status: resolved, RED/GREEN команды/результаты; merge integration tip в свою ветку.

