#include "session/command_mailbox.hpp"

#include <utility>

namespace vegaflow::session {

CommandMailbox::CommandMailbox(std::function<void()> wake, CommandMailboxOptions options)
    : wake_(std::move(wake)), options_(options) {}

CommandMailbox::~CommandMailbox() {
    Close();
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [&] { return inside_ == 0; });
}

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
        ++inside_;
    }
    if (wake_) wake_();

    std::unique_lock<std::mutex> lock(mutex_);
    const bool answered = cv_.wait_for(lock, options_.timeout, [&] { return entry->state == State::Done || closed_; });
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
        (void)answered;
    }
    --inside_;
    cv_.notify_all();  // the destructor may be waiting for inside_ == 0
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
        ipc::Response response = real.Handle(entry->request);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            entry->response = std::move(response);
            entry->state = State::Done;
        }
        cv_.notify_all();
    }
}

void CommandMailbox::Close() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
    }
    cv_.notify_all();
}

size_t CommandMailbox::Pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

} // namespace vegaflow::session
