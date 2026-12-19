# help\*.htm から目次 (StirForge.hhc) と索引 (StirForge.hhk) を生成する。
# 目次の構成は下の表で決める (ページを追加したらここにも追記する)。出力は Shift_JIS（HTML ヘルプの目次・索引の慣例）。
param([string]$HelpDir = (Join-Path $PSScriptRoot '..\help'))
$ErrorActionPreference = 'Stop'
$sjis = [Text.Encoding]::GetEncoding(932)

$toc = @(
    @(1, 'StirForge ヘルプ', 'index.htm'),
    @(1, 'オリジナルからの変更点', 'new.htm'),
    @(1, '変更履歴', 'history.htm'),
    @(1, 'ライセンス・免責', 'license.htm')
)

function Get-Esc([string]$s) { $s.Replace('&', '&amp;').Replace('"', '&quot;').Replace('<', '&lt;').Replace('>', '&gt;') }
function Get-Item([string]$name, [string]$local, [string]$indent) {
    $r = "$indent<LI> <OBJECT type=`"text/sitemap`">`r`n$indent  <param name=`"Name`" value=`"$(Get-Esc $name)`">`r`n"
    if ($local) { $r += "$indent  <param name=`"Local`" value=`"$local`">`r`n" }
    return $r + "$indent  </OBJECT>`r`n"
}
$header = "<!DOCTYPE HTML PUBLIC `"-//IETF//DTD HTML//EN`">`r`n<HTML>`r`n<HEAD>`r`n<meta http-equiv=`"Content-Type`" content=`"text/html; charset=shift_jis`">`r`n</HEAD>`r`n<BODY>`r`n"

# ---- 目次 ----
$sb = New-Object Text.StringBuilder
[void]$sb.Append($header)
[void]$sb.Append("<OBJECT type=`"text/site properties`">`r`n  <param name=`"Window Styles`" value=`"0x800025`">`r`n</OBJECT>`r`n<UL>`r`n")
$level = 1
foreach ($e in $toc) {
    $lv = $e[0]
    while ($level -lt $lv) { [void]$sb.Append(('  ' * $level) + "<UL>`r`n"); $level++ }
    while ($level -gt $lv) { $level--; [void]$sb.Append(('  ' * $level) + "</UL>`r`n") }
    [void]$sb.Append((Get-Item $e[1] $e[2] ('  ' * $lv)))
}
while ($level -gt 1) { $level--; [void]$sb.Append(('  ' * $level) + "</UL>`r`n") }
[void]$sb.Append("</UL>`r`n</BODY>`r`n</HTML>`r`n")
[IO.File]::WriteAllText((Join-Path $HelpDir 'StirForge.hhc'), $sb.ToString(), $sjis)

# ---- 索引：ページタイトルと、各ページの dt 項目（コマンド名など）----
$index = @{}
function Add-Key([string]$key, [string]$title, [string]$local) {
    $key = $key.Trim()
    if (-not $key) { return }
    if (-not $index.ContainsKey($key)) { $index[$key] = New-Object System.Collections.ArrayList }
    foreach ($x in $index[$key]) { if ($x[1] -eq $local) { return } }
    [void]$index[$key].Add(@($title, $local))
}
foreach ($f in Get-ChildItem $HelpDir -Filter *.htm) {
    $html = [IO.File]::ReadAllText($f.FullName, [Text.Encoding]::UTF8)
    $title = ([regex]::Match($html, '<title>(.*?)</title>')).Groups[1].Value
    $k = $title -replace '^\[([^\]]+)\] メニュー$', '$1メニュー'
    Add-Key $k $title $f.Name
    foreach ($m in [regex]::Matches($html, '<dt(?: id="([^"]+)")?>(.*?)</dt>')) {
        $name = ($m.Groups[2].Value -replace '<[^>]+>', '') -replace '^\[|\]$', '' -replace '\.\.\.$', ''
        if ($name -match '^\(p\d+\)$' -or $name -eq '（なし）') { continue }
        $local = $f.Name
        if ($m.Groups[1].Success) { $local += '#' + $m.Groups[1].Value }
        Add-Key $name $title $local
    }
}
$sb = New-Object Text.StringBuilder
[void]$sb.Append($header)
[void]$sb.Append("<UL>`r`n")
foreach ($key in ($index.Keys | Sort-Object)) {
    [void]$sb.Append("  <LI> <OBJECT type=`"text/sitemap`">`r`n    <param name=`"Name`" value=`"$(Get-Esc $key)`">`r`n")
    foreach ($x in $index[$key]) {
        [void]$sb.Append("    <param name=`"Name`" value=`"$(Get-Esc $x[0])`">`r`n    <param name=`"Local`" value=`"$($x[1])`">`r`n")
    }
    [void]$sb.Append("    </OBJECT>`r`n")
}
[void]$sb.Append("</UL>`r`n</BODY>`r`n</HTML>`r`n")
[IO.File]::WriteAllText((Join-Path $HelpDir 'StirForge.hhk'), $sb.ToString(), $sjis)
Write-Output ("目次 {0} 項目、索引 {1} 語を生成しました" -f $toc.Count, $index.Count)
