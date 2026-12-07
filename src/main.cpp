#include "application.h"
#include <shellapi.h>
#include <exception>
#include <stdexcept>
#include <string>

namespace {
std::wstring errorText(const char* message) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, message, -1, nullptr, 0);
    if (size <= 0) return L"Неизвестная ошибка";
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, message, -1, result.data(), size);
    result.pop_back();
    return result;
}
int runApplication(HINSTANCE instance) {
    try {
        fish::ApplicationOptions options;
        int count = 0;
        wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!arguments) throw std::runtime_error("Cannot parse application command line");
        struct FreeArguments { wchar_t** value; ~FreeArguments() { LocalFree(value); } } free{arguments};
        for (int index = 1; index < count; ++index) {
            const std::wstring argument = arguments[index];
            if (argument == L"--no-autostart") options.autostart = false;
            else if (argument == L"--no-tray") options.tray = false;
            else if (argument == L"--warp") options.renderer.useWarp = true;
            else throw std::invalid_argument("Unknown option; supported: --no-autostart, --no-tray, --warp");
        }
        fish::Application app;
        app.Initialize(instance, options);
        app.Run();
        return 0;
    } catch (const std::exception& exception) {
        const auto message = L"Не удалось запустить или продолжить работу рыб.\n\n" + errorText(exception.what()) +
            L"\n\nТребуется Windows 10 версии 1703 или новее с поддержкой Direct3D 11 и DirectComposition.";
        MessageBoxW(nullptr, message.c_str(), L"Spinning Fish — ошибка", MB_OK | MB_ICONERROR);
        return 1;
    } catch (...) {
        MessageBoxW(nullptr, L"Непредвиденная ошибка. Приложение завершено.", L"Spinning Fish — ошибка", MB_OK | MB_ICONERROR);
        return 1;
    }
}
}

#ifdef FISH_CONSOLE
int main() { return runApplication(GetModuleHandleW(nullptr)); }
#else
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) { return runApplication(instance); }
#endif
