#include "capstone.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    using namespace hft;
    using namespace hft::capstone;

    SpscRingBuffer q(8);
    ClientOrder a{1, Side::Buy, hft::capstone::OrderType::Market, 0, 3, 10};
    assert(q.push(a));
    ClientOrder b{};
    assert(q.pop(b));
    assert(b.id == 1 && b.qty == 3 && q.size() == 0);
    assert(q.capacity() == 8);
    for (std::uint64_t i=1;i<=8;++i) assert(q.push(ClientOrder{i,Side::Buy,hft::capstone::OrderType::Market,0,1,i}));
    assert(!q.push(ClientOrder{99,Side::Buy,hft::capstone::OrderType::Market,0,1,99}));
    for (int i=0;i<8;++i) assert(q.pop(b));
    assert(!q.pop(b));

    auto ticks = generate_ticks(1000, 7);
    const std::string path = "capstone_test_market.bin";
    BinaryMarketData::write(path, ticks);
    auto loaded = BinaryMarketData::read(path);
    assert(loaded.size() == ticks.size());
    assert(loaded[123].sequence == ticks[123].sequence);
    std::filesystem::remove(path);

    const std::string bad_path = "capstone_test_bad.bin";
    BinaryMarketData::write(bad_path, ticks);
    { std::fstream f(bad_path, std::ios::in | std::ios::out | std::ios::binary); f.seekg(-1, std::ios::end); char c{}; f.read(&c,1); f.seekp(-1,std::ios::end); c ^= 1; f.write(&c,1); }
    bool corrupted=false; try {(void)BinaryMarketData::read(bad_path);} catch (...) {corrupted=true;} assert(corrupted);
    std::filesystem::remove(bad_path);

    // Risk: quantity, market-notional and projected-position checks.
    RiskGateway risk(10, 5, 10'000);
    std::string reason;
    ClientOrder too_big{2,Side::Buy,hft::capstone::OrderType::Market,0,6,1};
    assert(!risk.check(too_big,0,100,300,reason) && reason=="order quantity limit");
    ClientOrder market_notional{3,Side::Buy,hft::capstone::OrderType::Market,0,5,1};
    assert(!risk.check(market_notional,0,100,3000,reason) && reason=="notional limit");
    ClientOrder flips{4,Side::Buy,hft::capstone::OrderType::Market,0,5,1};
    assert(!risk.check(flips,8,100,200,reason) && reason=="position limit");

    // L1 exchange: market orders consume only available displayed size.
    SimulatedExchange ex;
    MarketTick t{1,1,100,102,4,3,101};
    ex.update_reference_book(t);
    ClientOrder buy{10,Side::Buy,hft::capstone::OrderType::Market,0,5,2};
    auto ev=ex.submit(buy);
    assert(ev.size()==2 && ev[0].type==EventType::Trade && ev[0].trade->maker_id==0 && ev[0].trade->quantity==3 && ev[1].type==EventType::Rejected);
    assert(ex.best_ask_qty()==0);

    // Limit order becomes marketable on a later reference update and receives a fill.
    ClientOrder lim{11,Side::Buy,hft::capstone::OrderType::Limit,101,2,3};
    auto nofill=ex.submit(lim); assert(nofill.empty());
    auto later=ex.update_reference_book(MarketTick{2,2,99,100,5,5,99});
    bool got=false; for(const auto&e:later) if(e.type==EventType::Trade && e.trade && e.trade->maker_id==0){got=true;assert(e.trade->quantity==2);} assert(got);

    // Locked reference markets should not self-match external liquidity during refresh.
    SimulatedExchange locked;
    locked.update_reference_book(MarketTick{1,1,100,100,5,5,100});
    auto locked_buy=locked.submit(ClientOrder{20,Side::Buy,hft::capstone::OrderType::Market,0,2,2});
    auto locked_sell=locked.submit(ClientOrder{21,Side::Sell,hft::capstone::OrderType::Market,0,3,3});
    assert(locked_buy.size()==1 && locked_buy[0].trade && locked_buy[0].trade->price==100 && locked_buy[0].trade->maker_id==0);
    assert(locked_sell.size()==1 && locked_sell[0].trade && locked_sell[0].trade->price==100 && locked_sell[0].trade->maker_id==0);
    assert(locked.best_ask_qty()==3 && locked.best_bid_qty()==2);

    MeanReversionStrategy strategy(10, 1.0, 0.5, 5);
    TradingStack stack(1'000'000, RiskLimits{20, 5, 1'000'000});
    auto metrics = stack.run(ticks, strategy, true);
    assert(metrics.ticks == 1000);
    assert(metrics.final_equity > 0);
    assert(metrics.latency.end_to_end.count() == 1000);
    assert(metrics.sequence_gaps == 0 && metrics.sequence_out_of_order == 0);

    // Partial fill must not make strategy believe it owns the full target.
    auto partial_ticks=ticks;
    partial_ticks[20].bid_qty=0; partial_ticks[20].ask_qty=1;
    partial_ticks[21].bid_qty=100; partial_ticks[21].ask_qty=100;
    TradingStack stack2(1'000'000, RiskLimits{20,5,1'000'000});
    MeanReversionStrategy s2(2,0.01,0.01,5);
    auto mm=stack2.run(partial_ticks,s2,false);
    assert(mm.final_equity>0);

    std::cout << "capstone tests: PASS\n";
}
