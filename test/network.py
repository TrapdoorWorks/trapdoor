#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""One QEMU machine running trapdoor with a USB Ethernet adapter and a stick, driven from outside. See network.sh"""
import ftplib, hashlib, io, os, shutil, socket, subprocess, sys, time

W, PART = sys.argv[1:3]
OUT = W + '/' + PART
HERE = os.path.dirname(os.path.abspath(__file__))
PW = 'Correct-Horse#7'
failures = []


def check(ok, what, detail=''):
    print('ok  ' if ok else 'FAIL', what, '' if ok else detail, flush=True)
    if not ok:
        failures.append(what)


def sh(*a):
    return subprocess.run(a, check=True, capture_output=True)


def stick(name, files):
    p = OUT + '/' + name
    sh('truncate', '-s', '64M', p)
    sh('mkfs.fat', '-F', '32', '-s', '1', p)
    for d in ('trapdoor', 'trapdoor/config', 'trapdoor/apps', 'trapdoor/apps/Old'):
        sh('mmd', '-i', p, '::' + d)
    for k, v in dict({'apps/Old/app.txt': b'name=Old app\nkernel=k\n', 'apps/Old/k': b'k' * 100}, **files).items():
        open(OUT + '/f', 'wb').write(v)
        sh('mcopy', '-i', p, OUT + '/f', '::trapdoor/' + k)
    return p


def on_stick(p, path):
    r = subprocess.run(['mtype', '-i', p, '::trapdoor/' + path], capture_output=True)
    return r.stdout if r.returncode == 0 else None


class Machine:
    def __init__(self, image, net=True):
        for s in ('mon', 'ser'):
            if os.path.exists(OUT + '/' + s):
                os.remove(OUT + '/' + s)
        self.text = b''
        self.q = subprocess.Popen(
            ('qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 -display none '
             '-kernel %s/trapdoor.elf -monitor unix:%s/mon,server,nowait -serial unix:%s/ser,server,wait '
             '-device qemu-xhci,id=x -device usb-kbd,bus=x.0,port=1 '
             '-netdev user,id=n,hostfwd=tcp:127.0.0.1:2121-:21,hostfwd=tcp:127.0.0.1:50000-:50000 '
             '-drive if=none,id=s1,format=raw,file=%s -device usb-storage,bus=x.0,port=2,drive=s1,id=d1 '
             % (W, OUT, OUT, image) + ('-device usb-net,netdev=n,bus=x.0,port=3,id=e' if net else '')).split(),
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
        odd = {'-': 'minus', '#': 'shift-3', ' ': 'spc'}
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
    check(f.pwd() == '/', 'and the client is still logged in')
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
    try:
        socket.create_connection(('127.0.0.1', 2121), timeout=3).recv(10) and check(False, 'nobody answers')
    except OSError:
        pass
    m.ser.sendall(b'power\r')
    time.sleep(1.5)
    m.keys('down', 'down')
    time.sleep(1)
    m.keys('ret')
    m.picture('1-settings')
    m.keys('down', 'down', 'down', 'down', 'ret')
    m.picture('2-network')
    m.keys('down', 'down', 'ret')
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


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
try:
    {'files': files, 'menu': menu, 'plugs': plugs}[PART]()
except Exception:
    import traceback
    traceback.print_exc(file=sys.stdout)
    failures.append('stopped')
    subprocess.run(['pkill', '-f', OUT + '/mon'])
if failures and os.path.exists(OUT + '/serial.txt'):
    print(open(OUT + '/serial.txt', 'rb').read().decode('latin-1')[-3000:])
sys.exit(1 if failures else 0)
