// The anti-cheat service lookup is cached for a short time: a sweep over many PIDs opens the SCM once.

#include "detect/ttl_cache.hpp"
#include "../test_support.hpp"

namespace vftest {

void Test218() {
    using namespace std::chrono_literals;
    using vegaflow::TtlBoolCache;
    const auto t0 = TtlBoolCache::Clock::time_point{} + 100s;
    int calls = 0;
    bool answer = true;
    auto compute = [&] { ++calls; return answer; };

    TtlBoolCache cache(2s, 250ms);
    bool all_true = true;
    for (int i = 0; i < 50; ++i) all_true = all_true && cache.Get(t0 + std::chrono::milliseconds(i * 10), compute);
    RecordResult(all_true && calls == 1, "Test 218.1: 50 lookups inside the ttl -> one real query, same answer");

    answer = false;
    const bool still = cache.Get(t0 + 1999ms, compute);
    RecordResult(still && calls == 1, "Test 218.2: a true answer stands until ttl_true");

    const bool fresh = cache.Get(t0 + 2s, compute);
    RecordResult(!fresh && calls == 2, "Test 218.3: at ttl_true the query runs again and the new answer is used");

    answer = true;
    const bool f_old = cache.Get(t0 + 2s + 249ms, compute);
    RecordResult(!f_old && calls == 2, "Test 218.5: a false answer stands inside ttl_false");
    const bool f_new = cache.Get(t0 + 2s + 250ms, compute);
    RecordResult(f_new && calls == 3, "Test 218.6: a false answer is recomputed after ttl_false, not after ttl_true");

    const bool back = cache.Get(t0 + 1s, [&] { ++calls; return true; });
    RecordResult(back && calls == 4, "Test 218.4: a clock that went backwards recomputes instead of trusting the stamp");
}

} // namespace vftest
