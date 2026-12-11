#ifndef __SERVICE_HPP__
#define __SERVICE_HPP__

#include <cstdint>
#include <memory>

#include "SDK/Kernel/KernelProviderService.hpp"
#include "SDK/Messages/CommandMessages.hpp"
#include "SDK/AppConfig/AppConfig.hpp"

/**
 * HaRemote service.
 *
 * The app cannot reach the network itself. It talks to Home Assistant through
 * files in its app folder, which a bridge on the PC / server reads and writes
 * over USB or the watch's BLE file transfer:
 *
 *   items.txt  watch <- bridge/user   one entry per line:  Label|entity_id|action
 *   state.txt  watch <- bridge        one line per entity: entity_id=state
 *   cmd.txt    watch -> bridge        last command:        seq|entity_id|action
 *
 * The device list can also be set on the phone (UNA app, app_config.json): at
 * start the app turns those fields into items.txt, so the bridge sees the same list.
 */
class Service
{
public:
    Service(SDK::Kernel& kernel);
    virtual ~Service() = default;

    void run();

private:
    static constexpr int kMaxItems   = 8;
    static constexpr int kLabelLen   = 24;
    static constexpr int kEntityLen  = 48;
    static constexpr int kActionLen  = 16;
    static constexpr int kStateLen   = 12;

    struct Entry {
        char label[kLabelLen];
        char entity[kEntityLen];
        char action[kActionLen];
        char state[kStateLen];
    };

    SDK::Kernel& mKernel;
    std::unique_ptr<SDK::AppConfig> mConfig;   ///< what the phone app wrote (read once, at start)
    bool         mGUIStarted;
    Entry        mItems[kMaxItems];
    int          mCount;
    uint32_t     mSeq;
    uint32_t     mLastSendMs;
    bool         mSentOnce;

    // Bridge heartbeat: the bridge puts "@beat=<counter>" into state.txt on every refresh.
    static constexpr uint32_t kBeatTimeoutMs = 15000;  // bridge refreshes every ~3 s
    static constexpr uint32_t kBeatGraceMs   = 6000;   // after start: time to see a first change
    uint32_t     mStartMs;
    long         mBeat;           ///< last counter value, -1 = none read yet
    uint32_t     mBeatChangeMs;   ///< when the counter last changed
    bool         mBeatSeen;       ///< the counter changed at least once (a live bridge)
    int          mBridgeSent;     ///< last reported: -1 nothing, 0 offline, 1 online

    void onStartGUI();
    void onStopGUI();

    void loadItems();
    void applyPhoneConfig();
    void writeDefaultItems();
    void checkBridge(bool force);
    uint32_t pollStates();      ///< bit i set: the state of item i changed
    void sendItem(int index);
    void sendAllItems();
    void trigger(int index);
    uint32_t readLastSeq();
    void vibrate(SDK::Message::RequestVibroPlay::Effect effect);
};

#endif
