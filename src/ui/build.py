#!/usr/bin/env python3
"""Baut die Web-App: minifiziert, bettet alles in index.html ein, erzeugt Symbole,
Manifest und die Firmware-Datei tg_ui.h (gzip-komprimierte Arrays)."""
import gzip, hashlib, json, math, os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
DIST = os.path.join(HERE, "dist")
FW = os.path.join(ROOT, "firmware", "TobiGarage", "tg_ui.h")
TERSER = "/home/claude/tools/node_modules/.bin/terser"
os.makedirs(DIST, exist_ok=True)

def rd(n): return open(os.path.join(HERE, n), encoding="utf-8").read()

def min_css(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    s = re.sub(r"\s*\n\s*", "", s)
    s = re.sub(r"\s*([{};,>])\s*", r"\1", s)
    s = s.replace(";}", "}")
    return s.strip()

def min_js(src):
    if "--debug" in sys.argv or not os.path.exists(TERSER):
        return src
    p = subprocess.run([TERSER, "--compress", "passes=2", "--mangle", "--ecma", "2017"], input=src.encode(), capture_output=True)
    if p.returncode != 0:
        print(p.stderr.decode()); sys.exit(1)
    return p.stdout.decode()

parts = ["crypto.js", "client.js"] + (["qr.js"] if os.path.exists(os.path.join(HERE, "qr.js")) else []) + ["app.js"]
js = "\n".join(rd(p) for p in parts)
js = min_js(js)
css = min_css(rd("app.css"))
html = rd("index.html").replace("/*CSS*/", css).replace("/*JS*/", js.replace("</script", "<\\/script"))
html = re.sub(r">\s+<", "><", html)
open(os.path.join(DIST, "index.html"), "w", encoding="utf-8").write(html)

# ---- Fernzugriff-Seite (GitHub Pages): gleiche App, Transport über MQTT (mqtt.js vom CDN)
rjs = min_js("\n".join(rd(p) for p in ["crypto.js", "client.js"] + (["qr.js"] if os.path.exists(os.path.join(HERE, "qr.js")) else []) + ["remote.js", "app.js"]))
fern = rd("index.html").replace("/*CSS*/", css)
fern = fern.replace('<link rel="manifest" href="/app-v2.webmanifest">', "").replace('<link rel="apple-touch-icon" href="/icon-v2-192.png">', '<link rel="apple-touch-icon" href="icon-v2-192.png"><link rel="manifest" href="manifest.json">').replace('<link rel="icon" href="/icon-v2-192.png" type="image/png">', '<link rel="icon" href="icon-v2-192.png">')
fern = fern.replace("<title>Garage</title>", "<title>Garage Tobi · Fernzugriff</title>")
fern = fern.replace("<script>/*JS*/</script>", '<script src="https://cdn.jsdelivr.net/npm/mqtt@5/dist/mqtt.min.js"></script><script>' + rjs.replace("</script", "<\\/script") + "</script>")
fern = re.sub(r">\s+<", "><", fern)
open(os.path.join(DIST, "fern.html"), "w", encoding="utf-8").write(fern)

# ---- Symbole
import cairocffi as cairo
def icon(size, path, rounded=False):
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
    c = cairo.Context(s)
    k = size / 512.0
    if rounded:
        r = 110 * k
        c.new_sub_path(); c.arc(size - r, r, r, -math.pi / 2, 0); c.arc(size - r, size - r, r, 0, math.pi / 2)
        c.arc(r, size - r, r, math.pi / 2, math.pi); c.arc(r, r, r, math.pi, 1.5 * math.pi); c.close_path(); c.clip()
    g = cairo.LinearGradient(0, 0, 0, size); g.add_color_stop_rgb(0, 0.06, 0.12, 0.23); g.add_color_stop_rgb(1, 0.016, 0.04, 0.08)
    c.set_source(g); c.paint()
    rg = cairo.RadialGradient(size / 2, size * 0.5, 0, size / 2, size * 0.5, size * 0.42)
    rg.add_color_stop_rgba(0, 0.23, 0.51, 0.96, 0.55); rg.add_color_stop_rgba(0.45, 0.23, 0.51, 0.96, 0.18); rg.add_color_stop_rgba(1, 0.23, 0.51, 0.96, 0)
    c.set_source(rg); c.paint()
    c.save(); c.translate(size / 2 - 32 * 4.6 * k, size / 2 - 33 * 4.6 * k); c.scale(4.6 * k, 4.6 * k)
    c.set_source_rgb(0.88, 0.92, 0.97); c.set_line_width(4.6); c.set_line_join(cairo.LINE_JOIN_ROUND); c.set_line_cap(cairo.LINE_CAP_ROUND)
    c.move_to(9, 27.5); c.line_to(32, 10); c.line_to(55, 27.5); c.line_to(55, 56); c.line_to(9, 56); c.close_path(); c.stroke()
    c.move_to(19, 56); c.line_to(19, 35); c.line_to(45, 35); c.line_to(45, 56); c.stroke()
    c.move_to(19, 42); c.line_to(45, 42); c.stroke(); c.move_to(19, 49); c.line_to(45, 49); c.stroke()
    c.restore()
    s.write_to_png(path)
    from PIL import Image
    im = Image.open(path).convert("RGB")
    im.quantize(colors=96, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG).save(path, optimize=True)
import shutil; shutil.copy("/home/claude/tobi/ui/icon-192.png", os.path.join(DIST, "icon-192.png"))
fav = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64"><rect width="64" height="64" rx="14" fill="#0b1830"/><g fill="none" stroke="#e1ebf7" stroke-width="4.6" stroke-linejoin="round" stroke-linecap="round" transform="translate(4 4) scale(.875)"><path d="M9 27.5 32 10l23 17.5V56H9z"/><path d="M19 56V35h26v21M19 42h26M19 49h26"/></g></svg>'
open(os.path.join(DIST, "favicon.svg"), "w").write(fav)
man = {"name": "Garage Tobi", "short_name": "Garage", "start_url": "/", "scope": "/", "display": "standalone",
       "background_color": "#040a14", "theme_color": "#040a14", "lang": "de",
       "icons": [{"src": "/icon-v2-192.png", "sizes": "192x192", "type": "image/png", "purpose": "any"}]}
open(os.path.join(DIST, "app.webmanifest"), "w").write(json.dumps(man, ensure_ascii=False))
open(os.path.join(DIST, "app-v2.webmanifest"), "w").write(json.dumps(man, ensure_ascii=False))
shutil.copy(os.path.join(DIST, "icon-192.png"), os.path.join(DIST, "icon-v2-192.png"))  # für den Simulator

# ---- Firmware-Header
files = [("/", "index.html", "text/html; charset=utf-8"), ("/app-v2.webmanifest", "app.webmanifest", "application/manifest+json"),
         ("/icon-v2-192.png", "icon-192.png", "image/png")]
out = ["// Automatisch erzeugt von ui/build.py – nicht von Hand ändern", "#pragma once", "#include <stdint.h>", "#include <stddef.h>",
       "struct TgUiFile { const char* path; const char* type; const uint8_t* data; size_t len; };"]
allh = hashlib.sha256()
total = 0
for i, (url, fn, ct) in enumerate(files):
    raw = open(os.path.join(DIST, fn), "rb").read()
    gz = gzip.compress(raw, 9, mtime=0)
    allh.update(gz)
    total += len(gz)
    rows = [", ".join(str(b) for b in gz[j:j + 40]) for j in range(0, len(gz), 40)]
    out.append("static const uint8_t TG_UI_%d[%d] = {\n%s};" % (i, len(gz), ",\n".join(rows)))
out.append("static const TgUiFile TG_UI_FILES[] = {")
for i, (url, fn, ct) in enumerate(files):
    out.append('  {"%s", "%s", TG_UI_%d, sizeof(TG_UI_%d)},' % (url, ct, i, i))
out.append("};")
out.append("static const int TG_UI_COUNT = %d;" % len(files))
out.append('static const char* TG_UI_ETAG = "\\"%s\\"";' % allh.hexdigest()[:16])
open(FW, "w").write("\n".join(out) + "\n")
print("index.html %d Bytes (gz %d) · gesamt gz %d Bytes" % (len(html.encode()), len(gzip.compress(html.encode(), 9)), total))
