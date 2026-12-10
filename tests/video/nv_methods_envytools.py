"""Generates vid_nv_methods.c: the methods each class has on each chip, from envytools' PGRAPH hardware tests.

ClassTest::subtests (hwtest/pgraph_mthd.cc) runs each method test of a class whose supported() holds on the chip,
at s_mthd + s_stride * i for i < s_num, and expects ILLEGAL_MTHD from every other method below 2000h but 0. The
script reads the tests as text: the class list of PGraphClassTests::classes (pgraph.cc), each class's mthds() list
(pgraph_class_*.cc), and each method test's constructor and supported() (pgraph_mthd.h, pgraph_class_*.cc).

Usage: python3 nv_methods_envytools.py ENVYTOOLS/hwtest > src/video/nvidia/vid_nv_methods.c
"""
import os
import re
import sys

CHIPS = {  # name: (card_type, chipset), as envytools' chipset_info
    'nv4': (4, 4), 'nv5': (4, 5), 'nv10': (0x10, 0x10), 'nv15': (0x10, 0x15), 'nv11': (0x10, 0x11),
}

# How PGRAPH takes the methods of these tests, beyond running them (their is_valid_mthd and emulate_mthd).
KINDS = {
    'MthdMissing': 'MISSING', 'MthdVeryMissing': 'MISSING', 'MthdState': 'MISSING',
    'MthdCtxChroma': 'CONTEXT', 'MthdCtxClip': 'CONTEXT', 'MthdCtxPattern': 'CONTEXT', 'MthdCtxRop': 'CONTEXT',
    'MthdCtxBeta': 'CONTEXT', 'MthdCtxBeta4': 'CONTEXT', 'MthdCtxSurf': 'CONTEXT', 'MthdCtxSurf2D': 'CONTEXT',
    'MthdOperation': 'OPERATION', 'MthdClipHv': 'CLIP', 'MthdPmTrigger': 'PERFMON', 'MthdPatch': 'PATCH',
}
SHORT = {'HARDWARE': 'HW', 'MISSING': 'MIS', 'CONTEXT': 'CTX', 'OPERATION': 'OP', 'CLIP': 'CLP', 'PERFMON': 'PM',
         'PATCH': 'PAT'}


def load(dirpath):
    src = {}
    for fn in sorted(os.listdir(dirpath)):
        if fn.endswith(('.cc', '.h')):
            with open(os.path.join(dirpath, fn), encoding='utf-8', errors='replace') as f:
                src[fn] = f.read()
    return src


def strip_comments(s):
    s = re.sub(r'//[^\n]*', '', s)
    return re.sub(r'/\*.*?\*/', '', s, flags=re.S)


def split_args(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '([{':
            depth += 1
        elif ch in ')]}':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def match_paren(s, i, open_ch, close_ch):
    depth = 0
    for j in range(i, len(s)):
        if s[j] == open_ch:
            depth += 1
        elif s[j] == close_ch:
            depth -= 1
            if depth == 0:
                return j
    raise ValueError('unbalanced at %d' % i)


CLASS_RE = re.compile(r'^class (\w+) : public (\w+) \{\n(.*?)^\};', re.M | re.S)


def parse_types(src):
    """Each method test type: its base, its constructor (inherited, or its parameters and its base's arguments) and
    its supported() expression."""
    types = {}
    for text in src.values():
        for m in CLASS_RE.finditer(text):
            name, base, body = m.group(1), m.group(2), m.group(3)
            t = {'base': base, 'ctor': None, 'supported': None}
            u = re.search(r'using (\w+)::\1;', body)
            if u:
                t['ctor'] = ('inherit', u.group(1))
            c = re.search(name + r'\(([^)]*)\)\s*:\s*(\w+)\((.*?)\)\s*(?:,|\{)', body, re.S)
            if c:
                params = [p.split()[-1].lstrip('&*') for p in split_args(c.group(1))]
                t['ctor'] = ('explicit', params, c.group(2), split_args(c.group(3)))
            s = re.search(r'bool supported\(\) override \{\s*return (.*?);\s*\}', body, re.S)
            if s:
                t['supported'] = ' '.join(s.group(1).split())
            types[name] = t
    for text in src.values():
        for m in re.finditer(r'^bool (\w+)::supported\(\) \{\s*return (.*?);\s*\}', text, re.M | re.S):
            if m.group(1) in types:
                types[m.group(1)]['supported'] = ' '.join(m.group(2).split())
    return types


def cond_py(c):
    c = c.replace('&&', ' and ').replace('||', ' or ')
    c = re.sub(r'!(?!=)', ' not ', c)
    c = re.sub(r'nv04_pgraph_is_(nv\w+)\(&chipset\)', r'is_\1', c)
    c = c.replace('chipset.card_type', 'card_type').replace('chipset.chipset', 'chipset')
    return re.sub(r'(0x[0-9a-fA-F]+|\d+)u\b', r'\1', c)


def env_for(card_type, chipset):
    # envytools' include/nvhw/pgraph.h
    return {
        'card_type': card_type, 'chipset': chipset,
        'is_nv11p': chipset > 0x10 and chipset != 0x15,
        'is_nv15p': chipset > 0x10,
        'is_nv17p': chipset >= 0x17 and chipset != 0x1a and card_type < 0x20,
        'is_nv25p': False, 'is_nv44p': False,
    }


def ev(expr, env):
    m = re.fullmatch(r'(.+?)\s*\?\s*(.+?)\s*:\s*(.+)', expr.strip())
    if m:
        return ev(m.group(2), env) if ev(m.group(1), env) else ev(m.group(3), env)
    return eval(cond_py(expr), {'__builtins__': {}}, env)


def run_body(s, env):
    """The items a mthds() or classes() body returns: its statements are vector initialisations, inserts, returns,
    if/else chains and int declarations."""
    res, i = [], 0
    while True:
        i = re.compile(r'\s*').match(s, i).end()
        if i >= len(s) or s.startswith('return res;', i):
            return res
        m = re.compile(r'(?:std::vector<\w+ \*> res = |return |res\.insert\(res\.(?:end|begin)\(\), )\{').match(s, i)
        if m:
            j = match_paren(s, m.end() - 1, '{', '}')
            res += [x for x in split_args(s[m.end():j]) if x]
            i = re.compile(r'\s*\)?\s*;').match(s, j + 1).end()
            if s.startswith('return', m.start()):
                return res
            continue
        m = re.compile(r'int \w+ = [^;]*;').match(s, i)
        if m:
            i = m.end()
            continue
        m = re.compile(r'if\s*\(').match(s, i)
        if not m:
            raise ValueError('unparsed: ' + s[i:i + 120])
        taken = False
        while True:
            j = match_paren(s, m.end() - 1, '(', ')')
            k = s.index('{', j)
            e = match_paren(s, k, '{', '}')
            if not taken and ev(s[m.end():j], env):
                res += run_body(s[k + 1:e], env)
                taken = True
            i = e + 1
            m = re.compile(r'\s*else\s+if\s*\(').match(s, i)
            if m:
                continue
            m = re.compile(r'\s*else\s*\{').match(s, i)
            if m:
                e = match_paren(s, m.end() - 1, '{', '}')
                if not taken:
                    res += run_body(s[m.end():e], env)
                i = e + 1
            break


def new_item(item):
    m = re.match(r'new (\w+)\((.*)\)$', item.strip(), re.S)
    if not m:
        raise ValueError('item: ' + item)
    return m.group(1), split_args(m.group(2))


def single(args, env):
    """SingleMthdTest(opt, seed, name, trapbit, cls, mthd, num = 1, stride = 4)."""
    a = args + [None] * 8
    return (int(ev(a[5], env)), int(ev(a[6], env)) if a[6] else 1, int(ev(a[7], env)) if a[7] else 4,
            int(ev(a[3], env)))


def mthd_range(types, tname, args, env):
    ctor = types[tname]['ctor']
    if ctor is None:
        return single(args, env)
    if ctor[0] == 'inherit':
        return single(args, env) if ctor[1] == 'SingleMthdTest' else mthd_range(types, ctor[1], args, env)
    _, params, base, bargs = ctor
    local = dict(zip(params, args))
    mapped = [local.get(b, b) for b in bargs]
    return single(mapped, env) if base == 'SingleMthdTest' else mthd_range(types, base, mapped, env)


def supported(types, tname, env):
    while tname in types:
        if types[tname]['supported']:
            return bool(ev(types[tname]['supported'], env))
        tname = types[tname]['base']
    return True


def kind(types, tname, env):
    while tname in types:
        if tname in KINDS:
            if KINDS[tname] == 'CLIP' and env['card_type'] >= 0x10:
                return 'HARDWARE'  # MthdClipHv::is_valid_mthd: card_type >= 0x10 || DEBUG_3 bit 25
            if KINDS[tname] == 'PATCH' and env['chipset'] >= 5:
                return 'MISSING'  # MthdPatch::emulate_mthd: MISSING_HW from chipset 5 on
            return KINDS[tname]
        tname = types[tname]['base']
    return 'HARDWARE'


def class_bodies(src):
    bodies = {}
    for fn, text in src.items():
        if fn.startswith('pgraph_class_'):
            for m in re.finditer(r'^std::vector<SingleMthdTest \*> (\w+)::mthds\(\) \{', text, re.M):
                bodies[m.group(1)] = strip_comments(text[m.end():match_paren(text, m.end() - 1, '{', '}')])
    return bodies


def chip_classes(src, env):
    text = src['pgraph.cc']
    m = re.search(r'std::vector<Class \*> classes\(\) \{', text)
    body = strip_comments(text[m.end():match_paren(text, m.end() - 1, '{', '}')])
    out = []
    for item in run_body(body, env):
        cname, args = new_item(item)
        out.append((cname, int(args[2], 16), args[3].strip('"')))
    return out


def methods(types, bodies, env, cname, cls):
    """The kind of each method, and the method tests that have a trap bit: [first, last, stride, bit]."""
    e = dict(env, cls=cls)
    out, traps = {}, []
    for item in run_body(bodies[cname], e):
        tname, args = new_item(item)
        if not supported(types, tname, e):
            continue
        mthd, n, stride, trap = mthd_range(types, tname, args, e)
        k = kind(types, tname, e)
        for i in range(n):
            m = mthd + stride * i
            if out.get(m, k) != k:
                raise ValueError('%s %02x %x: %s and %s' % (cname, cls, m, out[m], k))
            out[m] = k
        if trap >= 0 and mthd:
            traps.append([mthd, mthd + stride * (n - 1), stride, trap])
    out.pop(0, None)
    return out, sorted(traps)


def ranges(ms):
    """Runs of methods 4 apart of one kind: [first, last, kind]."""
    out = []
    for m in sorted(ms):
        if out and out[-1][1] + 4 == m and out[-1][2] == ms[m]:
            out[-1][1] = m
        else:
            out.append([m, m, ms[m]])
    return out


HEADER = """/*
 * 86Box NVIDIA NV4 to NV15 class methods: the methods each class has on each chip.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Generated by tests/video/nv_methods_envytools.py from envytools' PGRAPH hardware tests: the class lists of
 * hwtest/pgraph.cc and the method lists of hwtest/pgraph_class_*.cc. A class takes method 0 and the listed methods;
 * any other method below 2000h raises ILLEGAL_MTHD. On the NV10 family a method whose trap bit is set in the object's
 * word 3 raises MISSING_HW instead (the trap lists, from the method tests' trapbit). Rerun the script rather than
 * editing the tables.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>
#include "vid_nv.h"

#define HW  NV_METHOD_HARDWARE
#define MIS NV_METHOD_MISSING
#define CTX NV_METHOD_CONTEXT
#define OP  NV_METHOD_OPERATION
#define CLP NV_METHOD_CLIP
#define PM  NV_METHOD_PERFMON
#define PAT NV_METHOD_PATCH
"""


def emit(hw, chips):
    src = load(hw)
    types = parse_types(src)
    bodies = class_bodies(src)
    names, order, tables = {}, [], {}
    trap_names, trap_order, trap_tables = {}, [], {}
    for chip in chips:
        env = env_for(*CHIPS[chip])
        tables[chip] = []
        trap_tables[chip] = []
        for cname, cls, label in chip_classes(src, env):
            ms, traps = methods(types, bodies, env, cname, cls)
            rs = ranges(ms)
            key = repr(rs)
            if key not in names:
                names[key] = '%s_%02x' % (chip, cls)
                order.append((names[key], '%02Xh %s on %s' % (cls, label, chip.upper()), rs))
            tables[chip].append((cls, names[key], len(rs), label))
            if env['card_type'] < 0x10 or not traps:
                continue  # envytools checks the trap bits from card type 10h on
            key = repr(traps)
            if key not in trap_names:
                trap_names[key] = '%s_traps_%02x' % (chip, cls)
                trap_order.append((trap_names[key], '%02Xh %s on %s' % (cls, label, chip.upper()), traps))
            trap_tables[chip].append((cls, trap_names[key], len(traps), label))
    out = [HEADER]
    for name, comment, rs in order:
        out.append('/* %s */' % comment)
        out.append('static const nv_method_range_t %s[] = {' % name)
        cells = ['{ 0x%04x, 0x%04x, %s }' % (a, b, SHORT[k]) for a, b, k in rs]
        for i in range(0, len(cells), 4):
            out.append('    ' + ', '.join(cells[i:i + 4]) + ',')
        out.append('};')
        out.append('')
    for chip in chips:
        out.append('const nv_method_list_t %s_methods[256] = {' % chip)
        for cls, name, n, label in sorted(tables[chip]):
            out.append('    [0x%02x] = { %s, %d }, /* %s */' % (cls, name, n, label))
        out.append('};')
        out.append('')
    for name, comment, traps in trap_order:
        out.append('/* %s: first, last, stride, trap bit */' % comment)
        out.append('static const nv_method_trap_t %s[] = {' % name)
        cells = ['{ 0x%04x, 0x%04x, %2d, %2d }' % tuple(t) for t in traps]
        for i in range(0, len(cells), 3):
            out.append('    ' + ', '.join(cells[i:i + 3]) + ',')
        out.append('};')
        out.append('')
    for chip in chips:
        if not trap_tables[chip]:
            continue
        out.append('const nv_trap_list_t %s_traps[256] = {' % chip)
        for cls, name, n, label in sorted(trap_tables[chip]):
            out.append('    [0x%02x] = { %s, %d }, /* %s */' % (cls, name, n, label))
        out.append('};')
        out.append('')
    out.append('#undef HW')
    out.append('#undef MIS')
    out.append('#undef CTX')
    out.append('#undef OP')
    out.append('#undef CLP')
    out.append('#undef PM')
    out.append('#undef PAT')
    return '\n'.join(out) + '\n'


if __name__ == '__main__':
    sys.stdout.write(emit(sys.argv[1], sys.argv[2:] or ['nv4', 'nv5', 'nv10', 'nv15']))
