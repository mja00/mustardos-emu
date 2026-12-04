/*
 * emu-inputd: turns the emulator's keyboard (and any passed-through host
 * gamepad) into the RG35XX H input devices muOS expects.
 *
 * The device kernel exposes its buttons as a gpio-keys-polled node labelled
 * "muOS-Input-Source" (see the board DTS) and the AXP2202 power key as a
 * separate node; muinput and muhotkey then read those by name and index.
 * This daemon recreates both with uinput and feeds them from grabbed host
 * devices, so the stock muOS input stack runs unmodified.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/pci_regs.h>
#include <linux/uinput.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <sys/stat.h>

#define SOURCE_NAME "muOS-Input-Source"
#define POWER_NAME  "axp2202-pek"
#define MAX_INPUTS  16
#define FF_EFFECTS_MAX 16

/* Codes from the gpio_keys node in the RG35XX H device tree */
enum {
	PAD_A = BTN_SOUTH,      /* 0x130 */
	PAD_B = BTN_EAST,       /* 0x131 */
	PAD_X = BTN_C,          /* 0x132 */
	PAD_Y = BTN_NORTH,      /* 0x133 */
	PAD_L1 = BTN_WEST,      /* 0x134 */
	PAD_R1 = BTN_Z,         /* 0x135 */
	PAD_SELECT = BTN_TL,    /* 0x136 */
	PAD_START = BTN_TR,     /* 0x137 */
	PAD_MENU = BTN_TL2,     /* 0x138 */
	PAD_L3 = BTN_TR2,       /* 0x139 */
	PAD_L2 = BTN_SELECT,    /* 0x13a */
	PAD_R2 = BTN_START,     /* 0x13b */
	PAD_R3 = BTN_MODE,      /* 0x13c */
	PAD_VOLDOWN = KEY_VOLUMEDOWN,
	PAD_VOLUP = KEY_VOLUMEUP,
};

enum { DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT, DIR_COUNT };
enum { STICK_LEFT, STICK_RIGHT, STICK_COUNT };

/* The device reports its sticks on these source axes; muinput remaps them (see h700_map_abs) */
static const unsigned short stick_axes[STICK_COUNT][2] = {
	{ ABS_Y, ABS_Z },
	{ ABS_RY, ABS_RZ },
};
#define STICK_MAX 32767

/* Pseudo codes for D-pad and stick directions, which the device reports as axes */
#define PAD_DIR_BASE   0x10000
#define PAD_LSTICK_BASE 0x10010
#define PAD_RSTICK_BASE 0x10020
#define PAD_POWER      0x20000

/* Halts muOS the same way its own power menu does, so the next boot is clean */
#define POWEROFF_CMD "/opt/muos/script/mux/quit.sh poweroff frontend"

struct map {
	unsigned short from;
	unsigned int to;
};

static const struct map keyboard_map[] = {
	{ KEY_UP, PAD_DIR_BASE + DIR_UP },
	{ KEY_DOWN, PAD_DIR_BASE + DIR_DOWN },
	{ KEY_LEFT, PAD_DIR_BASE + DIR_LEFT },
	{ KEY_RIGHT, PAD_DIR_BASE + DIR_RIGHT },
	{ KEY_X, PAD_A },
	{ KEY_Z, PAD_B },
	{ KEY_S, PAD_X },
	{ KEY_A, PAD_Y },
	{ KEY_Q, PAD_L1 },
	{ KEY_W, PAD_R1 },
	{ KEY_1, PAD_L2 },
	{ KEY_2, PAD_R2 },
	{ KEY_LEFTBRACE, PAD_L3 },
	{ KEY_RIGHTBRACE, PAD_R3 },
	{ KEY_ENTER, PAD_START },
	{ KEY_RIGHTSHIFT, PAD_SELECT },
	{ KEY_BACKSPACE, PAD_SELECT },
	{ KEY_ESC, PAD_MENU },
	{ KEY_MINUS, PAD_VOLDOWN },
	{ KEY_EQUAL, PAD_VOLUP },
	{ KEY_END, PAD_POWER },
	{ KEY_I, PAD_LSTICK_BASE + DIR_UP },
	{ KEY_K, PAD_LSTICK_BASE + DIR_DOWN },
	{ KEY_J, PAD_LSTICK_BASE + DIR_LEFT },
	{ KEY_L, PAD_LSTICK_BASE + DIR_RIGHT },
	{ KEY_T, PAD_RSTICK_BASE + DIR_UP },
	{ KEY_G, PAD_RSTICK_BASE + DIR_DOWN },
	{ KEY_F, PAD_RSTICK_BASE + DIR_LEFT },
	{ KEY_H, PAD_RSTICK_BASE + DIR_RIGHT },
};

/* Host pads map by face-button position, since the device uses the Nintendo layout */
static const struct map gamepad_map[] = {
	{ BTN_EAST, PAD_A },
	{ BTN_SOUTH, PAD_B },
	{ BTN_NORTH, PAD_X },
	{ BTN_WEST, PAD_Y },
	{ BTN_TL, PAD_L1 },
	{ BTN_TR, PAD_R1 },
	{ BTN_TL2, PAD_L2 },
	{ BTN_TR2, PAD_R2 },
	{ BTN_THUMBL, PAD_L3 },
	{ BTN_THUMBR, PAD_R3 },
	{ BTN_START, PAD_START },
	{ BTN_SELECT, PAD_SELECT },
	{ BTN_MODE, PAD_MENU },
	{ BTN_DPAD_UP, PAD_DIR_BASE + DIR_UP },
	{ BTN_DPAD_DOWN, PAD_DIR_BASE + DIR_DOWN },
	{ BTN_DPAD_LEFT, PAD_DIR_BASE + DIR_LEFT },
	{ BTN_DPAD_RIGHT, PAD_DIR_BASE + DIR_RIGHT },
};

static const unsigned short source_keys[] = {
	PAD_A, PAD_B, PAD_X, PAD_Y, PAD_L1, PAD_R1, PAD_SELECT, PAD_START,
	PAD_MENU, PAD_L3, PAD_L2, PAD_R2, PAD_R3, PAD_VOLDOWN, PAD_VOLUP,
};

enum input_kind { INPUT_KEYBOARD, INPUT_GAMEPAD, INPUT_POWERDOWN };
static const char *const input_kind_names[] = { "keyboard", "gamepad", "power-down button" };

struct input {
	int fd;
	enum input_kind kind;
	int trigger_max[2]; /* ABS_Z, ABS_RZ maxima for analogue triggers */
	int trigger_down[2];
	struct input_absinfo stick_info[STICK_COUNT][2]; /* host ABS_X/Y and ABS_RX/RY ranges */
};

static struct input inputs[MAX_INPUTS];
static int ninputs;
static int source_fd = -1;
static int power_fd = -1;
static int dir_held[DIR_COUNT];
static int stick_held[STICK_COUNT][DIR_COUNT];
static int verbose;

static void logmsg(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fputs("emu-inputd: ", stderr);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

static int test_bit(const unsigned long *bits, unsigned int bit)
{
	return (bits[bit / (8 * sizeof(long))] >> (bit % (8 * sizeof(long)))) & 1;
}

static void setup_abs(int fd, unsigned short code, int minimum, int maximum)
{
	struct uinput_abs_setup abs;

	memset(&abs, 0, sizeof(abs));
	abs.code = code;
	abs.absinfo.minimum = minimum;
	abs.absinfo.maximum = maximum;
	ioctl(fd, UI_SET_ABSBIT, code);
	ioctl(fd, UI_ABS_SETUP, &abs);
}

/* is_pad adds the D-pad hat, sticks and rumble, which muinput's H700 backend reads from its source */
static int create_uinput(const char *name, const unsigned short *keys, size_t nkeys, int is_pad)
{
	struct uinput_setup setup;
	int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	size_t i;

	if (fd < 0) {
		logmsg("open /dev/uinput: %s", strerror(errno));
		return -1;
	}

	ioctl(fd, UI_SET_EVBIT, EV_KEY);
	for (i = 0; i < nkeys; i++)
		ioctl(fd, UI_SET_KEYBIT, keys[i]);

	if (is_pad) {
		ioctl(fd, UI_SET_EVBIT, EV_FF);
		ioctl(fd, UI_SET_FFBIT, FF_RUMBLE);
		ioctl(fd, UI_SET_EVBIT, EV_ABS);
		setup_abs(fd, ABS_HAT0X, -1, 1);
		setup_abs(fd, ABS_HAT0Y, -1, 1);
		for (i = 0; i < STICK_COUNT; i++) {
			setup_abs(fd, stick_axes[i][0], -STICK_MAX, STICK_MAX);
			setup_abs(fd, stick_axes[i][1], -STICK_MAX, STICK_MAX);
		}
	}

	memset(&setup, 0, sizeof(setup));
	/* Same identity the gpio-keys driver reports on the device */
	setup.id.bustype = BUS_HOST;
	setup.id.vendor = 0x0001;
	setup.id.product = 0x0001;
	setup.id.version = 0x0100;
	snprintf(setup.name, sizeof(setup.name), "%s", name);
	setup.ff_effects_max = is_pad ? FF_EFFECTS_MAX : 0;

	if (ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
		logmsg("create %s: %s", name, strerror(errno));
		close(fd);
		return -1;
	}
	return fd;
}

static void emit(int fd, unsigned short type, unsigned short code, int value)
{
	struct input_event ev;

	memset(&ev, 0, sizeof(ev));
	ev.type = type;
	ev.code = code;
	ev.value = value;
	if (write(fd, &ev, sizeof(ev)) < 0 && verbose)
		logmsg("write: %s", strerror(errno));
}

static void sync_dev(int fd)
{
	emit(fd, EV_SYN, SYN_REPORT, 0);
}

static void update_hat(void)
{
	int x = dir_held[DIR_RIGHT] - dir_held[DIR_LEFT];
	int y = dir_held[DIR_DOWN] - dir_held[DIR_UP];

	emit(source_fd, EV_ABS, ABS_HAT0X, x);
	emit(source_fd, EV_ABS, ABS_HAT0Y, y);
	sync_dev(source_fd);
}

static void emit_stick_axis(int stick, int axis, int value)
{
	emit(source_fd, EV_ABS, stick_axes[stick][axis], value);
	sync_dev(source_fd);
}

static void update_key_stick(int stick)
{
	const int *held = stick_held[stick];

	emit(source_fd, EV_ABS, stick_axes[stick][0], (held[DIR_RIGHT] - held[DIR_LEFT]) * STICK_MAX);
	emit(source_fd, EV_ABS, stick_axes[stick][1], (held[DIR_DOWN] - held[DIR_UP]) * STICK_MAX);
	sync_dev(source_fd);
}

static void poweroff(void)
{
	logmsg("power-down request, shutting muOS down");
	if (fork() == 0) {
		setsid();
		execl("/bin/sh", "sh", "-c", POWEROFF_CMD, (char *)NULL);
		_exit(127);
	}
}

/* value: 1 press, 0 release; autorepeat (2) is dropped as the device never repeats */
static void press(unsigned int to, int value)
{
	if (value == 2)
		return;

	if (to >= PAD_DIR_BASE && to < PAD_DIR_BASE + DIR_COUNT) {
		dir_held[to - PAD_DIR_BASE] = value;
		update_hat();
	} else if (to >= PAD_LSTICK_BASE && to < PAD_LSTICK_BASE + DIR_COUNT) {
		stick_held[STICK_LEFT][to - PAD_LSTICK_BASE] = value;
		update_key_stick(STICK_LEFT);
	} else if (to >= PAD_RSTICK_BASE && to < PAD_RSTICK_BASE + DIR_COUNT) {
		stick_held[STICK_RIGHT][to - PAD_RSTICK_BASE] = value;
		update_key_stick(STICK_RIGHT);
	} else if (to == PAD_POWER) {
		if (power_fd >= 0) {
			emit(power_fd, EV_KEY, KEY_POWER, value);
			sync_dev(power_fd);
		}
	} else {
		emit(source_fd, EV_KEY, (unsigned short)to, value);
		sync_dev(source_fd);
	}
}

static int lookup(const struct map *table, size_t n, unsigned short code, unsigned int *to)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (table[i].from == code) {
			*to = table[i].to;
			return 1;
		}
	}
	return 0;
}

/* Rescales a host stick axis to the source range, whatever range the host pad reports */
static void handle_stick(struct input *in, int stick, int axis, int value)
{
	const struct input_absinfo *info = &in->stick_info[stick][axis];
	long long range = (long long)info->maximum - info->minimum;

	if (range <= 0)
		return;
	emit_stick_axis(stick, axis, (int)(((long long)value - info->minimum) * 2 * STICK_MAX / range - STICK_MAX));
}

static void handle_abs(struct input *in, const struct input_event *ev)
{
	int i;

	switch (ev->code) {
	case ABS_X:
	case ABS_Y:
		handle_stick(in, STICK_LEFT, ev->code == ABS_Y, ev->value);
		break;
	case ABS_RX:
	case ABS_RY:
		handle_stick(in, STICK_RIGHT, ev->code == ABS_RY, ev->value);
		break;
	case ABS_HAT0X:
		press(PAD_DIR_BASE + DIR_LEFT, ev->value < 0);
		press(PAD_DIR_BASE + DIR_RIGHT, ev->value > 0);
		break;
	case ABS_HAT0Y:
		press(PAD_DIR_BASE + DIR_UP, ev->value < 0);
		press(PAD_DIR_BASE + DIR_DOWN, ev->value > 0);
		break;
	case ABS_Z:
	case ABS_RZ:
		i = ev->code == ABS_Z ? 0 : 1;
		if (in->trigger_max[i] > 0) {
			int down = ev->value > in->trigger_max[i] / 2;
			if (down != in->trigger_down[i]) {
				in->trigger_down[i] = down;
				press(i == 0 ? PAD_L2 : PAD_R2, down);
			}
		}
		break;
	}
}

static void handle_event(struct input *in, const struct input_event *ev)
{
	unsigned int to;
	int found;

	if (in->kind == INPUT_POWERDOWN) {
		if (ev->type == EV_KEY && ev->code == KEY_POWER && ev->value == 1)
			poweroff();
		return;
	}

	if (ev->type == EV_KEY) {
		if (in->kind == INPUT_GAMEPAD)
			found = lookup(gamepad_map, sizeof(gamepad_map) / sizeof(gamepad_map[0]), ev->code, &to);
		else
			found = lookup(keyboard_map, sizeof(keyboard_map) / sizeof(keyboard_map[0]), ev->code, &to);
		if (found)
			press(to, ev->value);
	} else if (ev->type == EV_ABS && in->kind == INPUT_GAMEPAD) {
		handle_abs(in, ev);
	}
}

/*
 * Name is read from sysfs so our own and muinput's devices are never opened: closing an
 * evdev fd on a force-feedback device flushes its effects through the device owner, and
 * for our own source that owner is this blocked thread, which deadlocks muinput's rumble upload.
 */
static int sysfs_name(const char *event, char *name, size_t len)
{
	char path[300];
	FILE *f;

	snprintf(path, sizeof(path), "/sys/class/input/%s/device/name", event);
	f = fopen(path, "re");
	if (!f)
		return -1;
	if (!fgets(name, (int)len, f))
		name[0] = '\0';
	fclose(f);
	name[strcspn(name, "\n")] = '\0';
	return 0;
}

static void try_add(const char *event)
{
	unsigned long evbits[(EV_MAX + 1 + 8 * sizeof(long) - 1) / (8 * sizeof(long))];
	unsigned long keybits[(KEY_MAX + 1 + 8 * sizeof(long) - 1) / (8 * sizeof(long))];
	struct input_absinfo absinfo;
	char name[256] = "";
	char path[300];
	struct input *in;
	int fd, i;

	if (ninputs >= MAX_INPUTS)
		return;

	if (sysfs_name(event, name, sizeof(name)) < 0 ||
	    !strcmp(name, SOURCE_NAME) || !strcmp(name, POWER_NAME) || !strncmp(name, "muOS-", 5))
		return;

	snprintf(path, sizeof(path), "/dev/input/%s", event);
	fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return;

	memset(evbits, 0, sizeof(evbits));
	memset(keybits, 0, sizeof(keybits));
	ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits);
	ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits);

	in = &inputs[ninputs];
	memset(in, 0, sizeof(*in));
	in->fd = fd;

	if (!test_bit(evbits, EV_KEY)) {
		close(fd);
		return;
	}

	if (test_bit(keybits, BTN_GAMEPAD)) {
		in->kind = INPUT_GAMEPAD;
		for (i = 0; i < 2; i++) {
			if (ioctl(fd, EVIOCGABS(i == 0 ? ABS_Z : ABS_RZ), &absinfo) == 0)
				in->trigger_max[i] = absinfo.maximum;
		}
		ioctl(fd, EVIOCGABS(ABS_X), &in->stick_info[STICK_LEFT][0]);
		ioctl(fd, EVIOCGABS(ABS_Y), &in->stick_info[STICK_LEFT][1]);
		ioctl(fd, EVIOCGABS(ABS_RX), &in->stick_info[STICK_RIGHT][0]);
		ioctl(fd, EVIOCGABS(ABS_RY), &in->stick_info[STICK_RIGHT][1]);
	} else if (!strcmp(name, "gpio-keys") && test_bit(keybits, KEY_POWER)) {
		/* QEMU's virt board delivers system_powerdown as KEY_POWER on this node */
		in->kind = INPUT_POWERDOWN;
	} else if (test_bit(keybits, KEY_X) && test_bit(keybits, KEY_ENTER)) {
		in->kind = INPUT_KEYBOARD;
	} else {
		close(fd);
		return;
	}

	/* Keep raw keyboard and pad events away from apps; they only see the device controls */
	if (ioctl(fd, EVIOCGRAB, 1) < 0)
		logmsg("grab %s (%s): %s", path, name, strerror(errno));

	ninputs++;
	logmsg("using %s \"%s\" as %s", path, name, input_kind_names[in->kind]);
}

/* muinput uploads a rumble effect at start-up; uinput blocks it until we acknowledge */
static void handle_ff_requests(void)
{
	struct input_event ev;

	while (read(source_fd, &ev, sizeof(ev)) == sizeof(ev)) {
		/* muinput plays its own fixed effect for any app rumble, so only on/off is meaningful */
		if (ev.type == EV_FF) {
			logmsg("rumble %s", ev.value ? "on" : "off");
			continue;
		}
		if (ev.type != EV_UINPUT)
			continue;
		if (ev.code == UI_FF_UPLOAD) {
			struct uinput_ff_upload up;

			memset(&up, 0, sizeof(up));
			up.request_id = ev.value;
			if (ioctl(source_fd, UI_BEGIN_FF_UPLOAD, &up) == 0) {
				up.retval = 0;
				ioctl(source_fd, UI_END_FF_UPLOAD, &up);
			}
		} else if (ev.code == UI_FF_ERASE) {
			struct uinput_ff_erase er;

			memset(&er, 0, sizeof(er));
			er.request_id = ev.value;
			if (ioctl(source_fd, UI_BEGIN_FF_ERASE, &er) == 0) {
				er.retval = 0;
				ioctl(source_fd, UI_END_FF_ERASE, &er);
			}
		}
	}
}

static void remove_input(int idx)
{
	close(inputs[idx].fd);
	inputs[idx] = inputs[--ninputs];
}

static void scan_inputs(void)
{
	struct dirent *de;
	char path[300];
	DIR *dir = opendir("/dev/input");
	int i, known;

	if (!dir)
		return;
	while ((de = readdir(dir))) {
		struct stat st, st2;

		if (strncmp(de->d_name, "event", 5))
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", de->d_name);
		if (stat(path, &st) < 0)
			continue;

		known = 0;
		for (i = 0; i < ninputs; i++) {
			if (fstat(inputs[i].fd, &st2) == 0 && st2.st_rdev == st.st_rdev)
				known = 1;
		}
		if (!known)
			try_add(de->d_name);
	}
	closedir(dir);
}

/*
 * QEMU's sdhci-pci migrates its SDHCI registers but not its PCI config, so after a snapshot
 * load the SD card's BAR is unmapped and every block read fails. We keep a copy of the config
 * and write it back as soon as the memory-enable bit reads as cleared.
 */
#define SDHCI_CLASS "0x080501"
#define SDHCI_CHECK_MS 50

static int sdhci_fd = -1;
static unsigned char sdhci_config[PCI_STD_HEADER_SIZEOF];

static void find_sdhci(void)
{
	char path[300], class[16];
	struct dirent *de;
	DIR *dir = opendir("/sys/bus/pci/devices");
	FILE *f;

	if (!dir)
		return;
	while (sdhci_fd < 0 && (de = readdir(dir))) {
		snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/class", de->d_name);
		f = fopen(path, "re");
		if (!f)
			continue;
		if (fgets(class, sizeof(class), f) && !strncmp(class, SDHCI_CLASS, strlen(SDHCI_CLASS))) {
			snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/config", de->d_name);
			sdhci_fd = open(path, O_RDWR | O_CLOEXEC);
			if (sdhci_fd >= 0 && pread(sdhci_fd, sdhci_config, sizeof(sdhci_config), 0) != sizeof(sdhci_config)) {
				close(sdhci_fd);
				sdhci_fd = -1;
			}
		}
		fclose(f);
	}
	closedir(dir);
}

static void check_sdhci(void)
{
	unsigned short command;
	const int bars = PCI_BASE_ADDRESS_0, bars_len = PCI_CARDBUS_CIS - PCI_BASE_ADDRESS_0;

	/* We start before muOS mounts /sys, so keep looking until it appears */
	if (sdhci_fd < 0)
		find_sdhci();
	if (sdhci_fd < 0 || pread(sdhci_fd, &command, sizeof(command), PCI_COMMAND) != sizeof(command) ||
	    (command & PCI_COMMAND_MEMORY))
		return;
	/* BARs before the command register, so memory decoding never turns on at address 0 */
	if (pwrite(sdhci_fd, sdhci_config + bars, bars_len, bars) == bars_len &&
	    pwrite(sdhci_fd, sdhci_config + PCI_COMMAND, 2, PCI_COMMAND) == 2)
		logmsg("restored SD controller PCI config after a snapshot load");
}

int main(int argc, char **argv)
{
	struct pollfd pfds[MAX_INPUTS + 2];
	int opt, daemonise = 0, inotify_fd, i;
	static const unsigned short power_keys[] = { KEY_POWER };

	while ((opt = getopt(argc, argv, "dv")) != -1) {
		if (opt == 'd')
			daemonise = 1;
		else if (opt == 'v')
			verbose = 1;
	}

	signal(SIGPIPE, SIG_IGN);
	/* Reaps the power-off helper without a handler */
	signal(SIGCHLD, SIG_IGN);

	power_fd = create_uinput(POWER_NAME, power_keys, 1, 0);
	source_fd = create_uinput(SOURCE_NAME, source_keys, sizeof(source_keys) / sizeof(source_keys[0]), 1);
	if (source_fd < 0)
		return 1;

	if (daemonise && daemon(0, 1) < 0) {
		logmsg("daemon: %s", strerror(errno));
		return 1;
	}

	/* After a snapshot load the SD card is gone until check_sdhci runs, so none of it may page in */
	if (mlockall(MCL_CURRENT | MCL_FUTURE) < 0)
		logmsg("mlockall: %s", strerror(errno));

	inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (inotify_fd >= 0)
		inotify_add_watch(inotify_fd, "/dev/input", IN_CREATE | IN_ATTRIB);
	scan_inputs();

	for (;;) {
		int n = 0;

		for (i = 0; i < ninputs; i++) {
			pfds[n].fd = inputs[i].fd;
			pfds[n++].events = POLLIN;
		}
		pfds[n].fd = inotify_fd;
		pfds[n].events = POLLIN;
		pfds[n + 1].fd = source_fd;
		pfds[n + 1].events = POLLIN;

		if (poll(pfds, n + 2, SDHCI_CHECK_MS) < 0) {
			if (errno == EINTR)
				continue;
			logmsg("poll: %s", strerror(errno));
			return 1;
		}
		check_sdhci();

		if (pfds[n].revents & POLLIN) {
			char buf[4096];
			while (read(inotify_fd, buf, sizeof(buf)) > 0)
				;
			/* udev may still be setting permissions; a rescan is cheap */
			scan_inputs();
		}

		if (pfds[n + 1].revents & POLLIN)
			handle_ff_requests();

		for (i = n - 1; i >= 0; i--) {
			struct input_event evs[64];
			ssize_t r;

			if (!(pfds[i].revents & (POLLIN | POLLERR | POLLHUP)))
				continue;
			r = read(inputs[i].fd, evs, sizeof(evs));
			if (r < 0 && errno != EAGAIN) {
				logmsg("input device lost: %s", strerror(errno));
				remove_input(i);
				continue;
			}
			for (ssize_t k = 0; r > 0 && k < r / (ssize_t)sizeof(evs[0]); k++)
				handle_event(&inputs[i], &evs[k]);
		}
	}
}
