param([int]$ProcId)
# copia la consola serie de Flycast a un fichero cada 2 s, aunque el proceso termine (queda la ultima copia buena)
$s = 'C:\Users\alfon\AppData\Local\Temp\claude\387c7e02f1371951\029219a2-276b-41af-9015-301f2840f6b6\scratchpad'
$tmp = "$s\poll_tmp.txt"
$out = "$s\user_trace.txt"
while (Get-Process -Id $ProcId -ErrorAction SilentlyContinue) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$s\read_console.ps1" -ProcId $ProcId -Out $tmp
    $t = Get-Content $tmp -Raw -ErrorAction SilentlyContinue
    if ($t -and $t -notmatch 'no se pudo adjuntar') { Copy-Item $tmp $out -Force }
    Start-Sleep -Seconds 2
}
"fin" | Set-Content "$s\poll_done.txt"
