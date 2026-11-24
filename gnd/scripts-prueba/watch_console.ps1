param([string]$Dir)
# Mientras Flycast este abierto, guarda la consola serie cada 2 s (rota 20 copias) y la mas larga.
$s = $PSScriptRoot
New-Item -ItemType Directory -Force $Dir | Out-Null
$i = 0; $best = 0
while ($true) {
  $p = Get-Process flycast -ErrorAction SilentlyContinue
  if (-not $p) { break }
  $f = Join-Path $Dir ("snap_{0:D2}.txt" -f ($i % 20))
  powershell -NoProfile -ExecutionPolicy Bypass -File "$s\read_console.ps1" -ProcId $p[0].Id -Out $f
  $n = (Get-Item $f).Length
  Copy-Item $f (Join-Path $Dir 'ultima.txt') -Force
  if ($n -ge $best) { $best = $n; Copy-Item $f (Join-Path $Dir 'mas_larga.txt') -Force }
  $i++
  Start-Sleep 2
}
"flycast cerrado tras $i lecturas"
