# Lets the reco client reach devices in the network of this host. Which devices, is set in reco.
param([string]$Command)
$ErrorActionPreference = 'Stop'
$marker = Join-Path $PSScriptRoot 'sharing'

function Stop-Sharing {
    Get-NetNat -Name reco -ErrorAction SilentlyContinue | Remove-NetNat -Confirm:$false
    Remove-Item $marker -ErrorAction SilentlyContinue
}

switch ($Command) {
    'on' {
        # NAT: the devices see this computer and need no route back to the client
        if (-not (Get-NetNat -Name reco -ErrorAction SilentlyContinue)) {
            New-NetNat -Name reco -InternalIPInterfaceAddressPrefix '10.77.0.0/24' | Out-Null
        }
        Get-NetAdapter -Physical | Where-Object Status -eq 'Up' |
            ForEach-Object { Set-NetIPInterface -InterfaceIndex $_.ifIndex -AddressFamily IPv4 -Forwarding Enabled }
        New-Item -ItemType File -Force $marker | Out-Null
        'sharing is on, open the connection again'
    }
    'off' {
        Stop-Sharing
        'sharing is off (IP forwarding is left as it is)'
    }
    'status' {
        if (Test-Path $marker) { 'on' } else { 'off' }
    }
    default {
        'Usage: reco-share on|off|status  (as administrator)'
        exit 1
    }
}
