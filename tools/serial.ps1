# The serial port: shows everything from the machine and appends it to a log. What you type is sent a line at a time, as
# are the lines of a file another program puts at $Send (removed once sent).
param([string]$Port = 'COM8', [string]$Out = "$PSScriptRoot\..\out\serial.log", [string]$Send = "$PSScriptRoot\..\out\send.txt")
New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
$s = New-Object System.IO.Ports.SerialPort $Port,115200,'None',8,'One'
$s.ReadTimeout = 300; $s.Open()
$fs = [IO.File]::Open($Out,'Append','Write','Read')
$buf = New-Object byte[] 4096
$line = ''
Remove-Item $Send -ErrorAction SilentlyContinue      # never send something left over from before
Write-Host "Watching $Port. Type a command and press Enter to send it (help lists them)." -ForegroundColor Cyan
try {
  while ($true) {
    $busy = $false
    if ($s.BytesToRead -gt 0) {
      $r = $s.Read($buf,0,[Math]::Min($s.BytesToRead,4096)); $fs.Write($buf,0,$r); $fs.Flush()
      Write-Host -NoNewline ([Text.Encoding]::ASCII.GetString($buf,0,$r) -replace "`0",'')
      $busy = $true
    }
    while ([Console]::KeyAvailable) {
      $k = [Console]::ReadKey($true); $busy = $true
      if ($k.Key -eq 'Enter') { $s.Write("$line`r"); $line = '' }
      elseif ($k.Key -eq 'Backspace') { if ($line) { $line = $line.Substring(0, $line.Length - 1) } }
      elseif ($k.KeyChar -ge ' ') { $line += $k.KeyChar }     # the machine echoes it once the line is sent
    }
    if (Test-Path $Send) {
      try {
        $lines = [IO.File]::ReadAllLines($Send); Remove-Item $Send
        foreach ($l in $lines) { Write-Host "`n>> sending: $l" -ForegroundColor Yellow; $s.Write("$l`r"); Start-Sleep -Milliseconds 300 }
      } catch { Start-Sleep -Milliseconds 100 }          # still being written: try again
    }
    if (-not $busy) { Start-Sleep -Milliseconds 30 }
  }
} finally { $s.Close(); $fs.Close() }
