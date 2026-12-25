# Builds the public download (GitHub Releases):
#   <OutDir>\UFC3-Recomp-<Version>.zip       launcher + game exe, no game files
# (No DLSS 5 add-on any more: DLSS 5 ran on the emulated renderer and was dropped, FINDINGS-native-only.md step 1b.)
#   tools\release.ps1 [-GameBuild <dir with ufc3.exe>] [-OutDir dist\<date>] [-Version v1.0] [-AllowRdDlls]
# The Mod Pack is separate (tools\build_modpack.py, hosted elsewhere).
# Recomp zip, inside one UFC3-Recomp-<Version>\ folder: UFC3 Launcher.exe, ufc3.exe, SDK DLLs + app-local
# VC++ runtime, ufc3.toml, README.txt, LICENSE.txt, CREDITS.md, empty mods\.
# Native-only (FINDINGS-native-only.md): the exe must have the native renderer (build.bat native); it carries the shader
# cache tools: ufc3_shader_cache.exe, XenosRecomp.exe, ufc3_prelink.exe, dxcompiler.dll, dxil.dll (the launcher runs them
# on the player's own disc files). rexgpu-xenos*.dll stays: native loads its null backend for guest GPU sync.
# Plus pipelines_seed.bin (config\native) so first-use pipelines are built at load, not mid-fight.
# No game files, PDB, assets, saves, shader caches or logs.
# Default GameBuild: out\build\win-amd64-release (tools\build_release.bat); the RelWithDebInfo build
# works with -AllowRdDlls.
# Two-exe release (user decision 2026-11-12, high frame rate): -V3Build <dir with the x86-64-v3 ufc3.exe>
# (tools\build_release.bat v3) ships that exe as ufc3.exe and GameBuild's plain exe as ufc3_compat.exe; the launcher
# (launcher\Cpu.cs) starts ufc3_compat.exe only on CPUs without x86-64-v3. Without -V3Build: one exe, as before.
param(
  [string]$GameBuild,
  [string]$Date = (Get-Date -Format 'yyyy-MM-dd'),
  [string]$OutDir = "$(Split-Path $PSScriptRoot -Parent)\dist\$Date",
  [string]$Version = 'v1.0',
  [switch]$AllowRdDlls,
  [string]$V3Build
)
$ErrorActionPreference = 'Stop'
if ($Version -match '^v?1\.4\.') { throw 'Use tools/package_144.py for the paired release. See BUILDING.md.' }
$root = Split-Path $PSScriptRoot -Parent
$main = Split-Path $PSScriptRoot -Parent   # untracked launcher\publish may live in the main checkout

if (-not $GameBuild) {
  foreach ($c in "$root\out\build\win-amd64-release", "$main\out\build\win-amd64-release") {
    if (Test-Path "$c\ufc3.exe") { $GameBuild = $c; break }
  }
}
if (-not $GameBuild -or -not (Test-Path "$GameBuild\ufc3.exe")) { throw "no ufc3.exe: pass -GameBuild" }
$launcher = @("$root\launcher\publish\UFC3 Launcher.exe", "$main\launcher\publish\UFC3 Launcher.exe") |
  Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $launcher) { throw "no launcher: dotnet publish launcher -c Release -o launcher\publish" }

$name = "UFC3-Recomp-$Version"
$stageRoot = Join-Path $OutDir "_release_stage"
$stage = Join-Path $stageRoot $name
$zip = Join-Path $OutDir "$name.zip"
New-Item -ItemType Directory -Force $OutDir | Out-Null
if (Test-Path $stageRoot) { Remove-Item -Recurse -Force $stageRoot }   # no junctions in here: we make it
if (Test-Path $zip) { Remove-Item -Force $zip }
New-Item -ItemType Directory -Force $stage, "$stage\mods" | Out-Null

Copy-Item $launcher $stage
if ($V3Build) {
  if (-not (Test-Path "$V3Build\ufc3.exe")) { throw "no ufc3.exe in -V3Build $V3Build (tools\build_release.bat v3)" }
  Copy-Item "$V3Build\ufc3.exe" "$stage\ufc3.exe"
  Copy-Item "$GameBuild\ufc3.exe" "$stage\ufc3_compat.exe"
  "Two exes: ufc3.exe = x86-64-v3 ($V3Build), ufc3_compat.exe = plain ($GameBuild)"
} else {
  Copy-Item "$GameBuild\ufc3.exe" $stage
}
Get-ChildItem $GameBuild -Filter *.dll | ForEach-Object { Copy-Item $_.FullName $stage }
$rd = Get-ChildItem $stage -Filter *.dll | Where-Object { $_.Name -match 'rd\.dll$|Tracy' }
if ($rd -and -not $AllowRdDlls) { throw "dev (rd/Tracy) DLLs in package: $($rd.Name -join ', ') - use a Release build or -AllowRdDlls" }

# Same check as the launcher (launcher/NativeRenderer.cs). Native-only: there is no emulated fallback for players, so an
# exe without the native renderer, or a package missing one of these five, can't ship.
foreach ($e in (Get-ChildItem $stage -Filter 'ufc3*.exe' | Where-Object { $_.Name -in 'ufc3.exe', 'ufc3_compat.exe' })) {
  $exeText = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($e.FullName))
  if (-not $exeText.Contains('native: renderer on (experimental')) { throw "$($e.Name) has no native renderer: build it with build.bat native" }
}
if (-not (Get-ChildItem $stage -Filter 'rexgpu-xenos*.dll')) { throw "no rexgpu-xenos*.dll in $GameBuild : the native renderer loads its null backend" }
foreach ($f in 'ufc3_shader_cache.exe', 'XenosRecomp.exe', 'ufc3_prelink.exe', 'dxcompiler.dll', 'dxil.dll') {
  if (-not (Test-Path "$GameBuild\$f")) { throw "native build without $f in $GameBuild : build it with build.bat native" }
  Copy-Item "$GameBuild\$f" $stage -Force
}
# Pipeline seed (NR-15b): the game reads pipelines_seed.bin beside shader_cache.bin (beside the exe by default).
# Without it every pipeline compiles on first use during play. Shader content hashes only, no game data.
$seed = "$root\config\native\pipelines_seed.bin"
if (-not (Test-Path $seed)) { throw "native build without $seed (tools\nr_pso_seed.py)" }
Copy-Item $seed $stage -Force
'Native renderer build: shader cache tools + pipeline seed included'
Remove-Variable exeText

# App-local VC++ runtime so players need no redistributable installer.
$crt = Get-ChildItem 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT' -ErrorAction SilentlyContinue |
  Sort-Object Name -Descending | Select-Object -First 1
if ($crt) {
  foreach ($d in 'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') {
    Copy-Item (Join-Path $crt.FullName $d) $stage
  }
} else { Write-Warning 'VC++ redist folder not found: CRT DLLs not bundled' }

# Default settings: no paths (the exe uses assets\, userdata\, mods\ next to itself).
@"
# UFC Undisputed 3 Recomp settings (F4 in game edits these)
resolution_scale = 2
"@ | Set-Content -Encoding ascii "$stage\ufc3.toml"

Copy-Item "$PSScriptRoot\release\README.txt" "$stage\README.txt"
# GPL-3.0: the licence and the third-party credits travel with every download.
Copy-Item "$PSScriptRoot\..\LICENSE" "$stage\LICENSE.txt"
Copy-Item "$PSScriptRoot\..\CREDITS.md" "$stage\CREDITS.md"

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip, [IO.Compression.CompressionLevel]::Optimal, $true)
Get-ChildItem -Recurse $stage | Where-Object { -not $_.PSIsContainer } |
  Select-Object @{n = 'File'; e = { $_.FullName.Substring($stage.Length + 1) } }, Length | Format-Table -AutoSize
Remove-Item -Recurse -Force $stageRoot


"GameBuild: $GameBuild"
"ZIP:   $zip  ($([math]::Round((Get-Item $zip).Length / 1MB, 1)) MB)  sha256 $((Get-FileHash -Algorithm SHA256 $zip).Hash.ToLower())"
