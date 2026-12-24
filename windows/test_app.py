"""Runs the real .exe against a local web server: python -I test_app.py APP REPOSITORY OUTPUT"""
import hashlib, http.server, json, os, pathlib, shutil, struct, subprocess, sys, threading, zlib

app, repository, output = (pathlib.Path(p).resolve() for p in sys.argv[1:4])
page = (repository / "index.html").read_bytes()
library = (repository / "vendor/three.module.min.js").read_bytes()
files = {}
seen = []


class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = files.get(self.path)
        etag = '"%s"' % hashlib.md5(body or b"").hexdigest()
        status = 404 if body is None else 304 if self.headers.get("If-None-Match") == etag else 200
        seen.append(f"{status} {self.path}")
        self.send_response(status)
        if status == 200:
            self.send_header("ETag", etag)
            self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if status == 200:
            self.wfile.write(body)

    def log_message(self, *_):
        pass


def publish(version, broken=False):
    new = page.replace(b"<html", b'<html data-version="%s"' % version.encode(), 1)
    if broken:
        new = new.replace(b'<script type="module">', b'<script type="module">throw 1;', 1)
    files.update({"/index.html": new, "/vendor/three.module.min.js": library})


def colours(path):
    """Number of distinct colours in a PNG: a drawn 3D scene has thousands, a blank page a handful."""
    data, at, packed = path.read_bytes(), 8, b""
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        if kind == b"IHDR":
            width, height, depth, colour = struct.unpack(">IIBB", data[at + 8:at + 18])
        if kind == b"IDAT":
            packed += data[at + 8:at + 8 + size]
        at += 12 + size
    step = {2: 3, 6: 4}[colour]
    raw, stride, above, found = zlib.decompress(packed), width * step, bytearray(width * step), set()
    for y in range(height):
        start = y * (stride + 1)
        mode, row = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride):
            a = row[i - step] if i >= step else 0
            b = above[i]
            c = above[i - step] if i >= step else 0
            if mode == 1: row[i] = (row[i] + a) & 255
            elif mode == 2: row[i] = (row[i] + b) & 255
            elif mode == 3: row[i] = (row[i] + (a + b) // 2) & 255
            elif mode == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                row[i] = (row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        found.update(bytes(row[i:i + 3]) for i in range(0, stride, step))
        above = row
    return len(found)


def run(step, expected, source):
    folder = output / f"{step}"
    folder.mkdir(parents=True)
    seen.clear()
    subprocess.run([str(app), "--self-test", str(folder)], env={**os.environ, "TEST_SOURCE": source}, timeout=90)
    result = json.loads(json.loads((folder / "result.txt").read_text("utf-8")))
    print(step, result, seen, flush=True)
    assert result["scene"] and result["questions"] == 40, "The exam did not load"
    assert result["version"] == expected, f"Expected {expected}"


if output.exists():
    shutil.rmtree(output)
server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
threading.Thread(target=server.serve_forever, daemon=True).start()
online = f"http://127.0.0.1:{server.server_port}/"
offline = "http://127.0.0.1:1/"

files.update({"/index.html": page, "/vendor/three.module.min.js": library})
run("1-nothing-new", "embedded", online)
drawn = colours(output / "1-nothing-new" / "page.png")
print("colours on screen:", drawn)
assert drawn > 3000, "The 3D scene was not drawn"
publish("A")
run("2-downloads-A", "embedded", online)
run("3-uses-A-offline", "A", offline)
publish("broken", broken=True)
run("4-downloads-broken", "A", online)
run("5-drops-broken", "embedded", online)
publish("C")
run("6-downloads-C", "embedded", online)
run("7-uses-C", "C", online)
print("All checks passed")
