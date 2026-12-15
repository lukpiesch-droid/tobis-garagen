#!/usr/bin/env python3
"""Garage Tobi – Release bauen: Web-App, Firmware Nr. 1 + Nr. 2, Installer-Dateien,
Update-Manifest. Ergebnis: Ordner, der 1:1 ins GitHub-Repo (GitHub Pages) kommt.

Aufruf:  python3 tools/release.py <Zielordner>
Braucht: arduino-cli mit ESP32-Core 3.3.11 (siehe README, Abschnitt "Selbst bauen").
"""
import hashlib, json, os, re, shutil, subprocess, sys, datetime

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW = os.path.join(ROOT, "firmware", "TobiGarage")
CLI = os.environ.get("ARDUINO_CLI", "/home/claude/tools/arduino-cli")
CTAGS = os.environ.get("CTAGS_DIR", "/home/claude/tools/fakectags")
BASE_URL = "https://lukpiesch-droid.github.io/tobis-garagen"
CORE = os.path.expanduser("~/.arduino15/packages/esp32/hardware/esp32/3.3.11")


def version():
    s = open(os.path.join(FW, "tg_config.h"), encoding="utf-8").read()
    return re.search(r'#define TG_VERSION "([^"]+)"', s).group(1)


def compile_node(node, scheme, outdir):
    build = os.path.join(ROOT, "firmware", "build", f"rel-n{node}-{scheme}")
    cmd = [CLI, "compile", "-b", f"esp32:esp32:esp32:PartitionScheme={scheme}",
           "--build-property", f"runtime.tools.ctags.path={CTAGS}",
           "--build-property", f"compiler.cpp.extra_flags=-DTG_NODE={node}",
           "--build-path", build, "--output-dir", outdir, FW]
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0 or "Sketch uses" not in p.stdout:
        print(p.stdout[-3000:], p.stderr[-3000:])
        sys.exit("Kompilieren fehlgeschlagen")
    used = re.search(r"Sketch uses (\d+) bytes \((\d+)%\)", p.stdout)
    print(f"  Nr. {node} ({scheme}): {used.group(1)} Bytes ({used.group(2)} %)")


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()


def main():
    dest = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "release", "site"))
    ver = version()
    today = datetime.date.today().isoformat()
    notes = open(os.path.join(ROOT, "tools", "notes.txt"), encoding="utf-8").read().strip() if os.path.exists(
        os.path.join(ROOT, "tools", "notes.txt")) else ""
    print("Web-App bauen …")
    subprocess.run([sys.executable, os.path.join(ROOT, "ui", "build.py")], check=True)
    tmp = os.path.join(ROOT, "release", "tmp")
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    print("Firmware bauen …")
    for n in (1, 2):
        compile_node(n, "default", os.path.join(tmp, f"n{n}"))
    # USB-Installation mit großen App-Bereichen (min_spiffs: 2 × 1,9 MB) – Platz für künftige Versionen
    for n in (1, 2):
        compile_node(n, "min_spiffs", os.path.join(tmp, f"big{n}"))
    fwdir = os.path.join(dest, "firmware")
    insdir = os.path.join(dest, "install")
    os.makedirs(fwdir, exist_ok=True)
    os.makedirs(insdir, exist_ok=True)
    for d in (fwdir, insdir):
        for f in os.listdir(d):
            if f.endswith(".bin"):
                os.remove(os.path.join(d, f))
    nodes = {}
    for n in (1, 2):
        name = f"tobi-garage-nr{n}-{ver}.bin"
        shutil.copy(os.path.join(tmp, f"n{n}", "TobiGarage.ino.bin"), os.path.join(fwdir, name))
        p = os.path.join(fwdir, name)
        nodes[str(n)] = {"url": f"{BASE_URL}/firmware/{name}", "file": name, "size": os.path.getsize(p), "sha256": sha(p)}
    man = {"product": "tobi-garage", "version": ver, "date": today, "notes": notes, "nodes": nodes}
    json.dump(man, open(os.path.join(fwdir, "manifest.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    # USB-Installer (ESP Web Tools): Bootloader, Partitionen (min_spiffs = große App-Bereiche), boot_app0, App
    shutil.copy(os.path.join(tmp, "big1", "TobiGarage.ino.bootloader.bin"), os.path.join(insdir, "bootloader.bin"))
    shutil.copy(os.path.join(tmp, "big1", "TobiGarage.ino.partitions.bin"), os.path.join(insdir, "partitions.bin"))
    shutil.copy(os.path.join(CORE, "tools", "partitions", "boot_app0.bin"), os.path.join(insdir, "boot_app0.bin"))
    for n, label in ((1, "Haupttor"), (2, "Nebentore")):
        usb = f"tobi-garage-nr{n}-{ver}-usb.bin"
        shutil.copy(os.path.join(tmp, f"big{n}", "TobiGarage.ino.bin"), os.path.join(insdir, usb))
        m = {"name": f"Garage Tobi – ESP32 Nr. {n} ({label})", "version": ver, "new_install_prompt_erase": True,
             "builds": [{"chipFamily": "ESP32", "parts": [
                 {"path": "bootloader.bin", "offset": 0x1000},
                 {"path": "partitions.bin", "offset": 0x8000},
                 {"path": "boot_app0.bin", "offset": 0xE000},
                 {"path": usb, "offset": 0x10000}]}]}
        json.dump(m, open(os.path.join(insdir, f"manifest-nr{n}.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    print(f"Fertig: {dest}")
    for n in ("1", "2"):
        print(f"  Nr. {n}: {nodes[n]['file']} {nodes[n]['size']} Bytes sha256 {nodes[n]['sha256'][:16]}…")


if __name__ == "__main__":
    main()
