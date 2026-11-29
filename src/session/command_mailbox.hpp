#pragma once
// F6.3c: the hand-over between the two threads of the daemon. The pipe server answers on ITS thread, but ControlSurface
// edits AppConfig, the memory manager and the CPU orchestrator that the daemon loop uses, and it is not thread-safe. So
// the pipe thread calls CommandMailbox::Handle, which queues the request, wakes the loop and waits for the answer; the
// loop thread calls Drain(real) on waking, which runs each queued request on the loop thread and delivers its answer.
//
// Rules: at most `max_depth` requests wait (a 9th is answered LimitReached at once); a request waits at most `timeout`
// (then LimitReached, and a request that was never started is marked abandoned and NEVER runs, not even in a later
// Drain); a request already running when its timeout passes is waited for and gets its real answer. Close() is the
// shutdown: it wakes everyone with Refused and refuses new requests; Drain after Close runs nothing.
// Thread-safe: one mutex and one condition variable; each entry is answered exactly once.

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>

#include "model/ipc_protocol.hpp"
#include "ports/ipc_handler.hpp"

namespace vegaflow::session {

struct CommandMailboxOptions {
    size_t max_depth = 8;
    std::chrono::milliseconds timeout{5000};
};

class CommandMailbox final : public IpcHandler {
public:
    // wake: called (outside the lock) after a request is queued; it must make the loop thread call Drain soon.
    explicit CommandMailbox(std::function<void()> wake, CommandMailboxOptions options = {});
    ~CommandMailbox() override;  // closes and waits for the threads still inside Handle
    CommandMailbox(const CommandMailbox&) = delete;
    CommandMailbox& operator=(const CommandMailbox&) = delete;

    // Pipe thread (any thread, concurrently).
    ipc::Response Handle(const ipc::Request& request) override;
    // Loop thread: runs every request queued at the time of the call, in arrival order, with `real`.
    void Drain(IpcHandler& real);
    // Shutdown (idempotent): see the rules above. It also WAITS until no thread is inside Handle, so the owner may destroy the
    // mailbox right after it (the pipe thread cannot be left holding a freed object); later calls are refused at once.
    void Close();
    // Threads currently inside Handle (diagnostics and tests).
    size_t Inside() const;
    // Requests waiting to be taken by Drain (diagnostics and tests).
    size_t Pending() const;

private:
    enum class State { Queued, Running, Done, Abandoned };
    struct Entry {
        ipc::Request request;
        ipc::Response response;
        State state = State::Queued;
    };
    static ipc::Response Rejected(const ipc::Request& request, ipc::Reject why);

    std::function<void()> wake_;
    CommandMailboxOptions options_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::shared_ptr<Entry>> queue_;
    bool closed_ = false;
    size_t inside_ = 0;  // threads inside Handle
};

} // namespace vegaflow::session
