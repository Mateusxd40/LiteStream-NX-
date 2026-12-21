// LiteStream NX: in-app updater (installs the newest GitHub release over itself).
#pragma once
#include <borealis.hpp>
#include <memory>
#include <string>
#include <vector>

void lsnxCleanupOld();

class LsnxUpdateTab : public brls::Box {
  public:
    LsnxUpdateTab();
    ~LsnxUpdateTab() override;
    static brls::View* create();
    void willAppear(bool resetState) override;

  private:
    struct File { std::string name, url, sha; };
    void onAction();
    void check();
    void download();
    void relaunch();
    brls::Label* status;
    brls::DetailCell* current;
    brls::DetailCell* latest;
    brls::DetailCell* action;
    std::shared_ptr<bool> alive;
    std::vector<File> files;
    int state = 0;  // 0 new, 1 checking, 2 checked, 3 downloading, 4 done
    bool hasUpdate = false;
};
