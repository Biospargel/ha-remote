#!/usr/bin/env python3
"""HaRemote bridge: connects the UNA Watch app to any Home Assistant.

It does two things (Python standard library only, no installation needed):

1. Setup page   http://localhost:8099
   Log in to YOUR Home Assistant (URL + long-lived token), pick the entities,
   name them, put them in order. The result is written to items.txt in the
   app folder of the watch. The token stays on this computer (config.json, mode 600).

2. Bridge loop  (runs while this program runs)
   cmd.txt    (watch -> here)  "seq|entity_id|action"  -> Home Assistant service call
   items.txt  (here -> watch)  which entities the watch shows
   state.txt  (here -> watch)  "@beat=<counter>" + "entity_id=state" per line, every few seconds.
              The counter tells the watch that the bridge is running.

Usage:
  python3 ha_bridge.py                          # folder is searched, or entered on the page
  python3 ha_bridge.py /media/till/UNA/Apps/HaRemote
  python3 ha_bridge.py --port 8099 --no-browser

Optional environment (overrides the saved login): HA_URL, HA_TOKEN
"""
import argparse
import glob
import json
import os
import re
import ssl
import sys
import threading
import time
import unicodedata
import urllib.error
import urllib.request
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG_DIR = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config"), "ha-remote")
CONFIG_PATH = os.path.join(CONFIG_DIR, "config.json")

POLL_S = float(os.environ.get("POLL_S", "1"))
STATE_EVERY_S = float(os.environ.get("STATE_EVERY_S", "3"))

# Limits of the watch app (Commands.hpp / Service.hpp): label 23 bytes, entity 47, action 15, 8 items.
MAX_ITEMS, LABEL_BYTES, ENTITY_LEN, ACTION_LEN = 8, 23, 47, 15
FONT_EXTRA = "ÄÖÜäöüß"  # besides ASCII the watch fonts hold only these

# Entities of these domains have no state worth showing on the watch (a scene's state is a timestamp).
STATELESS_DOMAINS = {"scene", "script", "button", "input_button"}

# Domains offered on the setup page, with the actions that make sense on a remote (first = default).
DOMAIN_ACTIONS = {
    "light": ["toggle", "turn_on", "turn_off"],
    "switch": ["toggle", "turn_on", "turn_off"],
    "input_boolean": ["toggle", "turn_on", "turn_off"],
    "fan": ["toggle", "turn_on", "turn_off"],
    "cover": ["toggle", "open_cover", "close_cover", "stop_cover"],
    "lock": ["lock", "unlock", "open"],
    "scene": ["turn_on"],
    "script": ["turn_on"],
    "button": ["press"],
    "input_button": ["press"],
    "automation": ["trigger", "toggle", "turn_on", "turn_off"],
    "vacuum": ["start", "pause", "return_to_base"],
    "media_player": ["media_play", "media_pause", "toggle"],
}

_lock = threading.Lock()
_cfg = {"url": "", "token": "", "verify_tls": True, "folder": ""}
_status = {"ha_ok": None, "ha_error": ""}  # filled by the bridge loop


# ---------------------------------------------------------------- config

def load_config():
    try:
        with open(CONFIG_PATH, encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        data = {}
    with _lock:
        for key in _cfg:
            if key in data:
                _cfg[key] = data[key]
        if os.environ.get("HA_URL"):
            _cfg["url"] = os.environ["HA_URL"]
        if os.environ.get("HA_TOKEN"):
            _cfg["token"] = os.environ["HA_TOKEN"]


def save_config():
    os.makedirs(CONFIG_DIR, exist_ok=True)
    with _lock:
        data = dict(_cfg)
    fd = os.open(CONFIG_PATH, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    try:
        os.chmod(CONFIG_PATH, 0o600)
    except OSError:
        pass


def cfg():
    with _lock:
        return dict(_cfg)


def normalize_url(url):
    url = (url or "").strip().rstrip("/")
    if url and not re.match(r"^https?://", url, re.I):
        url = "http://" + url
    if url.lower().endswith("/api"):
        url = url[:-4]
    return url


# ---------------------------------------------------------------- Home Assistant

def ha(method, path, body=None, conf=None, timeout=10):
    conf = conf or cfg()
    if not conf["url"] or not conf["token"]:
        raise ConnectionError("Home Assistant ist nicht verbunden")
    req = urllib.request.Request(
        conf["url"] + path,
        data=None if body is None else json.dumps(body).encode(),
        method=method,
        headers={"Authorization": "Bearer " + conf["token"], "Content-Type": "application/json"},
    )
    ctx = None
    if conf["url"].startswith("https") and not conf["verify_tls"]:
        ctx = ssl._create_unverified_context()
    with urllib.request.urlopen(req, timeout=timeout, context=ctx) as resp:
        return json.loads(resp.read() or b"null")


def explain(exc):
    if isinstance(exc, urllib.error.HTTPError):
        if exc.code == 401:
            return "Token abgelehnt (401). Ist es ein gültiges langlebiges Zugriffstoken?"
        if exc.code == 404:
            return "Home Assistant antwortet nicht unter dieser Adresse (404). Stimmt die URL?"
        return f"Home Assistant antwortet mit Fehler {exc.code}"
    if isinstance(exc, urllib.error.URLError):
        reason = exc.reason
        if isinstance(reason, ssl.SSLError):
            return "TLS-Zertifikat nicht vertrauenswürdig. Bei selbstsigniertem Zertifikat die Prüfung abschalten."
        return f"Keine Verbindung: {reason}"
    if isinstance(exc, TimeoutError):
        return "Zeitüberschreitung, Home Assistant antwortet nicht"
    return str(exc) or exc.__class__.__name__


def list_entities():
    out = []
    for st in ha("GET", "/api/states"):
        entity = st.get("entity_id", "")
        domain = entity.split(".", 1)[0]
        attrs = st.get("attributes") or {}
        out.append({
            "id": entity,
            "name": attrs.get("friendly_name") or entity,
            "state": st.get("state", ""),
            "domain": domain,
            "supported": domain in DOMAIN_ACTIONS,
        })
    out.sort(key=lambda e: (e["domain"], e["name"].lower()))
    return out


# ---------------------------------------------------------------- watch folder / items

def read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except OSError:
        return ""


_ble = {}


def is_ble(folder):
    return str(folder).lower().startswith("ble:")


def ble_for(folder):
    """One long-lived BLE connection per address (folder = "ble:AA:BB:CC:DD:EE:FF")."""
    addr = folder[4:].strip()
    if addr not in _ble:
        from ble_fts import BleFolder
        _ble[addr] = BleFolder(addr)
    return _ble[addr]


def fs_read(folder, name):
    if is_ble(folder):
        try:
            return ble_for(folder).read(name)
        except OSError as exc:
            _status["ble_error"] = str(exc)
            raise
    return read(os.path.join(folder, name))


def fs_write(folder, name, text):
    if is_ble(folder):
        ble_for(folder).write(name, text)
        return
    with open(os.path.join(folder, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def parse_items(text):
    items = []
    for line in text.splitlines():
        parts = line.split("|")
        if len(parts) == 3 and not line.startswith("#"):
            items.append({"label": parts[0].strip(), "entity": parts[1].strip(), "action": parts[2].strip()})
    return items


def entities(folder):
    return [i["entity"] for i in parse_items(fs_read(folder, "items.txt"))]


def fit_label(label):
    """Characters the watch fonts lack are transliterated, then cut to 23 bytes."""
    out = []
    for ch in unicodedata.normalize("NFC", label):
        if ch in FONT_EXTRA or 0x20 <= ord(ch) <= 0x7E:
            out.append(ch)
        else:
            base = unicodedata.normalize("NFKD", ch).encode("ascii", "ignore").decode()
            out.append(base)
    text = re.sub(r"\s+", " ", "".join(out).replace("|", " ")).strip()
    while len(text.encode("utf-8")) > LABEL_BYTES:
        text = text[:-1].rstrip()
    return text


def clean_items(raw):
    if not isinstance(raw, list):
        raise ValueError("Ungültige Liste")
    if len(raw) > MAX_ITEMS:
        raise ValueError(f"Höchstens {MAX_ITEMS} Einträge")
    items = []
    for it in raw:
        label = fit_label(str(it.get("label", "")))
        entity = str(it.get("entity", "")).strip()
        action = str(it.get("action", "")).strip()
        if not re.fullmatch(r"[a-z_]+\.[a-z0-9_]+", entity) or len(entity) > ENTITY_LEN:
            raise ValueError(f"Ungültige Entität: {entity!r}")
        if not re.fullmatch(r"[a-z_]+", action) or len(action) > ACTION_LEN:
            raise ValueError(f"Ungültige Aktion für {entity}: {action!r} (a-z und _, höchstens {ACTION_LEN} Zeichen)")
        items.append({"label": label or entity.split(".", 1)[1][:LABEL_BYTES], "entity": entity, "action": action})
    return items


def write_items(folder, items):
    text = "".join(f"{i['label']}|{i['entity']}|{i['action']}\n" for i in items)
    fs_write(folder, "items.txt", text)


def find_folders():
    """Typical mount points of the watch's USB drive."""
    patterns = [
        "/media/*/*/Apps/HaRemote", "/run/media/*/*/Apps/HaRemote", "/Volumes/*/Apps/HaRemote",
        "/media/*/Apps/HaRemote", "/mnt/*/Apps/HaRemote",
    ] + [f"{d}:/Apps/HaRemote" for d in "DEFGHIJKLMNOPQRSTUVWXYZ"]
    found = []
    for pat in patterns:
        found += [p for p in glob.glob(pat) if os.path.isdir(p)]
    return sorted(set(found))


def valid_folder(path):
    return bool(path) and (is_ble(path) and len(path) > 6 or os.path.isdir(path))


# ---------------------------------------------------------------- bridge loop

_beat = int(time.time()) % 100000


def write_states(folder):
    """state.txt: a heartbeat line (the watch checks that it keeps changing), then one line per entity."""
    global _beat
    _beat += 1
    lines = [f"@beat={_beat}"]
    for entity in entities(folder):
        if entity.split(".", 1)[0] in STATELESS_DOMAINS:
            lines.append(f"{entity}=--")
            continue
        try:
            lines.append(f"{entity}={ha('GET', '/api/states/' + entity)['state']}")
            _status.update(ha_ok=True, ha_error="")
        except (OSError, KeyError, ValueError) as exc:
            _status.update(ha_ok=False, ha_error=explain(exc))
            print("state failed:", entity, explain(exc), file=sys.stderr)
    fs_write(folder, "state.txt", "\n".join(lines) + "\n")


def bridge_loop():
    last_seq = None
    seq_folder = ""
    next_state = 0.0
    while True:
        conf = cfg()
        folder = conf["folder"]
        if not (valid_folder(folder) and conf["url"] and conf["token"]):
            time.sleep(1)
            continue
        try:
            if last_seq is None or seq_folder != folder:  # ignore commands from before we started
                head = fs_read(folder, "cmd.txt").split("|")[0]
                last_seq = int(head) if head.isdigit() else 0
                seq_folder = folder
            parts = fs_read(folder, "cmd.txt").strip().split("|")
            if len(parts) == 3 and parts[0].isdigit() and int(parts[0]) > last_seq:
                last_seq = int(parts[0])
                seq, entity, action = parts
                domain = entity.split(".", 1)[0]
                if domain not in DOMAIN_ACTIONS or not re.fullmatch(r"[a-z_]+", action):
                    print(f"#{seq}: {entity} {action} ignored (not allowed)", file=sys.stderr)
                else:
                    try:
                        ha("POST", f"/api/services/{domain}/{action}", {"entity_id": entity})
                        print(f"#{seq}: {entity} {action} ok")
                        next_state = 0.0  # report the new state right away
                    except (OSError, ValueError) as exc:
                        print(f"#{seq}: {entity} {action} FAILED: {explain(exc)}", file=sys.stderr)
            if time.time() >= next_state:
                write_states(folder)
                next_state = time.time() + STATE_EVERY_S
        except OSError as exc:  # drive unplugged, watch out of Bluetooth range etc.
            print("folder:", exc, file=sys.stderr)
        time.sleep(POLL_S)


# ---------------------------------------------------------------- web server

class Handler(BaseHTTPRequestHandler):
    server_version = "HaRemoteSetup"

    def log_message(self, fmt, *args):
        pass

    def _allowed(self):
        """Only this computer may talk to the page (DNS rebinding / cross-site protection)."""
        port = self.server.server_address[1]
        hosts = {f"localhost:{port}", f"127.0.0.1:{port}", f"[::1]:{port}"}
        if self.headers.get("Host", "") not in hosts:
            return False
        origin = self.headers.get("Origin")
        return origin is None or origin.split("://", 1)[-1] in hosts

    def _send(self, code, payload, ctype="application/json; charset=utf-8"):
        body = payload if isinstance(payload, bytes) else json.dumps(payload).encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'")
        self.end_headers()
        self.wfile.write(body)

    def _fail(self, code, message):
        self._send(code, {"error": message})

    def do_GET(self):
        if not self._allowed():
            return self._fail(403, "Nicht erlaubt")
        path = self.path.split("?", 1)[0]
        if path == "/":
            with open(os.path.join(HERE, "setup.html"), "rb") as f:
                return self._send(200, f.read(), "text/html; charset=utf-8")
        if path == "/api/status":
            conf = cfg()
            folder = conf["folder"]
            return self._send(200, {
                "connected": bool(conf["url"] and conf["token"]),
                "url": conf["url"],
                "verify_tls": conf["verify_tls"],
                "folder": folder,
                "folder_ok": valid_folder(folder),
                "folder_candidates": find_folders(),
                "items": parse_items(fs_read(folder, "items.txt")) if valid_folder(folder) else [],
                "ha_ok": _status["ha_ok"],
                "ha_error": _status["ha_error"],
                "domain_actions": DOMAIN_ACTIONS,
                "limits": {"items": MAX_ITEMS, "label_bytes": LABEL_BYTES, "action": ACTION_LEN},
            })
        if path == "/api/entities":
            try:
                return self._send(200, {"entities": list_entities()})
            except (OSError, ValueError) as exc:
                return self._fail(502, explain(exc))
        self._fail(404, "Nicht gefunden")

    def do_POST(self):
        if not self._allowed():
            return self._fail(403, "Nicht erlaubt")
        if "application/json" not in self.headers.get("Content-Type", ""):
            return self._fail(415, "JSON erwartet")
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if length > 64 * 1024:
                return self._fail(413, "Zu groß")
            data = json.loads(self.rfile.read(length) or b"{}")
        except ValueError:
            return self._fail(400, "Ungültiges JSON")

        path = self.path.split("?", 1)[0]
        if path == "/api/connect":
            conf = cfg()
            url = normalize_url(data.get("url", conf["url"]))
            token = str(data.get("token", "")).strip() or conf["token"]
            conf.update(url=url, token=token, verify_tls=bool(data.get("verify_tls", True)))
            if not url or not token:
                return self._fail(400, "URL und Token eintragen")
            try:
                info = ha("GET", "/api/config", conf=conf)
            except (OSError, ValueError) as exc:
                return self._fail(400, explain(exc))
            with _lock:
                _cfg.update(url=url, token=token, verify_tls=conf["verify_tls"])
            save_config()
            return self._send(200, {"ok": True, "name": info.get("location_name", ""), "version": info.get("version", "")})

        if path == "/api/disconnect":
            with _lock:
                _cfg["token"] = ""
            save_config()
            return self._send(200, {"ok": True})

        if path == "/api/folder":
            folder = str(data.get("folder", "")).strip()
            if not valid_folder(folder):
                return self._fail(400, "Ordner nicht gefunden")
            with _lock:
                _cfg["folder"] = folder
            save_config()
            return self._send(200, {"ok": True, "items": parse_items(fs_read(folder, "items.txt"))})

        if path == "/api/items":
            folder = cfg()["folder"]
            if not valid_folder(folder):
                return self._fail(400, "Erst den Uhr-Ordner wählen (…/Apps/HaRemote)")
            try:
                items = clean_items(data.get("items"))
                write_items(folder, items)
            except ValueError as exc:
                return self._fail(400, str(exc))
            except OSError as exc:
                return self._fail(500, f"Schreiben fehlgeschlagen: {exc}")
            return self._send(200, {"ok": True, "items": items})

        self._fail(404, "Nicht gefunden")


def main():
    ap = argparse.ArgumentParser(description="HaRemote bridge + setup page")
    ap.add_argument("folder", nargs="?", help="app folder on the watch drive (…/Apps/HaRemote)")
    ap.add_argument("--ble", metavar="ADDRESS", help="use Bluetooth instead of USB (address of the paired watch)")
    ap.add_argument("--port", type=int, default=8099)
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()

    load_config()
    if args.ble:
        with _lock:
            _cfg["folder"] = "ble:" + args.ble.strip()
    elif args.folder:
        with _lock:
            _cfg["folder"] = os.path.abspath(args.folder)
    elif not valid_folder(cfg()["folder"]):
        found = find_folders()
        if len(found) == 1:
            with _lock:
                _cfg["folder"] = found[0]

    threading.Thread(target=bridge_loop, daemon=True).start()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    url = f"http://localhost:{args.port}"
    print(f"HaRemote Bridge läuft. Einrichtung: {url}   (Beenden mit Strg+C)")
    if not args.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
