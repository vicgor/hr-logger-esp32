# Read-only verification of the synthetic event_probe session.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Path)
$ErrorActionPreference = 'Stop'
$file = Get-Item -LiteralPath $Path
if ($file.Name -cnotmatch '^events_(?!0000)[0-9]{4}\.csv$') { throw 'Expected events_XXXX.csv' }
if ($file.Length -gt 10000) { throw 'Unexpected file size' }
$text = [IO.File]::ReadAllText($file.FullName)
if (!$text.EndsWith([char]10)) { throw 'Incomplete final line' }
$lines = $text -split '\r?\n'
if ($lines.Count -ne 102 -or $lines[0] -cne 't,wall_time,event,seq') {
    throw 'Expected the CSV header and exactly 100 rows'
}
$kinds = 'REST','MOVE','WALK','ADJUST','ARTIFACT'
$culture = [Globalization.CultureInfo]::InvariantCulture
$previous = -1
$hasUtc = $false
for ($i = 1; $i -le 100; ++$i) {
    $fields = $lines[$i].Split(',')
    if ($fields.Count -ne 4 -or $fields[3] -cne [string]$i -or
        $fields[2] -cne $kinds[($i - 1) % 5]) { throw "Bad event or sequence at row $i" }
    if ($fields[0] -notmatch '^[0-9]+\.[0-9]{4}$') { throw "Bad time at row $i" }
    $t = [decimal]::Parse($fields[0], $culture)
    if ($t -le $previous) { throw "Time did not increase at row $i" }
    $previous = $t
    if ($i -eq 1) { $hasUtc = $fields[1].Length -gt 0; $first = $t }
    if (($fields[1].Length -gt 0) -ne $hasUtc) { throw "UTC missing or unexpected at row $i" }
    if ($hasUtc) {
        if (!$fields[1].EndsWith('+00:00')) { throw "Bad UTC offset at row $i" }
        $utc = [DateTimeOffset]::ParseExact($fields[1], "yyyy-MM-dd'T'HH:mm:ss.fffzzz", $culture)
        if ($i -eq 1) { $epoch = $utc.ToUnixTimeMilliseconds() - $t * 1000 }
        if ($utc.ToUnixTimeMilliseconds() - $t * 1000 -ne $epoch) { throw "UTC drift at row $i" }
    }
}
[pscustomobject]@{ File = $file.Name; Rows = 100; FirstSeconds = $first; LastSeconds = $previous
                   UTC = $hasUtc; SHA256 = (Get-FileHash -LiteralPath $file.FullName).Hash }
