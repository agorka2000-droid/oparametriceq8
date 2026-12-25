# Copies the Windows build of OParametricEQ8 into one folder, the input of the zip and of the
# installer (opeq.iss): the CLAP, the VST3 bundle, and the license texts of the code
# the binaries are built from (THIRD_PARTY_NOTICES.md).
#
#   pwsh packaging/windows/stage.ps1 -BuildDir build -Config Release -OutDir dist/stage

param(
    [string]$BuildDir = 'build',
    [string]$Config = 'Release',
    [Parameter(Mandatory = $true)][string]$OutDir
)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot/../.."
Push-Location $root
try {
    $name = 'OParametricEQ8'
    $clap = "$BuildDir/plugins/CLAP/$Config/$name.clap"
    $vst3 = "$BuildDir/plugins/VST3/$name.vst3"
    foreach ($f in @($clap, $vst3)) { if (-not (Test-Path $f)) { throw "missing $f (build the plugin first)" } }

    if (Test-Path $OutDir) { Remove-Item -Recurse -Force $OutDir }
    New-Item -ItemType Directory -Force "$OutDir/licenses" | Out-Null
    Copy-Item $clap $OutDir
    Copy-Item -Recurse $vst3 $OutDir
    Copy-Item LICENSE, THIRD_PARTY_NOTICES.md, TRADEMARKS.md $OutDir

    # Where FetchContent / CPM put each dependency: the build tree, or a local checkout the cache points at.
    $cache = @{}
    Get-Content "$BuildDir/CMakeCache.txt" | ForEach-Object {
        if ($_ -match '^([A-Za-z0-9_.-]+):[A-Z]+=(.*)$') { $cache[$Matches[1]] = $Matches[2] }
    }
    function Get-Candidates([string]$dep, [string[]]$extra) {
        $list = @("$BuildDir/_deps/$dep-src")
        $override = $cache["FETCHCONTENT_SOURCE_DIR_$($dep.ToUpper())"]
        if ($override) { $list += $override }
        return $list + $extra
    }
    function Get-Cpm([string]$dep) {
        return @("$BuildDir/cpm/$dep", "$BuildDir/_deps/clap-wrapper-build/cpm/$dep", $cache["CPM_PACKAGE_$($dep)_SOURCE_DIR"])
    }
    $deps = [ordered]@{
        'clap-wrapper'  = Get-Candidates 'clap-wrapper' @()
        'clap'          = @(Get-Cpm 'clap') + @($cache['CLAP_SDK_ROOT'])
        'vst3sdk'       = @(Get-Candidates 'vst3sdk' @()) + @(Get-Cpm 'vst3sdk') + @($cache['VST3_SDK_ROOT'])
        'imgui'         = Get-Candidates 'imgui' @()
        'ibm-plex'      = @('resources/fonts')
    }
    foreach ($d in $deps.GetEnumerator()) {
        $f = $null
        foreach ($dir in $d.Value) {
            if (-not $dir -or -not (Test-Path $dir)) { continue }
            $f = Get-ChildItem -File -Path $dir | Where-Object { $_.Name -match '^(LICEN[CS]E|COPYING|OFL)' } | Select-Object -First 1
            if ($f) { break }
        }
        if (-not $f) { throw "no license file for $($d.Key) in $($d.Value -join ', ')" }
        Copy-Item $f.FullName "$OutDir/licenses/$($d.Key)-$($f.Name)"
    }
    Get-ChildItem -Recurse $OutDir | Select-Object FullName, Length | Format-Table -AutoSize
}
finally {
    Pop-Location
}
