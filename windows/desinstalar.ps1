# Quita "Alexa, apaga la computadora" de esta computadora.
# Uso: powershell -ExecutionPolicy Bypass -File desinstalar.ps1
Get-CimInstance Win32_Process -Filter "Name='pythonw.exe'" |
    Where-Object { $_.CommandLine -match 'apagar_por_alexa\.py' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
$lnk = Join-Path ([Environment]::GetFolderPath("Startup")) "Alexa - apagar la computadora.lnk"
if (Test-Path $lnk) { Remove-Item $lnk }
Write-Host "Desactivado. Ya no arranca con Windows."
Write-Host "La carpeta $env:USERPROFILE\AlexaApagado (con su clave) se conserva; bórrala a mano si quieres."
