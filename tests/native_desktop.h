#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>

namespace test_support {
inline std::runtime_error desktopError(const char* operation) {
    return std::runtime_error(std::string(operation) + " (Win32 " + std::to_string(GetLastError()) + ')');
}

// Owns a private desktop and a fresh worker, which attaches before any HWND is
// created. Scenarios own their native objects and must release them on return.
// Always attempts thread restoration and desktop close; reports the first
// scenario/native failure after joining. Never switches the input desktop.
template<class Scenario>
void onPrivateDesktop(const wchar_t* prefix, Scenario scenario) {
    const std::wstring name = std::wstring(prefix) + L'-' + std::to_wstring(GetCurrentProcessId());
    const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0,
        DESKTOP_CREATEWINDOW | DESKTOP_CREATEMENU | DESKTOP_READOBJECTS |
            DESKTOP_WRITEOBJECTS | DESKTOP_ENUMERATE, nullptr);
    if (!desktop) throw desktopError("CreateDesktop failed");
    std::exception_ptr failure;
    try {
        std::thread worker([&] {
            const HDESK previous = GetThreadDesktop(GetCurrentThreadId());
            bool attached = false;
            try {
                if (!previous) throw desktopError("GetThreadDesktop failed");
                if (!SetThreadDesktop(desktop)) throw desktopError("SetThreadDesktop failed");
                attached = true;
                scenario(desktop);
            } catch (...) { failure = std::current_exception(); }
            if (attached && !SetThreadDesktop(previous) && !failure)
                failure = std::make_exception_ptr(desktopError("Restoring worker desktop failed"));
        });
        worker.join();
    } catch (...) {
        CloseDesktop(desktop);
        throw;
    }
    const BOOL closed = CloseDesktop(desktop);
    if (failure) std::rethrow_exception(failure);
    if (!closed) throw desktopError("CloseDesktop failed after worker detached");
}
}
