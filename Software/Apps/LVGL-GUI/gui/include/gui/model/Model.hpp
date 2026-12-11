/**
 ******************************************************************************
 * @file    Model.hpp
 * @brief   GUI-side state of HaRemote and its link to the kernel and service.
 ******************************************************************************
 */
#ifndef MODEL_HPP
#define MODEL_HPP

#include "SDK/Interfaces/IGuiLifeCycleCallback.hpp"
#include "SDK/Interfaces/ICustomMessageHandler.hpp"
#include "SDK/Kernel/Kernel.hpp"

class ModelListener;

class Model : public SDK::Interface::IGuiLifeCycleCallback,
              public SDK::Interface::ICustomMessageHandler
{
public:
    Model();

    /// The screen that receives model events. Exactly one is bound at a time.
    void bind(ModelListener* listener) { modelListener = listener; }

    /// Ask the service for the item list (answered with one Item message per entry).
    void requestItems();

    /// Ask the service to send the command of item `index` to Home Assistant.
    void trigger(int index);

    void exitApp();

protected:
    ModelListener*     modelListener;
    const SDK::Kernel& mKernel;

    void onStart() override;
    void onResume() override;
    void onSuspend() override;
    void onStop() override;

    bool customMessageHandler(SDK::MessageBase* msg) override;
};

#endif // MODEL_HPP
