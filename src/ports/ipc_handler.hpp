#pragma once
// Port: whoever answers the orders of the GUI<->daemon pipe. The pipe server (F6.3b) hands each decoded request to a
// handler and writes back its response; the handler decides, the server only moves bytes.
// Contract: Handle is called from ONE thread at a time (the server serializes the connections) and a handler may use state
// that belongs to that thread without locking it.

#include "model/ipc_protocol.hpp"

namespace vegaflow {

class IpcHandler {
public:
    virtual ~IpcHandler() = default;
    virtual ipc::Response Handle(const ipc::Request& request) = 0;
};

} // namespace vegaflow
