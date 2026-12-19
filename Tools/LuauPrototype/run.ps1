# Builds whatever is missing, then runs the Luau prototype.
#
#   ./Tools/LuauPrototype/run.ps1                     every check and benchmark
#   ./Tools/LuauPrototype/run.ps1 Orbit.lua           one script, in both VMs
#   ./Tools/LuauPrototype/run.ps1 C:\my\Script.lua 600    any file, 600 frames
#   -Rebuild after changing the prototype's C++ or the engine
param([string]$Script, [int]$Frames = 300, [switch]$Rebuild)
$ErrorActionPreference = 'Stop'

$repo = (Resolve-Path "$PSScriptRoot/../..").Path.Replace('\', '/')
$temp = [IO.Path]::GetFullPath($env:TEMP).Replace('\', '/')
$engine = "$temp/tlu"
$luau = "$temp/luau-src-751"
$project = "$temp/lup/proj"
$exe = "$engine/luau_bench.exe"
$gcc = 'C:/msys64/ucrt64/bin'
$env:PATH = "$gcc;$env:PATH"

function Invoke-Step([string]$Name, [scriptblock]$Action) {
    Write-Host "== $Name" -ForegroundColor Cyan
    & $Action
    if ($LASTEXITCODE -ne 0) { throw "$Name failed" }
}

$file = $null
if ($Script) {
    $file = if (Test-Path $Script) { $Script } else { "$PSScriptRoot/scripts/$Script" }
    $file = (Resolve-Path $file).Path
}

$compilers = @('-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_C_COMPILER=$gcc/gcc.exe",
               "-DCMAKE_CXX_COMPILER=$gcc/g++.exe", "-DCMAKE_MAKE_PROGRAM=$gcc/ninja.exe")
if ($Rebuild -or -not (Test-Path $exe)) {
    if (-not (Test-Path "$luau/build-rel/libLuau.CodeGen.a")) {
        if (-not (Test-Path "$luau/CMakeLists.txt")) {
            Invoke-Step 'Download Luau 0.751' { git clone -q --depth 1 -b 0.751 https://github.com/luau-lang/luau.git $luau }
        }
        Invoke-Step 'Configure Luau' { cmake -S $luau -B "$luau/build-rel" @compilers -DLUAU_BUILD_TESTS=OFF -DLUAU_BUILD_CLI=OFF }
        Invoke-Step 'Build Luau' { cmake --build "$luau/build-rel" --target Luau.VM Luau.Compiler Luau.CodeGen }
    }
    if (-not (Test-Path "$engine/build.ninja")) {
        Invoke-Step 'Configure the engine' {
            cmake -S $repo -B $engine @compilers "-DCMAKE_TOOLCHAIN_FILE=$env:USERPROFILE/vcpkg/scripts/buildsystems/vcpkg.cmake" `
                '-DVCPKG_TARGET_TRIPLET=x64-mingw-dynamic' "-DVCPKG_INSTALLED_DIR=$repo/vcpkg_installed" `
                '-DVCPKG_MANIFEST_INSTALL=OFF' '-DTILKY_ENABLE_TRACY=OFF' '-DTILKY_ENABLE_LTO=OFF'
        }
    }
    Invoke-Step 'Build the engine' { cmake --build $engine --target Tilky_Engine }
    Invoke-Step 'Build the prototype' { python -I "$PSScriptRoot/build.py" $engine $luau $exe }
}
# A copy: the runner writes scripts into it.
if (-not (Test-Path "$project/project.tilky")) {
    New-Item -ItemType Directory -Force (Split-Path $project) | Out-Null
    Copy-Item -Recurse "$repo/Templates/fps-kit/project" $project
}

Push-Location $engine
try {
    if ($file) { & $exe "$project/project.tilky" 'Level 1 - Outpost' --try $file $Frames }
    else { & $exe "$project/project.tilky" 'Level 1 - Outpost' "$project/Assets/Scripts" "$PSScriptRoot/scripts" }
}
finally { Pop-Location }
exit $LASTEXITCODE
