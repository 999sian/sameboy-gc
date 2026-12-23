#!/usr/bin/env python3
# SPDX-License-Identifier: WTFPL
"""Derive SameBoy GC's Game Boy-rate VI timing records (formats custom, custom-m, hdcustom).

    python3 tools/vi_custom_timings.py          # print the C records for vi_rice.c (third_party/open-gameboy-player/frontend/video/)
    python3 tools/vi_custom_timings.py --table  # print a summary with refresh rates

Each record is a stock libogc-rice record (BSD 3-clause licence; NTSC or HD60) retimed so that the
VI field rate comes as close as possible to the Game Boy's 2^22 / 70224 = 59.7275 Hz.
The field rate of a record is

    rate = C / (hlw * nhlines)

where C = 13.5 MHz for standard (15 kHz / 720-line HD) records and 27 MHz for enhanced
(31 kHz) records with their usual VI clock, hlw is the half-line width in VI clocks and
nhlines the number of half-lines per field. This is the model of libogc-rice's
VIDEO_GetRetraceRate, documented in the GBI notes (07-video-implementation.md, sections
1.3 and 1.4). No values were taken from GBI.

Rules
-----
* Search space. custom: any nhlines within 4 lines (8 half-lines) of the stock count,
  with the same parity (odd for interlaced, even otherwise); hlw is the nearest integer
  for the target rate, and must stay within 1 % of stock (the line rate a TV or scaler
  expects). custom-m: hlw within 1 of stock (line rate within about 0.25 %
  of NTSC, for scalers that need it) and any nhlines of the same parity. hdcustom:
  as custom, from hd60. Pick the smallest rate error; ties prefer the smaller hlw change.
* Vertical. A field is 3*equ + prb + 2*acv + psb half-lines (true for every stock record).
  The active area (acv), equalisation (equ) and post-blanking (psb) are kept, so the
  half-lines gained or lost go to pre-blanking: prbOdd/prbEven += dn. The burst-blanking
  ends be1..be4 track the end of the field (+= dn); the starts bs1..bs4 are unchanged.
* Horizontal. A line grows by 2*dh samples (dh = new hlw - stock hlw). To keep the
  720-sample picture centred, the active start hbe moves by dh, so half the extra time
  goes to each porch. The sync width hsy and the colour burst window hcs/hce are fixed
  times after the sync edge, so they are unchanged. hbs is only used by a libogc-rice
  debug check of the right edge, which does not move; it is unchanged too.
* size2x (VI_STEREO) records are the matching non-size2x record with every horizontal
  field doubled, as in libogc-rice's own size2x records; hsy saturates at 127 (7-bit field).
"""
import sys

FIELDS = 'equ acv prbOdd prbEven psbOdd psbEven bs1 bs2 bs3 bs4 be1 be2 be3 be4 nhlines hlw hsy hcs hce hbs hbe'.split()

# Stock records from libogc-rice video.c video_timing[] (BSD 3-clause licence).
STOCK = {
    0:  (0x06,0x00F3, 0x0014,0x0015,0x0001,0x0000, 0x0C,0x0D,0x0C,0x0D, 0x0208,0x0207,0x0208,0x0207, 0x020D,0x01AD, 0x40,0x47,0x69, 0x019D,0x007A),  # NTSC INT
    1:  (0x06,0x00F3, 0x0016,0x0016,0x0000,0x0000, 0x0C,0x0C,0x0C,0x0C, 0x0208,0x0208,0x0208,0x0208, 0x020E,0x01AD, 0x40,0x47,0x69, 0x019D,0x007A),  # NTSC DS
    8:  (0x06,0x01E6, 0x003A,0x003B,0x0001,0x0000, 0x18,0x19,0x18,0x19, 0x040E,0x040D,0x040E,0x040D, 0x0419,0x01AD, 0x40,0x47,0x69, 0x019D,0x007A),  # NTSC ENH-INT
    9:  (0x0C,0x01E6, 0x002A,0x002A,0x0000,0x0000, 0x18,0x18,0x18,0x18, 0x040E,0x040E,0x040E,0x040E, 0x041A,0x01AD, 0x40,0x47,0x69, 0x019D,0x007A),  # NTSC PROG
    25: (0x05,0x0168, 0x000F,0x000F,0x0000,0x0000, 0x19,0x19,0x19,0x19, 0x02E9,0x02E9,0x02E9,0x02E9, 0x02EE,0x012C, 0x0F,0x14,0x36, 0x011A,0x0066),  # HD60 DS
    31: (0x0A,0x021C, 0x0010,0x0010,0x0000,0x0000, 0x28,0x28,0x28,0x28, 0x0460,0x0460,0x0460,0x0460, 0x0466,0x0190, 0x10,0x15,0x37, 0x018B,0x004B),  # HD60 PROG
}

GB_HZ = 2**22 / 70224

def rec(t):
    return dict(zip(FIELDS, t))

def rate(r, clk):
    return clk / (r['hlw'] * r['nhlines'])

def retime(base, clk, mode):
    b = rec(STOCK[base])
    n0, h0 = b['nhlines'], b['hlw']
    best = None
    if mode == 'm':
        cands = []
        for h in (h0 - 1, h0, h0 + 1):
            n = round(clk / (GB_HZ * h))
            for nn in (n - 1, n, n + 1):
                if nn % 2 == n0 % 2:
                    cands.append((h, nn))
    else:
        cands = []
        for nn in range(n0 - 8, n0 + 9):
            if nn % 2 == n0 % 2:
                h = round(clk / (GB_HZ * nn))
                if abs(h - h0) <= h0 // 100:
                    cands.append((h, nn))
    for h, nn in cands:
        err = abs(clk / (h * nn) - GB_HZ)
        key = (round(err, 9), abs(h - h0))
        if best is None or key < best[0]:
            best = (key, h, nn)
    _, h, n = best
    dn, dh = n - n0, h - h0
    r = dict(b)
    r['nhlines'], r['hlw'] = n, h
    r['prbOdd'] += dn; r['prbEven'] += dn
    for k in ('be1', 'be2', 'be3', 'be4'):
        r[k] += dn
    r['hbe'] += dh
    assert 3 * r['equ'] + r['prbOdd'] + 2 * r['acv'] + r['psbOdd'] == n
    assert 3 * r['equ'] + r['prbEven'] + 2 * r['acv'] + r['psbEven'] == n
    assert min(r['prbOdd'], r['prbEven']) > 0 and max(r[k] for k in ('be1', 'be2', 'be3', 'be4')) < n
    return r

def size2x(r):
    s = dict(r)
    for k in ('hlw', 'hcs', 'hce', 'hbs', 'hbe'):
        s[k] = 2 * r[k]
    s['hsy'] = min(2 * r['hsy'], 127)
    return s

STD, ENH = 13.5e6, 27e6

def build():
    """Records 48-67, in the order the selector in vi_rice.c expects."""
    c_int, c_ds = retime(0, STD, 'c'), retime(1, STD, 'c')
    m_int, m_ds = retime(0, STD, 'm'), retime(1, STD, 'm')
    c_ei, c_pr = retime(8, ENH, 'c'), retime(9, ENH, 'c')
    m_ei, m_pr = retime(8, ENH, 'm'), retime(9, ENH, 'm')
    h_ds, h_pr = retime(25, STD, 'c'), retime(31, ENH, 'c')
    out = [
        ('custom   INT', c_int, STD), ('custom   DS', c_ds, STD),
        ('custom-m INT', m_int, STD), ('custom-m DS', m_ds, STD),
        ('custom   ENH-INT', c_ei, ENH), ('custom   PROG', c_pr, ENH),
        ('custom-m ENH-INT', m_ei, ENH), ('custom-m PROG', m_pr, ENH),
    ]
    # size2x runs at the 54 MHz VI clock (27 MHz half-line clock, the maximum), so an
    # enhanced size2x record gives half the rate.
    out += [(name + ' S2x', size2x(r), ENH) for name, r, clk in out]
    out += [('hdcustom DS', h_ds, STD), ('hdcustom PROG', h_pr, ENH),
            ('hdcustom DS S2x', size2x(h_ds), ENH), ('hdcustom PROG S2x', size2x(h_pr), ENH)]
    return out

def cfmt(r):
    v = [r[f] for f in FIELDS]
    return ('{ 0x%02X,0x%04X, 0x%04X,0x%04X,0x%04X,0x%04X, 0x%02X,0x%02X,0x%02X,0x%02X, '
            '0x%04X,0x%04X,0x%04X,0x%04X, 0x%04X,0x%04X, 0x%02X,0x%02X,0x%02X, 0x%04X,0x%04X }') % tuple(v)

def check(path):
    """Compare STOCK with libogc-rice's video_timing[] (path to libogc-rice/libogc/video.c)."""
    import re
    src = open(path).read()
    i = src.index('} video_timing[] = {')
    body = src[i:src.index('};', i)]
    table = [tuple(int(x, 16) for x in re.findall(r'0x[0-9A-Fa-f]+', b)) for b in re.findall(r'\{([^{}]*)\}', body)]
    for k, v in STOCK.items():
        assert table[k] == v, 'stock record %d differs from %s' % (k, path)
    print('stock records match %s' % path, file=sys.stderr)

def main():
    if '--check' in sys.argv:
        check(sys.argv[sys.argv.index('--check') + 1])
    recs = build()
    if '--table' in sys.argv:
        print('GB rate %.5f Hz' % GB_HZ)
        for i, (name, r, clk) in enumerate(recs, 48):
            print('[%d] %-22s hlw %4d nhlines %4d  %.4f Hz  (err %+.4f)' %
                  (i, name, r['hlw'], r['nhlines'], rate(r, clk), rate(r, clk) - GB_HZ))
        return
    for i, (name, r, clk) in enumerate(recs, 48):
        print('\t/* [%d] %-18s %.4f Hz */ %s,' % (i, name, rate(r, clk), cfmt(r)))

if __name__ == '__main__':
    main()
