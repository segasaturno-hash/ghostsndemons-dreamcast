param([string]$Name, [string]$PrepArgs, [switch]$Build)
# Prepara el pak de prueba, crea el GDI, lo lanza en Flycast y saca las lineas del banco de pruebas.
$s = $PSScriptRoot
$sh = '/mnt/c/Users/alfon/AppData/Local/Temp/claude/387c7e02f1371951/029219a2-276b-41af-9015-301f2840f6b6/scratchpad/prepgdi.sh'
$pre = ''
if ($Build) { $pre = 'BUILD=1 ' }
wsl -d Ubuntu-24.04 --cd ~ -- bash -c "$pre bash $sh $Name $PrepArgs" | Out-Null
$win = "E:\Claude CODE carpeta\borc\gdi_prep"
New-Item -ItemType Directory -Force $win | Out-Null
Copy-Item "\\wsl.localhost\Ubuntu-24.04\home\alfon\borc\gdi\$Name\*" $win -Force
$g = (Get-ChildItem $win -Filter *.gdi)[0].FullName
& "$s\run_flycast.ps1" -Elf $g -Shot "$s\b_$Name.png" -Wait 28 -Extra 6 -ExtraMs 2500 | Out-Null
"##### $Name ($PrepArgs)"
Select-String -Path "$s\b_$Name.txt" -Pattern '\[prep\] (carga|RAM|primer|cuadros)|== sprites|^\s+(data|pagina|datos)' |
  ForEach-Object { $_.Line.TrimEnd() -replace '\s+\S$', '' }
