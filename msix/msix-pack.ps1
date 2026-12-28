Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RootDirectory = Split-Path -Parent $PSScriptRoot
$Version = (Get-Content -Raw (Join-Path $RootDirectory 'VERSION')).Trim()
$OutputDirectory = Join-Path $RootDirectory 'build/out'
$StagingDirectory = Join-Path $RootDirectory 'build/msix'

$Archives = @(Get-ChildItem -Path $OutputDirectory -Filter "jsonschema-$Version-*windows-x86_64.zip")
if ($Archives.Count -ne 1) {
  throw "Expected exactly one Windows ZIP in $OutputDirectory"
}
$PackageName = $Archives[0].BaseName

$MakeAppx = Get-ChildItem -Path "${env:ProgramFiles(x86)}/Windows Kits/10/bin/*/x64/makeappx.exe" |
  Sort-Object { [version]$_.Directory.Parent.Name } -Descending |
  Select-Object -First 1
if (-not $MakeAppx) {
  throw 'Could not find makeappx.exe in the Windows SDK'
}
Write-Output "Using $($MakeAppx.FullName)"

Remove-Item -Recurse -Force -ErrorAction Ignore $StagingDirectory
New-Item -ItemType Directory -Force $StagingDirectory | Out-Null
Expand-Archive -Path $Archives[0].FullName -DestinationPath $StagingDirectory
Move-Item (Join-Path $StagingDirectory "$PackageName/bin/jsonschema.exe") $StagingDirectory
Remove-Item -Recurse -Force (Join-Path $StagingDirectory $PackageName)

(Get-Content -Raw (Join-Path $PSScriptRoot 'AppxManifest.xml.in')).Replace('@PROJECT_VERSION@', $Version) |
  Set-Content -NoNewline -Encoding utf8NoBOM (Join-Path $StagingDirectory 'AppxManifest.xml')
Copy-Item (Join-Path $PSScriptRoot '*.png') $StagingDirectory

$PackagePath = Join-Path $OutputDirectory "$PackageName.msix"
& $MakeAppx.FullName pack /o /d $StagingDirectory /p $PackagePath
if ($LASTEXITCODE -ne 0) {
  exit $LASTEXITCODE
}

Write-Output "Package in: $PackagePath"
