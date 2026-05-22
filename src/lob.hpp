// lob.hpp -- public interface of the limit-order-book engine.
//
// Design summary
// --------------
//   - Bids in std::map<Price, Level, std::greater<>>  (best bid = begin())
//   - Asks in std::map<Price, Level>                  (best ask = begin())
//   - Each Level holds total_qty + std::list<Order> (FIFO time priority)
//   - OrderId -> location stored in an unordered_map for O(1) cancel
//
// Complexity (n = number of resting orders, k = price levels)
//   add_limit (non-crossing) : O(log k)              -- map insert / lookup
//   cancel                   : O(1) lookup, O(1) splice/erase
//   match against m levels   : O(m)
//   best_bid / best_ask      : O(1)  (map::begin is constant time)
//
// Why integer prices?  HFT exchanges quote in ticks.  Using int64 ticks
// keeps comparisons exact and removes any FP rounding pathology in matching.

#pragma once

#include <cstdint>
#include <list>
#include <map>
#include <optional>
#include <ostream>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lob {

using OrderId  = std::uint64_t;
using Price    = std::int64_t;    // integer ticks
using Quantity = std::int64_t;

enum class Side : std::uint8_t { Bid = 0, Ask = 1 };

constexpr Side opposite(Side s) noexcept {
    return s == Side::Bid ? Side::Ask : Side::Bid;
}

constexpr std::string_view to_string(Side s) noexcept {
    return s == Side::Bid ? "BID" : "ASK";
}

struct Order {
    OrderId  id;
    Side     side;
    Price    price;
    Quantity qty;        // remaining (post-match) quantity
};

struct Fill {
    OrderId  resting_id;     // order that was on the book
    OrderId  aggressor_id;   // order that crossed
    Price    price;          // taker pays the maker price (price improvement convention)
    Quantity qty;
};

class Book {
public:
    Book() = default;

    // Non-copyable, non-movable for simplicity (book owns iterators into its lists)
    Book(const Book&)            = delete;
    Book& operator=(const Book&) = delete;

    // --- Mutating operations ----------------------------------------------

    // Submit a limit order.  If marketable (crosses the book), matches against
    // the resting opposite side FIFO at each price level.  Any remaining
    // quantity rests on the book.  Returns the list of fills generated.
    //
    // Precondition: id must be unique across the lifetime of the book.
    std::vector<Fill> add_limit(OrderId id, Side side, Price price, Quantity qty);

    // Submit a market order.  Walks the opposite side from top.  If insufficient
    // liquidity, partially fills (no resting).  Returns fills.
    std::vector<Fill> market_order(OrderId id, Side side, Quantity qty);

    // Cancel a resting order by id.  Returns true if found and removed.
    bool cancel(OrderId id);

    // --- Read-only queries ------------------------------------------------

    std::optional<Price> best_bid() const noexcept;
    std::optional<Price> best_ask() const noexcept;
    std::optional<double> mid() const noexcept;      // (bb + ba) / 2  or nullopt
    std::optional<Price>  spread() const noexcept;   // ba - bb        or nullopt

    Quantity volume_at(Side side, Price price) const noexcept;
    std::size_t order_count() const noexcept { return id_to_loc_.size(); }
    std::size_t level_count(Side side) const noexcept;

    // Pretty-print top-of-book to `depth` levels per side
    void print(std::ostream& os, std::size_t depth = 10) const;

private:
    struct Level {
        Quantity            total_qty = 0;
        std::list<Order>    orders;        // FIFO: front == oldest (highest priority)
    };

    // Bids: best (highest price) first.
    std::map<Price, Level, std::greater<Price>> bids_;
    // Asks: best (lowest price) first.
    std::map<Price, Level>                      asks_;

    // O(1) cancel.  We store side+price+list-iterator (list iterators are
    // stable across other list modifications -- this is the linchpin of the
    // design).
    struct OrderLoc {
        Side                          side;
        Price                         price;
        std::list<Order>::iterator    it;
    };
    std::unordered_map<OrderId, OrderLoc> id_to_loc_;

    // --- internal helpers -------------------------------------------------

    template <class BookSide>
    std::vector<Fill> match_against(BookSide& opposing, OrderId aggressor_id,
                                    Side aggressor_side, Price limit_price,
                                    Quantity& remaining);

    void rest_order(Order o);
};

}  // namespace lob
