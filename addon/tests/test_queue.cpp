#include <thread>

#include "command_queue.hpp"
#include "test_util.hpp"

using namespace std::chrono_literals;
using cinebridge::CommandQueue;

TEST(queue_drain_keeps_order) {
    CommandQueue<int> q;
    for (int i = 0; i < 5; ++i) q.push(i);
    auto v = q.drain();
    CHECK(v.size() == 5);
    for (int i = 0; i < 5; ++i) CHECK(v[i] == i);
    CHECK(q.size() == 0);
    CHECK(q.drain().empty());
}

TEST(queue_rejects_when_full) {
    CommandQueue<int> q(2);
    CHECK(q.push(1));
    CHECK(q.push(2));
    CHECK(!q.push(3));
    CHECK(q.drain().size() == 2);
    CHECK(q.push(4));
}

TEST(queue_expire_only_old_items) {
    CommandQueue<int> q;
    const auto t0 = CommandQueue<int>::Clock::now();
    q.push(1, t0);
    q.push(2, t0 + 1500ms);
    auto expired = q.expire(2000ms, t0 + 2100ms);
    CHECK(expired.size() == 1 && expired[0] == 1);
    CHECK(q.size() == 1);
    auto rest = q.drain();
    CHECK(rest.size() == 1 && rest[0] == 2);
}

TEST(queue_concurrent_producers) {
    CommandQueue<int> q(100000);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&q] { for (int i = 0; i < 1000; ++i) q.push(i); });
    size_t total = 0;
    for (int i = 0; i < 50; ++i) { total += q.drain().size(); std::this_thread::sleep_for(1ms); }
    for (auto& t : threads) t.join();
    total += q.drain().size();
    CHECK(total == 4000);
}
