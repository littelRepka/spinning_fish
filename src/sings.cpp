#include "signs.h"
#include<algorithm>
#include<iostream>
#include <vector>
#include <string>
#include <map>
#include <numeric>
#include <stdexcept>
bool WitcherSigns::sort_fish(fish_info &f1 ,  fish_info &f2){
        if(f1.posY < (f2.posY-10)){
            return true;
        }
        if(f2.posY < (f1.posY-10)){
            return false;
        }
         if(f1.posX < (f2.posX-10)){
            return true;
        }
        if(f2.posX < (f1.posX-10)){
            return false;
        }
        return false;

    }

std::vector<std::string> WitcherSigns::buildPattern(const std::vector<std::string>& letters,
                                      const Font& font, int gap )const {
    if (letters.empty()) return {};
    const int h = static_cast<int>(font.at(letters[0]).size());
    std::vector<std::string> pat(h);
    for (size_t i = 0; i < letters.size(); ++i) {
        const Glyph& g = font.at(letters[i]);
        if (static_cast<int>(g.size()) != h)
            throw std::invalid_argument("разная высота фигур");
        if (i) for (auto& r : pat) r.append(gap, '.');
        for (int r = 0; r < h; ++r) pat[r] += g[r];
        for (auto i :g){
            std::cout << i<< "\n";
        }
    }
    
    return pat;
}

// --- поиск: только наличие, ранний выход ------------------------------
bool WitcherSigns::contains(const Field& F, const std::vector<std::string>& pat)const {
    if (F.empty() || pat.empty()) return false;
    const int Y = static_cast<int>(F.size());
    const int X = static_cast<int>(F[0].size());
    const int h = static_cast<int>(pat.size());
    const int w = static_cast<int>(pat[0].size());
    if (h > Y || w > X) return false;

    // порядок проверки строк шаблона: самая «редкая» — первой
    long long ink = 0;
    for (const auto& row : F) for (bool b : row) ink += b;
    const bool sparse = ink * 2 < 1LL * X * Y;
    std::vector<int> ord(h);
    std::iota(ord.begin(), ord.end(), 0);
    std::sort(ord.begin(), ord.end(), [&](int a, int b) {
        int ca = std::count(pat[a].begin(), pat[a].end(), '#');
        int cb = std::count(pat[b].begin(), pat[b].end(), '#');
        return sparse ? ca > cb : ca < cb;      // в пустом поле режет строка с '#'
    });

    for (int y = 0; y + h <= Y; ++y)
        for (int x = 0; x + w <= X; ++x) {
            bool ok = true;
            for (int k : ord) {
                const auto& pr = pat[k];
                const auto& fr = F[y + k];
                for (int j = 0; j < w; ++j)
                    if (fr[x + j] != (pr[j] == '#')) { ok = false; break; }
                if (!ok) break;
            }
            if (ok) return true;
        }
    return false;
}

// --- удобные обёртки ---------------------------------------------------
std::vector<std::string> WitcherSigns::utf8chars(const std::string& s) const{   // "ПТЕ" → {"П","Т","Е"}
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

bool WitcherSigns::containsWord(const Field& F, const std::string& word,
                  const Font& font, int gap ) const{
    return contains(F, buildPattern(utf8chars(word), font, gap));
}


WitcherSigns::WitcherSigns(std::function<void(int result, unsigned seq)> callback)
    : callback_(std::move(callback)), analizer_(&WitcherSigns::work_loop, this) {}

WitcherSigns::~WitcherSigns() {
    shutdown();
}

void WitcherSigns::shutdown() {
    stop_.store(true);
    sinh_.notify_one();
    if (analizer_.joinable()) analizer_.join();
}

void WitcherSigns::update_cords(std::vector<fish_info> snapshot) {
    unsigned seq = next_seq_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        slot_.emplace(seq, std::move(snapshot));
    }
    sinh_.notify_one();
}

int WitcherSigns::analyze(const std::vector<fish_info>& fishs_1) const {
    std::vector<fish_info> fishs = std::move(fishs_1);
    std::sort(fishs.begin(), fishs.end() , sort_fish);
    int normX = fishs.front().posX; 
    int normY = fishs.front().posY;
    for(auto &i : fishs){
        i.posX -= normX;
        i.posY -= normY;
    }
   // std::cout << "as";
    for(auto i : fishs){
        //std::cout << i.posY << " "<< i.posX<<"\n";
    }

    int size_y = 0; 
    int size_x = 0;
    for(auto i : fishs){
        size_y = std::max(i.posY, size_y);
        size_x = std::max(i.posX, size_x);
    }
    size_y /= 75;
    size_x /=75;
    std::vector<std::vector<bool>> matrix;
    for(int i = 0; i < size_y+6 ; i++){
        std::vector<bool> d(size_x+6, false);
        matrix.push_back(d);
    }
    std::cout << fishs.size();
    for(auto i : fishs){
        
        matrix.at(i.posY/75).at(i.posX/75) =true;
        std::cout << i.posY/75 << " "<< i.posX/75<<"\n";
        if(i.rotation %180 == 0 || i.rotation == 0){
            matrix.at(i.posY/75+1).at(i.posX/75) = true;
            std::cout << i.posY/75+1 << "h"<< i.posX/75<<"\n";
        }else if(i.rotation %90 == 0 && i.rotation != 0)
        {
            matrix.at(i.posY/75).at(i.posX/75+1) =true;
            std::cout << i.posY/75 << "f"<< i.posX/75+1<<"\n";
        }
        
    }
    std::cout<<"d";
    /*
    for(int i = 0 ; i < fishs.size()-1; i++){
        if(abs(fishs.at(i).posY -  fishs.at(i+1).posY) <=10){
            if(abs(fishs.at(i).posX - fishs.at(i+1).posX) <= 75 ){
                return 1;
            }
        }
    }
        */
    Font fon = {
        {"П", {"##.", "##.", "##."}},
        {"1", {"##.", "#..", "#.."}},
        {"Е", {"###", "##.", "###"}},
    };
    if (containsWord(matrix, "П1", fon , 1)){
        return 2;
    }
    if (containsWord(matrix, "1", fon , 1)){
        return 1;
    }
    return 0;
}

void WitcherSigns::work_loop() {
    std::unique_lock<std::mutex> lk(mtx_);
    while (!stop_.load()) {
        sinh_.wait(lk, [this] { return stop_.load() || slot_.has_value(); });
        if (stop_.load()) break;

        auto task = std::move(*slot_);
        slot_.reset();
        lk.unlock();

        try {
            if (callback_) callback_(analyze(task.second), task.first);
        } catch (...) {
        }

        lk.lock();
    }
}