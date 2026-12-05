#pragma once
#include<string>
#include <windows.h>
#include<iostream>
class Notepad
{
private:
    std::wstring messege;
    int tek_char = 0;
public:
    DWORD pid;
    HWND HwndNotepad = nullptr;
    HWND hEdit = nullptr;
    bool printing = false;

    std::string ReadMessege();
    void AddMessenge(std::wstring);
    void NextChar();
    void StartNotepad();
    static BOOL CALLBACK WinProc(HWND hwnd, LPARAM lParam);
    Notepad(/* args */) = default;
    ~Notepad() = default;
};

