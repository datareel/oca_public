# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA object classes, shared with oca_prod (cpp/oca_db/FORMAT.md). A JSONL row is
{"class", "event_id", "parent", <common members>, <the class's members>, "narrative"}; a key that is not a member is
refused by name. Types: i64, flag (true / false / null), f64 (NaN = not available), string, list (strings),
numbers (f64 list), reference (the target's event id).

Market classes (ids 1-5) are FORMAT.md's. The CIP run (20-26) and learning (40-43) classes are proposed here and sent
to oca_prod; their CSV-derived members are the CIP and trader output columns, lower case (Product -> product_id), so
a new output column is caught as an unknown member until both sides add it.
"""

COMMON = [('time_us', 'i64'), ('node', 'string'), ('src', 'string'), ('src_off', 'i64')]
TYPES = ('i64', 'flag', 'f64', 'string', 'list', 'numbers', 'reference')
DATABASES = {'market': (1, 19), 'cip': (20, 39), 'learn': (40, 59), 'news': (60, 79), 'news_learn': (80, 89),
             'patterns': (90, 99), 'forecast': (100, 109), 'regression': (110, 119), 'realtime': (120, 139),
             'journal': (140, 159), 'settings': (160, 169)}


class Class:
    def __init__(self, cid, name, database, parent, members):
        lo, hi = DATABASES[database]
        if not lo <= cid <= hi:
            raise ValueError('%s: class id %d outside %s %d-%d' % (name, cid, database, lo, hi))
        for m, t in members:
            if t not in TYPES:
                raise ValueError('%s.%s: unknown type %s' % (name, m, t))
        self.id, self.name, self.database, self.parent = cid, name, database, parent
        self.members = list(members)
        self.types = dict(COMMON + list(members) + [('narrative', 'string')])

    def keys(self):
        return ['class', 'event_id', 'parent'] + [m for m, _ in COMMON] + [m for m, _ in self.members] + ['narrative']


def csv_members(columns, strings=(), flags=(), lists=()):
    """Members from CSV column names: lower case, Product -> product_id; f64 unless named a string / flag / list."""
    out = []
    for c in columns:
        name = 'product_id' if c == 'Product' else c.lower()
        t = 'string' if c in strings else 'flag' if c in flags else 'list' if c in lists else 'f64'
        out.append((name, t))
    return out


def member_name(column):
    return 'product_id' if column == 'Product' else column.lower()


PRODUCT_MEMBERS = [('product_id', 'string'), ('symbol', 'string'), ('name', 'string'), ('quote', 'string'),
                   ('price', 'f64'), ('change_24h_pct', 'f64'), ('volume_24h', 'f64'), ('quote_volume_24h', 'f64'),
                   ('volume_change_24h_pct', 'f64'), ('status', 'string'), ('trading_disabled', 'flag'),
                   ('cancel_only', 'flag'), ('limit_only', 'flag'), ('post_only', 'flag'), ('new', 'flag'),
                   ('base_increment', 'f64'), ('quote_increment', 'f64'), ('base_min_size', 'f64'), ('source', 'string')]

# CIP output columns (oca_cip pipeline / daytrade CSVs)
SCAN_COLUMNS = ['Product', 'CIP_Score', 'Action', 'Direction', 'Side', 'Close', 'Change_1h', 'Change_4h', 'Change_24h',
                'RVOL', 'ATR_Pct', 'RSI_14', 'ADX_14', 'Peak_Text', 'Entry', 'Stop', 'Target_1', 'Target_2', 'Reasons',
                'Activity_Score', 'Setup_Score', 'Direction_Score', 'As_Of', 'Prev_Close', 'Change_7d', 'High_24h',
                'Low_24h', 'Quote_Volume_24h', 'Avg_Day_Quote_Volume', 'ATR_14', 'ADR_Pct', 'Plus_DI', 'Minus_DI',
                'PSAR', 'SAR_Trend', 'SAR_Flip_Bars', 'MACD', 'MACD_Signal', 'MACD_Hist', 'MACD_Hist_Prev',
                'MACD_Cross_Bars', 'EMA_9', 'EMA_20', 'VWAP_Day', 'High_7d', 'Low_7d', 'Breakout', 'High_30d',
                'Low_30d', 'Close_Location', 'Daily_Trend', 'Name', 'Symbol', 'New_Listing', 'Volume_Change_24h',
                'Vote_SAR', 'Vote_MACD', 'Vote_EMA', 'Vote_VWAP', 'Vote_RSI', 'Vote_DI', 'Vote_Day', 'Dist_30d_High',
                'Score_Volume', 'Score_Move', 'Score_Range', 'Score_Peak', 'Score_SAR', 'Score_MACD', 'Score_Trend',
                'Score_Breakout', 'Score_Liquidity', 'Risk_Per_Unit', 'Runup_P50', 'Runup_P70', 'Runup_P85',
                'Runup_P95', 'Dip_P40', 'Dip_P75', 'Dip_P90', 'Profile_Days', 'Profile_Busy_Days', 'Candles_Source',
                'Pre_Score', 'Volume_Rank']
SCAN_STRINGS = ('Product', 'Action', 'Direction', 'Side', 'Peak_Text', 'Reasons', 'As_Of', 'Breakout', 'Daily_Trend',
                'Name', 'Symbol', 'Candles_Source')
SCAN_FLAGS = ('New_Listing',)
PICK_COLUMNS = ['DT_Rank', 'Trading_Day', 'Product', 'Symbol', 'Name', 'Day_Trade_Score', 'Collapse_Risk',
                'Reference_Price', 'Entry_Style', 'Entry_Style_Note', 'Buy_Start', 'Add_Price', 'Stop_Exit',
                'Average_Entry', 'Sell_Target_1', 'Sell_Target_2', 'Sell_Target_3', 'Sell_Target_4', 'Gain_To_Peak_Pct',
                'Gain_To_T2_From_Average_Pct', 'Risk_From_Average_Pct', 'Reward_Risk', 'Resistance', 'Warnings',
                'Exit_Rules', 'Entry_Window', 'Peak_State', 'Peak_Start_How', 'Peak_End_How', 'Peak_Hours_Left',
                'Peak_Hours_Until', 'Weekend', 'Size_Factor', 'Close', 'Change_1h', 'Change_4h', 'Change_24h', 'RVOL',
                'Quote_Volume_24h', 'Volume_Rank', 'ATR_Pct', 'ADR_Pct', 'RSI_14', 'Spread_Pct', 'Bid_Depth_2pct',
                'Ask_Depth_2pct', 'Runup_P50', 'Runup_P70', 'Runup_P85', 'Runup_P95', 'Dip_P40', 'Dip_P75', 'Dip_P90',
                'Profile_Days', 'Reasons', 'DT_Move', 'DT_Volume', 'DT_Momentum', 'DT_Peak', 'DT_Setup',
                'DT_Liquidity', 'DT_Catalyst', 'DT_Penalty', 'Direction', 'Daily_Trend', 'ATR_14', 'Candles_Source']
PICK_STRINGS = ('Trading_Day', 'Product', 'Symbol', 'Name', 'Collapse_Risk', 'Entry_Style', 'Entry_Style_Note',
                'Warnings', 'Exit_Rules', 'Entry_Window', 'Peak_State', 'Reasons', 'Direction', 'Daily_Trend',
                'Candles_Source')
PICK_FLAGS = ('Weekend',)
BLOCK_COLUMNS = ['DT_Rank', 'Trading_Day', 'Product', 'Block', 'Start', 'End', 'In_Peak', 'Buy', 'Stop', 'Sell_1',
                 'Sell_2', 'Dip_P40', 'Dip_P90', 'Runup_P50', 'Runup_P80', 'Block_Days']
BLOCK_STRINGS = ('Trading_Day', 'Product', 'Block')
BLOCK_FLAGS = ('In_Peak',)
OUTCOME_COLUMNS = ['DT_Rank', 'Trading_Day', 'Product', 'Day_Trade_Score', 'Collapse_Risk', 'Entry_Style', 'Outcome',
                   'Net_Pct', 'Net_Dollars', 'Fees', 'Invested', 'Entry_Mode', 'Exit_Mode', 'Average_Entry',
                   'Exit_Reason', 'Targets_Hit', 'Max_Up_Pct', 'Max_Down_Pct', 'Reference_Price', 'Buy_Start',
                   'Add_Price', 'Stop_Exit', 'Sell_Target_1', 'Sell_Target_4', 'Entry_Window', 'Day_Open', 'Day_High',
                   'Day_Low', 'Day_Close', 'Bars', 'Why', 'Predicted_Peak_Pct', 'Hit_Target_1', 'Stopped', 'Entered']
OUTCOME_STRINGS = ('Trading_Day', 'Product', 'Collapse_Risk', 'Entry_Style', 'Outcome', 'Entry_Mode', 'Exit_Mode',
                   'Exit_Reason', 'Entry_Window', 'Why')
OUTCOME_FLAGS = ('Hit_Target_1', 'Stopped', 'Entered')
TRADE_COLUMNS = ['Day', 'Product', 'Entry', 'Exit_Mode', 'Result', 'Net', 'Net_Pct', 'Fees', 'Cost', 'Avg_Buy',
                 'Avg_Sell', 'Exits']
TRADE_STRINGS = ('Day', 'Product', 'Entry', 'Exit_Mode', 'Result', 'Exits')

CLASSES = {}


def _add(*args):
    c = Class(*args)
    if c.name in CLASSES or c.id in {x.id for x in CLASSES.values()}:
        raise ValueError('class %s / id %d defined twice' % (c.name, c.id))
    CLASSES[c.name] = c


# ---- market (FORMAT.md) ----
_add(1, 'MarketDay', 'market', None, [('day', 'string'), ('weekend', 'flag'), ('products', 'i64'), ('source', 'string')])
_add(2, 'CoinDay', 'market', 'MarketDay', PRODUCT_MEMBERS + [
    ('day_open', 'f64'), ('day_high', 'f64'), ('day_low', 'f64'), ('day_close', 'f64'), ('day_volume', 'f64'),
    ('day_quote_volume', 'f64')])
_add(3, 'CandleSet', 'market', 'CoinDay', [('product_id', 'string'), ('granularity', 'string'), ('source', 'string'),
                                          ('start', 'numbers'), ('open', 'numbers'), ('high', 'numbers'),
                                          ('low', 'numbers'), ('close', 'numbers'), ('volume', 'numbers')])
_add(4, 'BookSnapshot', 'market', 'CoinDay', [
    ('product_id', 'string'), ('best_bid', 'f64'), ('best_ask', 'f64'), ('mid', 'f64'), ('spread_pct', 'f64'),
    ('bid_depth_0.5pct_usd', 'f64'), ('ask_depth_0.5pct_usd', 'f64'), ('bid_depth_2pct_usd', 'f64'),
    ('ask_depth_2pct_usd', 'f64'), ('source', 'string'), ('bid_px', 'numbers'), ('bid_sz', 'numbers'),
    ('ask_px', 'numbers'), ('ask_sz', 'numbers')])
_add(5, 'PeakProfile', 'market', 'CoinDay', [
    ('product_id', 'string'), ('days', 'i64'), ('threshold', 'f64'), ('n', 'numbers'), ('quote_volume', 'numbers'),
    ('range_pct', 'numbers'), ('ret_pct', 'numbers'), ('up_frac', 'numbers'), ('vol_index', 'numbers'),
    ('range_index', 'numbers'), ('activity', 'numbers'), ('window_start_how', 'numbers'),
    ('window_end_how', 'numbers'), ('window_hours', 'numbers'), ('window_activity', 'numbers'),
    ('window_ret_pct', 'numbers'), ('window_up_frac', 'numbers'), ('windows', 'list')])

# ---- CIP run (proposed) ----
_add(20, 'CipDay', 'cip', None, [('day', 'string'), ('weekend', 'flag'), ('flatten_time', 'string')])
_add(21, 'CipRun', 'cip', 'CipDay', [
    ('stamp', 'string'), ('generated', 'string'), ('trading_day', 'string'), ('core', 'string'),
    ('analyzed', 'i64'), ('picks', 'i64'), ('session', 'string'), ('sessions', 'list'), ('btc_price', 'f64'),
    ('btc_change_24h', 'f64'), ('fear_greed', 'f64'), ('fear_greed_label', 'string'), ('market_peak', 'string'),
    ('market_peak_state', 'string')])
_add(22, 'ScanRow', 'cip', 'CipRun', csv_members(SCAN_COLUMNS, SCAN_STRINGS, SCAN_FLAGS))
_add(23, 'ListPick', 'cip', 'CipRun', csv_members(PICK_COLUMNS, PICK_STRINGS, PICK_FLAGS) + [('scan', 'reference')])
_add(24, 'BlockLevel', 'cip', 'ListPick', csv_members(BLOCK_COLUMNS, BLOCK_STRINGS, BLOCK_FLAGS))
_add(25, 'PickOutcome', 'cip', 'CipDay', csv_members(OUTCOME_COLUMNS, OUTCOME_STRINGS, OUTCOME_FLAGS)
     + [('pick', 'reference')])

# ---- learning: the trader record (proposed) ----
_add(40, 'TradeDay', 'learn', None, [('day', 'string'), ('weekend', 'flag')])
_add(41, 'TradeBook', 'learn', 'TradeDay', [
    ('api', 'string'), ('mode', 'string'), ('core', 'string'), ('start_cash', 'f64'), ('trades', 'i64'),
    ('wins', 'i64'), ('net', 'f64'), ('fees', 'f64'), ('flattened', 'flag')])
_add(42, 'Trade', 'learn', 'TradeBook', csv_members(TRADE_COLUMNS, TRADE_STRINGS) + [('n', 'i64'), ('pick', 'reference')])
_add(43, 'Fill', 'learn', 'Trade', [
    ('client_order_id', 'string'), ('product_id', 'string'), ('leg', 'string'), ('side', 'string'),
    ('order_type', 'string'), ('purpose', 'string'), ('filled_qty', 'f64'), ('filled_price', 'f64'), ('fee', 'f64'),
    ('fill_time', 'string')])
_add(44, 'Lesson', 'learn', 'Trade', [('product_id', 'string'), ('result', 'string'), ('net', 'f64'),
                                     ('tags', 'list')])


# ---- news (proposed) ----
_add(60, 'NewsDay', 'news', None, [('day', 'string'), ('items', 'i64'), ('sources', 'list')])
_add(61, 'NewsItem', 'news', 'NewsDay', [
    ('item_id', 'string'), ('source', 'string'), ('kind', 'string'), ('item_time', 'string'), ('title', 'string'),
    ('url', 'string'), ('products', 'list'), ('tone', 'string'), ('weight', 'i64'), ('tags', 'list')])
_add(62, 'HotEntry', 'news', 'NewsDay', [
    ('product_id', 'string'), ('as_of', 'string'), ('items', 'i64'), ('bearish', 'i64'), ('bullish', 'i64'),
    ('net', 'i64'), ('tags', 'list'), ('last_title', 'string'), ('last_time', 'string')])

# ---- news learning (proposed) ----
_add(80, 'NewsLearnDay', 'news_learn', None, [('day', 'string'), ('cases', 'i64')])
_add(81, 'RunnerCase', 'news_learn', 'NewsLearnDay', [
    ('product_id', 'string'), ('direction', 'string'), ('move_pct', 'f64'), ('items_before', 'i64'),
    ('tones', 'list'), ('tags', 'list'), ('titles', 'list'), ('first_item_time', 'string')])


# ---- patterns (proposed) ----
_add(90, 'PatternDay', 'patterns', None, [('day', 'string'), ('detections', 'i64')])
_add(91, 'PatternDetection', 'patterns', 'PatternDay', [
    ('setup', 'string'), ('product_id', 'string'), ('bar_time', 'string'), ('entry', 'f64'), ('stop', 'f64'),
    ('target', 'f64'), ('atr', 'f64'), ('vwap', 'f64'), ('regime', 'string'), ('note', 'string')])
_add(92, 'PatternOutcome', 'patterns', 'PatternDetection', [
    ('ret_4h', 'f64'), ('ret_12h', 'f64'), ('mae', 'f64'), ('mfe', 'f64'), ('first', 'string')])


# ---- forecast (oca_prod's proposal, adopted as is) ----
_add(100, 'ForecastDay', 'forecast', None, [('day', 'string'), ('forecasts', 'i64'), ('model_fit_date', 'string')])
_add(101, 'ForecastRun', 'forecast', 'ForecastDay', [
    ('stamp', 'string'), ('trading_day', 'string'), ('core', 'string'), ('regime', 'string'),
    ('btc_change_24h', 'f64'), ('model_format', 'i64'), ('model', 'string')])
_add(102, 'Forecast', 'forecast', 'ForecastRun', [
    ('product_id', 'string'), ('price', 'f64'), ('sigma', 'f64'), ('hours_to_flat', 'f64'), ('pick', 'reference')])
_add(103, 'ForecastHorizon', 'forecast', 'Forecast', [
    ('horizon', 'string'), ('hours', 'f64'), ('head', 'string'), ('q10', 'f64'), ('q25', 'f64'), ('q50', 'f64'),
    ('q75', 'f64'), ('q90', 'f64'), ('log_q', 'numbers')])
_add(104, 'ForecastScore', 'forecast', 'ForecastHorizon', [
    ('actual', 'f64'), ('ret', 'f64'), ('interval', 'f64'), ('interval_base', 'f64'), ('in80', 'flag'),
    ('in50', 'flag'), ('scored_time', 'string')])


# ---- realtime events (proposed): the 24/7 event stream of a day, OSA's realtime days for crypto ----
_add(120, 'RealtimeDay', 'realtime', None, [('day', 'string'), ('events', 'i64')])
_add(121, 'MarketEvent', 'realtime', 'RealtimeDay', [
    ('product_id', 'string'), ('event_time', 'string'), ('kind', 'string'), ('price', 'f64'), ('change_pct', 'f64'),
    ('value', 'f64'), ('note', 'string')])
_add(122, 'TraderEvent', 'realtime', 'RealtimeDay', [
    ('api', 'string'), ('mode', 'string'), ('core', 'string'), ('event_time', 'string'), ('event', 'string'),
    ('product_id', 'string'), ('client_order_id', 'string'), ('detail', 'string')])
_add(123, 'ServiceStatus', 'realtime', 'RealtimeDay', [
    ('service', 'string'), ('event_time', 'string'), ('job', 'string'), ('state', 'string'), ('rc', 'i64'),
    ('seconds', 'f64'), ('detail', 'string')])

# ---- journal (proposed): refusals, missed winners and the daily scorecard ----
_add(140, 'JournalDay', 'journal', None, [('day', 'string'), ('mode', 'string'), ('core', 'string')])
_add(141, 'Refusal', 'journal', 'JournalDay', [
    ('product_id', 'string'), ('reason', 'string'), ('first_time', 'string'), ('count', 'i64')])
_add(142, 'Missed', 'journal', 'JournalDay', [
    ('product_id', 'string'), ('outcome', 'string'), ('net_pct', 'f64'), ('why_not', 'string'), ('pick', 'reference')])
_add(143, 'Scorecard', 'journal', 'JournalDay', [
    ('trades', 'i64'), ('wins', 'i64'), ('net', 'f64'), ('fees', 'f64'), ('refused', 'i64'), ('missed_wins', 'i64'),
    ('picks_won', 'i64'), ('picks', 'i64'), ('top_reasons', 'list')])
_add(144, 'LossReview', 'journal', 'JournalDay', [
    ('product_id', 'string'), ('side', 'string'), ('entry_style', 'string'), ('exit_plan', 'string'),
    ('entry_time', 'string'), ('exit_time', 'string'), ('avg_entry', 'f64'), ('avg_exit', 'f64'), ('net', 'f64'),
    ('net_pct', 'f64'), ('btc_move_pct', 'f64'), ('regime', 'string'), ('weekend', 'flag'), ('causes', 'list'),
    ('news_count', 'i64'), ('final', 'flag'), ('review', 'string')])

# ---- settings history (proposed) ----
_add(160, 'SettingsDay', 'settings', None, [('day', 'string')])
_add(161, 'SettingsSnapshot', 'settings', 'SettingsDay', [
    ('file', 'string'), ('sha1', 'string'), ('text', 'string'), ('snap_time', 'string')])
_add(162, 'SettingsChange', 'settings', 'SettingsSnapshot', [
    ('file', 'string'), ('key', 'string'), ('old', 'string'), ('new', 'string')])


def check_row(row):
    """Raise ValueError unless the row is a valid JSONL object of its class; return the class."""
    cls = CLASSES.get(row.get('class'))
    if cls is None:
        raise ValueError('unknown class %r' % row.get('class'))
    unknown = [k for k in row if k not in cls.types and k not in ('class', 'event_id', 'parent')]
    if unknown:
        raise ValueError('%s: not members: %s' % (cls.name, ', '.join(unknown)))
    if not row.get('event_id'):
        raise ValueError('%s: no event_id' % cls.name)
    if (cls.parent is None) != (not row.get('parent')):
        raise ValueError('%s %s: parent %s' % (cls.name, row['event_id'], 'not allowed' if cls.parent is None
                                                else 'missing'))
    for k, v in row.items():
        t = cls.types.get(k)
        if t is None or v is None:
            continue
        ok = {'i64': lambda x: isinstance(x, int) and not isinstance(x, bool),
              'flag': lambda x: isinstance(x, bool),
              'f64': lambda x: isinstance(x, (int, float)) and not isinstance(x, bool),
              'string': lambda x: isinstance(x, str), 'reference': lambda x: isinstance(x, str),
              'list': lambda x: isinstance(x, list) and all(isinstance(i, str) for i in x),
              'numbers': lambda x: isinstance(x, list) and all(i is None or (isinstance(i, (int, float))
                                                                and not isinstance(i, bool)) for i in x)}[t]
        if not ok(v):
            raise ValueError('%s.%s: %r is not %s' % (cls.name, k, v, t))
    return cls
