// F6.3c unit tests: CommandMailbox hands each pipe request from the pipe thread to the daemon-loop thread and back.
// Real threads, a handler that records who ran what. Called by tests/test_main.cpp; see tests/test_support.hpp.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "session/command_mailbox.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using namespace vegaflow;
using namespace std::chrono_literals;

ipc::Request Req(uint32_t id) {
    ipc::Request r;
    r.request_id = id;
    r.op = ipc::Op::GetStatus;
    return r;
}

// Echoes the id and remembers the order and the thread that ran each request.
class RecordingHandler final : public IpcHandler {
public:
    ipc::Response Handle(const ipc::Request& request) override {
        std::lock_guard<std::mutex> lock(m);
        ran.push_back(request.request_id);
        threads.insert(std::this_thread::get_id());
        ipc::Response r;
        r.request_id = request.request_id;
        r.op = request.op;
        r.ok = true;
        r.body = {static_cast<uint8_t>(request.request_id & 0xFF)};
        return r;
    }
    std::mutex m;
    std::vector<uint32_t> ran;
    std::set<std::thread::id> threads;
};

bool WaitUntil(const std::function<bool()>& cond, std::chrono::milliseconds limit = 3000ms) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!cond()) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

} // namespace

void Test179() {
    using session::CommandMailbox;

    { // 1. a request is answered by the real handler, run on the thread that calls Drain
        std::atomic<int> wakes{0};
        CommandMailbox box([&] { ++wakes; });
        RecordingHandler real;
        ipc::Response got;
        std::thread pipe([&] { got = box.Handle(Req(7)); });
        const bool woke = WaitUntil([&] { return wakes.load() >= 1; });
        box.Drain(real);
        pipe.join();
        RecordResult(woke && got.ok && got.request_id == 7 && got.body.size() == 1 && got.body[0] == 7 &&
                         real.ran == std::vector<uint32_t>{7} && real.threads.count(std::this_thread::get_id()) == 1,
                     "Test 179.1: Handle wakes the loop, Drain runs the request on its own thread and delivers the answer");
    }
    { // 2. FIFO order
        CommandMailbox box([] {}, {8, 5000ms});
        RecordingHandler real;
        std::vector<std::thread> pipes;
        std::vector<ipc::Response> got(5);
        for (uint32_t i = 0; i < 5; ++i) {
            pipes.emplace_back([&, i] { got[i] = box.Handle(Req(100 + i)); });
            // Each one is queued before the next starts, so the arrival order is known.
            WaitUntil([&] { return box.Pending() >= i + 1; });
        }
        box.Drain(real);
        for (auto& t : pipes) t.join();
        bool all_ok = true;
        for (uint32_t i = 0; i < 5; ++i) all_ok = all_ok && got[i].ok && got[i].request_id == 100 + i;
        RecordResult(all_ok && real.ran == std::vector<uint32_t>{100, 101, 102, 103, 104},
                     "Test 179.2: requests run in arrival order and each one gets its own answer");
    }
    { // 3. timeout: LimitReached, and the abandoned request never runs, not even by a later Drain
        CommandMailbox box([] {}, {8, 40ms});
        RecordingHandler real;
        const auto t0 = std::chrono::steady_clock::now();
        const ipc::Response got = box.Handle(Req(1));
        const auto waited = std::chrono::steady_clock::now() - t0;
        box.Drain(real);
        RecordResult(!got.ok && got.reason == ipc::Reject::LimitReached && got.request_id == 1 && waited >= 30ms &&
                         waited < 2000ms && real.ran.empty(),
                     "Test 179.3: nobody drains -> LimitReached after the timeout and the request never runs");
    }
    { // 4. full queue: the 9th answers LimitReached at once and is not queued
        CommandMailbox box([] {}, {8, 5000ms});
        RecordingHandler real;
        std::vector<std::thread> pipes;
        std::vector<ipc::Response> got(8);
        for (uint32_t i = 0; i < 8; ++i) pipes.emplace_back([&, i] { got[i] = box.Handle(Req(i + 1)); });
        const bool full = WaitUntil([&] { return box.Pending() == 8; });
        const auto t0 = std::chrono::steady_clock::now();
        const ipc::Response ninth = box.Handle(Req(99));
        const auto waited = std::chrono::steady_clock::now() - t0;
        box.Drain(real);
        for (auto& t : pipes) t.join();
        bool all_ok = true;
        for (const auto& g : got) all_ok = all_ok && g.ok;
        bool no99 = true;
        for (uint32_t id : real.ran) no99 = no99 && id != 99;
        RecordResult(full && !ninth.ok && ninth.reason == ipc::Reject::LimitReached && waited < 1000ms && all_ok &&
                         real.ran.size() == 8 && no99,
                     "Test 179.4: queue of 8 full -> the 9th answers LimitReached at once, the 8 queued still run");
    }
    { // 5. many threads, Drain running at the same time: every request answered exactly once, with its own id
        constexpr uint32_t kThreads = 6, kPer = 40;
        std::atomic<int> wakes{0};
        CommandMailbox box([&] { ++wakes; }, {8, 5000ms});
        RecordingHandler real;
        std::atomic<bool> stop{false};
        std::thread loop([&] {
            while (!stop.load()) { box.Drain(real); std::this_thread::sleep_for(100us); }
            box.Drain(real);
        });
        std::atomic<uint32_t> ok{0}, limited{0}, wrong{0};
        std::vector<std::thread> pipes;
        for (uint32_t t = 0; t < kThreads; ++t) {
            pipes.emplace_back([&, t] {
                for (uint32_t i = 0; i < kPer; ++i) {
                    const uint32_t id = t * 1000 + i + 1;
                    const ipc::Response r = box.Handle(Req(id));
                    if (r.request_id != id) ++wrong;
                    else if (r.ok) ++ok;
                    else if (r.reason == ipc::Reject::LimitReached) ++limited;
                    else ++wrong;
                }
            });
        }
        for (auto& t : pipes) t.join();
        stop = true;
        loop.join();
        std::set<uint32_t> unique(real.ran.begin(), real.ran.end());
        RecordResult(wrong == 0 && ok + limited == kThreads * kPer && unique.size() == real.ran.size() && real.ran.size() == ok &&
                         ok > 0,
                     "Test 179.5: 6 threads x 40 requests with a concurrent Drain -> each answered once, none run twice",
                     std::to_string(ok.load()) + " ok, " + std::to_string(limited.load()) + " limited, " + std::to_string(wrong.load()) + " wrong");
    }
    { // 6. Close wakes the waiters with Refused, rejects new requests, and Drain after Close runs nothing
        CommandMailbox box([] {}, {8, 10000ms});
        RecordingHandler real;
        ipc::Response a, b;
        std::thread t1([&] { a = box.Handle(Req(1)); });
        std::thread t2([&] { b = box.Handle(Req(2)); });
        const bool queued = WaitUntil([&] { return box.Pending() == 2; });
        const auto t0 = std::chrono::steady_clock::now();
        box.Close();
        t1.join();
        t2.join();
        const auto waited = std::chrono::steady_clock::now() - t0;
        const ipc::Response late = box.Handle(Req(3));
        box.Drain(real);
        RecordResult(queued && !a.ok && a.reason == ipc::Reject::Refused && !b.ok && b.reason == ipc::Reject::Refused &&
                         !late.ok && late.reason == ipc::Reject::Refused && waited < 2000ms && real.ran.empty(),
                     "Test 179.6: Close wakes the waiters with Refused, refuses new requests and nothing runs afterwards");
    }
    { // 7. a request that is already running when its timeout passes still gets its real answer
        CommandMailbox box([] {}, {8, 100ms});
        struct Slow final : IpcHandler {
            ipc::Response Handle(const ipc::Request& q) override {
                started = true;
                std::this_thread::sleep_for(400ms);
                ipc::Response r; r.request_id = q.request_id; r.op = q.op; return r;
            }
            std::atomic<bool> started{false};
        } real;
        ipc::Response got;
        std::thread pipe([&] { got = box.Handle(Req(5)); });
        WaitUntil([&] { return box.Pending() == 1; });
        box.Drain(real);  // takes it at once, then runs 400 ms, longer than the 100 ms timeout
        pipe.join();
        RecordResult(real.started && got.ok && got.request_id == 5,
                     "Test 179.7: a request already running at its timeout is answered with its real result, not LimitReached");
    }
}

} // namespace vftest
