#pragma once
#include"fish.h"
#include<vector>
struct fish_info
{
    int rotation =0;
    int posX;
    int posY;

};

class WitcherSigns
{
private:
    std::vector<fish_info> _fish_base;
    
public:
    WitcherSigns();
    ~WitcherSigns() = default;

    void update_cords(std::vector<Fish*>*);
};


