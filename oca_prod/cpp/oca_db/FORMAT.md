# OCA object databases: formats (shared with oca_public)

Every OCA database (market, CIP run, learning, news, news learning, patterns, forecast, regression) is a DataReel 7.5
object database built on this layer, one database day per OCA day (the US Eastern calendar day). The design is
osa_prod's news object layer made generic. Replication is off (owner 11/18). Every integer is little endian.

## Where things are

| Path | What | Kept |
|---|---|---|
| `$OCA_DATA/db/<database>/oodb/YYYY/MM/DD/` | one day's database | forever (rebuildable from its export) |
| `$OCA_DATA/db/<database>/export/YYYY/MM/DD.txt` | the day's text export, then `DD.v2.txt` ... when a later export differs | forever: the master copy |
| `$OCA_DATA/db/<database>/writer.lock` | one writer per database (flock) | - |

## One day (a DataReel POD)

| File | What |
|---|---|
| `objects.gxd` | the DayHead in the static area (512 bytes: magic `'OCNH'`, version, objects, last_seq, root, day[12], database[24]), then the objects |
| `by_event.btx` | index 0: FNV-64 of the event id -> object |
| `by_product.btx` | index 1: product_id (at most 16 bytes, e.g. `BTC-USD`) + time -> object; `subject` = class id. An object with a `products` list (NewsItem) is indexed under each of its coins: the News DB's by-symbol index |
| `by_class.btx` | index 2: class id (2 bytes, big endian) + time -> object |

Since format version 2 (11/20) every index key is 48 raw bytes that sort with memcmp: [0,16) the prefix (event hash, product id or class id, zero padded) | [16,24) event time in microseconds, big endian with the sign bit flipped | [24,32) sequence, big endian | [32] subject | [33,40) zero | [40,48) the object address, little endian. The first 40 bytes are the DataReel 7.5 Python `BTree(path, 40)` key, the last 8 its value. A day in an older version is refused: rebuild it from its export with automate/oca_db_rebuild.sh. oca_public's python/oca_db/writer.py writes the same files with the DataReel 7.5 Python module (automate/tests/db_writer_parity.py).
| `commit.bin` | the seqlock commit block (magic `'OCNC'`): generation (odd = a batch is writing), objects, last_seq, gxd_eof, heartbeat_us, writer_pid, day[12], root |
| `day.jnl` | the gxdJournal over the data file and the three index files (one batch = one transaction) |

An object is a `gxObjectHeader` (class id, object id = the day's sequence), then `ObjLinks` (56 bytes, magic `'OCNO'`:
body version, node, CRC-32 of the body, body length, body capacity, parent, next sibling, first child, last child),
then the body: u16 body version, the common members (`event_id`, `time_us`, `node`, `src`, `src_off`), the class's
members in order, and `narrative` last.

| Type | Body encoding | Export | JSON (oca_public) |
|---|---|---|---|
| i64 | 8 bytes | `name=12` | number |
| flag | i64: 1 yes, 0 no, -1 not set | `name=1` | `true` / `false` / `null` |
| f64 | 8 bytes, NaN = not available (never 0) | `name=1.2345` (17 significant digits), `nan` | number, `NaN` or `null` |
| string | u32 length + bytes | `name="..."` (`\\ \" \t \n \r` escaped) | string |
| list | u32 count + strings | `name=["a","b"]` | array of strings |
| numbers | u32 count + f64s | `name=[1,2,nan]` | array of numbers (`NaN` / `null` = not available) |
| reference | i64 address + event id | local id, `@<event id>`, or `-` | the target's event id |

## The text export

```
# oca-db-export 1 database=market day=2026-11-17 objects=7
<lid> <parent lid or 0> <Class> v=<body version> event_id="..." time_us=... node=... src="..." src_off=-1 <members> narrative="..."
...
# checksum crc32=<8 hex of every line before this one> lines=<objects>
```

Lines are in tree order (a parent before its children). An import refuses a file with no checksum line, a checksum
that does not match, a different object count, an unknown class, or a parent that is not before its child. A day
exported, imported and exported again is byte-equal (`--check` proves it).

## JSONL from oca_public

One JSON object per line, `json.dumps(..., allow_nan=True)` (NaN is read as not available):

    {"class": "CoinDay", "event_id": "market:2026-11-19:coin:BTC-USD", "parent": "market:2026-11-19", "product_id": "BTC-USD", ...}

- `class` is the class name below, `parent` the parent's event id (the day's root has none). The other keys are the
  class's member names exactly; a key that is not a member is refused by name (so a rename is caught).
- A member left out keeps its default: NaN for a number, -1 for a flag, "" for a string.
- An object whose event id is already in the day is skipped, so an import can be run again.

The market database also reads oca_public's bar cache directly (`oca_market_db --import-cache`, below).

## Class ids (never reused)

| Ids | Database |
|---|---|
| 1-19 | market |
| 20-39 | CIP run |
| 40-59 | learning (trader record) |
| 60-79 | news |
| 80-89 | news learning |
| 90-99 | patterns |
| 100-109 | forecast |
| 110-119 | regression |

## The market database (`cpp/oca_market_db`)

| Id | Class | Parent | Event id | Members (after the common ones) |
|---|---|---|---|---|
| 1 | MarketDay | none | `market:<day>` | day, weekend (flag), products, source |
| 2 | CoinDay | MarketDay | `market:<day>:coin:<product_id>` | the PRODUCT record: product_id, symbol, name, quote, price, change_24h_pct, volume_24h, quote_volume_24h, volume_change_24h_pct, status, trading_disabled, cancel_only, limit_only, post_only, new (flags), base_increment, quote_increment, base_min_size, source; the OCA day's bar: day_open, day_high, day_low, day_close, day_volume, day_quote_volume |
| 3 | CandleSet | CoinDay | `market:<day>:candles:<product_id>:<GRANULARITY>` | product_id, granularity (ONE_MINUTE ... ONE_DAY), source, start (Unix seconds), open, high, low, close, volume (number lists) |
| 4 | BookSnapshot | CoinDay | `market:<day>:book:<product_id>:<HHMMSS ET>` | the BOOK record: product_id, best_bid, best_ask, mid, spread_pct, bid_depth_0.5pct_usd, ask_depth_0.5pct_usd, bid_depth_2pct_usd, ask_depth_2pct_usd, source; bid_px, bid_sz, ask_px, ask_sz (top levels, optional) |
| 5 | PeakProfile | CoinDay | `market:<day>:peak:<product_id>` | product_id, days, threshold; the 168 hour-of-week buckets (0 = Mon 00:00 ET): n, quote_volume, range_pct, ret_pct, up_frac, vol_index, range_index, activity; the windows: window_start_how, window_end_how, window_hours, window_activity, window_ret_pct, window_up_frac, windows (labels) |

`--import-cache` reads `$OCA_DATA/var/oca_market/candles/<GRANULARITY>/<day>/<PRODUCT>.jsonl` (CANDLE rows),
`books/<day>/<PRODUCT>.jsonl` (BOOK rows) and `products/<day>.jsonl` (PRODUCT rows that oca_public's
BarStore.save_products appends per snapshot; the last row of a product wins). The day bar comes from the finest granularity cached.

## The spec databases (`cpp/bin/oca_db`, classes from oca_public's spec.py)

| Ids | Database | Classes (parent) |
|---|---|---|
| 20-25 | cip | CipDay; CipRun (CipDay); ScanRow, ListPick (CipRun; ListPick.scan = its ScanRow); BlockLevel (ListPick); PickOutcome (CipDay; pick = the ListPick) |
| 40-44 | learn | TradeDay; TradeBook (TradeDay); Trade (TradeBook); Fill, Lesson (Trade) |
| 60-62 | news | NewsDay; NewsItem, HotEntry (NewsDay) |
| 80-81 | news_learn | NewsLearnDay; RunnerCase (NewsLearnDay) |
| 90-92 | patterns | PatternDay; PatternDetection (PatternDay); PatternOutcome (PatternDetection) |

`oca_db --classes` lists every member and its type. The members are generated (`cpp/oca_db/gen_spec.py`) from the
shared spec, so a column either side adds is refused by name until both add it. JSONL `node` may be the node's name
(oca_public writes it so): it is stored as the node id of that name.
