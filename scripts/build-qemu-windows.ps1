# Atalho do Windows (`npm run build:qemu:windows`) para scripts/build-qemu-windows.sh, que baixa o
# fonte, aplica os patches e compila. O resultado fica em build/qemu/windows/dist: trocar o executavel
# versionado em devices/qemu-esp32/bin e' um passo a parte, depois dos testes: scripts/qemu.py test e promote (docs/73-qemu-atualizacao.md).
[CmdletBinding()]
param([string]$MsysRoot = 'C:\SourceCode\tools\msys64')

$ErrorActionPreference = 'Stop'
$bash = Join-Path $MsysRoot 'usr\bin\bash.exe'
if (-not (Test-Path -LiteralPath $bash)) { throw "MSYS2 nao encontrado em $MsysRoot (use -MsysRoot)" }
$env:MSYSTEM = 'UCRT64'
& $bash --login (Join-Path $PSScriptRoot 'build-qemu-windows.sh').Replace('\', '/')
exit $LASTEXITCODE
