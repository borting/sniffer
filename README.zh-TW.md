# Linux Wi-Fi Sniffer Tool

[English](README.md) | **繁體中文**

提供在 Linux 環境下快速設定 Wi-Fi 網卡進入 Monitor Mode（監聽模式）與切換頻道的工具，目前針對 **Netgear A9000（MediaTek `mt7925u` 驅動）** 設計。

本專案同時提供 **C 語言版本（編譯為 binary）** 與 **Bash Script 版本**，可依使用習慣選擇。

## 功能特色

* **自動偵測網卡介面**：透過 `/sys/class/net` 自動尋找使用 `mt7925u` 驅動的介面，不需手動查詢 `wlx...` 名稱。
* **自動管理 NetworkManager**：啟動監聽時自動將網卡設為 `unmanaged` 避免背景掃描干擾；結束監聽（`stop`）時自動交回 NetworkManager 管理。
* **環境初始化**：啟動時自動設定法規區域為 `US` 並解除 `rfkill` 鎖定。
* **簡化參數輸入**：只需輸入 **Primary Channel** 與頻寬代碼，程式會自動換算 2.4 / 5 / 6 GHz 對應的頻率與 `center_freq1`。
* **免 `sudo` 執行（C 版本）**：安裝時自動設定 `u+s`（`4755`）權限，並透過固定系統絕對路徑與 `execv` 執行外部指令，避免 `PATH` 劫持風險。

## 支援硬體與環境需求

* **支援網卡**：Netgear A9000（`mt7925u`）
* **作業系統**：Ubuntu 24.04 或其他內建 `mt7925u` 驅動的 Linux 發行版
* **必要套件**：`iw`、`iproute2`（`ip`）
* **選用套件**：`network-manager`（`nmcli`）、`rfkill`

```bash
sudo apt update
sudo apt install -y build-essential iw iproute2
```

## 檔案說明

* `sniffer.c`：C 語言實作版本（支援 `start`、`set`、`stop`、`status`）。
* `Makefile`：用於編譯並安裝 `sniffer` 至系統路徑（預設設定 `4755` setuid 權限）。
* `monitor.sh`：Bash Script 版本（支援 `start`、`set`、`stop`）。

## 編譯與安裝

### 方式一：C 版本（推薦）

```bash
# 編譯
make

# 安裝至 /usr/local/bin/sniffer（含 u+s 權限，之後可免 sudo 執行）
sudo make install

# 移除安裝 / 清除編譯產物
sudo make uninstall
make clean
```

### 方式二：Bash Script 版本

```bash
chmod +x monitor.sh
```

## 使用方式

### 指令格式

```bash
# C 版本（安裝後不需 sudo）
sniffer start [band] [channel] [bw]
sniffer set   [band] [channel] [bw]
sniffer stop
sniffer status

# Bash 版本
sudo ./monitor.sh start [band] [channel] [bw]
sudo ./monitor.sh set   [band] [channel] [bw]
sudo ./monitor.sh stop
```

### 參數說明

| 參數 | 說明 | 預設值 |
| :--- | :--- | :--- |
| `action` | `start`（進入監聽）、`set`（切換頻道）、`stop`（退出監聽）、`status`（查詢狀態，僅 C 版） | 必填 |
| `band` | `0`: 2.4 GHz、`1`: 5 GHz、`2`: 6 GHz | `0`（2.4 GHz） |
| `channel` | Primary Channel（非 Center Channel） | 2G: `1`、5G: `36`、6G: `1` |
| `bw` | `0`: 20MHz、`1`: 40MHz、`2`: 80MHz、`3`: 160MHz、`4`: 320MHz | `0`（20MHz） |

### 使用範例

```bash
# 啟動監聽模式（預設 2.4 GHz, Ch 1, 20MHz）
sniffer start

# 啟動監聽模式：5 GHz, Primary Ch 36, 80MHz
sniffer start 1 36 2

# 監聽中直接切換頻道：6 GHz, Primary Ch 37, 160MHz
sniffer set 2 37 3

# 查看目前網卡模式、頻道與 NetworkManager 狀態
sniffer status

# 退出監聽模式並交回 NetworkManager 管理
sniffer stop
```

## 注意事項

* **頻寬上限**：參數雖保留 `4`（320MHz）供未來擴充，但 Netgear A9000（MT7925U）硬體上限為 **160MHz**，在 6 GHz 指定 320MHz 時 `iw` 會回傳不支援。
* **封包擷取**：進入 Monitor Mode 後，可直接搭配 `Wireshark`、`tshark` 或 `tcpdump` 選擇對應介面進行抓包。