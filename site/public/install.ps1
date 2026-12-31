param([string]$Version)

function Write-TrustProgress([long]$Received, [long]$Size, [double]$Seconds, [int]$Width) {
  $culture = [Globalization.CultureInfo]::InvariantCulture
  $mark = [string][char]0x2501
  Write-Host "`r  " -NoNewline
  if ($Size -gt 0) {
    $share = [Math]::Min(1.0, $Received / $Size)
    $filled = [int][Math]::Floor($share * $Width)
    Write-Host ($mark * $filled) -NoNewline -ForegroundColor Cyan
    Write-Host ($mark * ($Width - $filled)) -NoNewline -ForegroundColor DarkGray
    $percent = [int][Math]::Floor($share * 100)
    $text = [string]::Format($culture, "  {0,3}%  {1:0.0} / {2:0.0} MB", $percent, ($Received / 1e6), ($Size / 1e6))
  } else {
    $text = [string]::Format($culture, "{0:0.0} MB", ($Received / 1e6))
  }
  Write-Host $text -NoNewline
  $speed = ""
  if ($Seconds -gt 0.5) {
    $speed = [string]::Format($culture, "  {0:0.0} MB/s", ($Received / $Seconds / 1e6))
  }
  Write-Host $speed.PadRight(14) -NoNewline -ForegroundColor DarkGray
}

function Save-TrustArchive([string]$Url, [string]$File) {
  if ($Host.Name -ne "ConsoleHost" -or [Console]::IsOutputRedirected) {
    Invoke-WebRequest $Url -OutFile $File -UseBasicParsing
    return
  }

  $width = [Math]::Max(5, [Math]::Min(30, [Console]::WindowWidth - 50))
  $response = $null
  $reader = $null
  $writer = $null
  try {
    [Console]::CursorVisible = $false
    $response = [Net.WebRequest]::Create($Url).GetResponse()
    $size = $response.ContentLength
    $reader = $response.GetResponseStream()
    $writer = [IO.File]::Create($File)
    $buffer = New-Object byte[] 131072
    $received = 0
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $drawn = -100
    while (($count = $reader.Read($buffer, 0, $buffer.Length)) -gt 0) {
      $writer.Write($buffer, 0, $count)
      $received += $count
      if ($clock.ElapsedMilliseconds - $drawn -ge 100) {
        $drawn = $clock.ElapsedMilliseconds
        Write-TrustProgress $received $size $clock.Elapsed.TotalSeconds $width
      }
    }
    Write-TrustProgress $received $size $clock.Elapsed.TotalSeconds $width
    Write-Host ""
  } finally {
    if ($writer) {
      $writer.Dispose()
    }
    if ($reader) {
      $reader.Dispose()
    }
    if ($response) {
      $response.Dispose()
    }
    [Console]::CursorVisible = $true
  }
}

function Install-Trust([string]$Version) {
  $ErrorActionPreference = "Stop"
  $ProgressPreference = "SilentlyContinue"
  [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

  if (-not [Environment]::Is64BitOperatingSystem) {
    throw "trust needs a 64-bit Windows"
  }
  if (-not $env:USERPROFILE) {
    throw "USERPROFILE must be set"
  }

  $root = Join-Path $env:USERPROFILE ".trust"
  $archive = "trust-windows-x64.zip"
  $list = "https://api.github.com/repos/zahinafsar/trust-lang/releases"

  if (-not $Version) {
    try {
      $Version = (Invoke-RestMethod "$list/latest").tag_name
    } catch {
      $Version = (Invoke-RestMethod "${list}?per_page=1" | Select-Object -First 1).tag_name
    }
    if (-not $Version) {
      throw "there is no release yet"
    }
  }
  $source = "https://github.com/zahinafsar/trust-lang/releases/download/$Version"

  $temporary = Join-Path ([IO.Path]::GetTempPath()) ([Guid]::NewGuid().ToString())
  New-Item -ItemType Directory $temporary | Out-Null
  try {
    $file = Join-Path $temporary $archive
    Write-Host "Downloading trust $Version for windows-x64"
    try {
      Save-TrustArchive "$source/$archive" $file
      Invoke-WebRequest "$source/$archive.sha256" -OutFile "$file.sha256" -UseBasicParsing
    } catch {
      throw "trust $Version has no download for windows-x64"
    }
    $expected = ((Get-Content "$file.sha256" -Raw).Trim() -split "\s+")[0]
    if ((Get-FileHash $file -Algorithm SHA256).Hash -ne $expected) {
      throw "the checksum does not match"
    }
    Expand-Archive $file $temporary
    & (Join-Path $temporary "trust/bin/trust.exe") --version | Out-Null
    if ($LASTEXITCODE -ne 0) {
      throw "this computer cannot run the downloaded compiler"
    }

    New-Item -ItemType Directory -Force $root | Out-Null
    foreach ($folder in "bin", "lib", "licenses") {
      $target = Join-Path $root $folder
      if (Test-Path $target) {
        Remove-Item -Recurse -Force $target
      }
      Move-Item (Join-Path $temporary "trust/$folder") $target
    }
  } finally {
    Remove-Item -Recurse -Force $temporary
  }

  $bin = Join-Path $root "bin"
  Write-Host "Installed trust to $(Join-Path $bin "trust.exe")"
  if (($env:Path -split ";") -notcontains $bin) {
    Write-Host "Add it to your Path, then open a new terminal:"
    Write-Host "  [Environment]::SetEnvironmentVariable('Path', [Environment]::GetEnvironmentVariable('Path', 'User') + ';$bin', 'User')"
  }
}

Install-Trust $Version
