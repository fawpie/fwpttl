# fwpttl

A lightweight, zero-dependency CLI utility for **Linux** and **Windows** that toggles your system's default IPv4 TTL and IPv6 Hop Limit between `65` and the OS default (`64` on Linux, `128` on Windows) — **persisting automatically across reboots**.

## Features

- **One-command toggle**: Run `fwpttl` to lock TTL to `65`; run `fwpttl` again to disable and restore the default value.
- **Persistent across reboots**: Once enabled, TTL stays locked to `65` even after restarting or shutting down your machine until you toggle it off.
- **IPv4 & IPv6 support**: Updates both IPv4 default TTL and IPv6 default Hop Limit (including newly added network interfaces on Linux).
- **Automatic privilege handling**: Prompts for `sudo`/`doas` on Linux or UAC elevation on Windows only when modifying system settings.
- **Native single binary**: Written in portable C11 with zero external runtime dependencies.

## Installation

### Linux (amd64 / arm64)

```bash
curl -fsSL https://raw.githubusercontent.com/fawpie/fwpttl/main/install.sh | sudo bash
```

### Windows (PowerShell)

```powershell
irm https://raw.githubusercontent.com/fawpie/fwpttl/main/install.ps1 | iex
```

You can also download prebuilt binaries directly from the [Releases](https://github.com/fawpie/fwpttl/releases) page.

## Usage

```bash
# Toggle TTL lock on / off
fwpttl
```

When enabled:
```text
[fwpttl] Active - TTL locked to 65 (IPv4 & IPv6, persistent across reboots).
```

When disabled:
```text
# Linux
[fwpttl] Disabled - TTL restored to default (64).

# Windows
[fwpttl] Disabled - TTL restored to default (128).
```

### Additional Commands

```bash
fwpttl on         # Explicitly lock TTL to 65
fwpttl off        # Explicitly restore default TTL
fwpttl status     # Show current IPv4 TTL, IPv6 Hop Limit, and persistence state
fwpttl --help     # Show usage information
fwpttl --version  # Show version
```

## How Persistence Works

- **Linux**:
  - Applies `65` immediately to `/proc/sys/net/ipv4/ip_default_ttl` and `/proc/sys/net/ipv6/conf/*/hop_limit`.
  - Writes `/etc/sysctl.d/99-fwpttl.conf` so settings are reapplied automatically on every boot.
  - Writes `/etc/udev/rules.d/99-fwpttl.rules` so newly attached network interfaces also receive IPv6 Hop Limit `65`.
  - Saves the original TTL values in `/var/lib/fwpttl/state` and removes all managed files when toggled off.

- **Windows**:
  - Applies `65` to both the `active` and `persistent` IPv4/IPv6 network stack stores via `netsh`.
  - Saves the original TTL values in `%ProgramData%\fwpttl\state` and restores them cleanly when toggled off.

## Building from Source

### Linux

```bash
git clone https://github.com/fawpie/fwpttl.git
cd fwpttl
make
sudo make install
```

### Windows (MinGW / GCC)

```powershell
git clone https://github.com/fawpie/fwpttl.git
cd fwpttl
gcc -O2 -Wall -Wextra -std=c11 -static -o fwpttl.exe src/main.c -liphlpapi -lshell32 -ladvapi32
```

## Uninstall

### Linux
```bash
curl -fsSL https://raw.githubusercontent.com/fawpie/fwpttl/main/install.sh | sudo bash -s -- --uninstall
```

### Windows (PowerShell)
```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/fawpie/fwpttl/main/install.ps1))) -Uninstall
```

## License

[MIT](LICENSE)
