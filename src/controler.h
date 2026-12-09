#pragma once
#include <windows.h>
#include <shellapi.h>
#include <vector>
#include <string>
#include "frame.h"
#include"fish.h"
#include"signs.h"

// Таймеры 
static constexpr UINT TIMER_ANIM_ID = 1;
static constexpr UINT TIMER_MOVE_ID = 2;
static constexpr UINT TIMER_LONG_ID = 3;
static constexpr UINT TIMER_ANIM_MS = 100; // ~10 FPS
static constexpr UINT TIMER_MOVE_MS = 32;  // ~60 FPS
static constexpr UINT TIMER_LONG_MS = 1000;

static constexpr int TIME_INACTIVE = 2 * 60000;

// Трей 
static constexpr UINT CTRL_WM_TRAYICON = WM_APP + 1;
static constexpr UINT CTRL_TRAY_ID     = 1;
//результат анализа из знаков  очередь основного потока.
// wParam = int результата, lParam = seq снапшота 
static constexpr UINT CTRL_WM_SIGN_RESULT = WM_APP + 2;

// меню
static constexpr UINT IDM_PAUSE = 1001;
static constexpr UINT IDM_SHOW  = 1002;
static constexpr UINT IDM_HIDE  = 1003;
static constexpr UINT IDM_EXIT  = 1004;
static constexpr UINT IDM_POSIH = 1005;
static constexpr UINT IDM_BASE  = 1006;
static constexpr UINT IDM_NEW  = 1007;
static constexpr UINT IDM_DELETE = 1008;

class controler
{
private:
    HWND      hwnd_  = nullptr;
    HINSTANCE hInst_ = nullptr;

    NOTIFYICONDATA nid_       = {};
    bool trayAdded_ = false;

    LASTINPUTINFO last_act_{sizeof(LASTINPUTINFO), 0};
    QUERY_USER_NOTIFICATION_STATE state_{};

    bool LoadFrame(const void* ptr, int size, Frame& out);
    bool LoadSprites(const std::string& dir);
    void FreeFrames();

    bool AddTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();

    void NewFisch();

    void AnalisSign();
    // Вызывается ТОЛЬКО из воркера (callback)
    // PostMessageW в hwnd_ (result, seq) в очередь основного потока
    void RealiseSing(int result, unsigned seq);
    // UI-поток
    void ApplySignResult(int result);

    static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);

    std::vector<Fish*> fisch_;
    int fisch_len_;
    std::vector<Fish*> fisch_v2;

    WitcherSigns *signs_analizer = nullptr;

    unsigned last_applied_seq_ = 0;  // seq последнего результата
    int      last_sign_result_ = 0;  // последний код



    bool timer_inactive_ = false;
    bool end_move = false;
    bool active_move = false;
    //bool move_slop = false;

    bool paused_anim_        = false;
    bool paused_move        = true;
    bool paused_move_hard_   = true;
    bool hidden_full_screen_ = false;
    bool is_hidden_          = false;
    bool send_base_mode_     = false;
    bool isWalking_          = true;
    int timer_moved = 0;


public:
    std::vector<Frame> walkFrames;
    std::vector<Frame> idleFrames;
    std::vector<Frame> newYear;

    controler();
    ~controler();

    bool Create(HINSTANCE hInstance);
    void RunMessageLoop();
    HWND GetHwnd() const { return hwnd_; }
};
