# Remote Desktop through the tunnel

> [!NOTE]
> Port 3389 works through the tunnel in the test lab. A real RDP session between two computers over the
> internet has not been tried yet, see step 8 of the [roadmap](../roadmap.md).

## Host

- **Windows:** Remote Desktop needs the Pro edition or higher. Home cannot be an RDP server.
- **Linux with GNOME:** Settings, System, Remote Desktop.
- Allow port 3389 in the firewall only on `reco0`. Do not forward it in the router.
- Keep Network Level Authentication switched on and use a strong password.

## Client

On Arch Linux, install `freerdp`:

```bash
nc -zv 10.77.0.1 3389
xfreerdp3 /v:10.77.0.1 /u:NAME /dynamic-resolution
```

The first command checks whether the port answers. On Windows, enter `10.77.0.1` in Remote Desktop
Connection.

## Where reco runs

| RDP server | reco runs | Needs |
| --- | --- | --- |
| Linux computer | on that computer | steps 1 to 7 |
| Windows computer with a Raspberry Pi in the same network | on the Pi, which forwards to Windows | steps 1 to 7, and forwarding |
| Windows computer alone | on Windows | the Windows version |

No side needs a port forwarding. Only the relay must be reachable from the internet.

## Problems

| Symptom | Look at |
| --- | --- |
| `ping 10.77.0.1` fails | is the relay reachable, and are both endpoints registered? |
| Ping works, port 3389 does not | the RDP server is off, or the firewall blocks it on `reco0` |
| Connects, then the picture freezes | MTU, try `--mtu 1200` for a test (IPv4 only) |
| Slow reaction | distance to the relay, every packet passes it |
