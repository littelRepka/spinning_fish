#include "signs.h"
#include<algorithm>
#include<iostream>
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
        std::cout << i.posY << " "<< i.posX<<"\n";
    }
    for(int i = 0 ; i < fishs.size()-1; i++){
        if(abs(fishs.at(i).posY -  fishs.at(i+1).posY) <=10){
            if(abs(fishs.at(i).posX - fishs.at(i+1).posX) <= 75 ){
                return 1;
            }
        }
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