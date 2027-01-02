#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""trapdoor's web API from a PC (docs/network.md).
usage: a1200.py info | log [FROM] | screen FILE.png | keys down,down,enter | restart | apps | start FOLDER
A1200: the machine's address (a1200.local). KEY: a file with its password or key (~/.a1200_key)"""
import http.client, os, sys, urllib.parse


def call(method, path):
    c = http.client.HTTPConnection(os.environ.get('A1200', 'a1200.local'), timeout=30)
    c.request(method, path, headers={'X-Password': open(os.environ.get('KEY', os.path.expanduser('~/.a1200_key'))).read().strip()})
    r = c.getresponse()
    return r.status, r.read()


a = sys.argv[1:]
if a == ['info']:
    status, body = call('GET', '/v1/info')
elif a[:1] == ['log'] and len(a) < 3:
    status, body = call('GET', '/v1/log' + ('?from=' + a[1] if a[1:] else ''))
elif a[:1] == ['screen'] and len(a) == 2:
    status, body = call('GET', '/v1/screen')
    if status == 200:
        open(a[1], 'wb').write(body)
        body = b''
elif a[:1] == ['keys'] and len(a) == 2:
    status, body = call('PUT', '/v1/keys/' + a[1])
elif a == ['apps']:
    status, body = call('GET', '/v1/apps')
elif a[:1] == ['start'] and len(a) == 2:
    status, body = call('PUT', '/v1/apps/' + urllib.parse.quote(a[1], safe='') + ':start')
elif a == ['restart']:
    status, body = call('PUT', '/v1/restart')
else:
    sys.exit(__doc__)
sys.stdout.write(body.decode('utf-8', 'replace'))
sys.exit(status != 200)
