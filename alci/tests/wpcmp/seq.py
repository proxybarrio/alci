# The keys both word processors get, in this order, on a text opened at its
# start: two pages down, a line down, the line's end, three letters, Enter,
# Backspace; three pages up, Home, three letters, Enter, Backspace at the
# start. Scan codes of the XT keyboard (the keypad's PgDn, End...).
from box import latency
def k(*c): return lambda bb: bb.press(*c, hold=20)
def run(b, K, res):
    L = lambda a: latency(b, a, key=K)
    res['pgdn1'] = L(k(0x51))
    res['pgdn2'] = L(k(0x51))
    res['down'] = L(k(0x50))
    res['end'] = L(k(0x4f))
    res['mid_a1'] = L(k(0x1e)); res['mid_a2'] = L(k(0x30)); res['mid_a3'] = L(k(0x2e))
    res['mid_enter'] = L(k(0x1c))
    res['mid_bksp'] = L(k(0x0e))
    res['pgup1'] = L(k(0x49)); res['pgup2'] = L(k(0x49)); res['pgup3'] = L(k(0x49))
    res['home'] = L(k(0x47))
    res['start_a1'] = L(k(0x1e)); res['start_a2'] = L(k(0x30)); res['start_a3'] = L(k(0x2e))
    res['start_enter'] = L(k(0x1c))
    res['start_bksp'] = L(k(0x0e))
