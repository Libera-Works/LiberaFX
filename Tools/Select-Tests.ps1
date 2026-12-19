#Requires -Version 7.0
# Select-Tests is Tools/Select-Tests.py (#315). This keeps the old call alive for a runner of the PowerShell local CI, which
# starts this name in every commit it tests, and for commands written down with it: -IncludeEngines becomes --include-engines,
# and so on. It goes with stage 5 (docs/design/python-scripts.md).
$words = @(foreach ($word in $args) {
    if ($word -is [array]) { $word -join ',' }
    elseif ($word -match '^-[A-Za-z]') { '--' + ($word.Substring(1) -creplace '(?<=[a-z0-9])(?=[A-Z])', '-').ToLowerInvariant() }
    else { "$word" }
})
# Python writes UTF-8 and this process reads it as such, whatever the console's code page is.
$encoding = [Console]::OutputEncoding
$ioEncoding = $env:PYTHONIOENCODING
try {
    [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
    $env:PYTHONIOENCODING = 'utf-8'
    & $(if ($IsWindows) { 'python' } else { 'python3' }) (Join-Path $PSScriptRoot 'Select-Tests.py') @words
}
finally { [Console]::OutputEncoding = $encoding; $env:PYTHONIOENCODING = $ioEncoding }
exit $LASTEXITCODE
