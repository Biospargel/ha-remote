import asyncio, struct, sys, types, zlib
sys.path.insert(0, ""+__import__("os").path.join(__import__("os").path.dirname(__import__("os").path.abspath(__file__)),"..","Bridge")+"")
import ble_fts as B

class FakeWatch:
    """Classic FTS (v4) like the doc: ATT payload 20 bytes -> small chunks, to test reassembly."""
    mtu_size = 23
    is_connected = True
    def __init__(self): self.files = {"/Apps/HaRemote/cmd.txt": b"7|light.a|toggle\n" + b"x"*70, "/Apps/HaRemote/items.txt": b"A|light.a|toggle\n"}; self.cb=None; self.w=None
    async def connect(self): pass
    async def disconnect(self): self.is_connected=False
    async def start_notify(self, ch, cb): self.cb = cb
    def n(self, b): self.cb(None, bytearray(b))
    async def write_gatt_char(self, ch, data, response=False):
        data = bytes(data); cmd = data[0]
        if cmd == 0x10:
            _, _, pl, off, size = struct.unpack_from("<BBHII", data); path = data[12:12+pl].decode()
            self.path = path; self.send(path, off, size)
        elif cmd == 0x12:
            _, _, _, off, size = struct.unpack_from("<BBHII", data); self.send(self.path, off, size)
        elif cmd == 0x20:
            _, _, pl, off, t, total = struct.unpack_from("<BBHIQI", data); self.w = [data[20:20+pl].decode(), bytearray(), total]
            self.n(struct.pack("<BBHIQI", 0x21, 1, 0, 0, t, total))
        elif cmd == 0x22:
            _, _, _, off, dn = struct.unpack_from("<BBHII", data); self.w[1] += data[12:12+dn]
            free = self.w[2] - len(self.w[1]); self.n(struct.pack("<BBHIQI", 0x21, 1, 0, off, 0, free))
            if free == 0: self.files[self.w[0]] = bytes(self.w[1])
    def send(self, path, off, size):
        if path not in self.files: return self.n(struct.pack("<BBHIII", 0x11, 3, 0, 0, 0, 0))
        f = self.files[path]; chunk = f[off:off+min(size, 4)]  # tiny packets: forces a pacing round trip each time
        self.n(struct.pack("<BBHIII", 0x11, 1, 0, off, len(f), len(chunk)) + chunk)

async def main():
    w = FakeWatch(); c = B.FtsClient(w); await c.open()
    assert await c.read_file("/Apps/HaRemote/cmd.txt") == w.files["/Apps/HaRemote/cmd.txt"]
    assert await c.read_file("/Apps/HaRemote/nope.txt") == b""
    big = ("@beat=5\n" + "".join(f"light.l{i}=on\n" for i in range(40))).encode()
    await c.write_file("/Apps/HaRemote/state.txt", big)
    assert w.files["/Apps/HaRemote/state.txt"] == big, "write mismatch"
    print("FtsClient ok:", len(big), "bytes written in", -(-len(big)//(w.mtu_size-3-12)), "chunks")
asyncio.run(main())

# BleFolder with the fake in place of bleak
w2 = FakeWatch()
mod = types.ModuleType("bleak"); mod.BleakClient = lambda addr, timeout=0: w2; sys.modules["bleak"] = mod
f = B.BleFolder("AA:BB")
assert f.read("items.txt") == "A|light.a|toggle\n"
f.write("state.txt", "@beat=1\nlight.a=on\n"); assert w2.files["/Apps/HaRemote/state.txt"] == b"@beat=1\nlight.a=on\n"
w2.is_connected = False; assert f.read("items.txt").startswith("A|")  # reconnect path (is_connected False -> new client)
print("BleFolder ok")
