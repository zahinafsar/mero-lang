param([string]$Version)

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
    Write-Host "Downloading $source/$archive"
    try {
      Invoke-WebRequest "$source/$archive" -OutFile $file -UseBasicParsing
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
