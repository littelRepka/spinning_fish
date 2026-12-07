#pragma once
#include "fish_world.h"
#include <vector>
struct fish_info
{
    int rotation = 0;
    int posX = 0;
    int posY = 0;

};

class WitcherSigns
{
private:
    std::vector<fish_info> _fish_base;

public:
    WitcherSigns() = default;
    ~WitcherSigns() = default;

    // Unfinished upstream prototype: no sign algorithm or frame-loop integration.
    void update_cords(const fish::FishWorld& world);
};
