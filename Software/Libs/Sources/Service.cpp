#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "SDK/Messages/MessageGuard.hpp"
#include "SDK/Messages/CommandMessages.hpp"

#include "Commands.hpp"
#include "Service.hpp"
#include "AppConfigFields.hpp"

#define LOG_MODULE_PRX      "Service"
#define LOG_MODULE_LEVEL    LOG_LEVEL_DEBUG
#include "SDK/UnaLogger/Logger.h"

namespace
{
constexpr const char* kItemsFile = "items.txt";
constexpr const char* kStateFile = "state.txt";
constexpr const char* kCmdFile   = "cmd.txt";

// The app's fonts hold ASCII plus Ä Ö Ü ß ä ö ü; items.txt is UTF-8.
constexpr const char* kDefaultItems =
    "Licht Wohnen|light.wohnzimmer|toggle\n"
    "Licht Küche|light.kueche|toggle\n"
    "Garagentor|cover.garagentor|toggle\n"
    "Kino-Szene|scene.kino|turn_on\n"
    "Alles aus|script.alles_aus|turn_on\n";

/// Reads a whole (small) text file into buf. Returns the byte count, 0 if missing.
size_t readText(SDK::Kernel& kernel, const char* path, char* buf, size_t cap)
{
    auto file = kernel.fs.file(path);
    if (!file || !file->open(false)) {
        return 0;
    }
    size_t n = 0;
    file->read(buf, cap - 1, n);
    file->close();
    buf[n] = '\0';
    return n;
}

bool writeText(SDK::Kernel& kernel, const char* path, const char* text)
{
    auto file = kernel.fs.file(path);
    if (!file || !file->open(true)) {
        return false;
    }
    file->truncate(0);
    size_t bw = 0;
    bool ok = file->write(text, strlen(text), bw) && bw == strlen(text);
    file->flush();
    file->close();
    return ok;
}

void copyTrim(char* dst, size_t cap, const char* src, size_t len)
{
    while (len > 0 && (*src == ' ' || *src == '\t')) { src++; len--; }
    while (len > 0 && (src[len - 1] == ' ' || src[len - 1] == '\t' || src[len - 1] == '\r')) { len--; }
    if (len >= cap) { len = cap - 1; }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/// Default service for an entity's domain (what the bridge's setup page offers first).
const char* defaultAction(const char* entity)
{
    const char* dot = strchr(entity, '.');
    const size_t n = dot ? static_cast<size_t>(dot - entity) : 0;
    auto is = [&](const char* d) { return strlen(d) == n && strncmp(entity, d, n) == 0; };
    if (is("scene") || is("script"))       return "turn_on";
    if (is("button") || is("input_button")) return "press";
    if (is("lock"))                         return "lock";
    if (is("automation"))                   return "trigger";
    if (is("vacuum"))                       return "start";
    if (is("media_player"))                 return "media_play";
    return "toggle";
}

/// A name for the watch: only characters its fonts have (ASCII and Ä Ö Ü ä ö ü ß),
/// no '|' or line breaks, at most `cap - 1` bytes.
void sanitizeName(char* dst, size_t cap, const char* src)
{
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 1 < cap; ) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        if (c >= 0x20 && c <= 0x7E) {
            dst[o++] = (c == '|') ? ' ' : static_cast<char>(c);
            i++;
        } else if (c == 0xC3 && src[i + 1]) {
            const unsigned char d = static_cast<unsigned char>(src[i + 1]);
            const bool known = d == 0x84 || d == 0x96 || d == 0x9C || d == 0x9F || d == 0xA4 || d == 0xB6 || d == 0xBC;
            if (known && o + 2 < cap) { dst[o++] = static_cast<char>(c); dst[o++] = static_cast<char>(d); }
            else if (!known)          { dst[o++] = '?'; }
            i += 2;
        } else {
            dst[o++] = '?';
            // skip the rest of a multi-byte character
            i++;
            while (src[i] && (static_cast<unsigned char>(src[i]) & 0xC0) == 0x80) { i++; }
        }
    }
    dst[o] = '\0';
}

/// "light.living_room" -> "Living room"
void nameFromEntity(char* dst, size_t cap, const char* entity)
{
    const char* dot = strchr(entity, '.');
    const char* obj = dot ? dot + 1 : entity;
    size_t o = 0;
    for (size_t i = 0; obj[i] && o + 1 < cap; i++) {
        char c = obj[i] == '_' ? ' ' : obj[i];
        if (i == 0 && c >= 'a' && c <= 'z') { c = static_cast<char>(c - 'a' + 'A'); }
        dst[o++] = c;
    }
    dst[o] = '\0';
}
} // namespace

Service::Service(SDK::Kernel& kernel)
    : mKernel(SDK::KernelProviderService::GetInstance().getKernel())
    , mGUIStarted(false)
    , mItems()
    , mCount(0)
    , mSeq(0)
    , mLastSendMs(0)
    , mSentOnce(false)
    , mStartMs(0)
    , mBeat(-1)
    , mBeatChangeMs(0)
    , mBeatSeen(false)
    , mBridgeSent(-1)
{}

void Service::run()
{
    LOG_INFO("thread started\n");

    mStartMs = mKernel.sys.getTimeMs();
    // The phone's configuration is read once, here (not in the constructor).
    mConfig.reset(new SDK::AppConfig(mKernel, HaConfig::kFileName, HaConfig::kFields, HaConfig::kFieldCount));
    applyPhoneConfig();
    loadItems();
    mSeq = readLastSeq();
    pollStates();

    while (true) {
        SDK::MessageBase *msg;
        // 1 s timeout: this is also the poll interval for state.txt.
        if (mKernel.comm.getMessage(msg, 1000)) {
            switch (msg->getType()) {
                case SDK::MessageType::COMMAND_APP_STOP:
                    LOG_INFO("Force exit from the application\n");
                    mKernel.comm.releaseMessage(msg);
                    return;

                case SDK::MessageType::COMMAND_APP_NOTIF_GUI_RUN:
                    onStartGUI();
                    break;

                case SDK::MessageType::COMMAND_APP_NOTIF_GUI_STOP:
                    onStopGUI();
                    break;

                case CustomMessage::GET_ITEMS:
                    // Re-read both files so edits made over USB/BLE show up.
                    // (The GUI asks on start and on resume; answer once per burst.)
                    if (!mSentOnce || mKernel.sys.getTimeMs() - mLastSendMs > 300) {
                        loadItems();
                        pollStates();
                        sendAllItems();
                    }
                    checkBridge(true);
                    break;

                case CustomMessage::TRIGGER:
                    trigger(static_cast<CustomMessage::Trigger*>(msg)->index);
                    break;

                default:
                    break;
            }
            mKernel.comm.releaseMessage(msg);
        }

        const uint32_t changed = pollStates();
        checkBridge(false);
        if (mGUIStarted && changed) {
            // Only the entries whose state changed: the GUI's message queue is short.
            for (int i = 0; i < mCount; i++) {
                if (changed & (1u << i)) { sendItem(i); }
            }
        }
    }
}

void Service::onStartGUI()
{
    LOG_INFO("GUI started\n");
    mGUIStarted = true;
}

void Service::onStopGUI()
{
    LOG_INFO("GUI stopped\n");
    mGUIStarted = false;
}

void Service::writeDefaultItems()
{
    if (!writeText(mKernel, kItemsFile, kDefaultItems)) {
        LOG_WARNING("could not write default items file\n");
    }
}


/// Devices entered on the phone (UNA app) win over items.txt as long as at least one
/// entity is filled in: they are written to items.txt, which the bridge reads too.
void Service::applyPhoneConfig()
{
    if (!mConfig || !mConfig->isLoaded()) { return; }

    static char text[1024];
    size_t len = 0;
    int    n   = 0;
    for (int i = 1; i <= HaConfig::kDevices && n < kMaxItems; i++) {
        char key[24];
        char entity[kEntityLen] = "";
        char name[kLabelLen]    = "";
        char action[kActionLen] = "";

        snprintf(key, sizeof(key), "item%dEntity", i);
        mConfig->getString(key, entity, sizeof(entity));
        if (entity[0] == '\0') { continue; }

        char raw[64] = "";
        snprintf(key, sizeof(key), "item%dName", i);
        mConfig->getString(key, raw, sizeof(raw));
        sanitizeName(name, sizeof(name), raw);
        if (name[0] == '\0') { nameFromEntity(name, sizeof(name), entity); }

        snprintf(key, sizeof(key), "item%dAction", i);
        mConfig->getString(key, action, sizeof(action));
        if (action[0] == '\0') { snprintf(action, sizeof(action), "%s", defaultAction(entity)); }

        const int w = snprintf(text + len, sizeof(text) - len, "%s|%s|%s\n", name, entity, action);
        if (w < 0 || static_cast<size_t>(w) >= sizeof(text) - len) { break; }
        len += static_cast<size_t>(w);
        n++;
    }

    if (n == 0) { return; }   // nothing on the phone: items.txt stays as it is
    if (!writeText(mKernel, kItemsFile, text)) {
        LOG_WARNING("could not write items.txt from the phone configuration\n");
    }
    LOG_INFO("%d devices from the phone configuration\n", n);
}

void Service::loadItems()
{
    static char buf[1024];
    size_t n = readText(mKernel, kItemsFile, buf, sizeof(buf));
    if (n == 0) {
        writeDefaultItems();
        n = readText(mKernel, kItemsFile, buf, sizeof(buf));
        if (n == 0) {
            // File system unusable: fall back to the built-in list in RAM.
            strncpy(buf, kDefaultItems, sizeof(buf) - 1);
            buf[sizeof(buf) - 1] = '\0';
        }
    }

    // Keep known states across a reload.
    Entry old[kMaxItems];
    int   oldCount = mCount;
    memcpy(old, mItems, sizeof(old));

    memset(mItems, 0, sizeof(mItems));
    mCount = 0;

    char* line = buf;
    while (line && *line && mCount < kMaxItems) {
        char* next = strchr(line, '\n');
        if (next) { *next = '\0'; next++; }

        char* sep1 = strchr(line, '|');
        char* sep2 = sep1 ? strchr(sep1 + 1, '|') : nullptr;
        if (line[0] != '#' && sep1 && sep2) {
            Entry& e = mItems[mCount];
            copyTrim(e.label,  sizeof(e.label),  line,     static_cast<size_t>(sep1 - line));
            copyTrim(e.entity, sizeof(e.entity), sep1 + 1, static_cast<size_t>(sep2 - sep1 - 1));
            copyTrim(e.action, sizeof(e.action), sep2 + 1, strlen(sep2 + 1));
            if (e.label[0] && e.entity[0] && e.action[0]) {
                for (int i = 0; i < oldCount; i++) {
                    if (strcmp(old[i].entity, e.entity) == 0) {
                        strncpy(e.state, old[i].state, sizeof(e.state) - 1);
                    }
                }
                mCount++;
            }
        }
        line = next;
    }
    LOG_INFO("%d items loaded\n", mCount);
}

/// Tells the GUI whether the bridge is alive: its counter in state.txt must keep changing.
/// Right after the start the answer is "not known yet" (the counter needs one change).
void Service::checkBridge(bool force)
{
    const uint32_t now = mKernel.sys.getTimeMs();
    int online;
    if (mBeatSeen && now - mBeatChangeMs < kBeatTimeoutMs) {
        online = 1;
    } else if (!mBeatSeen && now - mStartMs < kBeatGraceMs) {
        return;  // still finding out
    } else {
        online = 0;
    }
    if (force || online != mBridgeSent) {
        mBridgeSent = online;
        if (mGUIStarted) {
            SDK::send_msg<CustomMessage::Bridge>(mKernel, 1, online);
        }
    }
}

uint32_t Service::pollStates()
{
    static char buf[768];
    if (readText(mKernel, kStateFile, buf, sizeof(buf)) == 0) {
        return 0;
    }

    uint32_t changed = 0;
    char* line = buf;
    while (line && *line) {
        char* next = strchr(line, '\n');
        if (next) { *next = '\0'; next++; }

        if (strncmp(line, "@beat=", 6) == 0) {
            const long beat = strtol(line + 6, nullptr, 10);
            if (mBeat >= 0 && beat != mBeat) {
                mBeatSeen     = true;
                mBeatChangeMs = mKernel.sys.getTimeMs();
            }
            mBeat = beat;
            line  = next;
            continue;
        }

        char* eq = strchr(line, '=');
        if (eq) {
            char entity[kEntityLen];
            char state[kStateLen];
            copyTrim(entity, sizeof(entity), line, static_cast<size_t>(eq - line));
            copyTrim(state,  sizeof(state),  eq + 1, strlen(eq + 1));
            for (int i = 0; i < mCount; i++) {
                if (strcmp(mItems[i].entity, entity) == 0 && strcmp(mItems[i].state, state) != 0) {
                    strncpy(mItems[i].state, state, sizeof(mItems[i].state) - 1);
                    mItems[i].state[sizeof(mItems[i].state) - 1] = '\0';
                    changed |= (1u << i);
                }
            }
        }
        line = next;
    }
    return changed;
}

void Service::sendItem(int index)
{
    SDK::send_msg<CustomMessage::Item>(mKernel, index, mCount, mItems[index].label, mItems[index].state,
                                       mItems[index].action);
}

void Service::sendAllItems()
{
    mLastSendMs = mKernel.sys.getTimeMs();
    mSentOnce   = true;
    if (mCount == 0) {
        SDK::send_msg<CustomMessage::Item>(mKernel, -1, 0, "", "", "");
        return;
    }
    for (int i = 0; i < mCount; i++) {
        sendItem(i);
    }
}

uint32_t Service::readLastSeq()
{
    char buf[96];
    if (readText(mKernel, kCmdFile, buf, sizeof(buf)) == 0) {
        return 0;
    }
    return static_cast<uint32_t>(strtoul(buf, nullptr, 10));
}

void Service::trigger(int index)
{
    if (index < 0 || index >= mCount) {
        LOG_WARNING("trigger: bad index %d\n", index);
        return;
    }

    mSeq++;
    char line[96];
    snprintf(line, sizeof(line), "%lu|%s|%s\n", static_cast<unsigned long>(mSeq),
             mItems[index].entity, mItems[index].action);
    bool ok = writeText(mKernel, kCmdFile, line);
    LOG_INFO("command %lu -> %s %s (%s)\n", static_cast<unsigned long>(mSeq),
             mItems[index].entity, mItems[index].action, ok ? "written" : "FAILED");

    SDK::send_msg<CustomMessage::Ack>(mKernel, index, static_cast<int32_t>(mSeq), ok ? 1 : 0);
    vibrate(ok ? SDK::Message::RequestVibroPlay::Effect::STRONG_CLICK_100
               : SDK::Message::RequestVibroPlay::Effect::ALERT_750MS_100);
}

void Service::vibrate(SDK::Message::RequestVibroPlay::Effect effect)
{
    auto* msg = mKernel.comm.allocateMessage<SDK::Message::RequestVibroPlay>();
    if (msg) {
        msg->notes[0].effect = static_cast<uint8_t>(effect);
        msg->notes[0].pause  = 0;
        msg->notesCount      = 1;
        mKernel.comm.sendMessage(msg);
        mKernel.comm.releaseMessage(msg);
    }
}
