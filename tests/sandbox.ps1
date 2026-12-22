# Runs the tests that start Chrome in Windows Sandbox, where its windows, mouse
# and keyboard input can't reach the desktop in use. Build them first with
# `build test`.
param(
  # The folder of the chrome.exe to test.
  [string]$Chrome = $env:CHROME_PLUS_TEST_CHROME,
  # The folder of the built tests and version.dll.
  [string]$Tests = (Join-Path $PSScriptRoot '..\build\ninja-x64\MinSizeRel'),
  [string]$Filter = '*',
  [int]$TimeoutMinutes = 15
)
$ErrorActionPreference = 'Stop'
if (-not $Chrome) {
  throw 'Pass -Chrome or set CHROME_PLUS_TEST_CHROME to the folder of chrome.exe.'
}
if (Get-Process WindowsSandboxRemoteSession -ErrorAction SilentlyContinue) {
  throw 'Windows Sandbox is already open, and it runs one at a time.'
}
$Chrome = (Resolve-Path $Chrome).Path
$Tests = (Resolve-Path $Tests).Path
if (-not (Test-Path (Join-Path $Tests 'chrome_plus_interactive_tests.exe'))) {
  throw "$Tests holds no tests. Build them with `build test norun`."
}
$out = Join-Path ([IO.Path]::GetTempPath()) "chrome_plus_sandbox_$(Get-Random)"
New-Item -ItemType Directory $out | Out-Null
try {
  @"
# Input reaches a desktop only once the sign-in has finished.
Start-Sleep -Seconds 5
`$env:CHROME_PLUS_TEST_CHROME = 'C:\Chrome\App'
`$env:CHROME_PLUS_INTERACTIVE = '1'
`$env:CHROME_PLUS_TEST_ARTIFACTS = 'C:\out\artifacts'
`$failed = 0
foreach (`$tests in 'browser', 'interactive') {
  & "C:\tests\chrome_plus_`${tests}_tests.exe" '--gtest_filter=$Filter' *>> C:\out\log.txt
  if (`$LASTEXITCODE) { `$failed = 1 }
}
Set-Content C:\out\exit.txt `$failed
shutdown /s /t 0
"@ | Set-Content (Join-Path $out 'run.ps1')
  @"
<Configuration>
  <Networking>Disable</Networking>
  <MappedFolders>
    <MappedFolder><HostFolder>$Tests</HostFolder><SandboxFolder>C:\tests</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$Chrome</HostFolder><SandboxFolder>C:\Chrome\App</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$out</HostFolder><SandboxFolder>C:\out</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder>
  </MappedFolders>
  <LogonCommand><Command>powershell -WindowStyle Hidden -ExecutionPolicy Bypass -File C:\out\run.ps1</Command></LogonCommand>
</Configuration>
"@ | Set-Content (Join-Path $out 'tests.wsb')
  $started = Get-Date
  Start-Process (Join-Path $out 'tests.wsb')
  $exit = Join-Path $out 'exit.txt'
  while (-not (Test-Path $exit)) {
    if ((Get-Date) -gt $started.AddMinutes($TimeoutMinutes)) {
      throw "The tests didn't finish in $TimeoutMinutes minutes."
    }
    Start-Sleep -Seconds 2
  }
  Start-Sleep -Seconds 1
  Get-Content (Join-Path $out 'log.txt')
  $artifacts = Join-Path $out 'artifacts'
  if (Test-Path $artifacts) {
    $kept = Join-Path $Tests 'test_artifacts'
    Remove-Item -Recurse -Force $kept -ErrorAction SilentlyContinue
    Copy-Item -Recurse $artifacts $kept
    "Screenshots and crash dumps of the failures: $kept"
  }
  exit [int](Get-Content $exit)
} finally {
  # Its window stays open after the sandbox shuts down, and the sandbox holds
  # the output folder until then.
  Start-Sleep -Seconds 3
  Get-Process WindowsSandboxRemoteSession -ErrorAction SilentlyContinue |
    Where-Object StartTime -ge $started |
    Stop-Process -ErrorAction SilentlyContinue
  foreach ($attempt in 1..30) {
    Remove-Item -Recurse -Force $out -ErrorAction SilentlyContinue
    if (-not (Test-Path $out)) {
      break
    }
    Start-Sleep -Seconds 1
  }
}
