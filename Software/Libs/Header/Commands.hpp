/**
 ******************************************************************************
 * @file    Commands.hpp
 * @brief   Messages between the HaRemote service and its GUI.
 *
 * Every struct stays far below the kernel's 256-byte message limit.
 ******************************************************************************
 */
#ifndef HA_COMMANDS_HPP
#define HA_COMMANDS_HPP

#include <cstdint>
#include <cstring>

#include "SDK/Messages/MessageBase.hpp"
#include "SDK/Messages/MessageTypes.hpp"

#pragma pack(push, 4)
namespace CustomMessage {

constexpr uint32_t kLabelLen = 24;
constexpr uint32_t kStateLen = 12;
constexpr uint32_t kActionLen = 16;

// GUI --> Service
constexpr SDK::MessageType::Type GET_ITEMS = 0x00000010;
constexpr SDK::MessageType::Type TRIGGER   = 0x00000011;
// Service --> GUI
constexpr SDK::MessageType::Type ITEM      = 0x00000012;
constexpr SDK::MessageType::Type ACK       = 0x00000013;
constexpr SDK::MessageType::Type BRIDGE    = 0x00000014;

struct GetItems : public SDK::MessageBase {
    GetItems() : SDK::MessageBase(GET_ITEMS) {}
};

/// The GUI asks the service to send the command of item `index` to Home Assistant.
struct Trigger : public SDK::MessageBase {
    int32_t index;
    Trigger() : SDK::MessageBase(TRIGGER), index(0) {}
    explicit Trigger(int32_t idx) : Trigger() { index = idx; }
};

/// One list entry: label, the last state Home Assistant reported ("" = unknown,
/// "--" = the entity has no state worth showing, e.g. a scene) and its action.
/// index = -1 with count = 0 means the list is empty.
struct Item : public SDK::MessageBase {
    int32_t index;
    int32_t count;
    char    label[kLabelLen];
    char    state[kStateLen];
    char    action[kActionLen];
    Item() : SDK::MessageBase(ITEM), index(0), count(0), label(), state(), action() {}
    Item(int32_t idx, int32_t cnt, const char* lbl, const char* st, const char* act) : Item()
    {
        index = idx;
        count = cnt;
        strncpy(label, lbl, kLabelLen - 1);
        strncpy(state, st, kStateLen - 1);
        strncpy(action, act, kActionLen - 1);
    }
};

/// The command is written to the outbox file (sequence number `seq`).
struct Ack : public SDK::MessageBase {
    int32_t index;
    int32_t seq;
    int32_t ok;
    Ack() : SDK::MessageBase(ACK), index(0), seq(0), ok(0) {}
    Ack(int32_t idx, int32_t s, int32_t success) : Ack() { index = idx; seq = s; ok = success; }
};

/// Whether the bridge on the computer is alive (its heartbeat in state.txt keeps changing).
/// `known` = 0 while the service is still finding out (first seconds after the app started).
struct Bridge : public SDK::MessageBase {
    int32_t known;
    int32_t online;
    Bridge() : SDK::MessageBase(BRIDGE), known(0), online(0) {}
    Bridge(int32_t k, int32_t on) : Bridge() { known = k; online = on; }
};

static_assert(sizeof(Item) <= 216, "message payload must fit the kernel pool on the watch");

} // namespace CustomMessage
#pragma pack(pop)

#endif // HA_COMMANDS_HPP
