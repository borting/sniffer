#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static void usage(const char *prog) {
	fprintf(stderr,
			"Usage:\n"
			"  %s start [band] [channel] [bw]\n"
			"  %s set   [band] [channel] [bw]\n"
			"  %s stop\n"
			"  %s status\n\n"
			"Arguments:\n"
			"  band    : 0 = 2.4GHz (default), 1 = 5GHz, 2 = 6GHz\n"
			"  channel : Primary channel (default: 2G=1, 5G=36, 6G=1)\n"
			"  bw      : 0 = 20MHz (default), 1 = 40MHz, 2 = 80MHz, 3 = 160MHz, 4 = 320MHz\n\n"
			"Examples:\n"
			"  %s start\n"
			"  %s start 1 36 2\n"
			"  %s set 2 37 3\n"
			"  %s stop\n"
			"  %s status\n",
			prog, prog, prog, prog, prog, prog, prog, prog, prog);
	exit(EXIT_FAILURE);
}

/* 僅從可信任的固定系統路徑尋找執行檔，不讀取 PATH 環境變數 */
static int resolve_trusted_cmd(const char *cmd, char *out_path, size_t out_size) {
	static const char *const trusted_dirs[] = {
		"/usr/sbin",
		"/sbin",
		"/usr/bin",
		"/bin",
		NULL
	};

	for (int i = 0; trusted_dirs[i] != NULL; i++) {
		int n = snprintf(out_path, out_size, "%s/%s", trusted_dirs[i], cmd);
		if (n > 0 && (size_t)n < out_size && access(out_path, X_OK) == 0) {
			return 1;
		}
	}
	out_path[0] = '\0';
	return 0;
}

static int run_cmd(const char *path, char *const argv[], int ignore_error) {
	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
		return -1;
	}
	if (pid == 0) {
		execv(path, argv);
		if (!ignore_error) {
			fprintf(stderr, "Error: failed to execute '%s': %s\n", path, strerror(errno));
		}
		_exit(127);
	}

	int status = 0;
	if (waitpid(pid, &status, 0) < 0) {
		perror("waitpid");
		return -1;
	}

	if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
		return 0;
	}
	return ignore_error ? 0 : -1;
}

static int detect_iface(char *out_iface, size_t out_size) {
	DIR *dir = opendir("/sys/class/net");
	if (!dir) {
		perror("opendir /sys/class/net");
		return -1;
	}

	struct dirent *ent;
	while ((ent = readdir(dir)) != NULL) {
		if (ent->d_name[0] == '.') {
			continue;
		}

		char driver_link[PATH_MAX];
		char resolved[PATH_MAX];
		snprintf(driver_link, sizeof(driver_link), "/sys/class/net/%s/device/driver", ent->d_name);

		if (realpath(driver_link, resolved) != NULL) {
			char *drv = basename(resolved);
			if (strcmp(drv, "mt7925u") == 0) {
				int n = snprintf(out_iface, out_size, "%s", ent->d_name);
				closedir(dir);
				return (n > 0 && (size_t)n < out_size) ? 0 : -1;
			}
		}
	}

	closedir(dir);
	return -1;
}

/* 使用 pipe + execv 取代 popen，避免透過 shell 執行 */
static int is_monitor_mode(const char *iw_path, const char *iface) {
	int pipefd[2];
	if (pipe(pipefd) != 0) {
		perror("pipe");
		return 0;
	}

	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
		close(pipefd[0]);
		close(pipefd[1]);
		return 0;
	}

	if (pid == 0) {
		close(pipefd[0]);
		dup2(pipefd[1], STDOUT_FILENO);
		close(pipefd[1]);

		int devnull = open("/dev/null", O_WRONLY);
		if (devnull >= 0) {
			dup2(devnull, STDERR_FILENO);
			close(devnull);
		}

		char *const args[] = {(char *)iw_path, "dev", (char *)iface, "info", NULL};
		execv(iw_path, args);
		_exit(127);
	}

	close(pipefd[1]);
	FILE *fp = fdopen(pipefd[0], "r");
	if (!fp) {
		close(pipefd[0]);
		waitpid(pid, NULL, 0);
		return 0;
	}

	char line[256];
	int found = 0;
	while (fgets(line, sizeof(line), fp) != NULL) {
		if (strstr(line, "type monitor") != NULL) {
			found = 1;
			break;
		}
	}

	fclose(fp);
	waitpid(pid, NULL, 0);
	return found;
}

static int calc_freq_and_cf1(int band, int ch, int bw, int *freq, int *cf1) {
	*cf1 = 0;
	int center_ch = 0;

	if (band == 0) {
		/* 2.4 GHz */
		if (ch >= 1 && ch <= 13) {
			*freq = 2407 + ch * 5;
		} else if (ch == 14) {
			*freq = 2484;
		} else {
			fprintf(stderr, "Error: Invalid 2.4GHz channel %d.\n", ch);
			return -1;
		}

		if (bw == 20) {
			*cf1 = 0;
		} else if (bw == 40) {
			*cf1 = (ch <= 7) ? (*freq + 10) : (*freq - 10);
		} else {
			fprintf(stderr, "Error: 2.4GHz does not support %dMHz.\n", bw);
			return -1;
		}
	} else if (band == 1) {
		/* 5 GHz */
		*freq = 5000 + ch * 5;
		if (bw == 20) {
			*cf1 = 0;
		} else if (bw == 40) {
			switch (ch) {
			case 36: case 40:   center_ch = 38;  break;
			case 44: case 48:   center_ch = 46;  break;
			case 52: case 56:   center_ch = 54;  break;
			case 60: case 64:   center_ch = 62;  break;
			case 100: case 104: center_ch = 102; break;
			case 108: case 112: center_ch = 110; break;
			case 116: case 120: center_ch = 118; break;
			case 124: case 128: center_ch = 126; break;
			case 132: case 136: center_ch = 134; break;
			case 140: case 144: center_ch = 142; break;
			case 149: case 153: center_ch = 151; break;
			case 157: case 161: center_ch = 159; break;
			case 165: case 169: center_ch = 167; break;
			case 173: case 177: center_ch = 175; break;
			default:
					    fprintf(stderr, "Error: Channel %d does not support 40MHz in 5GHz.\n", ch);
					    return -1;
			}
			*cf1 = 5000 + center_ch * 5;
		} else if (bw == 80) {
			switch (ch) {
			case 36: case 40: case 44: case 48:     center_ch = 42;  break;
			case 52: case 56: case 60: case 64:     center_ch = 58;  break;
			case 100: case 104: case 108: case 112: center_ch = 106; break;
			case 116: case 120: case 124: case 128: center_ch = 122; break;
			case 132: case 136: case 140: case 144: center_ch = 138; break;
			case 149: case 153: case 157: case 161: center_ch = 155; break;
			case 165: case 169: case 173: case 177: center_ch = 171; break;
			default:
								fprintf(stderr, "Error: Channel %d does not support 80MHz in 5GHz.\n", ch);
								return -1;
			}
			*cf1 = 5000 + center_ch * 5;
		} else if (bw == 160) {
			switch (ch) {
			case 36: case 40: case 44: case 48:
			case 52: case 56: case 60: case 64:     center_ch = 50;  break;
			case 100: case 104: case 108: case 112:
			case 116: case 120: case 124: case 128: center_ch = 114; break;
			case 149: case 153: case 157: case 161:
			case 165: case 169: case 173: case 177: center_ch = 163; break;
			default:
								fprintf(stderr, "Error: Channel %d does not support 160MHz in 5GHz.\n", ch);
								return -1;
			}
			*cf1 = 5000 + center_ch * 5;
		} else {
			fprintf(stderr, "Error: 5GHz does not support %dMHz.\n", bw);
			return -1;
		}
	} else if (band == 2) {
		/* 6 GHz */
		if (ch == 2) {
			*freq = 5935;
		} else if (ch >= 1 && ch <= 233) {
			*freq = 5950 + ch * 5;
		} else {
			fprintf(stderr, "Error: Invalid 6GHz channel %d.\n", ch);
			return -1;
		}

		switch (bw) {
		case 20:  *cf1 = 0; break;
		case 40:  center_ch = ((ch - 1) / 8)  * 8  + 3;  *cf1 = 5950 + center_ch * 5; break;
		case 80:  center_ch = ((ch - 1) / 16) * 16 + 7;  *cf1 = 5950 + center_ch * 5; break;
		case 160: center_ch = ((ch - 1) / 32) * 32 + 15; *cf1 = 5950 + center_ch * 5; break;
		case 320:
			  center_ch = (ch <= 189) ? (((ch - 1) / 64) * 64 + 31) : 191;
			  *cf1 = 5950 + center_ch * 5;
			  break;
		default:
			  return -1;
		}
	} else {
		fprintf(stderr, "Error: Invalid band %d.\n", band);
		return -1;
	}

	return 0;
}

int main(int argc, char *argv[]) {
	if (argc < 2) {
		usage(argv[0]);
	}

	const char *action = argv[1];

	char iw_path[PATH_MAX], ip_path[PATH_MAX], nmcli_path[PATH_MAX], rfkill_path[PATH_MAX];
	if (!resolve_trusted_cmd("iw", iw_path, sizeof(iw_path))) {
		fprintf(stderr, "Error: 找不到 'iw' 指令，請先安裝 (sudo apt install iw)。\n");
		return EXIT_FAILURE;
	}

	int has_nmcli  = resolve_trusted_cmd("nmcli", nmcli_path, sizeof(nmcli_path));
	int has_rfkill = resolve_trusted_cmd("rfkill", rfkill_path, sizeof(rfkill_path));

	char iface[64] = {0};
	if (detect_iface(iface, sizeof(iface)) != 0) {
		fprintf(stderr, "Error: 找不到 Netgear A9000 (mt7925u) 網卡介面，請確認裝置已插入。\n");
		return EXIT_FAILURE;
	}
	printf("[*] Detected Netgear A9000 interface: %s\n", iface);

	/* status 流程（不需 root 權限） */
	if (strcmp(action, "status") == 0) {
		printf("\n[*] Wireless interface info (iw):\n");
		char *cmd_info[] = {iw_path, "dev", iface, "info", NULL};
		run_cmd(iw_path, cmd_info, 0);

		printf("\n[*] NetworkManager status:\n");
		if (has_nmcli) {
			char *cmd_nm_status[] = {nmcli_path, "-f", "GENERAL.DEVICE,GENERAL.STATE", "device", "show", iface, NULL};
			run_cmd(nmcli_path, cmd_nm_status, 1);
		} else {
			printf("  (未安裝 nmcli，無法查詢 NetworkManager 狀態)\n");
		}
		return EXIT_SUCCESS;
	}

	/* 以下操作皆需要 root 權限與 ip 指令 */
	if (geteuid() != 0) {
		fprintf(stderr, "Error: Please run as root (sudo) or set u+s on binary.\n");
		return EXIT_FAILURE;
	}
	if (setuid(0) != 0) {
		perror("setuid");
		return EXIT_FAILURE;
	}

	if (!resolve_trusted_cmd("ip", ip_path, sizeof(ip_path))) {
		fprintf(stderr, "Error: 找不到 'ip' 指令，請先安裝 (sudo apt install iproute2)。\n");
		return EXIT_FAILURE;
	}

	/* stop 流程 */
	if (strcmp(action, "stop") == 0) {
		printf("[*] Stopping monitor mode on %s...\n", iface);
		char *cmd_down[]    = {ip_path, "link", "set", iface, "down", NULL};
		char *cmd_managed[] = {iw_path, "dev", iface, "set", "type", "managed", NULL};
		char *cmd_up[]      = {ip_path, "link", "set", iface, "up", NULL};
		char *cmd_nm_yes[]  = {nmcli_path, "device", "set", iface, "managed", "yes", NULL};
		char *cmd_info[]    = {iw_path, "dev", iface, "info", NULL};

		if (run_cmd(ip_path, cmd_down, 0) != 0 ||
				run_cmd(iw_path, cmd_managed, 0) != 0 ||
				run_cmd(ip_path, cmd_up, 0) != 0) {
			return EXIT_FAILURE;
		}

		if (has_nmcli) {
			printf("[*] Restoring %s to NetworkManager (managed)...\n", iface);
			run_cmd(nmcli_path, cmd_nm_yes, 1);
		} else {
			printf("[!] Warning: 未安裝 nmcli，略過 NetworkManager 還原步驟。\n");
		}

		run_cmd(iw_path, cmd_info, 0);
		return EXIT_SUCCESS;
	}

	int is_start = (strcmp(action, "start") == 0);
	int is_set   = (strcmp(action, "set") == 0);
	if (!is_start && !is_set) {
		fprintf(stderr, "Error: Unknown action '%s'. Use start, set, stop, or status.\n", action);
		usage(argv[0]);
	}

	/* 解析參數與預設值 */
	int band = (argc >= 3) ? atoi(argv[2]) : 0;
	int default_ch = 1;
	if (band == 0)      default_ch = 1;
	else if (band == 1) default_ch = 36;
	else if (band == 2) default_ch = 1;
	else {
		fprintf(stderr, "Error: Invalid band '%d' (use 0:2G, 1:5G, 2:6G).\n", band);
		return EXIT_FAILURE;
	}

	int ch      = (argc >= 4) ? atoi(argv[3]) : default_ch;
	int bw_code = (argc >= 5) ? atoi(argv[4]) : 0;
	int bw_table[] = {20, 40, 80, 160, 320};
	if (bw_code < 0 || bw_code > 4) {
		fprintf(stderr, "Error: Invalid bandwidth code '%d' (use 0..4).\n", bw_code);
		return EXIT_FAILURE;
	}
	int bw = bw_table[bw_code];

	int freq = 0, cf1 = 0;
	if (calc_freq_and_cf1(band, ch, bw, &freq, &cf1) != 0) {
		return EXIT_FAILURE;
	}

	if (is_start) {
		printf("[*] Setting regulatory domain to US...\n");
		char *cmd_reg[]    = {iw_path, "reg", "set", "US", NULL};
		char *cmd_rfkill[] = {rfkill_path, "unblock", "wifi", NULL};
		char *cmd_nm_no[]  = {nmcli_path, "device", "set", iface, "managed", "no", NULL};
		char *cmd_down[]   = {ip_path, "link", "set", iface, "down", NULL};
		char *cmd_mon[]    = {iw_path, "dev", iface, "set", "type", "monitor", NULL};
		char *cmd_up[]     = {ip_path, "link", "set", iface, "up", NULL};

		if (run_cmd(iw_path, cmd_reg, 0) != 0) return EXIT_FAILURE;

		if (has_rfkill) {
			run_cmd(rfkill_path, cmd_rfkill, 1);
		}

		if (has_nmcli) {
			printf("[*] Setting %s as unmanaged in NetworkManager...\n", iface);
			run_cmd(nmcli_path, cmd_nm_no, 1);
		} else {
			printf("[!] Warning: 未安裝 nmcli，略過解除 NetworkManager 管理步驟。\n");
		}

		printf("[*] Switching %s to monitor mode...\n", iface);
		if (run_cmd(ip_path, cmd_down, 0) != 0 ||
				run_cmd(iw_path, cmd_mon, 0) != 0 ||
				run_cmd(ip_path, cmd_up, 0) != 0) {
			return EXIT_FAILURE;
		}
	} else if (is_set) {
		if (!is_monitor_mode(iw_path, iface)) {
			fprintf(stderr, "Error: %s 目前不是 monitor mode，請先執行 '%s start'。\n", iface, argv[0]);
			return EXIT_FAILURE;
		}
	}

	/* 切換頻道與頻寬 */
	char freq_str[16], bw_str[16], cf1_str[16];
	snprintf(freq_str, sizeof(freq_str), "%d", freq);
	snprintf(bw_str, sizeof(bw_str), "%d", bw);

	if (cf1 > 0) {
		snprintf(cf1_str, sizeof(cf1_str), "%d", cf1);
		printf("[*] Tuning %s -> Band=%d, Primary Ch=%d (%d MHz), BW=%dMHz, Center=%d MHz...\n",
				iface, band, ch, freq, bw, cf1);
		char *cmd_freq[] = {iw_path, "dev", iface, "set", "freq", freq_str, bw_str, cf1_str, NULL};
		if (run_cmd(iw_path, cmd_freq, 0) != 0) return EXIT_FAILURE;
	} else {
		printf("[*] Tuning %s -> Band=%d, Primary Ch=%d (%d MHz), BW=%dMHz...\n",
				iface, band, ch, freq, bw);
		char *cmd_freq[] = {iw_path, "dev", iface, "set", "freq", freq_str, bw_str, NULL};
		if (run_cmd(iw_path, cmd_freq, 0) != 0) return EXIT_FAILURE;
	}

	printf("[+] Done. Current interface state:\n");
	char *cmd_info[] = {iw_path, "dev", iface, "info", NULL};
	run_cmd(iw_path, cmd_info, 0);

	return EXIT_SUCCESS;
}
