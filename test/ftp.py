#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Drive ftpserver (test/ftp.c) with ftplib, curl and bare sockets, on one FAT32 or exFAT image. See ftp.sh"""

import ftplib, hashlib, io, os, random, shutil, signal, socket, struct, subprocess, sys, threading, time

KIND, PART = sys.argv[2:4]         # PART: 'cuts0' and 'cuts1', each half of the power cuts, 'two', 'twocuts' or 'rest'
OUT = '%s/%s-%s' % (sys.argv[1], KIND, PART)
SERVER = sys.argv[1] + '/ftpserver'
os.makedirs(OUT, exist_ok=True)
PORT = 2121
PASSWORD = 'correct-horse-1'
failures = []
checks = 0
label = ''


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        failures.append('%s: %s' % (label, what))
        print('FAIL', label, what)


class Server:
    def __init__(self, image, password=PASSWORD, env=None):
        e = dict(os.environ, FTPPORT=str(PORT), **(env or {}))
        self.log = open(image + '.log', 'a+')
        self.p = subprocess.Popen([SERVER, image, password], stdout=subprocess.PIPE, stderr=self.log, env=e,
                                  text=True)
        self.state = self.p.stdout.readline().strip()
        time.sleep(0.05)

    def stop(self):
        if self.p.poll() is None:
            self.p.terminate()
        code = self.p.wait(10)
        self.log.seek(0)
        errors = self.log.read()
        check('Sanitizer' not in errors and 'runtime error' not in errors, 'sanitiser: ' + errors[-3000:])
        check(code in (0, 9, -15), 'server ended with %s: %s' % (code, errors[-2000:]))


def connect(user=True):
    for _ in range(50):
        try:
            f = ftplib.FTP()
            f.connect('127.0.0.1', PORT, timeout=20)
            break
        except OSError:
            time.sleep(0.05)
    if user:
        f.login('owner', PASSWORD)
    return f


def put(f, path, data, blocksize=8192):
    f.storbinary('STOR ' + path, io.BytesIO(data), blocksize)


def get(f, path):
    b = io.BytesIO()
    f.retrbinary('RETR ' + path, b.write)
    return b.getvalue()


def refused(what, call, code=None):
    try:
        r = call()
    except ftplib.all_errors as e:
        check(code is None or str(e).startswith(str(code)), '%s: wanted %s, got %s' % (what, code, e))
        return str(e)
    check(False, '%s was not refused (%r)' % (what, r))
    return ''


def names(f, path=''):
    return sorted(f.nlst(path) if path else f.nlst())


def raw_upload(f, path, data, allo=None):
    """STOR with the data connection in our hands"""
    f.voidcmd('TYPE I')
    if allo is not None:
        f.voidcmd('ALLO %d' % allo)
    s = f.transfercmd('STOR ' + path)
    s.sendall(data)
    return s


def image(kind, size_mb, cluster):
    path = '%s/%s.img' % (OUT, kind)
    for p in (path, path + '.log', path + '.inuse'):
        if os.path.exists(p):
            os.remove(p)
    with open(path, 'wb') as g:
        g.truncate(size_mb << 20)
    if kind.startswith('fat'):
        subprocess.run(['mkfs.fat', '-F', '32', '-s', str(cluster // 512), path], check=True, capture_output=True)
    else:
        subprocess.run(['mkfs.exfat', '-c', str(cluster), path], check=True, capture_output=True)
    subprocess.run([SERVER, path, 'x', '--init'], check=True)
    return path


def fsck(path, lost_allowed=False):
    cmd = ['fsck.fat', '-n', path] if os.path.basename(path).startswith('fat') else ['fsck.exfat', '-n', path]
    r = subprocess.run(cmd, capture_output=True, text=True)
    text = r.stdout + r.stderr
    if lost_allowed:
        return r.returncode, text
    check(r.returncode == 0, 'fsck: ' + text[-2000:])
    return r.returncode, text


def used_clusters(path):
    """clusters taken, by the table (FAT32) or the bitmap as fsck counts files (exFAT)"""
    with open(path, 'rb') as g:
        b = g.read(512)
        if b[3:11] == b'EXFAT   ':
            heap, count = struct.unpack_from('<II', b, 88)
            root = struct.unpack_from('<I', b, 96)[0]
            per = 1 << b[109]
            g.seek((heap + (root - 2) * per) * 512)
            d = g.read(per * 512)
            for i in range(0, len(d), 32):
                if d[i] == 0x81:
                    first = struct.unpack_from('<I', d, i + 20)[0]
                    g.seek((heap + (first - 2) * per) * 512)
                    bits = g.read((count + 7) // 8)
                    return sum(bin(x).count('1') for x in bits)
            raise ValueError('no bitmap')
        reserved, fats = struct.unpack_from('<H', b, 14)[0], b[16]
        size, total = struct.unpack_from('<I', b, 36)[0], struct.unpack_from('<I', b, 32)[0]
        count = (total - reserved - fats * size) // b[13]
        g.seek(reserved * 512)
        t = g.read((count + 2) * 4)
        return sum(1 for i in range(2, count + 2) if struct.unpack_from('<I', t, 4 * i)[0] & 0x0fffffff)


def emu68(seed, size=600000):
    d = bytearray(random.Random(seed).randbytes(size))
    d[56:60] = b'ARMd'
    return bytes(d)


def curl(*args, data=None, timeout=120):
    return subprocess.run(['curl', '-s', '-S', '--user', 'owner:' + PASSWORD] + list(args), input=data,
                          capture_output=True, timeout=timeout)


URL = 'ftp://127.0.0.1:%d' % PORT


def basics(img, cluster):
    f = connect(user=False)
    refused('before login', lambda: f.sendcmd('PWD'), 530)
    refused('wrong password', lambda: f.login('owner', 'wrong-password'), 530)
    f.login('owner', PASSWORD)
    check(f.pwd() == '/', 'pwd')
    check('UNIX' in f.sendcmd('SYST'), 'syst')
    check('MLST' in f.sendcmd('FEAT'), 'feat')
    check(sorted(names(f)) == ['bin', 'floppies', 'harddrives', 'outside', 'secret.txt', 'shared', 'trapdoor'], 'root: %s' % names(f))
    lines = []
    f.retrlines('LIST', lines.append)
    check(len(lines) == 7 and sum(l.startswith('d') for l in lines) == 6, 'LIST %s' % lines)
    lines = []
    f.retrlines('LIST -la floppies', lines.append)
    check(lines == [], 'LIST with options of an empty folder %s' % lines)
    facts = dict(f.mlsd())
    check(facts['bin']['type'] == 'dir', 'mlsd')

    f.cwd('floppies')
    check(f.pwd() == '/floppies', 'pwd after cwd')
    for i, size in enumerate([0, 1, 511, 512, 513, cluster - 1, cluster, cluster + 1, 3 * cluster, 16384, 16385,
                              65536, 901120]):
        d = random.Random(i).randbytes(size)
        put(f, 'Disk %d.adf' % i, d, [1, 100, 1460, 8192, 65536][i % 5] if size < 5000 else 8192)
        check(f.size('Disk %d.adf' % i) == size, 'SIZE of %d' % size)
        check(get(f, 'disk %d.ADF' % i) == d, 'round trip of %d' % size)
    lines = []
    f.retrlines('LIST Disk 12.adf', lines.append)
    check(len(lines) == 1 and '901120' in lines[0], 'LIST of a file %s' % lines)
    check(f.sendcmd('MDTM Disk 1.adf').startswith('213 '), 'MDTM')
    check('type=file;size=1;' in f.sendcmd('MLST Disk 1.adf'), 'MLST')
    # replace, smaller and larger
    for n, size in enumerate([10, 2000000, 0, 700]):
        d = random.Random(100 + n).randbytes(size)
        put(f, 'Disk 12.adf', d)
        check(get(f, 'Disk 12.adf') == d, 'replaced with %d' % size)
    # enough names to fill the folder's clusters over and over: it is made longer
    many = ['A game with quite a long name, disk number %d.adf' % i for i in range(60)]
    for i, n in enumerate(many):
        put(f, n, b'%d' % i)
    check(all(n in names(f) for n in many), 'many names')
    check(not [n for n in names(f) if n.startswith('~')], 'no spare left')
    check(get(f, many[59]) == b'59', 'content of the last')
    for n in many:
        f.delete(n)
    for i in range(13):
        f.delete('Disk %d.adf' % i)
    check(names(f) == [], 'empty again: %s' % names(f))

    # folders and renames
    f.mkd('Sub')
    refused('MKD twice', lambda: f.mkd('sub'), 550)
    put(f, 'Sub/one.txt', b'one')
    refused('RMD not empty', lambda: f.rmd('Sub'), 550)
    refused('DELE of a folder', lambda: f.delete('Sub'), 550)
    refused('RMD of a file', lambda: f.rmd('Sub/one.txt'), 550)
    f.rename('Sub/one.txt', 'Sub/A much longer name for the same file.txt')
    check(names(f, 'Sub') == ['A much longer name for the same file.txt'], 'renamed')
    f.rename('Sub/A much longer name for the same file.txt', 'Sub/a MUCH longer name for the same file.txt')
    check(names(f, 'Sub') == ['a MUCH longer name for the same file.txt'], 'case rename')
    put(f, 'Sub/two.txt', b'two')
    refused('rename onto another', lambda: f.rename('Sub/two.txt', 'Sub/a much longer name for the same file.txt'), 550)
    refused('rename to another folder', lambda: f.rename('Sub/two.txt', '/two.txt'), 553)
    refused('RNTO alone', lambda: f.voidcmd('RNTO x'), 503)
    f.rename('Sub', 'Other')
    check(get(f, 'Other/two.txt') == b'two', 'folder renamed')
    f.mkd('Away')
    f.rename('Other', 'Away/Moved')
    check(get(f, 'Away/Moved/two.txt') == b'two' and names(f) == ['Away'], 'folder moved: %s' % names(f))
    refused('folder into itself', lambda: f.rename('Away', 'Away/Moved/Away'), 550)
    refused('folder into no folder', lambda: f.rename('Away', 'nowhere/Away'), 550)
    f.rename('Away/Moved', 'Other')
    f.rmd('Away')
    f.delete('Other/two.txt')
    f.delete('Other/a MUCH longer name for the same file.txt')
    f.rmd('Other')
    check(names(f) == [], 'folder gone')
    refused('no such folder', lambda: put(f, 'nowhere/x', b'x'), 550)
    refused('bad name', lambda: put(f, 'what?.txt', b'x'), 553)
    refused('trailing dot', lambda: put(f, 'dot.', b'x'), 553)
    refused('device name', lambda: f.mkd('CON'), 553)
    refused('non-ASCII new name', lambda: put(f, 'caf\u00e9', b'x'))
    refused('too long', lambda: put(f, 'n' * 200, b'x'), 553)
    refused('very long line', lambda: f.sendcmd('CWD ' + 'a' * 3000))
    f = connect()

    # binary only
    f.voidcmd('TYPE A')
    f.makepasv()
    refused('ASCII upload', lambda: f.voidcmd('STOR x'), 550)
    refused('PORT', lambda: f.voidcmd('PORT 127,0,0,1,4,1'), 502)
    refused('EPRT', lambda: f.voidcmd('EPRT |1|127.0.0.1|1025|'), 502)
    refused('REST', lambda: f.voidcmd('REST 100'), 502)
    refused('APPE', lambda: f.voidcmd('APPE x'), 502)
    refused('RETR without PASV', lambda: f.voidcmd('RETR bin'), 425)
    f.quit()


def large(img):
    data = random.Random(5).randbytes(12 << 20)
    open(OUT + '/large.bin', 'wb').write(data)
    r = curl('-T', OUT + '/large.bin', URL + '/harddrives/large.hdf')
    check(r.returncode == 0, 'curl upload: %s' % r.stderr)
    r = curl(URL + '/harddrives/large.hdf')
    check(r.returncode == 0 and r.stdout == data, 'curl download %s' % r.stderr)
    r = curl('--disable-epsv', URL + '/harddrives/')
    check(r.returncode == 0 and b'large.hdf' in r.stdout, 'curl list with PASV %s' % r.stderr)
    r = curl('-I', URL + '/harddrives/large.hdf')
    check(b'Content-Length: %d' % len(data) in r.stdout, 'curl SIZE %s' % r.stdout)
    r = curl('-Q', 'DELE harddrives/large.hdf', URL + '/')
    check(r.returncode == 0, 'curl delete %s' % r.stderr)


def interrupted(img):
    """the old file survives every way an upload can end badly, and the room comes back"""
    old = emu68(1)
    new = emu68(2, 900000)
    f = connect()
    put(f, 'bin/Emu68.img', old)
    check(get(f, 'bin/Emu68.img') == old, 'image in place')

    def intact(what):
        g = connect()
        check(get(g, 'bin/Emu68.img') == old, what + ': the old image is there')
        check(names(g, 'bin') == ['Emu68.img'], what + ': nothing else in bin')
        check(used_clusters(img) == before, '%s: room not given back (%d, %d)' % (what, used_clusters(img), before))
        g.quit()
        fsck(img)

    before = used_clusters(img)
    f.quit()
    time.sleep(0.2)

    # ABOR
    f = connect()
    s = raw_upload(f, 'bin/Emu68.img', new[:300000])
    time.sleep(0.2)
    f.putcmd('ABOR')
    check(f.getmultiline().startswith('426'), 'ABOR 426')
    check(f.getmultiline().startswith('226'), 'ABOR 226')
    s.close()
    f.quit()
    intact('ABOR')

    # ABOR just after the data connection has closed
    f = connect()
    s = raw_upload(f, 'bin/Emu68.img', new[:400000])
    s.close()
    f.putcmd('ABOR')
    check(f.getmultiline().startswith('426'), 'late ABOR')
    f.getmultiline()
    f.quit()
    intact('late ABOR')

    # the data connection is reset
    f = connect()
    s = raw_upload(f, 'bin/Emu68.img', new[:300000])
    time.sleep(0.2)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
    s.close()
    check(f.getmultiline().startswith('426'), 'reset')
    f.quit()
    intact('reset')

    # both closed at once, as when the client is killed
    for data_first in (True, False):
        f = connect()
        s = raw_upload(f, 'bin/Emu68.img', new[:300000])
        time.sleep(0.2)
        if data_first:
            s.close()
            time.sleep(0.05)
            f.close()
        else:
            f.sock.shutdown(socket.SHUT_RDWR)
            f.close()
            time.sleep(0.05)
            s.close()
        time.sleep(0.9)
        intact('closed, data first %s' % data_first)

    # curl killed in the middle
    open(OUT + '/new.bin', 'wb').write(new)
    p = subprocess.Popen(['curl', '-s', '--limit-rate', '200k', '--user', 'owner:' + PASSWORD, '-T', OUT + '/new.bin',
                          URL + '/bin/Emu68.img'])
    time.sleep(1.5)
    check(p.poll() is None, 'curl still sending')
    p.kill()
    p.wait()
    time.sleep(1.0)
    intact('curl killed')

    # not the announced size
    f = connect()
    s = raw_upload(f, 'bin/Emu68.img', new[:300000], allo=len(new))
    s.close()
    check(f.getmultiline().startswith('426'), 'ALLO short')
    f.quit()
    intact('ALLO')

    # stopped at the machine
    f = connect()
    s = raw_upload(f, 'bin/Emu68.img', new[:300000])
    time.sleep(0.2)
    server.p.send_signal(signal.SIGHUP)
    time.sleep(0.2)
    try:
        s.sendall(new[300000:])
        s.close()
    except OSError:
        pass
    said = f.getmultiline()
    check(said.startswith('451') and 'Stopped at the machine' in said, 'stopped: ' + said)
    f.close()
    time.sleep(0.8)
    intact('stopped at the machine')

    # silence: the idle and stall clocks
    f = connect()
    s = raw_upload(f, 'bin/Emu68.img', new[:300000])
    time.sleep(0.2)
    server.p.send_signal(signal.SIGUSR1)
    check(f.getmultiline().startswith('426'), 'stall')
    s.close()
    time.sleep(0.1)
    server.p.send_signal(signal.SIGUSR1)
    check(f.getmultiline().startswith('421'), 'idle')
    f.close()
    intact('stall')

    # and a good one
    f = connect()
    s = raw_upload(f, 'bin/Emu68.img', new, allo=len(new))
    s.close()
    check(f.getmultiline().startswith('226'), 'good replacement')
    check(get(f, 'bin/Emu68.img') == new, 'new image there')
    f.quit()


def power_cut(img):
    """the server dies after so many sectors written, as a power cut: old or new, never a mixture, nothing else lost"""
    base = open(img, 'rb').read()
    old = emu68(3, 300000)
    new = emu68(4, 350000)
    global server
    f = connect()
    put(f, 'bin/Emu68.img', old)
    put(f, 'floppies/keep.adf', b'keep' * 1000)
    f.quit()
    server.stop()
    start = open(img, 'rb').read()
    results = {'old': 0, 'new': 0}
    for cut in [0, 1, 2, 3, 5, 9, 40, 100, 200, 400, 600, 683, 684, 685, 686, 687, 688, 689, 690, 691, 692, 693, 695,
                697, 700, 705, 710, 720][int(PART[-1])::2] + [100000]:
        open(img, 'wb').write(start)
        server = Server(img, env={'FTPCUT': str(cut)})
        try:
            f = connect()
            put(f, 'bin/Emu68.img', new)
            f.quit()
        except ftplib.all_errors:
            pass
        server.stop()
        server = Server(img)
        f = connect()
        got = get(f, 'bin/Emu68.img')
        check(got in (old, new), 'cut %d: the image is neither' % cut)
        results['old' if got == old else 'new'] += 1
        check(get(f, 'floppies/keep.adf') == b'keep' * 1000, 'cut %d: another file' % cut)
        check(names(f, 'bin') == ['Emu68.img'], 'cut %d: bin %s' % (cut, names(f, 'bin')))
        f.quit()
        server.stop()
        code, text = fsck(img, lost_allowed=True)
        for bad in ('share clusters', 'circular', 'Contains a free cluster', 'corrupted'):
            check(bad not in text, 'cut %d: fsck %s' % (cut, text[-1500:]))
    check(results['old'] and results['new'], 'cuts on both sides: %s' % results)
    open(img, 'wb').write(start)
    server = Server(img)


def full(img, cluster):
    f = connect()
    old = emu68(6)
    put(f, 'bin/Emu68.img', old)
    before = used_clusters(img)
    big = os.urandom(os.path.getsize(img))
    s_error = ''
    try:
        put(f, 'floppies/big.adf', big)
    except ftplib.all_errors as e:
        s_error = str(e)
    except OSError as e:
        s_error = 'socket'
    f.close()
    time.sleep(0.8)
    f = connect()
    check(s_error, 'the full stick was not noticed')
    check('big.adf' not in names(f, 'floppies'), 'no half file: %s' % names(f, 'floppies'))
    check(used_clusters(img) == before, 'room given back %d %d' % (used_clusters(img), before))
    check(get(f, 'bin/Emu68.img') == old, 'image intact')
    # leave some 4 MB, less than the replacement below wants
    put(f, 'floppies/fill.adf', big[:os.path.getsize(img) - used_clusters(img) * cluster - (4 << 20)])
    before = used_clusters(img)
    refused_text = ''
    try:
        put(f, 'bin/Emu68.img', emu68(7, 6 << 20))
    except ftplib.all_errors as e:
        refused_text = str(e)
    except OSError:
        refused_text = 'socket'
    f.close()
    time.sleep(0.8)
    f = connect()
    check(refused_text, 'no room for a replacement was not noticed')
    check(get(f, 'bin/Emu68.img') == old, 'image intact with a full stick')
    check(used_clusters(img) == before, 'room given back after the second %d %d' % (used_clusters(img), before))
    f.delete('floppies/fill.adf')
    f.quit()


def traversal(img):
    f = connect()
    # the whole stick is served: ".." stops at its top, however it is written
    for path, where in [('..', '/'), ('../..', '/'), ('/..', '/'), ('../outside', '/outside'), ('/../outside', '/outside'),
                        ('floppies/../../outside', '/outside'), ('.//..//..//outside', '/outside'), ('../outside/..', '/')]:
        f.cwd('/')
        f.cwd(path)
        check(f.pwd() == where, 'CWD %s went to %s' % (path, f.pwd()))
    f.cwd('/')
    for path in ['../secret.txt', '/../secret.txt', 'floppies/../../secret.txt', 'shared/../../secret.txt']:
        check(get(f, path) == b'at the top!\n', 'RETR ' + path)
    for path in ['..\\outside', 'floppies\\..\\..\\outside']:
        refused('CWD ' + path, lambda: f.cwd(path))
    for path in ['..\\secret.txt', '%2e%2e/secret.txt', '.../secret.txt', 'bin/.. /secret.txt']:
        refused('RETR ' + path, lambda: get(f, path))
        refused('DELE ' + path, lambda: f.delete(path))
        refused('RNFR ' + path, lambda: f.rename(path, 'stolen'))
        refused('SIZE ' + path, lambda: f.size(path))
    # the top itself, and the folder the machine starts from; what is in that one can be changed
    for path in ['/', '..', 'trapdoor', 'TRAPDOOR', '/trapdoor/']:
        refused('RMD ' + path, lambda: f.rmd(path), 550)
        refused('RNFR ' + path, lambda: f.rename(path, 'moved'), 550)
    put(f, 'trapdoor/in.txt', b'in')
    f.mkd('trapdoor/sub')
    f.rename('trapdoor/sub', 'Amiga')
    put(f, 'Amiga/Disk.adf', b'disk')
    check('Amiga' in names(f) and get(f, '/amiga/disk.adf') == b'disk', 'a folder at the top')
    f.delete('Amiga/Disk.adf')
    f.rmd('Amiga')
    f.delete('trapdoor/in.txt')
    # ".." can only ever stop at the top
    put(f, '../../../landed.txt', b'here')
    check('landed.txt' in names(f), 'landed at the top')
    f.delete('landed.txt')
    check('secret.txt' in names(f) and 'outside' in names(f) and 'trapdoor' in names(f), 'root list')
    lines = []
    f.retrlines('NLST ../..', lines.append)
    check(any('outside' in x for x in lines), 'NLST above is the top')
    refused('NUL in a line', lambda: f.sendcmd('DELE a\x00b'), 502)
    # a short alias is not the file
    put(f, 'floppies/A long file name.adf', b'long')
    refused('delete by short name', lambda: f.delete('floppies/ALONGF~1.ADF'), 550)
    try:
        put(f, 'floppies/ALONGF~1.ADF', b'short')
        check(os.path.basename(img).startswith('exfat'), 'a short alias was written over')
        f.delete('floppies/ALONGF~1.ADF')
    except ftplib.all_errors:
        pass
    f.close()
    f = connect()
    check(get(f, 'floppies/A long file name.adf') == b'long', 'long name untouched')
    f.delete('floppies/A long file name.adf')
    f.quit()


def guards(img):
    f = connect()
    put(f, 'floppies/spare.adf', b'spare')
    # a backup, a restore or the like is at work: nothing may be changed
    server.p.send_signal(signal.SIGUSR2)
    time.sleep(0.1)
    refused('STOR while busy', lambda: put(f, 'floppies/other.adf', b'x'), 450)
    refused('DELE while busy', lambda: f.delete('floppies/spare.adf'), 450)
    refused('MKD while busy', lambda: f.mkd('new'), 450)
    refused('RMD while busy', lambda: f.rmd('shared'), 450)
    refused('RNFR while busy', lambda: f.rename('floppies/spare.adf', 'floppies/other.adf'), 450)
    server.p.send_signal(signal.SIGUSR2)
    time.sleep(0.1)
    check(get(f, 'floppies/spare.adf') == b'spare', 'and it is there')
    f.delete('floppies/spare.adf')
    refused('SITE REBOOT', lambda: f.sendcmd('SITE REBOOT'))
    f.close()
    f = connect()

    # two clients at a time
    second = connect()
    s = socket.create_connection(('127.0.0.1', PORT), timeout=10)
    check(s.recv(100).startswith(b'421'), 'third client')
    s.close()
    second.quit()
    # the data port answers only the control connection's address
    f.voidcmd('TYPE I')
    host, port = ftplib.parse227(f.sendcmd('PASV'))
    other = socket.socket()
    other.settimeout(10)
    other.bind(('127.0.0.2', 0))
    other.connect((host, port))
    try:
        got = other.recv(100)
    except ConnectionResetError:
        got = b''
    check(got == b'', 'a stranger on the data port got %r' % got)
    mine = socket.create_connection((host, port), timeout=10)
    check(f.sendcmd('NLST').startswith('150'), 'NLST 150')
    check(b'floppies' in mine.recv(1000), 'and the real one gets the list')
    f.voidresp()
    mine.close()

    f.quit()


def swapped(img):
    """the stick is changed for another in the middle of an upload: not one byte of that one is written"""
    global server
    server.stop()
    for blind in (False, True):
        first, second = OUT + '/%s-1.img' % KIND, OUT + '/%s-2.img' % KIND
        shutil.copy(img, first)
        shutil.copy(img, second)
        before = open(second, 'rb').read()
        server = Server(first, env=dict({'FTPSECOND': second}, **({'FTPBLIND': '1'} if blind else {})))
        f = connect()
        s = raw_upload(f, 'floppies/big.adf', os.urandom(700000))
        time.sleep(0.2)
        server.p.send_signal(signal.SIGALRM)
        time.sleep(0.2)
        try:
            s.sendall(os.urandom(700000))
            s.close()
        except OSError:
            pass
        check(not f.getmultiline().startswith('2'), 'blind %s: the upload is not said to be saved' % blind)
        check(open(second, 'rb').read() == before, 'blind %s: the other stick is as it was' % blind)
        f.close()
        time.sleep(0.8)
        f = connect()
        put(f, 'floppies/after.adf', b'after')
        check(get(f, 'floppies/after.adf') == b'after', 'blind %s: the other stick can be used' % blind)
        f.quit()
        server.stop()
        fsck(second)
    server = Server(img)


def reply_of(f):
    """the next whole reply and its lines, refused or not"""
    text = f.getmultiline()
    return text[:3], text


def two(img):
    """two connections at once"""
    a, b = connect(), connect()
    old, new, other = os.urandom(900000), os.urandom(700000), os.urandom(400000)
    put(a, 'floppies/old.adf', old)
    s = socket.create_connection(('127.0.0.1', PORT), timeout=10)
    check(s.recv(100).startswith(b'421 Two'), 'a third is turned away')
    s.close()

    # one uploads: the other lists, downloads and changes folder meanwhile
    up = raw_upload(a, 'floppies/new.adf', new[:300000])
    check('old.adf' in names(b, 'floppies') and 'new.adf' not in names(b, 'floppies'), 'a list during an upload')
    check(get(b, 'floppies/old.adf') == old, 'a download during an upload')
    b.cwd('floppies')
    check(b.size('old.adf') == len(old), 'SIZE during an upload')
    b.cwd('/')
    # its own upload waits, and is told so
    b.voidcmd('TYPE I')
    host, port = b.makepasv()
    data = socket.create_connection((host, port), timeout=20)
    began = time.time()
    b.putcmd('STOR floppies/other.adf')
    line = b.getline()
    check(line.startswith('150-') and 3 < time.time() - began < 6, 'told to wait: %r after %.1f' % (line, time.time() - began))
    line = b.getline()
    check(line.startswith('150-'), 'and again: %r' % line)
    up.sendall(new[300000:])
    up.close()
    check(reply_of(a)[0] == '226', 'the first upload is saved')
    line = b.getline()
    while line.startswith('150-'):
        line = b.getline()
    check(line.startswith('150 '), 'its turn: %r' % line)
    data.sendall(other)
    data.close()
    check(reply_of(b)[0] == '226', 'the second upload is saved')
    check(get(a, 'floppies/new.adf') == new and get(a, 'floppies/other.adf') == other, 'both are whole')

    # a bad name is refused at once, with one reply, and so is one with no data connection asked for
    up = raw_upload(a, 'floppies/slow.adf', b'x' * 50000)
    began = time.time()
    b.makepasv()
    refused('a bad path', lambda: b.sendcmd('STOR a\\b'), 553)
    refused('no PASV', lambda: b.sendcmd('STOR c.adf'), 425)
    check(time.time() - began < 2, 'at once')
    # one that is found out only when its turn comes: the reply that was begun is ended first
    b.makepasv()
    b.putcmd('STOR bin')
    time.sleep(4.5)
    # what is being replaced is not to be read
    up.close()
    check(reply_of(a)[0] == '226', 'slow saved')
    code, text = reply_of(b)
    check(code == '150' and text.splitlines()[-1].startswith('150 '), 'the begun reply is ended: %r' % text)
    check(reply_of(b)[0] == '550', 'and the folder refused')
    up = raw_upload(a, 'floppies/old.adf', b'y' * 50000)
    refused('RETR of a file being replaced', lambda: get(b, 'floppies/OLD.adf'), 450)

    # a new folder waits, and is made when the upload has ended
    b.putcmd('MKD shared/made')
    time.sleep(1)
    up.close()
    check(reply_of(a)[0] == '226' and reply_of(b)[0] == '257', 'the folder is made after the upload')
    # and is refused when that takes too long, for a client gives up after 20 seconds
    up = raw_upload(a, 'floppies/slow.adf', b'z' * 50000)
    began = time.time()
    refused('MKD for 15 s', lambda: b.mkd('shared/made2'), 450)
    check(14 < time.time() - began < 18, 'after %.1f s' % (time.time() - began))
    # the uploader goes without a word: nothing is saved, and whoever waits gets the turn
    b.putcmd('DELE floppies/other.adf')
    time.sleep(0.3)
    a.sock.close()
    a.file.close()
    up.close()
    check(reply_of(b)[0] == '250', 'DELE after the uploader has gone')
    check(get(b, 'floppies/slow.adf') == b'x' * 50000, 'its half file is not there')
    a = connect()

    # stopped at the machine: only the uploader is told, the other's upload goes on
    up = raw_upload(a, 'floppies/esc.adf', b'e' * 40000)
    b.voidcmd('TYPE I')
    data = socket.create_connection(b.makepasv(), timeout=20)
    b.putcmd('STOR floppies/next.adf')
    time.sleep(0.5)
    server.p.send_signal(signal.SIGHUP)
    data.sendall(b'n' * 60000)
    try:
        up.sendall(b'e' * 40000)
        up.close()
    except OSError:
        pass
    code, text = reply_of(a)
    if code == '150':
        code, text = reply_of(a)
    check(code == '451', 'stopped: %r' % text)
    data.close()
    code, text = reply_of(b)
    if code == '150':
        code, text = reply_of(b)
    check(code == '226', 'the other is saved: %r' % text)
    check('esc.adf' not in names(a, 'floppies') and get(a, 'floppies/next.adf') == b'n' * 60000, 'and only that one')

    # what one is downloading or listing the other cannot change
    big = os.urandom(6000000)
    put(a, 'floppies/big.adf', big)
    b.voidcmd('TYPE I')
    data = b.transfercmd('RETR floppies/big.adf')
    got = data.recv(1000)
    refused('replaced under a download', lambda: put(a, 'floppies/big.adf', b'1'), 450)
    refused('deleted under a download', lambda: a.delete('floppies/BIG.adf'), 450)
    refused('renamed under a download', lambda: a.rename('floppies/big.adf', 'floppies/big2.adf'), 450)
    refused('its folder renamed', lambda: a.rename('floppies', 'floppies2'), 450)
    put(a, 'floppies/beside.adf', b'beside')
    a.delete('floppies/beside.adf')
    data.settimeout(20)
    while True:
        d = data.recv(65536)
        if not d:
            break
        got += d
    data.close()
    check(reply_of(b)[0] == '226' and got == big, 'the download is whole')
    a.rename('floppies/big.adf', 'floppies/big2.adf')
    a.delete('floppies/big2.adf')
    a.mkd('shared/listed')
    b.sendcmd('EPSV')
    b.sendcmd('LIST shared/listed')             # with no data connection it stays open
    refused('RMD under a listing', lambda: a.rmd('shared/listed'), 450)
    refused('the listing given up', lambda: b.sendcmd('ABOR'), 426)
    check(reply_of(b)[0] == '226', 'ABOR')
    a.rmd('shared/listed')

    # both download the same file; each has its own data port
    put(a, 'floppies/same.adf', new)
    pa, pb = a.makepasv(), b.makepasv()
    check(pa[1] != pb[1], 'data ports %s and %s' % (pa[1], pb[1]))
    res = {}
    t = [threading.Thread(target=lambda k, f: res.update({k: get(f, 'floppies/same.adf')}), args=x) for x in ((0, a), (1, b))]
    [x.start() for x in t]
    [x.join(60) for x in t]
    check(res.get(0) == new and res.get(1) == new, 'the same file twice at once')

    # a wait of more than the 5 minutes a quiet client gets: here the uploader stalls, and the turn comes
    up = raw_upload(b, 'floppies/slow.adf', b'w' * 50000)
    a.voidcmd('TYPE I')
    data = socket.create_connection(a.makepasv(), timeout=20)
    a.putcmd('STOR floppies/late.adf')
    line = a.getline()
    check(line.startswith('150-'), 'waiting: %r' % line)
    server.p.send_signal(signal.SIGUSR1)
    line = a.getline()
    while line.startswith('150-'):
        line = a.getline()
    check(line.startswith('150 '), 'still there after a long wait: %r' % line)
    data.sendall(b'late')
    data.close()
    check(reply_of(a)[0] == '226' and get(a, 'floppies/late.adf') == b'late', 'and saved')
    check(reply_of(b)[0].startswith('4'), 'the one that stalled is told')
    up.close()
    a.close()
    b.close()
    time.sleep(0.3)
    stress(20)


def stress(seconds):
    """two clients that do anything, each checked against what it did; the other's turn is waited for as FileZilla does"""
    wrong = []

    def client(k):
        rng = random.Random(k * 77 + 5)
        f = connect()
        mine, folder, done = {}, 'shared/s%d' % k, 0

        def again(call):
            for _ in range(20):
                try:
                    return call()
                except ftplib.error_temp as e:
                    if not str(e).startswith('450'):
                        raise
                    time.sleep(0.05)
            raise RuntimeError('always 450')
        try:
            again(lambda: f.mkd(folder))
            end = time.time() + seconds
            while time.time() < end:
                name, what = 'f%d' % rng.randrange(8), rng.random()
                if what < 0.4:
                    d = rng.randbytes(rng.choice([0, 1, 511, 4096, 30000, 200000]))
                    again(lambda: put(f, folder + '/' + name, d))
                    mine[name] = d
                elif what < 0.7 and name in mine:
                    if get(f, folder + '/' + name) != mine[name]:
                        wrong.append('%s/%s is not what was sent' % (folder, name))
                elif what < 0.8 and name in mine:
                    again(lambda: f.delete(folder + '/' + name))
                    del mine[name]
                elif what < 0.9 and name in mine and name + 'r' not in mine:
                    again(lambda: f.rename(folder + '/' + name, folder + '/' + name + 'r'))
                    mine[name + 'r'] = mine.pop(name)
                    again(lambda: f.delete(folder + '/' + name + 'r'))
                    del mine[name + 'r']
                elif [os.path.basename(x) for x in names(f, folder)] != sorted(mine):
                    wrong.append('%s: %s, wanted %s' % (folder, names(f, folder), sorted(mine)))
                done += 1
            for name in list(mine):
                if get(f, folder + '/' + name) != mine[name]:
                    wrong.append('%s/%s at the end' % (folder, name))
                again(lambda: f.delete(folder + '/' + name))
            again(lambda: f.rmd(folder))
            f.quit()
            if done < 15:           # an upload takes half a second to be confirmed, and they go one at a time
                wrong.append('only %d steps' % done)
        except Exception as e:
            wrong.append('%s stopped by %r' % (folder, e))
    t = [threading.Thread(target=client, args=(k,)) for k in (0, 1)]
    [x.start() for x in t]
    [x.join(seconds + 60) for x in t]
    check(not wrong, 'stress: %s' % wrong[:5])


def two_cuts(img):
    """the power goes while one uploads and the other downloads, lists or waits with a change of its own"""
    global server
    old, new, keep = emu68(5, 200000), emu68(6, 250000), os.urandom(500000)
    f = connect()
    put(f, 'bin/Emu68.img', old)
    put(f, 'floppies/keep.adf', keep)
    put(f, 'floppies/gone.adf', b'gone' * 9000)
    f.quit()
    server.stop()
    start = open(img, 'rb').read()
    seen = set()
    for cut in [0, 2, 9, 100, 300, 480, 484, 486, 488, 490, 492, 494, 496, 498, 500, 503, 506, 510, 516, 525, 540, 100000]:
        open(img, 'wb').write(start)
        server = Server(img, env={'FTPCUT': str(cut)})

        def reads():
            try:
                g = connect()
                while True:
                    if get(g, 'floppies/keep.adf') != keep:
                        check(False, 'cut %d: a wrong download' % cut)
                    names(g, 'floppies')
            except Exception:
                pass

        def writes():
            try:
                g = connect()
                put(g, 'bin/Emu68.img', new)
                g.quit()
            except ftplib.all_errors:
                pass

        def deletes():
            try:
                g = connect()
                time.sleep(0.02)
                g.delete('floppies/gone.adf')
                g.quit()
            except ftplib.all_errors:
                pass
        t = [threading.Thread(target=x) for x in (writes, reads if cut % 4 else deletes)]
        [x.start() for x in t]
        t[0].join(30)
        if not cut % 4:
            t[1].join(30)
        server.stop()
        t[1].join(30)
        server = Server(img)
        f = connect()
        got = get(f, 'bin/Emu68.img')
        check(got in (old, new), 'cut %d: the image is neither' % cut)
        seen.add(got == new)
        check(get(f, 'floppies/keep.adf') == keep, 'cut %d: another file' % cut)
        if 'floppies/gone.adf' in str(names(f, 'floppies')) or 'gone.adf' in str(names(f, 'floppies')):
            check(get(f, 'floppies/gone.adf') == b'gone' * 9000, 'cut %d: a file half deleted' % cut)
        f.quit()
        server.stop()
        code, text = fsck(img, lost_allowed=True)
        for bad in ('share clusters', 'circular', 'Contains a free cluster', 'corrupted'):
            check(bad not in text, 'cut %d: fsck %s' % (cut, text[-1500:]))
    check(len(seen) == 2, 'cuts on both sides')
    open(img, 'wb').write(start)
    server = Server(img)


def lockout(img):
    global server
    server.stop()
    server = Server(img)
    for i in range(5):
        f = connect(user=False)
        try:
            f.login('owner', 'guess number %d' % i)
        except ftplib.all_errors as e:
            check(str(e).startswith('421' if i == 4 else '530'), 'guess %d: %s' % (i, e))
        f.close()
        time.sleep(0.05)
    s = socket.create_connection(('127.0.0.1', PORT), timeout=10)
    check(s.recv(100).startswith(b'421 Locked'), 'locked out')
    s.close()
    server.p.send_signal(signal.SIGUSR1)
    time.sleep(0.1)
    f = connect()
    check(f.pwd() == '/', 'and let in later')
    f.quit()
    server.stop()
    for bad in ['short', '']:
        server = Server(img, password=bad)
        f = connect(user=False)
        refused('password %r: nobody gets in' % bad, lambda: f.login('owner', bad or 'x'), 530)
        f.close()
        server.stop()
    server = Server(img)


for kind, size, cluster in [('fat32', 64, 512), ('fat32b', 300, 4096), ('exfat', 64, 4096), ('exfat2', 64, 512)]:
    if kind != KIND:
        continue
    img = image(kind, size, cluster)
    server = Server(img)
    for name, test in [('basics', lambda: basics(img, cluster)), ('large', lambda: large(img)),
                       ('interrupted', lambda: interrupted(img)), ('power cut', lambda: power_cut(img)),
                       ('full', lambda: full(img, cluster)), ('traversal', lambda: traversal(img)),
                       ('guards', lambda: guards(img)), ('swapped', lambda: swapped(img)), ('lockout', lambda: lockout(img)),
                       ('two', lambda: two(img)), ('two cuts', lambda: two_cuts(img))]:
        if {'power cut': 'cuts', 'two': 'two', 'two cuts': 'twocuts'}.get(name, 'rest') != PART.rstrip('01'):
            continue
        label = '%s %s' % (kind, name)
        print(label, flush=True)
        try:
            test()
        except Exception as e:
            import traceback
            traceback.print_exc()
            check(False, 'stopped by %r' % e)
            server.stop()
            server = Server(img)
        if name not in ('power cut', 'two cuts'):
            fsck(img)
    server.stop()
    with open(img, 'rb') as g:
        check(b'not for ftp' in g.read(), 'the file outside is still there')

print('%d checks, %d failures' % (checks, len(failures)))
for x in failures[:40]:
    print(' ', x[:400])
sys.exit(1 if failures else 0)
