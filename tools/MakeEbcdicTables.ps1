# EBCDIC・EBCDIK の変換表 (src\core\EbcdicTables.inc) を Windows / .NET 標準のコードページから生成する。
#   EBCDIC : コードページ 37    (IBM EBCDIC US-Canada)
#   EBCDIK : コードページ 20290 (IBM EBCDIC Japanese Katakana Extended)
# 表の値は ASCII (0x20-0x7E) と JIS X 0201 の 8 ビットコード (0xA1-0xDF の半角カナ) で持つ。
# 制御文字と、対応する文字の無い位置は 0 (表示は「.」、書き込み時は「?」になる)。
# 実行: powershell -ExecutionPolicy Bypass -File tools\MakeEbcdicTables.ps1
$ErrorActionPreference = 'Stop'
$out = Join-Path (Split-Path -Parent $PSScriptRoot) 'src\core\EbcdicTables.inc'

function Get-Strict([int]$cp) {
    [Text.Encoding]::GetEncoding($cp, [Text.EncoderFallback]::ExceptionFallback, [Text.DecoderFallback]::ExceptionFallback)
}
$ebcdic = Get-Strict 37
$ebcdik = Get-Strict 20290

# Unicode の 1 文字 → ASCII (印字可能文字のみ)
function ConvertTo-Ascii([int]$u) { if ($u -ge 0x20 -and $u -lt 0x7F) { return $u } return 0 }
# Unicode の 1 文字 → JIS X 0201 8 ビットコード (0x5C は円記号、0x7E はオーバーライン)
function ConvertTo-Jis8([int]$u) {
    if ($u -eq 0xA5) { return 0x5C }
    if ($u -eq 0x203E) { return 0x7E }
    if ($u -ge 0x20 -and $u -lt 0x7F -and $u -ne 0x5C -and $u -ne 0x7E) { return $u }
    if ($u -ge 0xFF61 -and $u -le 0xFF9F) { return $u - 0xFF61 + 0xA1 }
    return 0
}
# JIS X 0201 8 ビットコード → Unicode (0 は対応なし)
function ConvertFrom-Jis8([int]$c) {
    if ($c -eq 0x5C) { return 0xA5 }
    if ($c -eq 0x7E) { return 0x203E }
    if ($c -ge 0x20 -and $c -lt 0x7F) { return $c }
    if ($c -ge 0xA1 -and $c -le 0xDF) { return $c - 0xA1 + 0xFF61 }
    return 0
}
# EBCDIC のバイト → Unicode (対応なしは -1)
function ConvertFrom-Ebcdic($enc, [int]$b) {
    try { $s = $enc.GetString([byte[]]@($b)) } catch { return -1 }
    if ($s.Length -ne 1) { return -1 }
    return [int]$s[0]
}
# Unicode → EBCDIC のバイト (対応なし・2 バイト以上は 0)
function ConvertTo-Ebcdic($enc, [int]$u) {
    try { $b = $enc.GetBytes([string][char]$u) } catch { return 0 }
    if ($b.Length -ne 1) { return 0 }
    return [int]$b[0]
}

$e2a = New-Object int[] 256; $k2j = New-Object int[] 256; $a2e = New-Object int[] 256; $j2k = New-Object int[] 256
for ($i = 0; $i -lt 256; $i++) {
    $u = ConvertFrom-Ebcdic $ebcdic $i; if ($u -ge 0) { $e2a[$i] = ConvertTo-Ascii $u }
    $u = ConvertFrom-Ebcdic $ebcdik $i; if ($u -ge 0) { $k2j[$i] = ConvertTo-Jis8 $u }
    if ($i -ge 0x20 -and $i -lt 0x7F) { $a2e[$i] = ConvertTo-Ebcdic $ebcdic $i }
    $u = ConvertFrom-Jis8 $i; if ($u) { $j2k[$i] = ConvertTo-Ebcdic $ebcdik $u }
}

function Format-Table([string]$name, [int[]]$t, [string]$comment) {
    $sb = New-Object Text.StringBuilder
    [void]$sb.Append("// $comment`r`nconst unsigned char $name[256] = {`r`n")
    for ($r = 0; $r -lt 16; $r++) {
        [void]$sb.Append('    ')
        for ($c = 0; $c -lt 16; $c++) { [void]$sb.Append(('0x{0:X2},' -f $t[$r * 16 + $c])) }
        [void]$sb.Append("`r`n")
    }
    [void]$sb.Append("};`r`n")
    return $sb.ToString()
}
$text = "// このファイルは tools\MakeEbcdicTables.ps1 が生成する。直接編集しないこと。`r`n" +
        "// EBCDIC はコードページ 37、EBCDIK はコードページ 20290 (Windows / .NET の標準コードページ) から作成。`r`n" +
        "// 値 0 は「対応する文字なし」。`r`n" +
        (Format-Table 'kEbcdicToAscii' $e2a 'EBCDIC (CP37) -> ASCII') +
        (Format-Table 'kEbcdikToJis8' $k2j 'EBCDIK (CP20290) -> JIS X 0201 8 ビット') +
        (Format-Table 'kAsciiToEbcdic' $a2e 'ASCII -> EBCDIC (CP37)') +
        (Format-Table 'kJis8ToEbcdik' $j2k 'JIS X 0201 8 ビット -> EBCDIK (CP20290)')
[IO.File]::WriteAllText($out, $text, (New-Object Text.UTF8Encoding $true))
Write-Output "生成しました: $out"
