# Compares two lists of round-tripping characters ("U+XXXX hexbytes" lines), or a list with
# Microsoft's table (unicode.org WindowsBestFit/bestfitNNN.txt, the same round-trip rule).
# The first argument is the reference (Windows). Exit code 1 when a character is accepted by the
# second side only or maps to different bytes (the cases that would write wrong data).
# Usage: python -I cmp.py <reference: list or bestfitNNN.txt> <list or bestfitNNN.txt>
import sys

def bestfit(path):
    sec = ''; lead = 0; mb = {}; wc = {}
    for raw in open(path, 'rb').read().split(b'\n'):
        line = raw.decode('latin-1'); up = line.strip().upper(); kw = (up.split() or [''])[0]
        if kw == 'MBTABLE': sec = 'mb'; continue
        if kw == 'WCTABLE': sec = 'wc'; continue
        if kw == 'DBCSTABLE': sec = 'dbcs'; lead = int(up.split('0X')[1][:2], 16); continue
        # "0xe0 0xfc ;Lead Byte Range" lines of DBCSRANGE can sit between the DBCSTABLEs.
        if kw in ('CODEPAGE', 'CPINFO', 'DBCSRANGE', 'ENDCODEPAGE') or 'LEAD BYTE RANGE' in up: sec = ''; continue
        f = line.split(';')[0].split()
        if len(f) < 2: continue
        try: a = int(f[0], 16); b = int(f[1], 16)
        except ValueError: continue
        if sec == 'mb': mb[bytes([a])] = b
        elif sec == 'dbcs': mb[bytes([lead, a])] = b
        elif sec == 'wc': wc[a] = bytes([b >> 8, b & 255]) if b > 255 else bytes([b])
    return {u: b for u, b in wc.items() if u >= 0x80 and mb.get(b) == u}

def listing(path):
    out = {}
    for line in open(path, encoding='ascii'):
        if line.startswith('U+'):
            u, h = line.split(); out[int(u[2:], 16)] = bytes.fromhex(h)
    return out

load = lambda p: bestfit(p) if 'bestfit' in p else listing(p)  # either side can be Microsoft's table
ref = load(sys.argv[1])
other = load(sys.argv[2])
pua = lambda u: 0xE000 <= u <= 0xF8FF
only_ref = sorted(u for u in ref if u not in other)
only_other = sorted(u for u in other if u not in ref)
diff = sorted(u for u in ref if u in other and ref[u] != other[u])
fmt = lambda s: ' '.join('U+%04X' % u for u in s[:12]) + (' ...' if len(s) > 12 else '')
print('reference only: %d (outside the private use area %d: %s)' % (len(only_ref), len([u for u in only_ref if not pua(u)]), fmt([u for u in only_ref if not pua(u)])))
print('other only: %d [%s]' % (len(only_other), fmt(only_other)))
print('different bytes: %d [%s]' % (len(diff), fmt(diff)))
sys.exit(1 if only_other or diff else 0)
