#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""One QEMU machine running trapdoor with a USB Ethernet adapter and a stick, driven from outside. See network.sh"""
import ftplib, hashlib, http.client, io, json, os, re, shutil, socket, struct, subprocess, sys, time, urllib.parse, zlib

W, PART = sys.argv[1:3]
OUT = W + '/' + PART
HERE = os.path.dirname(os.path.abspath(__file__))
PW = 'Correct-Horse#7'
failures = []
started = time.time()


def check(ok, what, detail=''):
    print('ok  ' if ok else 'FAIL', what, '' if ok else detail, flush=True)
    if not ok:
        failures.append(what)


def sh(*a):
    return subprocess.run(a, check=True, capture_output=True)


def stick(name, files, folders=()):
    p = OUT + '/' + name
    sh('truncate', '-s', '64M', p)
    sh('mkfs.fat', '-F', '32', '-s', '1', p)
    for d in ('trapdoor', 'trapdoor/config', 'trapdoor/apps', 'trapdoor/apps/Old', *folders):
        sh('mmd', '-i', p, '::' + d)
    for k, v in dict({'apps/Old/app.txt': b'name=Old app\nkernel=k\n', 'apps/Old/k': b'k' * 100}, **files).items():
        open(OUT + '/f', 'wb').write(v)
        sh('mcopy', '-i', p, OUT + '/f', '::trapdoor/' + k)
    return p


def on_stick(p, path):
    r = subprocess.run(['mtype', '-i', p, '::trapdoor/' + path], capture_output=True)
    return r.stdout if r.returncode == 0 else None


class Machine:
    def __init__(self, image, net=True, guest=''):
        for s in ('mon', 'ser'):
            if os.path.exists(OUT + '/' + s):
                os.remove(OUT + '/' + s)
        self.text = b''
        self.q = subprocess.Popen(
            ('qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 -display none '
             '-kernel %s/trapdoor.elf -monitor unix:%s/mon,server,nowait -serial unix:%s/ser,server,wait '
             '-device qemu-xhci,id=x -device usb-kbd,bus=x.0,port=1 '
             '-netdev user,id=n,hostfwd=tcp:127.0.0.1:2121-%s:21,hostfwd=tcp:127.0.0.1:50000-%s:50000,hostfwd=tcp:127.0.0.1:8080-%s:80 '
             '-drive if=none,id=s1,format=raw,file=%s -device usb-storage,bus=x.0,port=2,drive=s1,id=d1 '
             % (W + '/air' if PART.startswith('wifi') else W, OUT, OUT, guest, guest, guest, image) + ('-device usb-net,netdev=n,bus=x.0,port=3,id=e' if net else '') +
             (' -device usb-mouse,bus=x.0,port=4' if PART in ('mouse', 'names') else '')).split(),
            stdout=open(OUT + '/qemu.txt', 'w'), stderr=subprocess.STDOUT)
        self.ser, self.mon = self.open('ser'), self.open('mon')

    def open(self, name):
        for _ in range(100):
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(OUT + '/' + name)
                s.setblocking(False)
                return s
            except OSError:
                time.sleep(.1)
        raise RuntimeError(open(OUT + '/qemu.txt').read())

    def read(self):
        for s, keep in ((self.ser, 1), (self.mon, 0)):
            try:
                while True:
                    b = s.recv(65536)
                    if not b:
                        break
                    if keep:
                        self.text += b
            except BlockingIOError:
                pass
        open(OUT + '/serial.txt', 'wb').write(self.text)

    def wait(self, what, seconds=25, since=0):
        end = time.time() + seconds
        while time.time() < end:
            self.read()
            if what.encode() in self.text[since:]:
                return True
            time.sleep(.1)
        return False

    def mark(self):
        self.read()
        return len(self.text)

    def monitor(self, *commands):
        for c in commands:
            self.mon.sendall(c.encode() + b'\n')
            time.sleep(.15)
        self.read()

    def keys(self, *names):
        self.monitor(*('sendkey ' + n for n in names))

    def type(self, text):
        odd = {'-': 'minus', '.': 'dot', '#': 'shift-3', ' ': 'spc'}
        self.keys(*(odd.get(c) or ('shift-' + c.lower() if c.isupper() else c) for c in text))

    def picture(self, name):
        p = '%s/%s' % (OUT, name)
        time.sleep(.5)
        self.monitor('pmemsave 0x50000000 3686400 "%s.raw"' % p)
        time.sleep(.7)
        subprocess.run([sys.executable, '-I', HERE + '/png.py', p + '.raw', p + '.png'], check=True)

    def end(self):
        self.read()
        self.q.kill()
        self.q.wait()


def ftp(password=PW, tries=20):
    for i in range(tries):
        try:
            f = ftplib.FTP()
            f.connect('127.0.0.1', 2121, timeout=8)
            f.login('me', password)
            f.cwd('trapdoor')
            return f
        except ftplib.error_perm:
            raise
        except (OSError, EOFError, ftplib.Error):
            time.sleep(.3)
    return None


def put(f, path, data):
    try:
        return f.storbinary('STOR ' + path, io.BytesIO(data))
    except ftplib.Error as e:
        return str(e)


def get(f, path):
    b = io.BytesIO()
    f.retrbinary('RETR ' + path, b.write)
    return b.getvalue()


def files():
    """a password typed into the file on a PC; transfers; the menu follows what arrives"""
    s = stick('s.img', {'config/network.txt': ('ftp=on\r\npassword=%s\r\n' % PW).encode()})
    m = Machine(s)
    check(m.wait('network: 10.0.2.15'), 'an address by DHCP')
    check(m.wait('FTP on'), 'FTP on')
    try:
        ftp('wrong-password')
        check(False, 'a wrong password is refused')
    except ftplib.error_perm as e:
        check(str(e).startswith('530'), 'a wrong password is refused', e)
    f = ftp()
    check(f and sorted(f.nlst()) == ['apps', 'config'], 'log in and list')
    check(m.wait('network: saved'), 'the settings are written back')
    saved = get(f, 'config/network.txt')
    check(b'sha256$' in saved and PW.encode() not in saved, 'with the hash and not the password', saved)
    data = os.urandom(6 << 20)
    began = time.time()
    check(put(f, 'big.bin', data).startswith('226'), 'upload 6 MB')
    print('     %d KB/s up' % (6144 / (time.time() - began)))
    began = time.time()
    check(get(f, 'big.bin') == data, 'it comes back the same')
    print('     %d KB/s down' % (6144 / (time.time() - began)))
    at = m.mark()
    f.mkd('apps/New')
    put(f, 'apps/New/k', b'k' * 5000)
    put(f, 'apps/New/app.txt', b'name=New app\nkernel=k\n')
    check(m.wait('app: New app', 10, at), 'an app that was uploaded is listed')
    check(f.pwd() == '/trapdoor', 'and the client is still logged in')
    f.mkd('/Amiga')
    f.mkd('/Amiga/floppies')
    check(put(f, '/Amiga/floppies/a.adf', b'a' * 901120).startswith('226') and put(f, '/top.txt', b'top').startswith('226') and
          sorted(x.strip('/') for x in f.nlst('/')) == ['Amiga', 'top.txt', 'trapdoor'], 'the whole stick', f.nlst('/'))
    f.voidcmd('TYPE I')                                 # a list leaves it at text
    # a slow upload with the menu on: the page, then Esc
    m.ser.sendall(b'power\r')
    time.sleep(1)
    m.picture('1-first-page')
    c = f.transfercmd('STOR big.bin')
    c.sendall(os.urandom(1 << 20))
    time.sleep(1)
    m.picture('2-arriving')
    at = m.mark()
    m.keys('ret', 'ret')
    check(b'starting' not in m.text[at:], 'the menu does nothing else meanwhile')
    m.keys('esc')
    time.sleep(.5)
    try:
        c.sendall(b'x' * 100000)
        c.close()
    except OSError:
        pass
    said = f.getmultiline()
    check('Stopped at the machine' in said, 'Esc stops it', said)
    check(get(f, 'big.bin') == data, 'and the old file is whole')
    f.quit()
    m.end()
    r = subprocess.run(['fsck.fat', '-n', s], capture_output=True, text=True)
    check(r.returncode == 0, 'the stick is clean', r.stdout)


def menu():
    """from a new stick to a login, by keyboard"""
    s = stick('s.img', {})
    m = Machine(s)
    check(m.wait('network: 10.0.2.15'), 'an address')
    check(m.wait('app: Old app'), 'the stick is read')
    check(b'FTP on' not in m.text, 'FTP is off to begin with')
    check(b'API on' not in m.text, 'and the API')
    try:
        socket.create_connection(('127.0.0.1', 2121), timeout=3).recv(10) and check(False, 'nobody answers')
    except OSError:
        pass
    m.ser.sendall(b'power\r')
    time.sleep(1.5)
    m.keys('up', 'up')
    time.sleep(1)
    m.keys('ret')
    m.picture('1-settings')
    m.keys('down', 'down', 'down', 'down', 'ret')
    m.picture('2-network')
    m.keys('down', 'down', 'down', 'ret')
    m.type('short')
    m.keys('ret')
    m.picture('3-too-short')
    check(b'FTP on' not in m.text, 'a short password turns nothing on')
    m.keys(*['backspace'] * 5)
    m.type(PW)
    m.picture('4-password')
    m.keys('ret')
    check(m.wait('FTP on', 5) and m.wait('network: saved', 5), 'the password turns FTP on, and is saved')
    m.picture('5-on')
    f = ftp()
    check(f is not None and 'apps' in f.nlst(), 'log in with it')
    f.quit()
    at = m.mark()
    m.keys('ret')
    check(m.wait('network: saved', 5, at), 'off again, and saved')
    try:
        check(ftp(tries=3) is None, 'and nobody answers')
    except ftplib.Error as e:
        check(False, 'and nobody answers', e)
    m.keys('esc')
    m.picture('6-back')
    m.end()
    saved = on_stick(s, 'config/network.txt') or b''
    check(b'ftp=off' in saved and b'sha256$' in saved and PW.encode() not in saved, 'the file on the stick', saved)
    check(PW.encode() not in m.text and PW.encode() not in open(s, 'rb').read(), 'the password is nowhere in clear')


def to(m, where):
    # in small steps: QEMU adds up what has not been fetched yet, and hands out 127 at a time
    steps = max(abs(where[0] - m.at[0]), abs(where[1] - m.at[1])) // 60 + 1
    for i in range(steps):
        dx, dy = ((where[k] - m.at[k]) * (i + 1) // steps - (where[k] - m.at[k]) * i // steps for k in (0, 1))
        m.mon.sendall(('mouse_move %d %d\n' % (dx, dy)).encode())
        time.sleep(.04)
    m.at = where
    time.sleep(.3)



def click(m):
    for b in '10':
        m.mon.sendall(('mouse_button %s\n' % b).encode())
        time.sleep(.05)


def mouse():
    """a disk is started by a double click and nothing less"""
    front, behind = (1146, 512), (1146, 458)               # on the first disk; on what is seen of the one behind it
    s = stick('s.img', {'apps/Zed/app.txt': b'name=Zed\nkernel=k\n', 'apps/Zed/k': b'k' * 100}, ['trapdoor/apps/Zed'])

    def begin():
        m = Machine(s, net=False)
        m.at = (640, 360)
        check(m.wait('app: Zed'), 'the stick is read')
        m.ser.sendall(b'power\r')
        time.sleep(2)
        return m

    def nothing(m, what):
        check(not m.wait('app: starting', 2.5), what)

    m = begin()
    to(m, front)
    click(m)
    nothing(m, 'one click on the disk in front')
    click(m)
    time.sleep(.8)
    click(m)
    nothing(m, 'two slow ones')
    click(m)
    to(m, (front[0] - 60, front[1]))
    click(m)
    nothing(m, 'two apart')
    click(m)
    m.monitor('sendkey left')
    click(m)
    nothing(m, 'a key between them')
    m.monitor('mouse_button 1')
    time.sleep(1)
    m.monitor('mouse_button 0')
    nothing(m, 'the button held')
    m.picture('mouse-1')
    m.end()

    m = begin()
    to(m, front)
    click(m)
    click(m)
    check(m.wait('app: starting Old app', 20), 'a double click on the disk in front')
    m.end()

    m = begin()
    to(m, behind)
    click(m)
    nothing(m, 'one click on the one behind')
    m.picture('mouse-2')
    m.end()
    m = begin()
    to(m, behind)
    click(m)
    click(m)
    check(m.wait('app: starting Zed', 20), 'a double click on it, though the first moves it')
    m.end()


def address():
    """set by hand, in the file and in the menu, and back to the router's"""
    file = 'ftp=on\npassword=%s\naddress=manual\nip=%s\nnetmask=%s\ngateway=10.0.2.2\ndns=10.0.2.3\n'
    s = stick('s.img', {'config/network.txt': (file % (PW, '10.0.2.77', '255.255.255.0')).encode()})
    m = Machine(s, guest='10.0.2.77')
    check(m.wait('network: address static') and m.wait('network: 10.0.2.77'), 'the address in the file')
    f = ftp()
    check(f and 'config' in f.nlst(), 'it answers there')
    f.quit()
    since = m.mark()
    m.monitor('device_del e')
    check(m.wait('network: no adapter', 10, since), 'the adapter is pulled out')
    since = m.mark()
    m.monitor('device_add usb-net,netdev=n,bus=x.0,port=3,id=e')
    check(m.wait('network: 10.0.2.77', 10, since), 'put back, the address too')       # QEMU forwards nothing to it from here on
    saved = (on_stick(s, 'config/network.txt') or b'').decode()
    check(all(x in saved for x in ('address=manual\n', 'ip=10.0.2.77\n', 'netmask=255.255.255.0\n', 'gateway=10.0.2.2\n',
                                   'dns=10.0.2.3\n', 'password-hash=')), 'written back', saved)
    m.end()

    for ip, mask in (('10.0.2.77', '255.0.255.0'), ('10.0.2.0', '255.255.255.0'), ('10.0.2.777', '255.255.255.0')):
        m = Machine(stick('s.img', {'config/network.txt': (file % (PW, ip, mask)).encode()}))
        check(m.wait('network: 10.0.2.15') and b'address static' not in m.text, 'the router is asked instead of %s %s' % (ip, mask))
        m.end()

    s = stick('s.img', {'config/network.txt': ('ftp=on\npassword=%s\n' % PW).encode()})
    m = Machine(s, guest='10.0.2.99')
    check(m.wait('network: 10.0.2.15') and m.wait('app: Old app'), 'automatic without a word')
    m.ser.sendall(b'power\r')
    time.sleep(1.5)
    m.keys('up', 'up')                                  # Settings
    time.sleep(1)
    m.keys('ret', 'down', 'down', 'down', 'down', 'ret', 'down', 'down', 'down', 'down', 'down')
    m.picture('address-1')
    m.keys('ret', 'down', 'ret')
    m.picture('address-2')                              # not while automatic
    since = m.mark()
    m.keys('up', 'ret')
    check(m.wait('network: address static', 5, since), 'by hand')
    m.keys('down', 'ret', 'backspace', 'backspace')
    m.type('x999')
    m.keys('ret')
    m.picture('address-3')                              # 10.0.2.999: refused
    m.keys('backspace')
    since = m.mark()
    m.keys('ret')
    check(m.wait('network: 10.0.2.99', 8, since), 'the address that was typed')
    m.picture('address-4')
    f = ftp()
    check(f and 'config' in f.nlst(), 'it answers there')
    check(b'ip=10.0.2.99\nnetmask=255.255.255.0\ngateway=10.0.2.2\ndns=10.0.2.3\n' in (on_stick(s, 'config/network.txt') or b''), 'saved')
    since = m.mark()
    m.keys('up', 'ret')
    check(m.wait('network: 10.0.2.15', 15, since), 'automatic again')
    time.sleep(1)
    saved = on_stick(s, 'config/network.txt') or b''
    check(b'address=' not in saved and b'ip=10.0.2.99' in saved, 'and saved, the numbers kept', saved)
    m.end()


def names():
    """more disks than fit: the list of their names on the monitor, by keys and by mouse"""
    files, folders = {}, []
    for i in range(1, 13):
        n = 'A%02d' % i
        name = 'A game with quite a long name, disk 5' if i == 5 else 'Game %d' % i
        files.update({'apps/%s/app.txt' % n: b'name=%s\nkernel=k\n' % name.encode(), 'apps/%s/k' % n: b'k' * 100})
        folders.append('trapdoor/apps/' + n)
    s = stick('s.img', files, folders)                  # and "Old app", the 13th
    row = lambda i: (640, 131 + 26 * i)

    def begin():
        m = Machine(s, net=False)
        m.at = (640, 360)
        check(m.wait('app: Old app'), 'the stick is read')
        m.ser.sendall(b'power\r')
        time.sleep(2)
        return m

    m = begin()
    m.picture('names-1')
    m.keys(*['down'] * 6)                               # the 7th: 3 to 7 are shown
    time.sleep(1)
    m.picture('names-2')
    to(m, row(0))
    click(m)
    check(not m.wait('app: starting', 2.5), 'one click on a name starts nothing')
    m.keys('ret')
    check(m.wait('app: starting Game 3', 20), 'but picks it', m.text[-200:])
    m.end()

    m = begin()
    m.keys('up', 'up', 'up')                            # past Tools and Settings to the last
    time.sleep(1)
    m.picture('names-3')
    m.keys('ret')
    check(m.wait('app: starting Old app', 20), 'up from the first comes to the last')
    m.end()

    m = begin()
    to(m, row(3))
    click(m)
    click(m)
    check(m.wait('app: starting Game 4', 20), 'a double click on a name')
    m.end()

    m = begin()
    to(m, (547, 264))                                   # "Settings", one click
    click(m)
    m.picture('names-4')
    m.keys('esc')
    to(m, (735, 264))                                   # "Tools"
    click(m)
    m.picture('names-5')
    m.end()


def clock():
    """the time: a name server and a time server of our own (10.0.2.2 is this machine), the date files get, the menu"""
    asked = []

    def names():
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.bind(('127.0.0.1', 53))
        while True:
            q, who = u.recvfrom(512)
            end = q.index(b'\0', 12)
            asked.append(q[12:end])
            u.sendto(q[:2] + b'\x81\x80\0\1\0\1\0\0\0\0' + q[12:end + 5] + b'\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4\x0a\0\2\2', who)

    def times():
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.bind(('127.0.0.1', 123))
        while True:
            q, who = u.recvfrom(512)
            t = struct.pack('>II', 1804136768 + 2208988800, 0)          # 2027-03-04 05:06:08 UTC
            u.sendto(b'\x24\2\6\xec' + bytes(8) + b'TEST' + t + q[40:48] + t + t, who)

    import threading
    for f in names, times:
        threading.Thread(target=f, daemon=True).start()
    s = stick('s.img', {'config/network.txt': ('ftp=on\npassword=%s\naddress=manual\nip=10.0.2.15\nnetmask=255.255.255.0\n'
                                               'gateway=10.0.2.2\ndns=10.0.2.2\nntp=time.test\nutc=-05:30\nhostname=amiga-2\nuse=wifi\n'
                                               'developer=on\n' % PW).encode()})
    m = Machine(s)
    check(m.wait('network: time 2027-03-03 23:36', 30), 'the time, in its zone')
    check(asked and asked[0] == b'\4time\4test', 'by the name server that was set', asked)
    f = ftp()
    put(f, 'dated.txt', b'x')
    check(dict(f.mlsd())['dated.txt'].get('modify', '').startswith('2027030323'), 'a file gets the date', dict(f.mlsd()))
    f.quit()
    saved = on_stick(s, 'config/network.txt') or b''
    check(b'ntp=time.test\nutc=-05:30\n' in saved, 'written back', saved)
    m.ser.sendall(b'power\r')
    time.sleep(1.5)
    m.keys('up', 'up')
    time.sleep(1)
    m.keys('ret', 'down', 'down', 'down', 'down', 'down')
    m.picture('time-1')
    m.keys('ret')
    m.picture('time-2')
    m.keys('down', 'left', 'right', 'right')            # -5:30, -6:00, -5:30, -5:00
    m.picture('time-3')
    m.keys('up', 'ret', *['backspace'] * 9)
    m.type('10.0.2.2')
    m.picture('time-4')
    since = m.mark()
    m.keys('ret')
    check(m.wait('network: time 2027-03-04 00:06', 30, since), 'another server and zone, from the menu')
    time.sleep(1)
    saved = on_stick(s, 'config/network.txt') or b''
    check(b'ntp=10.0.2.2\nutc=-05:00\n' in saved, 'saved', saved)
    check(all(x in saved for x in (b'hostname=amiga-2\n', b'use=wifi\n', b'developer=on\n')), "and bare metal's lines kept", saved)
    check(b'as amiga-2' in m.text, 'the name bare metal was given')
    m.keys('ret', *['backspace'] * 8, 'ret')
    time.sleep(1.5)
    saved = on_stick(s, 'config/network.txt') or b''
    check(b'ntp=off\n' in saved, 'and off', saved)
    m.end()


def plugs():
    """the stick pulled out in the middle of an upload, and the adapter pulled out and put back"""
    # QEMU never finishes a read from a stick plugged in after another was unplugged: changing sticks is in ftp.py
    m = Machine(stick('s.img', {'config/network.txt': ('ftp=on\npassword=%s\n' % PW).encode()}))
    check(m.wait('network: 10.0.2.15') and m.wait('network: saved'), 'started')
    f = ftp()
    f.voidcmd('TYPE I')
    c = f.transfercmd('STOR big.bin')
    c.sendall(os.urandom(1 << 20))
    time.sleep(.5)
    m.monitor('device_del d1')
    check(m.wait('stick removed', 5), 'the stick is missed')
    time.sleep(1)
    at = m.mark()
    m.ser.sendall(b'info\r')
    check(m.wait('picture', 5, at) or m.mark() > at + 20, 'the machine goes on')
    f.close()
    c.close()
    time.sleep(1)
    check(ftp(tries=2) is None, 'FTP is off without a stick')
    at = m.mark()
    m.monitor('device_del e')
    check(m.wait('network: no adapter', 10, at), 'the adapter is missed')
    at = m.mark()
    m.monitor('device_add usb-net,netdev=n,bus=x.0,port=3,id=e2')
    check(m.wait('network: 10.0.2.15', 25, at), 'and gets an address again', m.text[at:])
    m.end()


def call(method, path, password=PW):
    c = http.client.HTTPConnection('127.0.0.1', 8080, timeout=20)
    c.request(method, path, headers={'X-Password': password} if password is not None else {})
    r = c.getresponse()
    body = r.read()
    c.close()
    return r.status, body, r.headers


def png(b):
    """rows of red, green, blue"""
    assert b[:8] == b'\x89PNG\r\n\x1a\n'
    at, packed = 8, b''
    while at < len(b):
        n, = struct.unpack('>I', b[at:at + 4])
        kind, part = b[at + 4:at + 8], b[at + 8:at + 8 + n]
        assert struct.unpack('>I', b[at + 8 + n:at + 12 + n])[0] == zlib.crc32(kind + part)
        if kind == b'IHDR':
            w, h = struct.unpack('>II', part[:8])
        packed += part if kind == b'IDAT' else b''
        at += 12 + n
    raw, above, out = zlib.decompress(packed), bytes(w * 3), []
    assert len(raw) == h * (1 + w * 3)
    for y in range(h):
        line = raw[y * (1 + w * 3):(y + 1) * (1 + w * 3)]
        assert line[0] == 2
        above = bytes((x + a) & 255 for x, a in zip(line[1:], above))
        out.append(above)
    return w, h, b''.join(out)


def apps():
    """the apps over the web API: the list, and starting one from the menu, from standby and from another page"""
    a = lambda name, more=b'': b'name=%s\nkernel=k\n%s' % (name, more)
    files = {'config/network.txt': ('api=on\nftp=on\npassword=%s\n' % PW).encode(), 'config/prefs.txt': b'remember=yes\n'}
    folders = []
    for folder, text in (('My App & more', a(b'Say "hi" \\ there')), ('Twin 1', a(b'Twin')), ('Twin 2', a(b'Twin', b'network=wired\n'))):
        files.update({'apps/%s/app.txt' % folder: text, 'apps/%s/k' % folder: b'k' * 100})
        folders.append('trapdoor/apps/' + folder)
    s = stick('s.img', files, folders)
    start = lambda folder: call('PUT', '/v1/apps/%s:start' % urllib.parse.quote(folder, safe=''))
    info = lambda: json.loads(call('GET', '/v1/info')[1])

    def begin():
        m = Machine(s)
        check(m.wait('network: 10.0.2.15') and m.wait('API on') and m.wait('app: Twin'), 'on')
        return m

    m = begin()
    check(call('GET', '/v1/apps', None)[0] == 403 and call('PUT', '/v1/apps/Old:start', None)[0] == 403, 'not without the password')
    code, body, _ = call('GET', '/v1/apps')
    got = json.loads(body)
    check(code == 200 and got['apps'] == [
        {'folder': 'My App & more', 'name': 'Say "hi" \\ there', 'wired': False}, {'folder': 'Old', 'name': 'Old app', 'wired': False},
        {'folder': 'Twin 1', 'name': 'Twin', 'wired': False}, {'folder': 'Twin 2', 'name': 'Twin', 'wired': True}], 'the list', body)
    i = info()
    check(i['apps_read'] == got['apps_read'] and i['wireless'] is False, 'info has the same number')
    for bad in ('Nothing', 'old', 'x' * 200, '..'):
        check(start(bad)[0] == 404, 'no such app: ' + bad[:10])
    check(all(call('PUT', '/v1/apps/' + x)[0] == 404 for x in ('', ':start', 'Old', 'Old:stop', '%zz:start')), 'no such call')
    f = ftplib.FTP()
    f.connect('127.0.0.1', 2121, 20)
    f.login('a', PW)
    f.voidcmd("TYPE I")
    c = f.transfercmd('STOR big')
    c.sendall(b'x' * 100000)
    time.sleep(1)
    check(start('Old')[0] == 409, 'not while a file arrives')
    c.close()
    f.voidresp()
    f.quit()
    for _ in range(40):
        if info()['apps_read'] > got['apps_read']:
            break
        time.sleep(.25)
    check(info()['apps_read'] > got['apps_read'], 'the stick has been read again, and the number says so')
    # from standby, with a page open: it is told. The second of two with one name
    check(info()['menu'] is False, 'in standby')
    at = m.mark()
    check(start('Twin 2')[0] == 200, 'a start is answered')
    check(start('Old')[0] == 409, 'only one at a time')
    told = [info() for _ in range(1)]
    while not told[-1].get('starting') and len(told) < 40:
        time.sleep(.1)
        told.append(info())
    check(told[-1].get('starting') == 'Twin' and told[-1]['menu'], 'the page is told, and the menu is on', told[-1])
    check(m.wait('app: starting Twin', 20, at), 'and it starts', m.text[at:])
    m.end()
    check(b'last=Twin' in (on_stick(s, 'config/prefs.txt') or b''), 'remembered as from the menu', on_stick(s, 'config/prefs.txt'))

    del files['config/prefs.txt']                       # nothing remembered: the first is picked, and up from it is Tools
    s = stick('t.img', files, folders)
    m = begin()
    call('PUT', '/v1/keys/power')
    time.sleep(1)
    call('PUT', '/v1/keys/up,enter')
    time.sleep(1)
    open(OUT + '/tools.png', 'wb').write(call('GET', '/v1/screen')[1])
    time.sleep(3.5)                                     # no page is open
    at = m.mark()
    check(start('My App & more')[0] == 200 and m.wait('app: starting Say "hi"', 20, at), 'from another page of the menu', m.text[at:])
    m.end()


def api():
    """the web API: who may, what is running, the log, the picture, keys, and what keys may not do"""
    key = 'a-long-random-key-for-a-program-0123456789'
    salt = bytes(range(16))
    s = stick('s.img', {'config/network.txt': ('api=on\npassword=%s\nkey-hash=sha256$1$%s$%s\n' % (
        PW, salt.hex(), hashlib.sha256(salt + key.encode()).hexdigest())).encode()})
    m = Machine(s)
    check(m.wait('network: 10.0.2.15') and m.wait('API on') and m.wait('network: saved'), 'on')
    check(b'FTP on' not in m.text, 'without FTP')
    check(call('GET', '/v1/info', None)[0] == 403, 'no password: refused')
    check(call('GET', '/v1/info', 'wrong-password')[0] == 403, 'a wrong one: refused')
    code, body, _ = call('GET', '/v1/info', key)
    info = json.loads(body)
    check(code == 200 and info['build'] == open(W + '/build-id.txt').read().strip(), 'the build that runs, with the key', body)
    check(info['menu'] is False and info['stick_mb'] == 64 and info['address'] == '10.0.2.15', 'and its state', body)
    version = open(HERE + '/../VERSION').read().strip()
    check(info['program'] == 'trapdoor' and info['version'].startswith(version) and
          info['can'] == ['screen', 'log', 'keys', 'restart', 'apps'], 'who it is, and what it can', body)
    check(call('GET', '/v1/nothing')[0] == 404, 'no such call')

    code, log, h = call('GET', '/v1/log')
    m.read()
    check(code == 200 and log.startswith(b'trapdoor at EL') and b'network: 10.0.2.15' in log, 'the log from the start', log[:300])
    end = int(h['X-Log-End'])
    check(end == len(log), 'and where it ends')
    m.ser.sendall(b'info\r')
    time.sleep(1)
    code, more, h = call('GET', '/v1/log?from=%d' % end)
    check(code == 200 and b'info' in more and len(more) < 2000 and int(h['X-Log-End']) == end + len(more), 'only what is new', more)
    check(call('GET', '/v1/log?from=4294967295')[1] == b'', 'nothing from beyond the end')
    check(all(call('GET', '/v1/log?from=' + x)[0] == 400 for x in ('', '-1', 'x', '99999999999')), 'a bad from=')

    check(call('PUT', '/v1/keys/down')[0] == 409, 'keys while the menu is off')
    check(call('PUT', '/v1/keys/power')[0] == 200 and json.loads(call('GET', '/v1/info')[1])['menu'], 'the power button')
    check(all(call('PUT', '/v1/keys/' + x)[0] == 400 for x in ('', 'down,,up', 'down,', 'F13', 'x' * 300, '%00')), 'unknown keys')
    time.sleep(2)
    began = time.time()
    code, picture, _ = call('GET', '/v1/screen')
    print('     picture: %d KB in %.1f s' % (len(picture) / 1024, time.time() - began))
    m.monitor('pmemsave 0x48000000 3686400 "%s/back.raw"' % OUT)
    time.sleep(1)
    raw = open(OUT + '/back.raw', 'rb').read()
    w, h, rgb = png(picture)
    want = bytearray(len(raw) // 4 * 3)
    want[0::3], want[1::3], want[2::3] = raw[2::4], raw[1::4], raw[0::4]
    check((w, h) == (1280, 720) and rgb == bytes(want) and len(set(rgb)) > 10, 'the picture is what is on the screen')
    open(OUT + '/screen.png', 'wb').write(picture)

    at = m.mark()
    code, body, _ = call('PUT', '/v1/keys/up,up,enter,down,down,down,down,enter,down,down,down,enter')
    check(code == 200 and m.wait('FTP on', 5, at), 'to the Network page by keys, and FTP on', body)
    open(OUT + '/network.png', 'wb').write(call('GET', '/v1/screen')[1])

    # a page that asks before the NAND is written: put there by hand, as QEMU has no NAND
    call('PUT', '/v1/keys/esc,esc,up,enter')
    where = dict((x[2], int(x[0], 16)) for x in (l.split() for l in subprocess.run(
        ['aarch64-linux-gnu-nm', W + '/trapdoor.elf'], capture_output=True, text=True).stdout.splitlines()) if len(x) == 3)

    def word(name, v=None):
        at = m.mark()
        m.ser.sendall((('mw %x %x' % (where[name], v)) if v is not None else 'md %x 4' % where[name]).encode() + b'\r')
        m.wait('\n> ', 10, at)
        return m.text[at:]
    check('written' in word('restoring', 2).decode('latin-1'), 'on such a page')        # its first row is picked
    for k in ('enter', 'space', 'a', 'enter,enter'):
        check(call('PUT', '/v1/keys/' + k)[0] == 409, 'writing the NAND is not for the API: ' + k)
    text = word('holding').decode('latin-1')
    held = re.search(r': ([0-9a-f]{8}) ([0-9a-f]{8})', text)
    check(held and held.groups() == ('00000000', '00000000'), 'and no hold has begun', text)
    check(call('PUT', '/v1/keys/esc')[0] == 200, 'but Esc leaves the page')

    # what is not a request, and who says nothing
    for junk in (os.urandom(4000), b'GET / HTTP/1.1\r\nContent-Length: 99999\r\n\r\n', b'\r\n\r\n', b'GET /' + b'a' * 5000):
        c = socket.create_connection(('127.0.0.1', 8080), timeout=15)
        try:
            c.sendall(junk)
            got = c.recv(4000)
            check(not got or b' 400 ' in got.split(b'\r\n')[0], 'junk', got[:100])
        except OSError:
            pass
        c.close()
    # THE A1200 is chosen while a page is open: it is told before the start, which fails in QEMU, and then told nothing
    check('starting' not in json.loads(call('GET', '/v1/info')[1]), 'nothing is starting')
    at = m.mark()
    word('start_wanted', 1)
    check(json.loads(call('GET', '/v1/info')[1]).get('starting') == 'THE A1200', 'a page is told what starts')
    check(m.wait('stock: ', 10, at), 'and then it starts', m.text[at:])
    time.sleep(.5)
    check('starting' not in json.loads(call('GET', '/v1/info')[1]), 'and when it has not, that is over')
    # with no page open it does not wait
    time.sleep(3.5)
    at = m.mark()
    began = time.time()
    word('start_wanted', 1)
    check(m.wait('stock: ', 10, at) and time.time() - began < 1.5, 'no page, no wait', time.time() - began)

    at = m.mark()
    check(call('PUT', '/v1/restart')[0] == 200, 'a restart is answered')
    check(m.wait('restarting', 5, at) and m.wait('trapdoor at EL', 10, at) and m.wait('API on', 25, at) and
          m.wait('network: 10.0.2.15', 25, at), 'and it comes back', m.text[at:])
    code, page, h = call('GET', '/', None)
    check(code == 200 and page == open(HERE + '/../app/page.html', 'rb').read() and
          "default-src 'none'" in h['Content-Security-Policy'], 'the web page, without a password')
    check(b'network: ' not in page and call('GET', '/index', None)[0] == 403, 'and nothing else')
    # a browser's spare connections, which say nothing
    quiet = [socket.create_connection(('127.0.0.1', 8080), timeout=15) for _ in range(4)]
    time.sleep(.5)
    began = time.time()
    check(all(call('GET', '/v1/info')[0] == 200 for _ in range(5)) and time.time() - began < 2, 'silent ones hold nobody up',
          time.time() - began)
    quiet[0].sendall(('GET /v1/info HTTP/1.1\r\nX-Password: %s\r\n\r\n' % PW).encode())
    check(quiet[0].recv(100).startswith(b'HTTP/1.1 200'), 'and one of them can still ask')
    half = socket.create_connection(('127.0.0.1', 8080), timeout=15)
    half.sendall(b'GET /v1/in')
    check(call('GET', '/v1/info')[0] == 200, 'half a request is given up')
    began = time.time()
    try:
        gone = quiet[1].recv(10) == b''
    except OSError:
        gone = time.time() - began < 14
    check(gone, 'and so are the silent ones')
    for c in quiet + [half]:
        c.close()
    began = time.time()
    check(all(call('GET', '/v1/screen')[0] == 200 for _ in range(12)), 'again and again')
    print('     %.1f s for 12 pictures' % (time.time() - began))
    check([call('GET', '/v1/info', 'guess-%d' % i)[0] for i in range(5)] == [403] * 5 and
          call('GET', '/v1/info')[0] == 403, 'locked after five guesses, for the right one too')
    m.read()
    check(PW.encode() not in m.text and key.encode() not in m.text and PW.encode() not in log, 'no password in the log')
    m.end()
    saved = on_stick(s, 'config/network.txt') or b''
    check(b'api=on' in saved and b'ftp=on' in saved and b'key-hash=' in saved and PW.encode() not in saved, 'kept on the stick', saved)


FIRMWARE = b'\xe1\x88' + b'\0' * 30 + os.urandom(9000)      # its beginning is all that is looked at
AIR = 'correct horse 5'                                     # the pretend router's: test/wifi_air.c
NO_ADAPTER, SILENT, CABLE, DEAD, TURN_AWAY = 1, 2, 4, 8, 16


def out_there(m, what):
    """what the pretend adapter and router do from now on"""
    at = m.mark()
    m.ser.sendall(b'mw 4f000000 %x\r' % what)
    check(m.wait('written', 5, at), 'switched to %d' % what)
    return at


def to_wifi(m):
    """with the menu just switched on: Settings, Network, Wi-Fi"""
    m.keys('up', 'up')
    time.sleep(.5)
    m.keys('ret', 'down', 'down', 'down', 'down', 'ret', 'down', 'ret')


def join(m, password=AIR):
    """on the list, with the first network highlighted"""
    at = m.mark()
    m.keys('ret')
    m.type(password)
    m.keys('ret')
    return at


def wifi_machine(name='s.img', where='firmware'):
    settings = ('ftp=on\npassword=%s\n' % PW).encode()
    s = stick(name, {'config/network.txt': settings})
    sh('mmd', '-i', s, '::trapdoor/' + where)
    open(OUT + '/f', 'wb').write(FIRMWARE)
    sh('mcopy', '-i', s, OUT + '/f', '::trapdoor/%s/rtl8188eufw.bin' % where)
    return s


def joined_machine(where='firmware'):
    """one that has joined, by keyboard"""
    s = wifi_machine(where=where)
    m = Machine(s)
    check(m.wait('network: not set up') and m.wait('app: Old app'), 'an adapter, and nothing saved')
    m.ser.sendall(b'power\r')
    time.sleep(1)
    to_wifi(m)
    check(m.wait('wi-fi: 6 networks', 15), 'the networks are heard')
    at = join(m)
    check(m.wait('network: 10.0.2.15', 25, at) and m.wait('wi-fi: saved', 5, at), 'joined, with an address, and saved')
    return s, m


def transfers(what):
    f = ftp()
    data = os.urandom(1 << 20)
    check(f and put(f, 'air.bin', data).startswith('226') and get(f, 'air.bin') == data, what)
    if f:
        f.quit()


def wifi_join():
    """the list, what cannot be joined, a wrong password, the right one, and the next start"""
    s = wifi_machine()
    m = Machine(s)
    check(m.wait('network: not set up') and m.wait('app: Old app'), 'an adapter, and nothing saved')
    check(b'firmware' not in m.text, 'it is left asleep')
    m.ser.sendall(b'power\r')
    time.sleep(1)
    to_wifi(m)
    m.picture('1-looking')
    check(m.wait('wi-fi: 6 networks', 15), 'the networks are heard')
    m.picture('2-list')
    m.keys('down', 'ret')
    m.picture('3-open')
    m.keys(*['down'] * 6)
    m.picture('4-scrolled')
    m.keys(*['down'] * (8 - 7))
    at = join(m, 'wrong horse 55')
    check(m.wait('wi-fi: not joined', 15, at) and b'air: wrong password' in m.text, 'a wrong password is said to be')
    m.picture('5-wrong')
    m.keys('ret')
    at = m.mark()
    m.keys('ret')
    m.type(AIR)
    m.picture('6-password')
    check(on_stick(s, 'config/wifi.bin') is None, 'the wrong one was not saved')
    m.keys('ret')
    check(m.wait('network: 10.0.2.15', 25, at) and m.wait('wi-fi: saved', 5, at), 'the right one is, with an address')
    m.picture('7-joined')
    transfers('a file each way by FTP')
    m.end()
    image = open(s, 'rb').read()
    check(len(on_stick(s, 'config/wifi.bin') or b'') > 100, 'the file is there')
    for secret in (AIR.encode(), b'Home Net'):
        check(secret not in image and secret not in m.text, 'nowhere in clear: %s' % secret)
    r = subprocess.run(['fsck.fat', '-n', s], capture_output=True, text=True)
    check(r.returncode == 0, 'the stick is clean', r.stdout)
    m = Machine(s)
    check(m.wait('network: 10.0.2.15', 40), 'the next start joins by itself, in standby')
    at = out_there(m, TURN_AWAY)
    check(m.wait('connection lost', 5, at) and m.wait('air: a station has joined', 10, at) and
          m.wait('network: 10.0.2.15', 20, at), 'turned away, it goes back')
    transfers('and FTP goes on')
    m.end()


def wifi_router():
    """the router switched off and on"""
    s, m = joined_machine()
    at = out_there(m, SILENT)
    check(m.wait('the network has gone', 15, at), 'a router that is switched off is missed')
    check(m.wait('network: not connected', 10, at), 'and not heard')
    m.picture('1-gone')
    at = out_there(m, 0)
    check(m.wait('network: 10.0.2.15', 50, at), 'it is joined when it is back')
    m.end()


def wifi_adapter():
    """the adapter pulled out and put back, and the network forgotten"""
    s, m = joined_machine()
    at = out_there(m, NO_ADAPTER)
    check(m.wait('network: no adapter', 5, at), 'the adapter is missed')
    at = out_there(m, 0)
    check(m.wait('network: 10.0.2.15', 30, at), 'and goes back to its network')
    at = m.mark()
    m.keys('ret', 'up', 'up', 'ret')
    check(m.wait('wi-fi: forgotten', 5, at) and m.wait('wi-fi: saved', 5, at), 'forgotten')
    check(m.wait('network: not set up', 5, at), 'and left')
    m.picture('2-forgotten')
    m.end()


def wifi_cable():
    """the cable goes first"""
    s, m = joined_machine()
    transfers('FTP by Wi-Fi')
    at = out_there(m, CABLE)
    check(m.wait('network: asking...', 10, at) and m.wait('network: 10.0.2.16', 20, at), 'the cable takes over')
    m.picture('1-cable')                        # another adapter, another address: QEMU forwards only to the first
    at = out_there(m, 0)
    check(m.wait('network: asking...', 10, at) and m.wait('network: 10.0.2.15', 20, at), 'and Wi-Fi after it')
    transfers('FTP by Wi-Fi again')
    m.end()


def wifi_dead():
    """an adapter that answers no more, and does again; its firmware in an app's folder"""
    s, m = joined_machine('apps/Old/firmware')
    at = out_there(m, DEAD)
    check(m.wait('stopped answering', 20, at), 'a dead adapter is noticed')
    m.picture('2-dead')
    at = out_there(m, 0)
    check(m.wait('network: 10.0.2.15', 45, at), 'and woken again')
    m.end()


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
try:
    {'files': files, 'menu': menu, 'mouse': mouse, 'names': names, 'address': address, 'clock': clock, 'plugs': plugs, 'api': api, 'apps': apps, 'wifi-join': wifi_join, 'wifi-router': wifi_router,
     'wifi-adapter': wifi_adapter, 'wifi-cable': wifi_cable, 'wifi-dead': wifi_dead}[PART]()
except Exception:
    import traceback
    traceback.print_exc(file=sys.stdout)
    failures.append('stopped')
    subprocess.run(['pkill', '-f', OUT + '/mon'])
if failures and os.path.exists(OUT + '/serial.txt'):
    print(open(OUT + '/serial.txt', 'rb').read().decode('latin-1')[-3000:])
print('     %d s' % (time.time() - started))
sys.exit(1 if failures else 0)
