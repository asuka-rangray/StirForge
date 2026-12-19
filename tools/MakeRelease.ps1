# 配布用 ZIP を作る。x64 と x86 (Win32) を Release でビルドし直し、配布に必要なファイルだけを ZIP にする。
#   出力: out\release\StirForge-<バージョン>-x64.zip、StirForge-<バージョン>-x86.zip
#   中身: StirForge.exe・StirForge.chm・Struct.def・LICENSE・README.md
#   (out\ に残っている動作確認用の Setting.ini などは入れない)
# 実行: powershell -ExecutionPolicy Bypass -File tools\MakeRelease.ps1
#   エクスプローラーでこのファイルを右クリック →「PowerShell で実行」でも動く。
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

# バージョンは StirForge.rc の ProductVersion から取る (例: "2.0")
$rc = [IO.File]::ReadAllText((Join-Path $root 'src\resources\StirForge.rc'), [Text.Encoding]::UTF8)
$m = [regex]::Match($rc, 'VALUE "ProductVersion", "([^"]+)"')
if (-not $m.Success) { throw 'StirForge.rc から ProductVersion を読めませんでした' }
$version = $m.Groups[1].Value

# MSBuild を探す (Visual Studio Installer の vswhere を使う)
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe が見つかりません。Visual Studio をインストールしてください' }
$msbuild = & $vswhere -latest -prerelease -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) { throw 'MSBuild.exe が見つかりません' }

$outDir = Join-Path $root 'out\release'
New-Item -ItemType Directory -Force $outDir | Out-Null

foreach ($t in @(@{ Platform = 'x64'; Dir = 'x64'; Name = 'x64' }, @{ Platform = 'x86'; Dir = 'Win32'; Name = 'x86' })) {
    Write-Output "== $($t.Name) を Release でビルドしています..."
    & $msbuild (Join-Path $root 'StirForge.slnx') /m /nologo /v:m /t:Rebuild /p:Configuration=Release "/p:Platform=$($t.Platform)"
    if ($LASTEXITCODE -ne 0) { throw "$($t.Name) のビルドに失敗しました (終了コード $LASTEXITCODE)" }

    $bin = Join-Path $root "out\$($t.Dir)\Release"
    $stage = Join-Path $outDir "StirForge-$version-$($t.Name)"
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    New-Item -ItemType Directory -Force $stage | Out-Null
    foreach ($f in @("$bin\StirForge.exe", "$bin\StirForge.chm", "$bin\Struct.def", "$root\LICENSE", "$root\README.md")) {
        if (-not (Test-Path $f)) { throw "ファイルがありません: $f" }
        Copy-Item $f $stage
    }
    $zip = "$stage.zip"
    if (Test-Path $zip) { Remove-Item $zip -Force }
    Compress-Archive -Path "$stage\*" -DestinationPath $zip
    Remove-Item $stage -Recurse -Force
    Write-Output "作成しました: $zip"
}
Write-Output ''
Write-Output "完了。$outDir の 2 つの ZIP を GitHub の Releases にアップロードしてください。"
