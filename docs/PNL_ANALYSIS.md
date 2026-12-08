# PnL Analysis: Why the Current Strategy Loses Money

This document records the cost decomposition behind every published PnL figure. It exists because earlier revisions of this project modelled fees at 0.5 bps, roughly fifteen times below the cheapest realistic retail rate, which made every result look better than it was.

## 1. The fee floor

Binance Spot rates as of 2026-12-08, retrieved from https://www.binance.com/en/fee/schedule:

| Tier | 30-day volume | Maker | Taker | Maker with BNB | Taker with BNB |
|---|---|---|---|---|---|
| VIP0 (Regular) | under 1M USD | 10.0 bps | 10.0 bps | 7.5 bps | 7.5 bps |
| VIP1 | 1M USD | 9.0 bps | 10.0 bps | 6.75 bps | 7.5 bps |
| VIP3 | 20M USD | 4.0 bps | 6.0 bps | 3.0 bps | 4.5 bps |
| VIP5 | 150M USD | 2.5 bps | 3.1 bps | 1.875 bps | 2.325 bps |
| VIP9 | 4B USD | 1.1 bps | 2.3 bps | 0.825 bps | 1.725 bps |

There is no maker rebate on Binance Spot at any standard VIP tier. The lowest spot maker rate available to anyone is 1.1 bps at VIP9, which requires 4 billion USD of 30-day volume.

A solo project is realistically VIP0. The round-trip cost is therefore **15 bps with the BNB discount, 20 bps without**.

For comparison, Binance USD-M futures at VIP0 charge 2.0 bps maker and 5.0 bps taker, so a maker-both-sides round trip is **4 bps**. That is a five-fold cheaper venue and is the single most important structural fact for any future strategy work.

## 2. The demo strategy's edge

`apps/meridian.cpp` quotes a 2 bps band around a 240-event mean and trades a fixed 0.001 BTC.

Measured over the 50,747-event dataset (97 fills, 4,369.69 USDT of notional):

| Item | Value |
|---|---|
| Gross PnL | +1.1293 USDT |
| Gross edge | **2.58 bps of notional** |
| Fees at 7.5 bps | -3.2773 USDT |
| **Net PnL** | **-2.1717 USDT** |
| Break-even fee | 2.58 bps per side |

The strategy needs fees roughly three times cheaper than the best retail tier to break even. Fee sensitivity on the same run:

| Fee per side | Fees (USDT) | Net PnL (USDT) |
|---|---|---|
| 0.0 bps (rebate) | 0.00 | +1.13 |
| 2.0 bps | 0.87 | +0.26 |
| 5.0 bps | 2.18 | -1.06 |
| 7.5 bps (VIP0 + BNB) | 3.28 | -2.15 |
| 10.0 bps (VIP0) | 4.37 | -3.24 |

## 3. The horizon problem

Fees are charged per unit of notional, so they are independent of how long a position is held. The edge, however, scales with how far price moves while you hold. That ratio decides everything.

On the 100,000-event sample tape, the distribution of price moves by holding horizon:

| Hold (events) | Mean absolute move | 95th percentile | Share of windows above 15 bps |
|---|---|---|---|
| 200 | 1.54 bps | 3.86 bps | 0.00% |
| 1,000 | 4.11 bps | 8.67 bps | 0.18% |
| 2,000 | 6.47 bps | 13.37 bps | 2.09% |
| 5,000 | 10.96 bps | 22.05 bps | 30.49% |
| 10,000 | 17.30 bps | 35.09 bps | 58.37% |
| 20,000 | 25.18 bps | 59.78 bps | 68.13% |
| 40,000 | 38.79 bps | 79.65 bps | 75.01% |

**The largest 200-event move anywhere in the sample is 10 bps, which is below a 15 bps round trip.** A strategy trading at a 200-event horizon cannot be profitable, regardless of signal quality, because the maximum available gross move is smaller than the minimum available cost.

This is confirmed by the random-entry baseline in `strategy_benchmark`: 10,000 randomly timed trades, each held 200 events, produced **zero profitable outcomes** (95th percentile -11.73 bps, mean -14.84 bps). The null hypothesis loses money with certainty, which means any strategy measured at that horizon is being tested against an impossible bar.

The break-even horizon is about **10,000 events**, where the mean absolute move (17.3 bps) first exceeds the round-trip fee. Any strategy must therefore hold for at least that long, which caps the number of round trips at single digits over the whole sample.

## 4. What the baselines say

On the same 100,000-event tape with 7.5 bps per side:

| Baseline | Net result |
|---|---|
| Buy and hold (one round trip) | **+56.42 bps** (+56.42 USDT on 10,000) |
| Random entry, 200-event hold | -14.84 bps mean, 0% profitable |
| Market maker (current model) | -88.36 USDT on 10,000 events |

Buy and hold beats every strategy in this repository, because it pays the fee once instead of hundreds of times. That is not an argument for buy and hold as a strategy; it is a demonstration that trading frequency is currently the dominant term in the PnL equation.

## 5. The L2 validation correction

`validate_l2` previously reported `top_price_mismatch_fraction` of 0.989, which read as a catastrophic book failure. The metric was mislabelled: it counted mismatches across every compared level, not the top of book.

The metric now reports top-of-book (five levels per side) separately from full depth:

| Metric | Value |
|---|---|
| Top 5 levels mismatch | 0.879 |
| All levels mismatch | 0.989 |
| Mean absolute mid error | 2.54 USDT (about 0.6 bps) |
| Mean absolute spread error | 0.008 USDT |

The corrected figure is still high. The reconstructed book matches the real mid to within about 0.6 bps but disagrees on individual level prices, which means the seeded liquidity model is not a faithful reconstruction of level structure. **Market-maker fill simulation on the reconstructed book should be treated as illustrative, not as a validated backtest.** Use `--l2-depth` with a real depth CSV for results that can be trusted.

## 6. Conclusion

Every strategy in the repository is net negative after realistic fees. The cause is structural rather than a tuning error:

1. Spread capture on BTCUSDT spot is about 2 bps, while the fee floor is 15 bps round trip.
2. Trading horizons are far too short for the edge to exceed the fee.
3. The one venue where the arithmetic works, USD-M futures at 4 bps round trip, is not currently used.

Any change that does not address one of these three cannot produce a positive result, which is why the roadmap targets venue, horizon and fee tier before it targets signal quality.
