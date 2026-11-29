#include "session/command_mailbox.hpp"

#include <utility>

namespace vegaflow::session {

CommandMailbox::CommandMailbox(std::function<void()> wake, CommandMailboxOptions options)
    : wake_(std::move(wake)), options_(options) {}

CommandMailbox::~CommandMailbox() { Close(); }

ipc::Response CommandMailbox::Rejected(const ipc::Request& request, ipc::Reject why) {
    ipc::Response r;
    r.request_id = request.request_id;
    r.op = request.op;
    r.ok = false;
    r.reason = why;
    return r;
}

ipc::Response CommandMailbox::Handle(const ipc::Request& request) {
    auto entry = std::make_shared<Entry>();
    entry->request = request;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (closed_) return Rejected(request, ipc::Reject::Refused);
        if (queue_.size() >= options_.max_depth) return Rejected(request, ipc::Reject::LimitReached);
        queue_.push_back(entry);
        ++inside_;  // counted from here to the return: Close() and the destructor wait for it
    }
    if (wake_) wake_();

    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, options_.timeout, [&] { return entry->state == State::Done || closed_; });
    ipc::Response result;
    if (entry->state == State::Done) {
        result = std::move(entry->response);
    } else if (entry->state == State::Queued) {
        // Timed out or closed before the loop took it: it must never run.
        entry->state = State::Abandoned;
        for (auto it = queue_.begin(); it != queue_.end(); ++it) {
            if (*it == entry) { queue_.erase(it); break; }
        }
        result = Rejected(request, closed_ ? ipc::Reject::Refused : ipc::Reject::LimitReached);
    } else {
        // Running: the loop thread is executing it and will finish; its real result is better than a refusal.
        cv_.wait(lock, [&] { return entry->state == State::Done || closed_; });
        result = entry->state == State::Done ? std::move(entry->response) : Rejected(request, ipc::Reject::Refused);
    }
    --inside_;
    cv_.notify_all();  // Close() and the destructor wait for inside_ == 0
    return result;
}

void CommandMailbox::Drain(IpcHandler& real) {
    size_t budget;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        budget = queue_.size();
    }
    while (budget-- > 0) {
        std::shared_ptr<Entry> entry;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_ || queue_.empty()) return;
            entry = queue_.front();
            queue_.pop_front();
            if (entry->state != State::Queued) continue;  // abandoned
            entry->state = State::Running;
        }
        ipc::Response response;
        try {
            response = real.Handle(entry->request);
        } catch (...) {
            // The loop thread must survive a handler that throws, and the waiter must not stay in Running forever.
            response = Rejected(entry->request, ipc::Reject::Refused);
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            entry->response = std::move(response);
            entry->state = State::Done;
        }
        cv_.notify_all();
    }
}

void CommandMailbox::Close() {
    std::unique_lock<std::mutex> lock(mutex_);
    closed_ = true;
    cv_.notify_all();
    cv_.wait(lock, [&] { return inside_ == 0; });
}

size_t CommandMailbox::Inside() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return inside_;
}

size_t CommandMailbox::Pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

} // namespace vegaflow::session
