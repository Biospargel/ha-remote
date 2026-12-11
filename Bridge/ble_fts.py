"""BLE access to the files of the watch app (UNA "File Transfer Service", service 0xFEBB).

Lets the bridge do over Bluetooth what it otherwise does over the USB drive: read cmd.txt / items.txt,
write state.txt / items.txt. Protocol: Docs/BLE-File-Transfer-Service.md in the UNA SDK (classic, v4,
stop-and-wait: it is enough for these tiny files and works with every watch version).

Needs the third-party package `bleak` (MIT):  pip install bleak
The computer must be bonded (paired) with the watch once, see the README.
"""
import asyncio
import struct
import threading
import time

SERVICE_CHAR = "ADAF0002-4669-6C65-5472-616E73666572"
APP_DIR = "/Apps/HaRemote"

READ, READ_DATA, READ_PACING = 0x10, 0x11, 0x12
WRITE, WRITE_PACING, WRITE_DATA = 0x20, 0x21, 0x22
OK, ERR_NO_FILE = 0x01, 0x03


class FtsError(OSError):
    pass


# ---------------------------------------------------------------- wire format (pure functions)

def enc_read(path, offset=0, size=4096):
    p = path.encode("utf-8")
    return struct.pack("<BBHII", READ, 0, len(p), offset, size) + p


def enc_read_pacing(offset, size=4096):
    return struct.pack("<BBHII", READ_PACING, OK, 0, offset, size)


def dec_read_data(msg):
    cmd, status, _r, off, total, n = struct.unpack_from("<BBHIII", msg, 0)
    if cmd != READ_DATA:
        raise FtsError(f"unexpected answer 0x{cmd:02X}")
    return status, off, total, msg[16:16 + n]


def enc_write(path, total, offset=0, now_ns=None):
    p = path.encode("utf-8")
    now_ns = time.time_ns() if now_ns is None else now_ns
    return struct.pack("<BBHIQI", WRITE, 0, len(p), offset, now_ns, total) + p


def enc_write_data(offset, data):
    return struct.pack("<BBHII", WRITE_DATA, OK, 0, offset, len(data)) + data


def dec_write_pacing(msg):
    cmd, status, _r, off, _t, free = struct.unpack_from("<BBHIQI", msg, 0)
    if cmd != WRITE_PACING:
        raise FtsError(f"unexpected answer 0x{cmd:02X}")
    return status, off, free


# ---------------------------------------------------------------- client

class FtsClient:
    """One connection. All methods are coroutines; `client` is a bleak BleakClient (or a test double)."""

    def __init__(self, client, timeout=5.0):
        self.c = client
        self.timeout = timeout
        self.q = asyncio.Queue()

    async def open(self):
        await self.c.start_notify(SERVICE_CHAR, lambda _h, data: self.q.put_nowait(bytes(data)))

    def _chunk(self):
        mtu = getattr(self.c, "mtu_size", 23) or 23
        return max(16, min(mtu - 3 - 12, 400))

    async def _next(self):
        try:
            return await asyncio.wait_for(self.q.get(), self.timeout)
        except asyncio.TimeoutError:
            raise FtsError("watch did not answer (timeout)")

    def _drain(self):
        while not self.q.empty():
            self.q.get_nowait()

    async def read_file(self, path):
        """Whole file as bytes; b'' if it does not exist."""
        self._drain()
        await self.c.write_gatt_char(SERVICE_CHAR, enc_read(path), response=False)
        buf = bytearray()
        while True:
            status, off, total, data = dec_read_data(await self._next())
            if status == ERR_NO_FILE:
                return b""
            if status != OK:
                raise FtsError(f"read {path}: status {status}")
            if off == len(buf):
                buf += data
            if len(buf) >= total:
                return bytes(buf)
            await self.c.write_gatt_char(SERVICE_CHAR, enc_read_pacing(len(buf)), response=False)

    async def write_file(self, path, data):
        if not data:
            raise FtsError("empty files are not written")
        self._drain()
        await self.c.write_gatt_char(SERVICE_CHAR, enc_write(path, len(data)), response=False)
        status, _off, free = dec_write_pacing(await self._next())
        if status != OK:
            raise FtsError(f"write {path}: status {status}")
        sent, step = 0, self._chunk()
        while sent < len(data):
            part = data[sent:sent + step]
            await self.c.write_gatt_char(SERVICE_CHAR, enc_write_data(sent, part), response=False)
            status, _off, free = dec_write_pacing(await self._next())
            if status != OK:
                raise FtsError(f"write {path}: status {status}")
            sent += len(part)
            if free == 0:
                break
        if free != 0:
            raise FtsError(f"write {path}: watch did not confirm the end")


# ---------------------------------------------------------------- synchronous wrapper for the bridge

class BleFolder:
    """Keeps one connection to the watch alive in a background thread; read()/write() block and are thread safe."""

    def __init__(self, address, app_dir=APP_DIR):
        self.address = address
        self.app_dir = app_dir.rstrip("/")
        self.loop = asyncio.new_event_loop()
        self.lock = threading.Lock()
        self.fts = None
        self.client = None
        threading.Thread(target=self.loop.run_forever, daemon=True).start()

    async def _ensure(self):
        if self.fts is not None and self.client.is_connected:
            return
        from bleak import BleakClient  # imported late: USB users do not need it
        await self._close()
        client = BleakClient(self.address, timeout=15)
        await client.connect()
        fts = FtsClient(client)
        await fts.open()
        self.client, self.fts = client, fts

    async def _close(self):
        if self.client is not None:
            try:
                await self.client.disconnect()
            except Exception:
                pass
        self.client = self.fts = None

    async def _do(self, op, name, data=None):
        path = f"{self.app_dir}/{name}"
        try:
            await self._ensure()
            return await (self.fts.read_file(path) if op == "r" else self.fts.write_file(path, data))
        except Exception as exc:
            await self._close()  # reconnect on the next call
            raise FtsError(f"BLE {self.address}: {exc}") from exc

    def _run(self, op, name, data=None):
        with self.lock:
            fut = asyncio.run_coroutine_threadsafe(self._do(op, name, data), self.loop)
            return fut.result(timeout=40)

    def read(self, name):
        return self._run("r", name).decode("utf-8", "replace")

    def write(self, name, text):
        self._run("w", name, text.encode("utf-8"))
