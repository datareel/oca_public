# feeds

Builders that turn OCA output files into database objects (oca_db.jsonl rows).

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| cip.py | a CIP run -> CipDay > CipRun > ScanRow, ListPick > BlockLevel; a validated day -> PickOutcome (references the ListPick) |
| learn.py | a day's trader ledger -> TradeDay > TradeBook > Trade > Fill, Lesson (tags: result, stopped, targets, flattened, exit mode); the shorts ledger too (mode virtual_futures) |
| news.py | oca_news's store -> NewsDay > NewsItem, HotEntry; the news learning cases -> NewsLearnDay > RunnerCase |
| patterns.py | oca_patterns detections -> PatternDay > PatternDetection > PatternOutcome |
| forecast.py | oca_cone cones of a CIP list -> ForecastDay > ForecastRun > Forecast > ForecastHorizon, and ForecastScore |
| journal.py | the trader ledger + validation + loss review -> JournalDay > Refusal (per product and reason), Missed (winning picks not traded), Scorecard, LossReview (144, one per losing trade) |
| realtime.py | product snapshots, ledgers and manager runs -> RealtimeDay > MarketEvent (moves, listings, status changes), TraderEvent, ServiceStatus |
| settings.py | settings files -> SettingsDay > SettingsSnapshot (on change) > SettingsChange (per key) |
