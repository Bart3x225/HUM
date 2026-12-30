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
signal.pause()
