# Adds the folder of reco to the system PATH or removes it. The value is read and written
# unexpanded, so that entries like %SystemRoot% stay as they are.
param([string]$Command)
$ErrorActionPreference = 'Stop'
$key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey(
    'SYSTEM\CurrentControlSet\Control\Session Manager\Environment', $true)
$value = $key.GetValue('Path', '', 'DoNotExpandEnvironmentNames')
$entries = @($value -split ';' | Where-Object { $_ -and $_ -ne $PSScriptRoot })
if ($Command -eq 'add') { $entries += $PSScriptRoot }
$key.SetValue('Path', ($entries -join ';'), 'ExpandString')
$key.Close()
