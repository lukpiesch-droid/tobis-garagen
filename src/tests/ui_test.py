#!/usr/bin/env python3
"""Klickt die Web-App in Chrome gegen die PC-Simulation durch und macht Screenshots."""
import json, os, sys, time, urllib.request
from playwright.sync_api import sync_playwright

N1, N2 = "http://localhost:8081", "http://localhost:8082"
SHOTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots")
os.makedirs(SHOTS, exist_ok=True)
errors = []
results = []

def ok(name, cond):
    results.append((name, bool(cond)))
    print(("  ✓ " if cond else "  ✗ ") + name, flush=True)

def dbg(q):
    return json.loads(urllib.request.urlopen(N1 + q).read())

IPHONE_UA = "Mozilla/5.0 (iPhone; CPU iPhone OS 18_1 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.1 Mobile/15E148 Safari/604.1"

def ctx(b):
    c = b.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2, is_mobile=True, has_touch=True, user_agent=IPHONE_UA, locale="de-DE")
    return c

def page_of(c, url):
    p = c.new_page()
    p.on("console", lambda m: errors.append(f"console[{m.type}]: {m.text}") if m.type == "error" else None)
    p.on("pageerror", lambda e: errors.append(f"pageerror: {e}"))
    p.goto(url)
    return p

def shot(p, name, full=False):
    p.wait_for_timeout(350)
    p.screenshot(path=os.path.join(SHOTS, name + ".png"), full_page=full)

def hold(p, sel, ms=750):
    box = p.locator(sel).first.bounding_box()
    p.mouse.move(box["x"] + box["width"] / 2, box["y"] + box["height"] / 2)
    p.mouse.down()
    p.wait_for_timeout(ms)
    p.mouse.up()

with sync_playwright() as pw:
    b = pw.chromium.launch(executable_path="/usr/bin/google-chrome", args=["--no-sandbox"])
    a = ctx(b)
    p = page_of(a, N1)
    print("Ersteinrichtung")
    p.wait_for_selector("text=Willkommen")
    shot(p, "01_setup")
    p.click("text=Los geht's")
    inputs = p.locator("input")
    inputs.nth(0).fill("Lukas iPhone")
    inputs.nth(1).fill("246810")
    inputs.nth(2).fill("246810")
    shot(p, "01b_setup_admin")
    p.click("text=Weiter")
    p.locator("input").nth(0).fill("1357")
    p.locator("input").nth(1).fill("1357")
    p.click("text=Weiter")
    p.locator("input").nth(0).fill("Garage-Tobias-1")
    shot(p, "01c_setup_ap")
    p.click("text=Einrichtung abschließen")
    p.wait_for_selector(".gates .gate:first-child", timeout=15000)
    p.wait_for_timeout(1800)
    ok("Startseite nach Einrichtung", p.locator(".hdr h1").inner_text().startswith("Garage · Admin"))
    shot(p, "02_home_admin")

    print("Kopplung")
    p.goto(N1 + "/#/link")
    p.wait_for_selector("text=Jetzt koppeln")
    p.click("text=Jetzt koppeln")
    p.wait_for_selector("text=Prüfcode", timeout=20000)
    p.wait_for_timeout(2500)
    shot(p, "04_link")
    ok("gekoppelt", "verbunden" in p.content())
    p.goto(N1 + "/#/")
    p.wait_for_function("document.querySelector('.status .cnt b') && document.querySelector('.status .cnt b').textContent==='2'", timeout=15000)
    p.wait_for_timeout(800)
    shot(p, "05_home_paired")
    ok("2 online", p.locator(".status .cnt b").inner_text() == "2")

    print("Tor auslösen (gedrückt halten)")
    before = len(dbg("/dbg/pulses"))
    p.locator(".gates .gate:first-child").click()  # nur antippen: darf nicht auslösen
    p.wait_for_timeout(600)
    ok("Antippen löst nicht aus", len(dbg("/dbg/pulses")) == before)
    hold(p, ".gates .gate:first-child")
    p.wait_for_timeout(300)
    shot(p, "06_trigger_haupttor")
    ok("Halten löst Haupttor aus", any(x["pin"] == 26 for x in dbg("/dbg/pulses")[before:]))
    hold(p, ".gate.c2")
    p.wait_for_timeout(1500)
    ok("Magazin über Funk ausgelöst", any(x["pin"] == 23 and x["node"] == 2 for x in dbg("/dbg/pulses")))
    shot(p, "06b_trigger_magazin")

    print("Einstellungen")
    p.click(".rbtn.r")
    p.wait_for_selector("text=Benutzerrechte & Zeiten")
    shot(p, "03_settings")
    shot(p, "03_settings_full", full=True)

    print("Gast an Nr. 2")
    g = ctx(b)
    gp = page_of(g, N2)
    gp.wait_for_selector("text=Anmelden")
    shot(gp, "15_public")
    gp.click(".actions >> text=Anmelden")
    gp.locator(".sheet input").nth(0).fill("Anna Handy")
    gp.locator(".sheet input").nth(1).fill("1357")
    shot(gp, "07a_login_sheet")
    gp.click(".sheet button.btn.pri")
    gp.wait_for_selector(".sheet", state="detached", timeout=10000)
    gp.wait_for_selector(".hdr .sub >> text=Anna Handy", timeout=10000)
    gp.wait_for_timeout(1500)
    shot(gp, "07_guest_home")
    ok("Gast sieht 3 Tore", gp.locator(".gate").count() == 3)

    print("Geräte")
    p.goto(N1 + "/#/devices")
    for _ in range(10):
        try:
            p.wait_for_selector("text=Anna Handy", timeout=1500)
            break
        except Exception:
            p.goto(N1 + "/#/settings"); p.goto(N1 + "/#/devices")
    shot(p, "08_devices")
    p.click("text=Anna Handy")
    p.wait_for_selector("text=Erlaubte Tore")
    p.wait_for_timeout(300)
    shot(p, "09_device_full", full=True)
    # Zeitfenster aktivieren und speichern
    p.click("text=Nur zu bestimmten Zeiten")
    p.locator(".chips").first.locator("text=Mo").click()
    p.click("text=Speichern")
    p.wait_for_timeout(900)
    ok("Rechte gespeichert", "/#/devices" in p.url)

    print("Codes")
    p.goto(N1 + "/#/codes")
    p.wait_for_selector("text=Neuer Tor-Code")
    p.locator(".card .chips").first.locator("text=Werkzeuggarage").click()
    p.click("text=Codes erzeugen")
    p.wait_for_selector(".code", timeout=8000)
    shot(p, "10_codes_full", full=True)
    code = p.locator(".card .code").first.inner_text().replace(" ", "")
    p.locator("[aria-label=Teilen]").first.click()
    p.wait_for_selector("text=Code teilen")
    shot(p, "11_share")
    ok("Teilen-Text enthält Passwort", "Garage-Tobias-1" in p.locator(".sheet textarea").input_value())
    p.keyboard.press("Escape")
    # Besucher löst Code ein
    v = ctx(b)
    vp = page_of(v, N1)
    vp.wait_for_selector("text=Besucher-Code eingeben")
    vp.click("text=Besucher-Code eingeben")
    vp.locator(".sheet input").fill(code)
    shot(vp, "16_visitor_code")
    vp.click("text=Code einlösen")
    vp.wait_for_selector("text=öffnet", timeout=8000)
    shot(vp, "17_visitor_ok")
    ok("Besucher-Code geöffnet", True)

    print("WLAN, Update, Protokoll")
    p.goto(N1 + "/#/wifi")
    p.wait_for_selector("text=Netze suchen")
    p.click("text=Netze suchen")
    p.wait_for_selector("text=FRITZ!Box Tobias", timeout=8000)
    shot(p, "12_wifi")
    p.click("text=FRITZ!Box Tobias")
    p.locator(".sheet input[type=password]").fill("richtig123")
    p.click("text=Verbinden & testen")
    p.wait_for_selector("text=Verbunden mit", timeout=15000)
    shot(p, "12b_wifi_ok")
    ok("WLAN gewechselt", True)
    p.goto(N1 + "/#/ota")
    p.wait_for_selector("text=Nach Updates suchen")
    p.click("text=Nach Updates suchen")
    p.wait_for_selector("text=13.0.1", timeout=8000)
    shot(p, "13_ota_full", full=True)
    p.goto(N1 + "/#/log")
    p.wait_for_selector(".ev")
    shot(p, "14_log")
    p.goto(N1 + "/#/gates")
    p.wait_for_selector("text=Impulsdauer")
    shot(p, "18_gates_full", full=True)
    p.goto(N1 + "/#/ap")
    p.wait_for_selector("text=Passwort & QR-Code zeigen")
    p.click("text=Passwort & QR-Code zeigen")
    shot(p, "19_ap")
    p.goto(N1 + "/#/")
    p.wait_for_timeout(1500)
    shot(p, "20_home_end")
    b.close()

print("\nKonsolenfehler:", len(errors))
for e in errors[:20]:
    print("  ", e)
bad = [n for n, c in results if not c]
print(f"{len(results) - len(bad)} von {len(results)} bestanden")
sys.exit(1 if bad or errors else 0)
