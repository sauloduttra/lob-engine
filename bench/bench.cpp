// bench.cpp -- throughput benchmark for lob-engine.
//
// Generates a deterministic random order stream (mix of limit-adds and
// cancels) and replays it through the book, measuring ops/sec.
//
// Designed to be fair against the Python reference (bench.py): same seed,
// same op mix, same price/qty distributions.

#include "../src/lob.hpp"

#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

using namespace lob;

enum class Op : std::uint8_t { Add, Cancel };

struct Event {
    Op       op;
    OrderId  id;       // for Add: new id;  for Cancel: id to remove
    Side     side;     // unused for Cancel
    Price    price;
    Quantity qty;
};

static std::vector<Event> generate_events(std::size_t n, std::uint64_t seed)
{
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<int>  side_d(0, 1);
    std::uniform_int_distribution<int>  price_d(9'000, 11'000);   // ~ 2k ticks
    std::uniform_int_distribution<int>  qty_d(1, 100);
    std::uniform_int_distribution<int>  op_d(0, 3);               // 25% cancels

    std::vector<Event> events;
    events.reserve(n);
    std::vector<OrderId> live_ids;
    live_ids.reserve(n);
    OrderId next_id = 1;

    for (std::size_t i = 0; i < n; ++i) {
        const bool can_cancel = !live_ids.empty();
        const bool do_cancel  = can_cancel && (op_d(rng) == 0);

        if (do_cancel) {
            std::uniform_int_distribution<std::size_t> pick(0, live_ids.size() - 1);
            const std::size_t idx = pick(rng);
            const OrderId    id   = live_ids[idx];
            live_ids[idx] = live_ids.back();
            live_ids.pop_back();
            events.push_back(Event{Op::Cancel, id, Side::Bid, 0, 0});
        } else {
            const OrderId id = next_id++;
            const Side  s   = side_d(rng) == 0 ? Side::Bid : Side::Ask;
            const Price p   = price_d(rng);
            const Quantity q = qty_d(rng);
            live_ids.push_back(id);
            events.push_back(Event{Op::Add, id, s, p, q});
        }
    }
    return events;
}

int main(int argc, char** argv)
{
    std::size_t n = 1'000'000;
    if (argc > 1) n = std::stoull(argv[1]);

    std::printf("== lob-engine throughput benchmark ==\n");
    std::printf("  generating %zu events (seed=42, 25%% cancels)...\n", n);
    auto events = generate_events(n, 42);

    Book book;
    // Warm: replay a small subset first to get cache warm
    std::size_t warm_n = std::min<std::size_t>(10'000, events.size());
    for (std::size_t i = 0; i < warm_n; ++i) {
        const auto& e = events[i];
        if (e.op == Op::Add) book.add_limit(e.id, e.side, e.price, e.qty);
        else                 book.cancel(e.id);
    }

    // Time the full replay (re-create a fresh book)
    Book book2;
    auto t0 = std::chrono::high_resolution_clock::now();
    std::size_t adds = 0, cancels = 0;
    for (const auto& e : events) {
        if (e.op == Op::Add) {
            book2.add_limit(e.id, e.side, e.price, e.qty);
            ++adds;
        } else {
            book2.cancel(e.id);
            ++cancels;
        }
    }
    auto t1 = std::chrono::high_resolution_clock::now();

    const double secs = std::chrono::duration<double>(t1 - t0).count();
    const double ops_per_sec = events.size() / secs;
    const std::size_t resting = book2.order_count();

    std::printf("\n  events            : %zu  (adds=%zu, cancels=%zu)\n",
                events.size(), adds, cancels);
    std::printf("  time              : %.4f s\n", secs);
    std::printf("  throughput        : %.2f M ops/s\n", ops_per_sec / 1e6);
    std::printf("  avg latency       : %.1f ns/op\n", secs * 1e9 / events.size());
    std::printf("  resting at end    : %zu orders\n", resting);
    std::printf("  bid levels / ask  : %zu / %zu\n",
                book2.level_count(Side::Bid), book2.level_count(Side::Ask));

    return 0;
}
