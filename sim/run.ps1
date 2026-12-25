param(
  [string]$VivadoBin = $env:UBA_VIVADO,
  [string]$Capture = ''
)
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path $PSScriptRoot)
try {
  if (-not $VivadoBin -and (Test-Path -LiteralPath .local/vivado)) {
    $VivadoBin = (Get-Content -LiteralPath .local/vivado -Encoding UTF8 -Raw).Trim()
  }
  if (-not $VivadoBin) { $VivadoBin = Split-Path (Get-Command vivado.bat).Source }
  $vectorArgs = @()
  if ($Capture) { $vectorArgs += (Resolve-Path $Capture).Path }
  python -m sim.vectors generate @vectorArgs
  if ($LASTEXITCODE) {throw 'Vector generation failed'}
  $sources = @(Get-Content rtl/files.f | ForEach-Object { (Resolve-Path $_).Path })
  $sources += (Resolve-Path sim/tb.sv).Path
  Push-Location build/sim
  try {
    & "$VivadoBin\xvlog.bat" -sv @sources
    if ($LASTEXITCODE) {throw 'xvlog failed'}
    & "$VivadoBin\xelab.bat" tb -timescale 1ns/1ps -s front_sim
    if ($LASTEXITCODE) {throw 'xelab failed'}
    & "$VivadoBin\xsim.bat" front_sim -runall
    if ($LASTEXITCODE) {throw 'xsim failed'}
  } finally { Pop-Location }
  python -m sim.vectors verify @vectorArgs
  if ($LASTEXITCODE) {throw 'RTL comparison failed'}
} finally { Pop-Location }
