/* Stream live /dev/kmsg to /dev/ttyGS0 while probing /dev/sdc80 UFS I/O. */
#define AT_FDCWD -100
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_NOCTTY 0x100
#define O_NONBLOCK 0x800
#define MS_RDONLY 1
#define MS_NOSUID 2
#define MS_NOEXEC 8
#define MS_RELATIME 0x200000

struct timespec { long tv_sec; long tv_nsec; };

static long ksys(long n, long a, long b, long c, long d, long e)
{
	register long x0 asm("x0") = a;
	register long x1 asm("x1") = b;
	register long x2 asm("x2") = c;
	register long x3 asm("x3") = d;
	register long x4 asm("x4") = e;
	register long x8 asm("x8") = n;
	asm volatile("svc 0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x8) : "memory");
	return x0;
}
static long mount_(const char *src, const char *tgt, const char *type,
		   unsigned long flags, const void *data)
{ return ksys(40, (long)src, (long)tgt, (long)type, flags, (long)data); }
static long open_(const char *path, long flags)
{ return ksys(56, AT_FDCWD, (long)path, flags, 0, 0); }
static long close_(long fd) { return ksys(57, fd, 0, 0, 0, 0); }
static long read_(long fd, void *buf, long n) { return ksys(63, fd, (long)buf, n, 0, 0); }
static long write_(long fd, const void *buf, long n) { return ksys(64, fd, (long)buf, n, 0, 0); }
static long pread64_(long fd, void *buf, long n, long off) { return ksys(67, fd, (long)buf, n, off, 0); }
static long mkdir_(const char *path, long mode) { return ksys(34, AT_FDCWD, (long)path, mode, 0, 0); }
static long nanosleep_(const struct timespec *ts) { return ksys(101, (long)ts, 0, 0, 0, 0); }
static long fork_(void) { return ksys(220, 17 /* SIGCHLD */, 0, 0, 0, 0); }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void msg(const char *s)
{
	long fd = open_("/dev/kmsg", O_WRONLY);
	if (fd >= 0) { write_(fd, s, slen(s)); close_(fd); }
}

static long lseek_(long fd, long off, long whence) { return ksys(62, fd, off, whence, 0, 0); }
static void hex8(char *dst, unsigned long v)
{
	static const char hx[] = "0123456789abcdef";
	int i;
	for (i = 7; i >= 0; i--) { dst[i] = hx[v & 0xf]; v >>= 4; }
}
static void msg_hex(const char *prefix, long v)
{
	char buf[96];
	int i = 0;
	while (prefix[i] && i < 80) { buf[i] = prefix[i]; i++; }
	buf[i++] = '0'; buf[i++] = 'x';
	hex8(buf + i, (unsigned long)v); i += 8;
	buf[i++] = '\n'; buf[i] = 0;
	msg(buf);
}

static void stream_kmsg_usb(void)
{
	static char buf[4096];
	struct timespec short_ts = { 0, 50000000 }; /* 50ms */
	long kfd = open_("/dev/kmsg", O_RDONLY | O_NONBLOCK);
	long sfd = -1;

	/* Skip the 800KB early-boot backlog so we stream live events from t=2s onwards */
	lseek_(kfd, 0, 2 /* SEEK_END */);
	while (sfd < 0) {
		sfd = open_("/dev/ttyGS0", O_WRONLY | O_NOCTTY | O_NONBLOCK);
		if (sfd < 0)
			nanosleep_(&short_ts);
	}
	/* Wait until host opens /dev/ttyACM0 and write succeeds */
	while (write_(sfd, "=== COROT LIVE KMSG (SEEK_END) ===\n", 35) < 0)
		nanosleep_(&short_ts);
	for (;;) {
		long n = read_(kfd, buf, sizeof(buf));
		if (n > 0) {
			long off = 0;
			while (off < n) {
				long w = write_(sfd, buf + off, n - off);
				if (w > 0)
					off += w;
				else
					nanosleep_(&short_ts);
			}
		} else {
			nanosleep_(&short_ts);
		}
	}
}

void _start(void)
{
	static char sb[1024];
	struct timespec ts = { 1, 0 };
	long fd, n, ret;
	int i;

	mkdir_("/dev", 0755); mkdir_("/proc", 0755); mkdir_("/sys", 0755);
	mkdir_("/newroot", 0755);
	mount_("devtmpfs", "/dev", "devtmpfs", MS_NOSUID | MS_NOEXEC, "mode=0755");
	mount_("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_RELATIME, 0);
	mount_("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NOEXEC | MS_RELATIME, 0);

	fd = open_("/dev/watchdog0", O_RDWR);
	if (fd >= 0) {
		write_(fd, "V", 1);
		close_(fd);
		msg("corot-diag: watchdog0 disarmed\n");
	}

	if (fork_() == 0)
		stream_kmsg_usb();

	/* Give host 5s to open /dev/ttyACM0 before we trigger UFS I/O */
	for (i = 0; i < 5; i++)
		nanosleep_(&ts);
	msg("corot-diag: waiting for /dev/sdc80\n");
	for (i = 0; i < 15; i++) {
		fd = open_("/dev/sdc80", O_RDONLY);
		if (fd >= 0)
			break;
		nanosleep_(&ts);
	}
	if (fd < 0) {
		msg_hex("corot-diag: /dev/sdc80 open failed ret=", fd);
		for (;;) nanosleep_(&ts);
	}
	msg("corot-diag: /dev/sdc80 opened, calling pread64(1024, 1024)\n");
	n = pread64_(fd, sb, sizeof(sb), 1024);
	close_(fd);
	msg_hex("corot-diag: pread64 ret=", n);

	msg("corot-diag: calling mount(/dev/sdc80, /newroot, ext4, MS_RDONLY)\n");
	ret = mount_("/dev/sdc80", "/newroot", "ext4", MS_RDONLY, 0);
	msg_hex("corot-diag: mount ret=", ret);

	for (;;)
		nanosleep_(&ts);
}
