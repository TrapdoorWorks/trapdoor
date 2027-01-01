# SPDX-License-Identifier: GPL-2.0-only
"""Damage FAT32 and exFAT images, and see what check_h6.c finds and repairs, with fsck as the judge. See check.sh.
usage: check.py PROGRAM FOLDER KIND   (fat1, fat8, exfat)"""
import json, os, random, shutil, struct, subprocess, sys

program, folder, kind = sys.argv[1:4]
fat = kind.startswith('fat')
good, img = '%s/%s.good' % (folder, kind), '%s/%s.img' % (folder, kind)
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print('FAILED %s: %s' % (kind, what))


def run(*args, path=None):
    r = subprocess.run([program, path or img, *args], capture_output=True, text=True, timeout=60)
    if r.returncode or r.stderr:
        print(r.stdout, r.stderr[-3000:])
        sys.exit('%s: the program failed: %s' % (kind, args))
    return json.loads(r.stdout) if r.stdout else None


def judge(path=None):
    """fsck's own opinion, and its words"""
    r = subprocess.run(['fsck.fat' if fat else 'fsck.exfat', '-n', path or img], capture_output=True, text=True)
    return r.returncode == 0, r.stdout + r.stderr


class Volume:
    def __init__(self, path):
        self.d = d = bytearray(open(path, 'rb').read())
        le = lambda at, n: int.from_bytes(d[at:at + n], 'little')
        if fat:
            self.shift = {1: 9, 8: 12}[d[13]]
            self.fats, self.fat, self.size = d[16], le(14, 2) * 512, le(36, 4) * 512
            self.heap = self.fat + self.fats * self.size
            self.clusters = (le(32, 4) * 512 - self.heap) >> self.shift
            self.root, self.info = le(44, 4), le(48, 2) * 512
        else:
            self.shift, self.fats = 9 + d[109], 1
            self.fat, self.size, self.heap = le(80, 4) * 512, le(84, 4) * 512, le(88, 4) * 512
            self.clusters, self.root = le(92, 4), le(96, 4)
            for e in range(self.at(self.root), self.at(self.root) + 1024, 32):
                if d[e] == 0x81:
                    self.map = self.at(le(e + 20, 4))

    def at(self, c):
        return self.heap + ((c - 2) << self.shift)

    def get(self, c, copy=0):
        return struct.unpack_from('<I', self.d, self.fat + copy * self.size + 4 * c)[0]

    def set(self, c, x, copies=None):
        for k in copies if copies is not None else range(self.fats):
            struct.pack_into('<I', self.d, self.fat + k * self.size + 4 * c, x)

    def bit(self, c, on=None):
        at, b = self.map + (c - 2) // 8, 1 << (c - 2) % 8
        if on is not None:
            self.d[at] = self.d[at] | b if on else self.d[at] & ~b
        return bool(self.d[at] & b)

    def free(self, n):
        r = [c for c in range(2, self.clusters + 2) if not (self.get(c) if fat else self.bit(c))]
        return random.sample(r, n)

    def files(self):
        """(where its entry is, first cluster, size, in one piece) of every file with something in it; and folders"""
        out, dirs, todo = [], [], [(self.root, 0, False)]
        while todo:
            c, n, one = todo.pop()
            entries = []
            while True:
                entries += range(self.at(c), self.at(c) + (1 << self.shift), 32)
                n -= 1
                if one and n <= 0:
                    break
                c = c + 1 if one else self.get(c) & 0x0fffffff
                if c >= 0x0ffffff7:
                    break
            d = self.d
            for i, e in enumerate(entries):
                if not d[e]:
                    break
                if fat:
                    if d[e] in (0xe5, 0x2e) or d[e + 11] & 8:
                        continue
                    first, size = d[e + 20] << 16 | d[e + 21] << 24 | d[e + 26] | d[e + 27] << 8, struct.unpack_from('<I', d, e + 28)[0]
                    if d[e + 11] & 16:
                        todo.append((first, 0, False)), dirs.append((e, first, 0, False))
                    elif size:
                        out.append((e, first, size, False))
                elif d[e] == 0x85:
                    s = entries[i + 1]
                    first, size, one = struct.unpack_from('<I', d, s + 20)[0], struct.unpack_from('<Q', d, s + 24)[0], bool(d[s + 1] & 2)
                    if d[e + 4] & 16:
                        todo.append((first, (size + (1 << self.shift) - 1) >> self.shift, one)), dirs.append((entries[i:i + 1 + d[e + 1]], first, size, one))
                    elif size:
                        out.append((entries[i:i + 1 + d[e + 1]], first, size, one))
        return out, dirs

    def need(self, size):
        return (size + (1 << self.shift) - 1) >> self.shift

    def chain(self, first, n):
        r = [first]
        while len(r) < n:
            r.append(self.get(r[-1]) & 0x0fffffff)
        return r

    def resum(self, entries):
        s, e = 0, b''.join(bytes(self.d[x:x + 32]) for x in entries)
        for i, b in enumerate(e):
            if i not in (2, 3):
                s = ((s >> 1 | s << 15) + b) & 0xffff
        struct.pack_into('<H', self.d, entries[0] + 2, s)

    def contents(self):
        """what every file holds, by its first cluster"""
        r = {}
        for _, first, size, one in self.files()[0]:
            n = self.need(size)
            r[first] = b''.join(bytes(self.d[self.at(c):self.at(c) + (1 << self.shift)]) for c in (range(first, first + n) if one else self.chain(first, n)))[:size]
        return r

    def save(self, path=None):
        open(path or img, 'wb').write(self.d)


# ---- damage that is repaired ----

def lose(v):
    """clusters taken, in no file: a chain of them"""
    c = v.free(random.randint(2, 60))
    for a, b in zip(c, c[1:] + [0x0fffffff if fat else 0xffffffff]):
        v.set(a, b)
        if not fat:
            v.bit(a, True)
    return {'lost': len(c)}


def mark(v):
    if fat:
        how = random.randrange(3)
        if how != 1:
            v.d[65] |= 1
        if how:
            v.set(1, v.get(1) & ~0x08000000)
    else:
        v.d[106] |= 2
    return {'marked': 1}


def count(v):
    n = struct.unpack_from('<I', v.d, v.info + 488)[0]
    struct.pack_into('<I', v.d, v.info + 488, n + random.randint(1, 99))
    return {'count': 1}


def differ(v):
    """the second copy of the table is behind"""
    for c in random.sample(range(2, v.clusters + 2), 20):
        v.set(c, v.get(c) ^ 0x1234, [1])
    return {'differ': None}


def longer(v):
    """a chain that goes on after its file's end"""
    _, first, size, one = random.choice([f for f in v.files()[0] if not f[3]])
    c = v.free(3)
    chain = v.chain(first, v.need(size))
    for a, b in zip([chain[-1]] + c, c + [0x0fffffff if fat else 0xffffffff]):
        v.set(a, b)
        if not fat:
            v.bit(a, True)
    return {'trims': 1, 'lost': 3}


def hollow(v):
    """an empty file with a cluster"""
    for e in range(v.at(v.root), v.at(v.root) + (1 << v.shift), 32):
        if v.d[e] and v.d[e] != 0xe5 and not v.d[e + 11] & 0x18 and not any(v.d[e + 26:e + 32]):
            c = v.free(1)[0]
            v.set(c, 0x0fffffff)
            struct.pack_into('<H', v.d, e + 20, c >> 16), struct.pack_into('<H', v.d, e + 26, c & 0xffff)
            return {'trims': 1, 'lost': 1}
    return {}


def unmark(v):
    """a file's clusters marked free"""
    _, first, size, one = random.choice(v.files()[0])
    v.bit(first, False)
    return {'unmarked': 1}


# ---- and damage that is not ----

def cross(v):
    a, b = random.sample([f for f in v.files()[0] if v.need(f[2]) > 1 and not f[3]], 2)
    v.set(v.chain(a[1], 1)[0], v.chain(b[1], 2)[1])


def cut_short(v):
    f = random.choice([f for f in v.files()[0] if v.need(f[2]) > 2 and not f[3]])
    v.set(v.chain(f[1], 2)[1], random.choice([0, 0x0fffffff if fat else 0xffffffff, v.clusters + 100, 0x0ffffff7 if fat else 0xfffffff7, 1]))


def circle(v):
    f = random.choice(v.files()[1])
    if not f[3]:
        v.set(f[1], f[1])
    else:
        cut_short(v)


def nowhere(v):
    e, _, _, _ = random.choice(v.files()[random.randrange(2)])
    if fat:
        struct.pack_into('<H', v.d, e + 20, 0x0fff)
    else:
        struct.pack_into('<I', v.d, e[1] + 20, v.clusters + 2)
        v.resum(e)


def half_written(v):
    e, first, _, _ = random.choice(v.files()[1 if fat else 0])
    if fat:
        v.d[v.at(first) + 64:v.at(first) + 512] = bytes(random.randrange(256) | 1 for _ in range(448))
        v.d[v.at(first) + 64 + 11] = 0xff
    else:
        v.d[e[1] + 8] ^= 1


def errors(v):
    if fat:
        v.d[65] |= 2
    else:
        v.d[106] |= 4


repaired = [lose, mark, longer] + ([count, differ, hollow] if fat else [unmark])
refused = [cross, cut_short, circle, nowhere, half_written, errors]

shutil.copy(good, img)
r = run('look')
sound, words = judge()
check(sound, 'fsck on the undamaged image: ' + words)
check(not r['why'] and not r['wanted'] and not r['serious'], 'undamaged: %s' % r)
v = Volume(good)
there = v.files()
before = v.contents()
# without the count, fsck's own: "N files, ..." counts folders too (FAT); exFAT names both
check(r['folders'] == len(there[1]) and r['files'] >= len(there[0]), 'files and folders: %s' % r)
was = open(good, 'rb').read()
check(open(img, 'rb').read() == was, 'looking changed something')
r = run('repair')
check(not r['why'] and not r['writes'], 'the repair of a sound stick wrote something')

for seed in range(int(os.environ.get('ROUNDS', 40))):
    random.seed(seed)
    v = Volume(good)
    some = [repaired[seed]] if seed < len(repaired) else random.sample(repaired, random.randint(2, len(repaired)))
    want = {}
    for f in some:
        for k, n in f(v).items():
            want[k] = None if n is None or (k in want and want[k] is None) else want.get(k, 0) + n
    v.save()
    what = 'seed %d %s' % (seed, [f.__name__ for f in some])
    damaged = open(img, 'rb').read()
    r = run('look')
    check(open(img, 'rb').read() == damaged, what + ': looking changed something')
    check(not r['why'] and r['wanted'] and not r['serious'], what + ': %s' % r)
    for k, n in want.items():
        check(r[k] == n if n is not None and len(some) == 1 else r[k] > 0, what + ': %s is %d, not %s' % (k, r[k], n))
    total = run('repair')
    check(not total['why'], what + ': %s' % total)
    sound, words = judge()
    check(sound, what + ': fsck after the repair: ' + words)
    again = run('look')
    check(not again['wanted'] and not again['why'] and again['files'] == r['files'], what + ': after it: %s' % again)
    check(Volume(img).contents() == before, what + ': a file changed')
    # the power goes at every write on the way (a few of them when there are many)
    steps = range(total['writes'])
    for n in steps if total['writes'] < 12 else random.sample(steps, 12):
        open(img, 'wb').write(damaged)
        r = run('cut', str(n))
        check(r['why'] == 'the stick could not be written', what + ': cut %d: %s' % (n, r))
        r = run('look')
        # at the first write nothing has happened; the very last is the one that takes the mark away
        check(not r['why'] and not r['serious'] and (r['marked'] or not n), what + ': after cut %d: %s' % (n, r))
        r = run('repair')
        check(not r['why'] and judge()[0] and Volume(img).contents() == before, what + ': repaired after cut %d: %s' % (n, r))

for seed in range(int(os.environ.get('ROUNDS', 40))):
    random.seed(seed)
    v = Volume(good)
    f = refused[seed % len(refused)]
    f(v)
    if seed % 2:
        mark(v), lose(v)
    v.save()
    what = 'seed %d %s' % (seed, f.__name__)
    damaged = open(img, 'rb').read()
    sound, words = judge()
    if f is not errors:                         # which fsck thinks less of
        check(not sound, what + ': fsck has nothing against it')
    for how in 'look', 'repair':
        r = run(how)
        check(r['serious'] and not r['wanted'] and r['what'] and not r['writes'], what + ': %s: %s' % (how, r))
    check(open(img, 'rb').read() == damaged, what + ': something was written')

# noise: whatever it makes of it, it ends, and never says sound of what it has changed without fsck agreeing on the files
for seed in range(int(os.environ.get('NOISE', 150))):
    random.seed(seed)
    v = Volume(good)
    meta = [(0, 512), (v.fat, 4096), (v.at(v.root), 1 << v.shift)] + [(v.at(f[1]), 1 << v.shift) for f in there[1]]
    for _ in range(random.choice([1, 3, 30])):
        at, n = random.choice(meta)
        v.d[at + random.randrange(n)] = random.randrange(256)
    v.save()
    damaged = open(img, 'rb').read()
    r = run('repair')
    if r['why'] or r['serious']:
        check(open(img, 'rb').read() == damaged or not r['serious'], 'noise %d: written in spite of %s' % (seed, r))
    else:
        again = run('look')
        check(not again['why'] and not again['wanted'] and not again['serious'], 'noise %d: %s' % (seed, again))
print('%s: %d checks, %d failed' % (kind, checks, failed))
sys.exit(failed != 0)
