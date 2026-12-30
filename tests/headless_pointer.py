"""Give Sway's empty test seat pointer capability. Sway IPC drives the probe."""
import os
from pathlib import Path
import signal
import socket
from struct import pack, unpack

runtime = Path(os.environ['XDG_RUNTIME_DIR'])
if (runtime.parent != Path(os.environ['TMPDIR']) or not runtime.name.startswith('hm.')
        or os.environ.get('WLR_BACKENDS') != 'headless'):
    raise SystemExit('Only for the nested test compositor')

client = socket.socket(socket.AF_UNIX)
client.settimeout(3)
client.connect(str(runtime / 'wayland-1'))


def send(target, opcode, payload):
    client.sendall(pack('II', target, (8 + len(payload)) << 16 | opcode) + payload)


# Request registry (2), delimit its globals with a sync callback (3).
send(1, 1, pack('I', 2))
send(1, 0, pack('I', 3))
manager = None
while True:
    obj, header = unpack('II', client.recv(8, socket.MSG_WAITALL))
    body = client.recv((header >> 16) - 8, socket.MSG_WAITALL)
    if obj == 3:
        break
    if obj == 2 and (header & 65535) == 0:
        name, size = unpack('II', body[:8])
        if body[8:8 + size] == b'zwlr_virtual_pointer_manager_v1\0':
            manager = body[:-4]
if manager is None:
    raise SystemExit('No virtual pointer protocol')
# Bind version 1 (4); ask for one device (5) on the default seat.
send(2, 0, manager + pack('II', 1, 4))
send(4, 0, pack('II', 0, 5))
# The test driver requests a short drag exclusively on this private device.
import time

def stroke(*_):
    def now():
        return int(time.monotonic() * 1000) % (1 << 32)
    def move(x,y):
        send(5, 1, pack('IIIII', now(), x, y, 1280, 720))
        send(5, 4, b'')
    move(950, 84)
    time.sleep(.04)
    send(5, 2, pack('III', now(), 272, 1))
    send(5, 4, b'')
    time.sleep(.05)
    for i in range(1,31):
        move(950 - 5*i, 84 + i)
        time.sleep(.002)
    time.sleep(.15)
    send(5, 2, pack('III', now(), 272, 0))
    send(5, 4, b'')

signal.signal(signal.SIGUSR1, stroke)
while True:
    signal.pause()
