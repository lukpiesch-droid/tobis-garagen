# Garage Tobi – beide ESP32 per USB flashen (Windows, nutzt esptool aus der Arduino-Installation)
# Erkennt Nr. 1 / Nr. 2 an der MAC-Adresse. Unbekannte ESP32 werden NICHT angefasst.
$ErrorActionPreference = "Continue"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$ProgressPreference = "SilentlyContinue"
$base = "https://lukpiesch-droid.github.io/tobis-garagen"
$macs = @{ "a4:f0:0f:66:99:0c" = 1; "a4:f0:0f:66:ce:70" = 2; "30:76:f5:93:f7:18" = 1; "f8:b3:b7:a2:8b:54" = 2 }
Write-Host "=== Garage Tobi – Flashen ===" -ForegroundColor Cyan
$et = Get-ChildItem "$env:LOCALAPPDATA\Arduino15\packages\esp32\tools\esptool_py" -Recurse -Filter esptool.exe -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
if (-not $et) { Write-Host "esptool.exe nicht gefunden" -ForegroundColor Red; return }
Write-Host "esptool: $($et.FullName)"
$dir = Join-Path $env:TEMP "TobiGarage"; New-Item -ItemType Directory -Force $dir | Out-Null
$man = Invoke-RestMethod "$base/firmware/manifest.json?n=$(Get-Random)"
$ver = $man.version
Write-Host "Firmware $ver wird geladen …"
foreach ($f in @("bootloader.bin", "partitions.bin", "boot_app0.bin", "tobi-garage-nr1-$ver-usb.bin", "tobi-garage-nr2-$ver-usb.bin")) {
  Invoke-WebRequest "$base/install/$f" -OutFile (Join-Path $dir $f) -UseBasicParsing
}
$ports = [System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object -Unique
Write-Host "COM-Ports: $($ports -join ', ')"
$done = @()
foreach ($p in $ports) {
  $out = & $et.FullName --port $p read_mac 2>&1 | Out-String
  $m = [regex]::Match($out, "MAC:\s*([0-9a-fA-F:]{17})")
  if (-not $m.Success) { Write-Host "$p : kein ESP32" -ForegroundColor DarkGray; continue }
  $mac = $m.Groups[1].Value.ToLower()
  if (-not $macs.ContainsKey($mac)) { Write-Host "$p : ESP32 $mac unbekannt – wird nicht geflasht" -ForegroundColor Yellow; continue }
  $n = $macs[$mac]
  Write-Host "$p : ESP32 Nr. $n ($mac) – lösche und flashe …" -ForegroundColor Cyan
  & $et.FullName --chip esp32 --port $p --baud 460800 erase_flash 2>&1 | Out-Host
  & $et.FullName --chip esp32 --port $p --baud 460800 write_flash -z 0x1000 "$dir\bootloader.bin" 0x8000 "$dir\partitions.bin" 0xe000 "$dir\boot_app0.bin" 0x10000 "$dir\tobi-garage-nr$n-$ver-usb.bin" 2>&1 | Out-Host
  if ($LASTEXITCODE -eq 0) { $done += "Nr. $n OK ($p)" } else { $done += "Nr. $n FEHLER ($p)" }
}
Write-Host ""
Write-Host "=== ERGEBNIS: $($done -join ' | ') ===" -ForegroundColor Green
if (-not $done) { Write-Host "=== ERGEBNIS: kein bekannter ESP32 gefunden ===" -ForegroundColor Red }
