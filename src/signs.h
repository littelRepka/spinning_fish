#pragma once

#include <vector>
#include <thread>
#include <functional>
#include <condition_variable>
#include <mutex>
#include <atomic>
#include <optional>
#include <utility>
#include<map>
struct fish_info {
    int rotation = 0;
    int posX = 0;
    int posY = 0;

    
};

class WitcherSigns {

public:
    
    

    // Запускает поток; 
    explicit WitcherSigns(std::function<void(int result, unsigned seq)> callback);
    
    ~WitcherSigns();

    
    WitcherSigns(const WitcherSigns&) = delete;
    WitcherSigns& operator=(const WitcherSigns&) = delete;

    // UI-поток 
    void update_cords(std::vector<fish_info> snapshot);

    // UI-поток: n.
    void shutdown();

private:
    

    using Field = std::vector<std::vector<bool>>;
    using Glyph = std::vector<std::string>;          // маска буквы: '#' / '.'
    using Font  = std::map<std::string, Glyph>;   
    // Анализ 
    int analyze(const std::vector<fish_info>& fishs) const;
    std::vector<std::string> buildPattern(const std::vector<std::string>& letters,
                                      const Font& font, int gap)const;
    
    bool contains(const Field& F, const std::vector<std::string>& pat) const;
    std::vector<std::string> utf8chars(const std::string& s) const;
    bool containsWord(const Field& F, const std::string& word,
                  const Font& font, int gap )const;

    // Воркер: ждём
    void work_loop();

    static bool sort_fish(fish_info &f1,fish_info &f2);

    std::function<void(int result, unsigned seq)> callback_;

    std::atomic<bool> stop_{false};      // сигнал остановки воркера
    std::atomic<unsigned> next_seq_{1};  // монотонный номер снапшота (фильтр устаревших)

    std::mutex mtx_;
    std::condition_variable sinh_;
    // Номер/снапшот 
    std::optional<std::pair<unsigned, std::vector<fish_info>>> slot_;
    std::thread analizer_;
};