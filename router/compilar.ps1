# Compila alexa-wol para el router con Zig (https://ziglang.org/download/), desde Windows.
# Uso: powershell -ExecutionPolicy Bypass -File compilar.ps1 [-Destino mipsel]
#   mipsel  -> routers Broadcom MIPS (Belkin, Asus RT-N, Netgear viejos con FreshTomato)  [por defecto]
#   arm     -> routers ARM (Asus RT-AC68U, Netgear R7000...)
#   aarch64 -> routers ARM de 64 bits
param([ValidateSet("mipsel", "arm", "aarch64")][string]$Destino = "mipsel")
$aqui = Split-Path -Parent $MyInvocation.MyCommand.Path
$t = @{
    mipsel  = @("-target", "mipsel-linux-musleabi", "-mcpu=mips32r2")
    arm     = @("-target", "arm-linux-musleabi")
    aarch64 = @("-target", "aarch64-linux-musl")
}[$Destino]
$salida = if ($Destino -eq "mipsel") { "alexa-wol" } else { "alexa-wol-$Destino" }
& zig cc @t -Os -static -s -Wall -o (Join-Path $aqui $salida) (Join-Path $aqui "alexa-wol.c")
if ($LASTEXITCODE -eq 0) { Write-Host "Listo: $salida" } else { Write-Host "Falló la compilación" -ForegroundColor Red }
