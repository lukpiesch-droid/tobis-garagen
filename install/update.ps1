# Garage Tobi - Firmware-Update per USB OHNE Löschen (PIN, Passwort, Geräte bleiben erhalten)
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$ProgressPreference = "SilentlyContinue"
$base = "https://lukpiesch-droid.github.io/tobis-garagen"
$macs = @{ "a4:f0:0f:66:99:0c" = 1; "a4:f0:0f:66:ce:70" = 2; "30:76:f5:93:f7:18" = 1; "f8:b3:b7:a2:8b:54" = 2 }
Write-Host "=== Garage Tobi - Update (Einstellungen bleiben) ===" -ForegroundColor Cyan
$et = Get-ChildItem "$env:LOCALAPPDATA\Arduino15\packages\esp32\tools\esptool_py" -Recurse -Filter esptool.exe -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
$dir = Join-Path $env:TEMP "TobiGarageUpd"; Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force $dir | Out-Null
$ver = (Invoke-RestMethod "$base/firmware/manifest.json?n=$(Get-Random)").version
Write-Host "Firmware $ver wird geladen ..."
foreach ($f in @("boot_app0.bin", "tobi-garage-nr1-$ver-usb.bin", "tobi-garage-nr2-$ver-usb.bin")) {
  Invoke-WebRequest "$base/install/${f}?n=$(Get-Random)" -OutFile (Join-Path $dir $f) -UseBasicParsing
}
foreach ($f in @("boot_app0.bin", "tobi-garage-nr1-$ver-usb.bin", "tobi-garage-nr2-$ver-usb.bin")) { if (-not (Test-Path (Join-Path $dir $f))) { Write-Host "=== ERGEBNIS: Download $f fehlgeschlagen - nichts geflasht ===" -ForegroundColor Red; return } }
$ports = [System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object -Unique
$done = @()
foreach ($p in $ports) {
  $out = ""
  foreach ($try in 1..3) { $out = & $et.FullName --port $p --connect-attempts 10 read-mac 2>&1 | Out-String; if ($out -match "MAC:") { break }; Start-Sleep 1 }
  $m = [regex]::Match($out, "MAC:\s*([0-9a-fA-F:]{17})")
  if (-not $m.Success) { Write-Host "$p : kein ESP32" -ForegroundColor DarkGray; continue }
  $mac = $m.Groups[1].Value.ToLower()
  if (-not $macs.ContainsKey($mac)) { Write-Host "$p : ESP32 $mac unbekannt - wird nicht angefasst" -ForegroundColor Yellow; continue }
  $n = $macs[$mac]
  Write-Host "$p : Nr. $n ($mac) - Update auf $ver ..." -ForegroundColor Cyan
  & $et.FullName --chip esp32 --port $p --baud 460800 write-flash -z 0xe000 "$dir\boot_app0.bin" 0x10000 "$dir\tobi-garage-nr$n-$ver-usb.bin" 2>&1 | Out-Host
  if ($LASTEXITCODE -eq 0) { $done += "Nr. $n OK $ver ($p)" } else { $done += "Nr. $n FEHLER ($p)" }
}
Write-Host ""
if ($done) { Write-Host "=== ERGEBNIS: $($done -join ' | ') ===" -ForegroundColor Green } else { Write-Host "=== ERGEBNIS: kein bekannter ESP32 gefunden ===" -ForegroundColor Red }
"$(Get-Date -Format s) UPDATE $ver : $($done -join ' | ')" | Out-File -Append -Encoding utf8 "$env:USERPROFILE\Downloads\GarageTobi-flash-log.txt"
