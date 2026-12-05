#include"notepad.h"
void Notepad::StartNotepad(){
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    wchar_t cmd[] = L"notepad.exe"; 

    if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        WaitForInputIdle(pi.hProcess, 5000); 
        pid = pi.dwProcessId;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    EnumWindows(WinProc , reinterpret_cast<LPARAM>(this));
    //FindWindowW(L"Notepad", nullptr);

    if(!HwndNotepad){
         HwndNotepad = FindWindowW(L"Notepad", nullptr);
    }

    hEdit = FindWindowExW (HwndNotepad, nullptr, L"Edit", nullptr);
    if(hEdit == nullptr){
        HWND hBox = FindWindowExW(HwndNotepad, nullptr, L"NotepadTextBox", nullptr);
        hEdit = hBox ? FindWindowExW(hBox, nullptr, L"RichEditD2DPT", nullptr) : nullptr;
    }
}
void Notepad::AddMessenge(std::wstring messenge){
    this->messege = messenge;
}
void Notepad::NextChar(){
    //std::cout <<messege.at(tek_char);
    if (!(hEdit == nullptr) && printing){
        if(messege.length() <= tek_char) return;
        wchar_t buf[2] = {messege.at(tek_char), L'\0'};
        
        
       // PostMessageW(hEdit, WM_CHAR, (WPARAM)messege.at(tek_char), 1);
        SendMessageW(hEdit, EM_SETSEL, -1, -1);
        SendMessageW(hEdit, EM_REPLACESEL, false, reinterpret_cast<LPARAM>(buf));
        tek_char++;
    }
    
}
BOOL CALLBACK Notepad::WinProc(HWND hwnd , LPARAM lParam){
    auto* self = reinterpret_cast<Notepad*> (lParam);

    if(IsWindowVisible(hwnd)){
        DWORD winPid;
        GetWindowThreadProcessId(hwnd, &winPid);
        if(winPid == self->pid){
            wchar_t cls[64]{};
            GetClassNameW(hwnd, cls, 64);
            if (wcscmp(cls, L"Notepad") == 0) {
                self->HwndNotepad = hwnd;
                return false; 
            }
            
        }
    }
    return true;
}