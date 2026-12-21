// LiteStream NX: PC library, downloads and PC usage tabs.
#pragma once
#include <borealis.hpp>
#include <borealis/extern/nlohmann/json.hpp>
#include <map>
#include <memory>

class LsnxTab : public brls::Box {
  public:
    LsnxTab(const std::string& title, int refreshMs);
    ~LsnxTab() override;
    void willAppear(bool resetState) override;

  protected:
    virtual void refresh() = 0;
    virtual void userRefresh() {}  // Y pressed by the user
    void scheduleNext();
    void showMessage(const std::string& text, bool askPin);
    brls::DetailCell* cell(const std::string& key, const std::string& title);
    brls::Header* header;
    brls::Box* content;
    std::map<std::string, brls::DetailCell*> cells;
    std::shared_ptr<bool> alive;
    bool busy = false;
    int refreshMs;
    std::string logName;
};

class LsnxLibraryTab : public LsnxTab {
  public:
    LsnxLibraryTab();
    static brls::View* create();
  protected:
    void refresh() override;
    void userRefresh() override;
  private:
    void build(const nlohmann::json& body, bool onlyInst);
    void selectStore(int index);
    int storeIndex = 0;
    size_t shown = 24;
    bool focusStore = false;
    bool installedOnly = false;
};

class LsnxDownloadsTab : public LsnxTab {
  public:
    LsnxDownloadsTab();
    static brls::View* create();
  protected:
    void refresh() override;
};

class LsnxPcTab : public LsnxTab {
  public:
    LsnxPcTab();
    static brls::View* create();
  protected:
    void refresh() override;
};
