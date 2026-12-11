/**
 ******************************************************************************
 * @file    Model.cpp
 * @brief   GUI-side state of HaRemote and its link to the kernel and service.
 ******************************************************************************
 */
#include "gui/model/Model.hpp"
#include "gui/model/ModelListener.hpp"

#include "Commands.hpp"

#include "SDK/Kernel/KernelProviderGUI.hpp"
#include "SDK/Messages/MessageGuard.hpp"
#include "SDK/Port/LVGL/LvglPort.hpp"

#define LOG_MODULE_PRX      "Model"
#define LOG_MODULE_LEVEL    LOG_LEVEL_DEBUG
#include "SDK/UnaLogger/Logger.h"

Model::Model()
    : modelListener(nullptr)
    , mKernel(SDK::KernelProviderGUI::GetInstance().getKernel())
{
    SDK::LVGL::Port::GetInstance().setAppLifeCycleCallback(this);
    SDK::LVGL::Port::GetInstance().setCustomMessageHandler(this);

#if defined(SIMULATOR)
    LOG_INFO("Keys: 1 = L1 (previous), 2 = L2 (next), 3 = R1 (send command), 4 = R2 (exit), Esc = close\n");
#endif
}

void Model::requestItems()
{
    SDK::send_msg<CustomMessage::GetItems>(mKernel);
}

void Model::trigger(int index)
{
    SDK::send_msg<CustomMessage::Trigger>(mKernel, static_cast<int32_t>(index));
}

void Model::exitApp()
{
    LOG_INFO("Manually exiting the application\n");
    SDK::LVGL::Port::GetInstance().setAppLifeCycleCallback(nullptr);
    SDK::LVGL::Port::GetInstance().setCustomMessageHandler(nullptr);
    mKernel.sys.exit();
}

void Model::onStart()   { LOG_INFO("called\n"); }
void Model::onResume()  { requestItems(); }
void Model::onSuspend() { LOG_INFO("called\n"); }
void Model::onStop()    { LOG_INFO("called\n"); }

bool Model::customMessageHandler(SDK::MessageBase* msg)
{
    switch (msg->getType()) {
        case CustomMessage::ITEM: {
            auto* m = static_cast<CustomMessage::Item*>(msg);
            if (modelListener) {
                modelListener->onItem(m->index, m->count, m->label, m->state, m->action);
            }
        } break;

        case CustomMessage::ACK: {
            auto* m = static_cast<CustomMessage::Ack*>(msg);
            if (modelListener) {
                modelListener->onAck(m->index, m->seq, m->ok != 0);
            }
        } break;

        case CustomMessage::BRIDGE: {
            auto* m = static_cast<CustomMessage::Bridge*>(msg);
            if (modelListener && m->known) {
                modelListener->onBridge(m->online != 0);
            }
        } break;

        default:
            break;
    }
    return true;
}
