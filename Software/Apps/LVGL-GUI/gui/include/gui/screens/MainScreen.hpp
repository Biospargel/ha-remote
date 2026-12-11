/**
 ******************************************************************************
 * @file    MainScreen.hpp
 * @brief   HaRemote's one screen: a list of Home Assistant entries.
 *
 * Five rows are visible at once, shaped for the round display: the selected
 * row is large (name, state, what R1 will do), its neighbours are smaller and
 * the outer ones are reduced to a dot and a name. The list scrolls smoothly;
 * a key pressed during a scroll retargets it instead of being dropped.
 * L1/L2 scroll, R1 sends the selected entry's command, R2 exits.
 * The last row, "Einstellungen", opens a small settings page (R1) with
 * "Verbinden", which shows the QR code of the setup guide.
 ******************************************************************************
 */

#ifndef MAIN_SCREEN_HPP
#define MAIN_SCREEN_HPP

#include <cstdint>
#include <memory>

#include "lvgl.h"

#include "SDK/GUI/LVGL/Buttons.hpp"
#include "SDK/GUI/LVGL/ScrollIndicator.hpp"

#include "gui/model/Model.hpp"
#include "gui/model/ModelListener.hpp"

class MainScreen : public ModelListener
{
public:
    explicit MainScreen(Model& model);
    ~MainScreen();

    MainScreen(const MainScreen&)            = delete;
    MainScreen& operator=(const MainScreen&) = delete;

    lv_obj_t* root() const { return mRoot; }

    void onItem(int index, int count, const char* label, const char* state, const char* action) override;
    void onAck(int index, int seq, bool ok) override;
    void onBridge(bool online) override;

private:
    static constexpr int kMaxItems = 8;
    static constexpr int kMaxRows  = kMaxItems + 1;   ///< + the settings row

    /// What is on the display. Only one page at a time.
    enum class Page { LIST, SETTINGS, QR_AUTO, QR_CONNECT };

    struct Row {
        lv_obj_t* box   = nullptr;
        lv_obj_t* dot   = nullptr;
        lv_obj_t* name  = nullptr;
        lv_obj_t* state = nullptr;   ///< state word (right side, or under the name when selected)
        lv_obj_t* hint  = nullptr;   ///< what R1 does (selected row only)
        int       cls   = -1;        ///< 0 selected, 1 neighbour, 2 outer; -1 not laid out
    };

    struct Data {
        char     label[24]  = "";
        char     state[12]  = "";
        char     action[16] = "";
        bool     pending    = false;
        char     pendText[8] = "";
        uint32_t pendColor  = 0;
        uint32_t pendUntil  = 0;
    };

    void onKey(uint8_t code);
    static void keyEventCb(lv_event_t* e);

    void select(int index);
    void layout();
    void layoutRow(int i, int ad256, int sign);
    void styleRow(int i, int cls);
    void showMessage(const char* text);
    void buildSetup();
    void buildSettings();
    void setPage(Page page);
    int  rows() const { return mCount > 0 ? mCount + 1 : 0; }   ///< entries + settings row
    bool isSettingsRow(int i) const { return mCount > 0 && i == mCount; }

    void rowState(int i, char* text, size_t cap, uint32_t& color, bool& hasState) const;
    void startPending(int i, const char* text, uint32_t color, uint32_t ms);

    static void scrollAnimCb(void* var, int32_t value);
    static void flashAnimCb(void* var, int32_t value);
    static void timerCb(lv_timer_t* t);
    void flash();
    void onTimer();

    Model&    mModel;
    lv_obj_t* mRoot = nullptr;
    lv_obj_t* mHost = nullptr;
    lv_obj_t* mLens = nullptr;
    lv_obj_t* mMsg  = nullptr;
    lv_timer_t* mTimer = nullptr;

    // QR page (shown automatically without a bridge, or from the settings).
    lv_obj_t* mSetup = nullptr;
    lv_obj_t* mSetupTitle = nullptr;
    lv_obj_t* mSetupHint  = nullptr;
    bool      mSetupDismissed = false;
    std::unique_ptr<SDK::LVGL::Buttons> mSetupButtons;

    // Settings page.
    lv_obj_t* mSettings = nullptr;
    lv_obj_t* mBridgeLabel = nullptr;
    std::unique_ptr<SDK::LVGL::Buttons> mSettingsButtons;

    Page mPage = Page::LIST;
    bool mBridgeOnline = false;

    Row  mRows[kMaxRows];
    Data mData[kMaxRows];
    int  mCount = 0;
    int  mSel   = 0;
    int32_t mPos = 0;                   ///< scroll position in 1/256 rows

    std::unique_ptr<SDK::LVGL::ScrollIndicator> mIndicator;
    std::unique_ptr<SDK::LVGL::Buttons>         mButtons;
};

#endif // MAIN_SCREEN_HPP
