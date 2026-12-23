#!/usr/bin/env python3
"""The public ABI of include/v90modem.h, and of include/v90mfax.h, each as a
manifest a check can compare.

  tools/abi.py probe HEADER > probe.c
      a C program that, built with the target's compiler and run on the
      target (or under qemu), prints the manifest: every typedef'd struct
      and union's size and alignment, each struct member's offset and size,
      every enumerator's value (under its type's name, or alone when the
      enum is no typedef), the integer value of every object-like
      V90M_* (V90MFAX_*) macro, and the name of every v90m_* (v90mfax_*)
      function the header declares. Leaves out what changes on purpose with each version: the
      V90M_VERSION_* numbers and the V90M_*_MEM_SIZE upper bounds (the init
      functions check the length they are given).

  tools/abi.py compare GOLD NOW
      GOLD and NOW are manifests whose first line is "soname X.Y". Exit 0
      when they are the same. When they differ in the same soname, exit 1
      if the change can break a program built against GOLD's header (a line
      of GOLD gone or changed), naming each, and exit 3 if it only adds
      (a new type, member at the end of a struct that starts with a size
      member the caller fills, enumerator, macro or function): re-record.
      Not so the structs in EXACT, which the library takes at one size only.
      With a new soname every difference is expected: exit 3.

The header is parsed, not compiled, so it has to stay as regular as it is:
one typedef per struct and union (nested anonymous aggregates are
followed, but not into an array of them), no bit-fields and no conditional
members. A header that strays makes the probe fail to build: the check
fails loudly rather than missing something."""
import re
import sys


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
    return re.sub(r'//[^\n]*', ' ', text)


def split_top(body, sep):
    """body cut at each sep outside braces and parentheses"""
    parts, depth, cur = [], 0, ''
    for ch in body:
        if ch in '{(':
            depth += 1
        elif ch in '})':
            depth -= 1
        if ch == sep and depth == 0:
            parts.append(cur)
            cur = ''
        else:
            cur += ch
    if cur.strip():
        parts.append(cur)
    return parts


def members(body, prefix=''):
    """each member's designator (a.b for a member of a nested aggregate)"""
    names = []
    for decl in split_top(body, ';'):
        decl = decl.strip()
        if not decl:
            continue
        if '{' in decl:     # a nested struct or union: itself, then its members
            inner = decl[decl.index('{') + 1:decl.rindex('}')]
            name = decl[decl.rindex('}') + 1:].strip()
            array = '[' in name
            name = re.sub(r'\[[^\]]*\]', '', name).strip()
            names.append(prefix + name)
            if not array:
                names += members(inner, prefix + name + '.')
            continue
        m = re.search(r'\(\s*\*\s*(\w+)\s*\)', decl)   # a function pointer
        if m:
            names.append(prefix + m.group(1))
            continue
        decl = re.sub(r'\[[^\]]*\]', '', decl)
        for piece in decl.split(','):
            m = re.search(r'(\w+)\s*$', piece)
            if m:
                names.append(prefix + m.group(1))
    return names


def body_end(text, i):
    """the index past the brace that closes the one before text[i]"""
    depth = 1
    while depth:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
    return i


def typedefs(text):
    """(kind, body, name) of each typedef'd struct, union and enum with a body"""
    out = []
    for m in re.finditer(r'\btypedef\s+(struct|union|enum)\s*(\w+\s*)?\{', text):
        i = body_end(text, m.end())
        name = re.match(r'\s*(\w+)\s*;', text[i:])
        if name:
            out.append((m.group(1), text[m.end():i - 1], name.group(1)))
    return out


def loose_enums(text):
    """the body of each enum that is no typedef: its constants have no type
    name to go under, and a program is built with their values all the same"""
    return [text[m.end():body_end(text, m.end()) - 1]
            for m in re.finditer(r'(\btypedef\s+)?\benum\s*(\w+\s*)?\{', text) if not m.group(1)]


def enumerators(body):
    return re.findall(r'(?:^|,)\s*(\w+)', body)


SKIP_DEFINE = re.compile(r'^V90M(?:FAX)?_(VERSION_\w+|\w*MEM_SIZE)$')


def probe(path):
    raw = open(path).read()
    text = strip_comments(raw)
    out = ['#include <stdio.h>', '#include <stddef.h>', '#include "%s"' % path.rsplit('/', 1)[-1],
           '#define ALIGNOF(T) offsetof(struct { char c; T t; }, t)',
           '#define MSIZE(T, f) sizeof(((T *)0)->f)',
           'int main(void)', '{']
    tds = typedefs(text)
    for kind, body, name in [t for t in tds if t[0] != 'enum']:
        out.append('    printf("type %s size %%lu align %%lu\\n", (unsigned long)sizeof(%s), (unsigned long)ALIGNOF(%s));'
                   % (name, name, name))
        if kind == 'struct':
            for f in members(body):
                out.append('    printf("field %s.%s %%lu %%lu\\n", (unsigned long)offsetof(%s, %s), (unsigned long)MSIZE(%s, %s));'
                           % (name, f, name, f, name, f))
    for _, body, name in [t for t in tds if t[0] == 'enum']:
        out.append('    printf("type %s size %%lu\\n", (unsigned long)sizeof(%s));' % (name, name))
        for e in enumerators(body):
            out.append('    printf("enum %s.%s %%lld\\n", (long long)%s);' % (name, e, e))
    for body in loose_enums(text):
        for e in enumerators(body):
            out.append('    printf("enum %s %%lld\\n", (long long)%s);' % (e, e))
    for name, val in re.findall(r'^[ \t]*#[ \t]*define[ \t]+(V90M(?:FAX)?_\w+)[ \t]+(\S[^\n]*)$', text, flags=re.M):
        if SKIP_DEFINE.match(name) or '"' in val:
            continue
        out.append('    printf("define %s %%lld\\n", (long long)(%s));' % (name, name))
    funcs = set()
    for decl in re.findall(r'[^;{}#]*?\b(v90m(?:fax)?_\w+)\s*\([^;{}]*\)\s*;', text):
        funcs.add(decl)
    for f in sorted(funcs):
        out.append('    printf("func %s\\n"); (void)%s;' % (f, f))
    out += ['    return 0;', '}']
    return '\n'.join(out) + '\n'


# These start with a size as well, but the library wants its own sizeof there
# and v90mfax_cfg_default writes that much: one octet more breaks every program
# built before. They grow into their `reserved` members, by index
EXACT = {'v90mfax_cfg', 'v90mfax_status'}


def compare(gold_path, now_path):
    gold = open(gold_path).read().splitlines()
    now = open(now_path).read().splitlines()
    if gold == now:
        return 0
    if not gold or not now or gold[0] != now[0]:
        print('abi: the soname changed (%s, now %s): re-record (make abi-record)' % (gold[:1], now[:1]))
        return 3

    def key(line):
        w = line.split()
        return w[0] + ' ' + w[1]

    g = {key(l): l for l in gold[1:]}
    n = {key(l): l for l in now[1:]}
    sized = {k.split()[1].split('.')[0] for k, l in g.items()
             if k.startswith('field ') and k.endswith('.size') and l.split()[2] == '0'} - EXACT
    breaks, adds = [], []
    for k, l in g.items():
        if k not in n:
            breaks.append('- ' + l)
        elif n[k] != l:
            t = k.split()[1]
            # a struct that starts with a size member the caller fills may grow
            if k.startswith('type ') and t in sized and int(n[k].split()[3]) > int(l.split()[3]) \
                    and n[k].split()[4:] == l.split()[4:]:
                adds.append('~ ' + n[k])
            else:
                breaks.append('- ' + l + '\n+ ' + n[k])
    for k, l in n.items():
        if k not in g:
            if k.startswith('field '):
                t = k.split()[1].split('.')[0]
                old_size = g.get('type ' + t)
                off = int(l.split()[2])
                # a member of a new type is new with it; a new member of an old
                # type moves or grows it, unless the type is sized and it is
                # appended past the old end
                if old_size is not None and (t not in sized or off < int(old_size.split()[3])):
                    breaks.append('+ ' + l)
                    continue
            adds.append('+ ' + l)
    if breaks:
        print('abi: %s: a change that breaks programs built against the recorded header, in the same soname:' % gold[0])
        for b in breaks:
            print('  ' + b.replace('\n', '\n  '))
        print('abi: keep the layout and the values, or move to a new soname (the next 0.x)')
        return 1
    print('abi: only additions since the recorded manifest: re-record (make abi-record)')
    for a in adds:
        print('  ' + a)
    return 3


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == 'probe':
        sys.stdout.write(probe(sys.argv[2]))
    elif len(sys.argv) == 4 and sys.argv[1] == 'compare':
        sys.exit(compare(sys.argv[2], sys.argv[3]))
    else:
        sys.stderr.write('usage: tools/abi.py probe HEADER | compare GOLD NOW\n')
        sys.exit(2)
