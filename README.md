# Linux Wi-Fi Sniffer Tool

**English** | [繁體中文](README.zh-TW.md)

A lightweight tool for quickly configuring Wi-Fi adapters into Monitor Mode and switching channels on Linux. Currently designed for the **Netgear A9000 (MediaTek `mt7925u` driver)**.

This project provides both a **C implementation (compiled binary)** and a **Bash script**, allowing you to choose whichever fits your workflow best.

## Features

* **Auto-Detect Interface**: Automatically locates the `mt7925u` interface via `/sys/class/net`, eliminating the need to manually check `wlx...` interface names.
* **NetworkManager Integration**: Automatically sets the interface to `unmanaged` when starting Monitor Mode to prevent background scanning interference, and restores it to `managed` upon `stop`.
* **Environment Initialization**: Automatically sets the regulatory domain to `US` and unblocks `rfkill` on startup.
* **Simplified Arguments**: Only requires the **Primary Channel** and a bandwidth code; automatically calculates the control frequency and `center_freq1` for 2.4 / 5 / 6 GHz bands.
* **Passwordless Execution (C Version)**: Installs with `u+s` (`4755`) permissions and invokes external commands via fixed trusted system paths (`execv`) to prevent `PATH` hijacking risks.

## Supported Hardware & Requirements

* **Supported Adapter**: Netgear A9000 (`mt7925u`)
* **OS**: Ubuntu 24.04 or other Linux distributions with built-in `mt7925u` driver support
* **Required Packages**: `iw`, `iproute2` (`ip`)
* **Optional Packages**: `network-manager` (`nmcli`), `rfkill`

```bash
sudo apt update
sudo apt install -y build-essential iw iproute2
```

## Project Files

* `sniffer.c`: C implementation supporting `start`, `set`, `stop`, and `status`.
* `Makefile`: Compiles and installs the `sniffer` binary to the system path with `4755` (setuid) permissions.
* `monitor.sh`: Bash script implementation supporting `start`, `set`, and `stop`.

## Build & Installation

### Option 1: C Version (Recommended)

```bash
# Build
make

# Install to /usr/local/bin/sniffer (with u+s permissions for non-sudo execution)
sudo make install

# Uninstall / Clean build artifacts
sudo make uninstall
make clean
```

### Option 2: Bash Script Version

```bash
chmod +x monitor.sh
```

## Usage

### Command Syntax

```bash
# C version (no sudo required after installation)
sniffer start [band] [channel] [bw]
sniffer set   [band] [channel] [bw]
sniffer stop
sniffer status

# Bash version
sudo ./monitor.sh start [band] [channel] [bw]
sudo ./monitor.sh set   [band] [channel] [bw]
sudo ./monitor.sh stop
```

### Arguments

| Argument | Description | Default |
| :--- | :--- | :--- |
| `action` | `start` (enter monitor mode), `set` (change channel/bw), `stop` (exit monitor mode), `status` (check status, C version only) | Required |
| `band` | `0`: 2.4 GHz, `1`: 5 GHz, `2`: 6 GHz | `0` (2.4 GHz) |
| `channel` | Primary Channel (not Center Channel) | 2G: `1`, 5G: `36`, 6G: `1` |
| `bw` | `0`: 20MHz, `1`: 40MHz, `2`: 80MHz, `3`: 160MHz, `4`: 320MHz | `0` (20MHz) |

### Examples

```bash
# Start monitor mode with defaults (2.4 GHz, Ch 1, 20MHz)
sniffer start

# Start monitor mode on 5 GHz, Primary Ch 36, 80MHz
sniffer start 1 36 2

# Switch channel while in monitor mode: 6 GHz, Primary Ch 37, 160MHz
sniffer set 2 37 3

# Check current wireless mode, channel, and NetworkManager status
sniffer status

# Stop monitor mode and return control to NetworkManager
sniffer stop
```

## Notes

* **Bandwidth Limit**: Although `4` (320MHz) is reserved for future hardware, the Netgear A9000 (MT7925U) hardware limit is **160MHz**. Specifying 320MHz on 6 GHz will return an unsupported error from `iw`.
* **Packet Capture**: Once in Monitor Mode, you can immediately capture 802.11 frames using `Wireshark`, `tshark`, or `tcpdump` on the detected interface.