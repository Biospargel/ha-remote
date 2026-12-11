/**
 ******************************************************************************
 * @file    ModelListener.hpp
 * @brief   Events the Model raises towards the active screen.
 ******************************************************************************
 */
#ifndef MODEL_LISTENER_HPP
#define MODEL_LISTENER_HPP

#include <cstdint>

class Model;

class ModelListener
{
public:
    ModelListener() : model(nullptr) {}
    virtual ~ModelListener() = default;
    void bind(Model* m) { model = m; }

    /// One list entry from the service (also sent again when its state changes).
    virtual void onItem(int index, int count, const char* label, const char* state, const char* action) {}
    /// The service has written command `seq` for item `index` (ok = file write worked).
    virtual void onAck(int index, int seq, bool ok) {}

    /// The bridge on the computer came online or went away.
    virtual void onBridge(bool online) {}

protected:
    Model* model;
};

#endif // MODEL_LISTENER_HPP
