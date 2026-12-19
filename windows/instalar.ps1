<#
  Instala en esta computadora la parte de "Alexa, apaga la computadora".

  Uso (PowerShell normal, NO hace falta administrador):
      powershell -ExecutionPolicy Bypass -File instalar.ps1
      powershell -ExecutionPolicy Bypass -File instalar.ps1 -Router 192.168.1.1

  Qué hace:
    1. Copia apagar_por_alexa.py a  %USERPROFILE%\AlexaApagado
    2. Crea una clave nueva y la guarda en apagado.json y en alexa-wol.clave
    3. Hace que arranque solo al iniciar sesión en Windows
    4. Lo arranca ya
  Después copia alexa-wol.clave al router (ver README).
#>
param(
    [string]$Router = "192.168.1.1",
    [int]$Puerto = 49914
)
$ErrorActionPreference = "Stop"
$aqui = Split-Path -Parent $MyInvocation.MyCommand.Path
$destino = Join-Path $env:USERPROFILE "AlexaApagado"

function Salir($m) { Write-Host "`nERROR: $m" -ForegroundColor Red; exit 1 }

Write-Host "`n=== Alexa, apaga la computadora: instalación ===`n" -ForegroundColor Cyan

# 1) Python con tkinter (viene incluido en el instalador oficial de python.org)
$python = $null
foreach ($c in @("py -3", "python")) {
    try {
        $exe = & ([scriptblock]::Create("$c -c `"import sys, tkinter; print(sys.executable)`"")) 2>$null
        if ($LASTEXITCODE -eq 0 -and $exe) { $python = $exe.Trim(); break }
    } catch {}
}
if (-not $python) { Salir "no encuentro Python 3 con tkinter. Instálalo desde https://www.python.org (marca 'Add python.exe to PATH')." }
$pythonw = Join-Path (Split-Path $python) "pythonw.exe"
if (-not (Test-Path $pythonw)) { Salir "no encuentro $pythonw" }
Write-Host "Python: $python"

# 2) Copiar el programa
New-Item -ItemType Directory -Force $destino | Out-Null
Copy-Item (Join-Path $aqui "apagar_por_alexa.py") $destino -Force

# 3) Clave (se conserva si ya existía, para no tener que volver a copiarla al router)
$json = Join-Path $destino "apagado.json"
$clave = $null
if (Test-Path $json) { try { $clave = (Get-Content $json -Raw | ConvertFrom-Json).clave } catch {} }
if (-not $clave) {
    $bytes = New-Object byte[] 24
    [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($bytes)
    $clave = -join ($bytes | ForEach-Object { $_.ToString("x2") })
    Write-Host "Clave nueva creada."
} else { Write-Host "Se conserva la clave que ya había." }
$cfg = [ordered]@{ router = $Router; puerto = $Puerto; clave = $clave } | ConvertTo-Json
$utf8 = New-Object Text.UTF8Encoding($false)
[IO.File]::WriteAllText($json, $cfg, $utf8)
[IO.File]::WriteAllText((Join-Path $destino "alexa-wol.clave"), "$clave`n", $utf8)

# 4) Arranque automático (carpeta Inicio del usuario)
$lnk = Join-Path ([Environment]::GetFolderPath("Startup")) "Alexa - apagar la computadora.lnk"
$w = New-Object -ComObject WScript.Shell
$s = $w.CreateShortcut($lnk)
$s.TargetPath = $pythonw
$s.Arguments = "`"$destino\apagar_por_alexa.py`""
$s.WorkingDirectory = $destino
$s.Description = "Alexa puede apagar esta computadora (con aviso)"
$s.Save()

# 5) Arrancar (o reiniciar) ya
Get-CimInstance Win32_Process -Filter "Name='pythonw.exe'" |
    Where-Object { $_.CommandLine -match 'apagar_por_alexa\.py' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
Start-Process $pythonw -ArgumentList "`"$destino\apagar_por_alexa.py`"" -WorkingDirectory $destino
Start-Sleep 5
$log = Join-Path $destino "apagado.log"
Write-Host "`nÚltimas líneas del registro:"
if (Test-Path $log) { Get-Content $log -Tail 3 -Encoding utf8 } else { Write-Host "  (aún vacío)" }

Write-Host "`nListo en esta computadora." -ForegroundColor Green
Write-Host "Falta copiar al router este archivo, junto a alexa-wol:"
Write-Host "    $destino\alexa-wol.clave" -ForegroundColor Yellow
Write-Host "Mientras el router no lo tenga, el registro dirá 'sin conexión con el router'. Es normal.`n"
