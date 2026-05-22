// demo.cpp -- small scripted demonstration of the LOB engine.

#include "lob.hpp"

#include <iostream>

using namespace lob;

static void show_fills(const std::vector<Fill>& fs, std::string_view label)
{
    if (fs.empty()) {
        std::cout << "  [" << label << "] no fills (order rests)\n";
        return;
    }
    std::cout << "  [" << label << "] " << fs.size() << " fill(s):\n";
    for (const auto& f : fs) {
        std::cout << "      " << f.qty << " @ " << f.price
                  << "  (taker=" << f.aggressor_id
                  << "  vs maker=" << f.resting_id << ")\n";
    }
}

int main()
{
    Book book;

    std::cout << "================================================================\n";
    std::cout << "  lob-engine demo -- single threaded matching\n";
    std::cout << "================================================================\n\n";

    // Build a small book: bids at 100, 99, 98 and asks at 101, 102, 103
    std::cout << "[1] Seed resting orders\n";
    book.add_limit(1, Side::Bid, 100, 50);
    book.add_limit(2, Side::Bid, 100, 30);   // adds to existing level (FIFO behind id 1)
    book.add_limit(3, Side::Bid,  99, 20);
    book.add_limit(4, Side::Bid,  98, 80);
    book.add_limit(5, Side::Ask, 101, 40);
    book.add_limit(6, Side::Ask, 102, 25);
    book.add_limit(7, Side::Ask, 103, 60);
    book.print(std::cout);

    // Cancel order 2 (the second-priority order at price 100)
    std::cout << "[2] Cancel order #2 (the 30 @ 100, behind the 50 @ 100)\n";
    bool ok = book.cancel(2);
    std::cout << "  cancel returned " << std::boolalpha << ok << "\n";
    book.print(std::cout);

    // Aggressive buy: walks one ask level
    std::cout << "[3] Limit buy 30 @ 101 (marketable, fills against ask side)\n";
    auto fills = book.add_limit(100, Side::Bid, 101, 30);
    show_fills(fills, "limit 100");
    book.print(std::cout);

    // Aggressive buy walking *multiple* levels
    std::cout << "[4] Limit buy 40 @ 103 (walks 101, 102, then partially 103)\n";
    fills = book.add_limit(101, Side::Bid, 103, 40);
    show_fills(fills, "limit 101");
    book.print(std::cout);

    // Market sell that walks bids
    std::cout << "[5] Market sell 60 (eats top bids until done)\n";
    fills = book.market_order(200, Side::Ask, 60);
    show_fills(fills, "market 200");
    book.print(std::cout);

    std::cout << "[done]  remaining open orders: " << book.order_count() << "\n";
}
