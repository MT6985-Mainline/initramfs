/* corot initramfs: mount Debian ext4 on cust and pivot_root into it. */
#define AT_FDCWD -100
#define O_RDONLY 0
#define MS_RDONLY 1
#define MS_NOSUID 2
#define MS_NOEXEC 8
#define MS_RELATIME 0x200000
#define MS_MOVE 0x2000
#define MNT_DETACH 2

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
static long umount2_(const char *path, long flags)
{ return ksys(39, (long)path, flags, 0, 0, 0); }
static long open_(const char *path, long flags)
{ return ksys(56, AT_FDCWD, (long)path, flags, 0, 0); }
static long close_(long fd)
{ return ksys(57, fd, 0, 0, 0, 0); }
static long write_(long fd, const char *s, long n)
{ return ksys(64, fd, (long)s, n, 0, 0); }
static long mkdir_(const char *path, long mode)
{ return ksys(34, AT_FDCWD, (long)path, mode, 0, 0); }
static long chdir_(const char *path)
{ return ksys(49, (long)path, 0, 0, 0, 0); }
static long chroot_(const char *path)
{ return ksys(51, (long)path, 0, 0, 0, 0); }
static long execve_(const char *path, char *const argv[], char *const envp[])
{ return ksys(221, (long)path, (long)argv, (long)envp, 0, 0); }
static long nanosleep_(const struct timespec *ts)
{ return ksys(101, (long)ts, 0, 0, 0, 0); }
static long reboot_bl_(void)
{
	static const char arg[] = "bootloader";
	return ksys(142, (long)0xfee1deadUL, (long)0x28121969UL,
		    (long)0xa1b2c3d4UL, (long)arg, 0);
}
static long fork_(void)
{
	return ksys(220, 17 /* SIGCHLD */, 0, 0, 0, 0);
}
static int slen(const char *s) { int n=0; while (s[n]) n++; return n; }
static void msg(const char *s)
{
	long fd = open_("/dev/kmsg", 1);
	if (fd >= 0) { write_(fd, s, slen(s)); close_(fd); }
}

static long dup3_(long oldfd, long newfd, long flags)
{ return ksys(24, oldfd, newfd, flags, 0, 0); }
static long setsid_(void)
{ return ksys(157, 0, 0, 0, 0, 0); }
static long wait4_(long pid)
{ return ksys(260, pid, 0, 0, 0, 0); }

void _start(void)
{
	struct timespec ts = { 1, 0 };
	char *sh_argv[] = { (char *)"/bin/bash", (char *)"-i", 0 };
	char *sh_fallback[] = { (char *)"/bin/sh", (char *)"-i", 0 };
	char *envp[] = {
		(char *)"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
		(char *)"HOME=/root",
		(char *)"TERM=xterm-256color",
		(char *)"PS1=corot-debian# ",
		0
	};
	int i;
	long fd, ret, pid;

	mkdir_("/dev", 0755); mkdir_("/proc", 0755); mkdir_("/sys", 0755);
	mkdir_("/newroot", 0755); mkdir_("/newroot/oldroot", 0755);
	mount_("devtmpfs", "/dev", "devtmpfs", MS_NOSUID | MS_NOEXEC, "mode=0755");
	mount_("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_RELATIME, 0);
	mount_("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NOEXEC | MS_RELATIME, 0);
	/* Disarm preloader/mtk-wdt (nowayout=0) so interactive Debian does not reset at 31s */
	fd = open_("/dev/watchdog0", 2 /* O_RDWR */);
	if (fd >= 0) {
		write_(fd, "V", 1);
		close_(fd);
		msg("corot-init: watchdog0 disarmed\n");
	}
	msg("corot-init: waiting for UFS userdata /dev/sdc85 (fallback cust /dev/sdc80)\n");
	for (i = 0; i < 30; i++) {
		fd = open_("/dev/sdc85", O_RDONLY);
		if (fd >= 0) { close_(fd); break; }
		fd = open_("/dev/sdc80", O_RDONLY);
		if (fd >= 0) { close_(fd); break; }
		nanosleep_(&ts);
	}
	if (i == 30) {
		msg("corot-init: /dev/sdc85 and /dev/sdc80 missing\n");
		for (;;) nanosleep_(&ts);
	}
	msg("corot-init: mounting Debian userdata /dev/sdc85 ext4 rw\n");
	ret = mount_("/dev/sdc85", "/newroot", "ext4", 0, 0);
	if (ret < 0) {
		msg("corot-init: sdc85 mount failed, falling back to cust /dev/sdc80\n");
		ret = mount_("/dev/sdc80", "/newroot", "ext4", 0, 0);
	}
	if (ret < 0) {
		msg("corot-init: rootfs mount failed\n");
		for (;;) nanosleep_(&ts);
	}
	msg("corot-init: rootfs mounted ok\n");
	mount_("/dev", "/newroot/dev", 0, MS_MOVE, 0);
	mount_("/proc", "/newroot/proc", 0, MS_MOVE, 0);
	mount_("/sys", "/newroot/sys", 0, MS_MOVE, 0);
	if (chdir_("/newroot") < 0 ||
	    mount_(".", "/", 0, MS_MOVE, 0) < 0 ||
	    chroot_(".") < 0 ||
	    chdir_("/") < 0) {
		msg("corot-init: switch_root failed\n");
		for (;;) nanosleep_(&ts);
	}
	mkdir_("/dev/pts", 0755);
	mount_("devpts", "/dev/pts", "devpts", 0, "gid=5,mode=620");
	mount_("tmpfs", "/run", "tmpfs", MS_NOSUID, "mode=0755");
	mount_("tmpfs", "/tmp", "tmpfs", MS_NOSUID, "mode=1777");
	/* Silence console loglevel to 4 and cycle fb0 blank/unblank for clean ODDMR crop */
	fd = open_("/proc/sys/kernel/printk", 1 /* O_WRONLY */);
	if (fd >= 0) {
		write_(fd, "4 4 1 7\n", 8);
		close_(fd);
	}
	fd = open_("/sys/class/graphics/fb0/blank", 1 /* O_WRONLY */);
	if (fd >= 0) {
		struct timespec ms300 = { 0, 300000000 };
		write_(fd, "1\n", 2);
		nanosleep_(&ms300);
		write_(fd, "0\n", 2);
		close_(fd);
	}
	/* Run optional Debian boot hook (usb0 networking, hostname, etc.) */
	pid = fork_();
	if (pid == 0) {
		char *boot_argv[] = { (char *)"/bin/sh", (char *)"/usr/local/sbin/corot-boot.sh", 0 };
		execve_("/bin/sh", boot_argv, envp);
		ksys(93, 0, 0, 0, 0, 0); /* exit */
	}
	if (pid > 0)
		wait4_(pid);
	/* Hand off PID 1 to systemd when /etc/corot-use-systemd is present */
	fd = open_("/etc/corot-use-systemd", O_RDONLY);
	if (fd >= 0) {
		char *init_argv[] = { (char *)"/sbin/init", 0 };
		close_(fd);
		msg("corot-init: handing off PID 1 to /sbin/init (systemd)\n");
		execve_("/sbin/init", init_argv, envp);
		msg("corot-init: /sbin/init exec failed, falling back to shell\n");
	}
	/* Show Debian 12 interactive console on /dev/tty1 (phone screen) */
	if (fork_() == 0) {
		for (;;) {
			pid = fork_();
			if (pid == 0) {
				setsid_();
				fd = open_("/dev/tty1", 2 /* O_RDWR */);
				if (fd >= 0) {
					dup3_(fd, 0, 0);
					dup3_(fd, 1, 0);
					dup3_(fd, 2, 0);
					if (fd > 2)
						close_(fd);
					write_(1, "\n=== Redmi K60 Ultra (corot / MT6985) Debian 12 ===\n", 52);
				}
				execve_("/bin/bash", sh_argv, envp);
				execve_("/bin/sh", sh_fallback, envp);
				for (;;) nanosleep_(&ts);
			}
			if (pid > 0)
				wait4_(pid);
			nanosleep_(&ts);
		}
	}
	msg("corot-init: Debian 12 ready on tty1 and /dev/ttyGS0\n");
	for (;;) {
		pid = fork_();
		if (pid == 0) {
			setsid_();
			fd = open_("/dev/ttyGS0", 2 /* O_RDWR */);
			if (fd >= 0) {
				dup3_(fd, 0, 0);
				dup3_(fd, 1, 0);
				dup3_(fd, 2, 0);
				if (fd > 2)
					close_(fd);
			}
			execve_("/bin/bash", sh_argv, envp);
			execve_("/bin/sh", sh_fallback, envp);
			for (;;) nanosleep_(&ts);
		}
		if (pid > 0)
			wait4_(pid);
		nanosleep_(&ts);
	}
}
