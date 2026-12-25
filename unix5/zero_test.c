#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fs.h>

#define BUF_SIZE	(1u << 20)
#define ALIGN		4096u

static int failures;
static unsigned char *buf;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "[ OK ]" : "[FAIL]", what);
	if (!ok)
		failures++;
}

static uint64_t rnd(void)
{
	static uint64_t s = 0x9E3779B97F4A7C15ULL;

	s ^= s << 13;
	s ^= s >> 7;
	s ^= s << 17;
	return s;
}

static void dirty(void)
{
	memset(buf, 0xAA, BUF_SIZE);
}

static int all_zero(const unsigned char *p, size_t n)
{
	uint64_t acc = 0;
	size_t i = 0;

	for (; i + sizeof(uint64_t) <= n; i += sizeof(uint64_t)) {
		uint64_t v;

		memcpy(&v, p + i, sizeof(v));
		acc |= v;
	}
	for (; i < n; i++)
		acc |= p[i];
	return acc == 0;
}

static ssize_t read_full(int fd, void *p, size_t n)
{
	unsigned char *b = p;
	size_t done = 0;

	while (done < n) {
		ssize_t r = read(fd, b + done, n - done);

		if (r < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (r == 0)
			break;
		done += (size_t)r;
	}
	return (ssize_t)done;
}

static double now_sec(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	const char *dev = (argc > 1) ? argv[1] : "/dev/zeroblk";
	uint64_t size = 0, total, got;
	unsigned int ssz = 0;
	char msg[256];
	int fd = -1, rc = 1;
	double t0, dt;

	buf = NULL;
	if (posix_memalign((void **)&buf, ALIGN, BUF_SIZE) != 0) {
		fprintf(stderr, "нет памяти\n");
		return 1;
	}

	fd = open(dev, O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "open(%s): %s\n", dev, strerror(errno));
		goto out;
	}

	if (ioctl(fd, BLKGETSIZE64, &size) < 0 || ioctl(fd, BLKSSZGET, &ssz) < 0) {
		fprintf(stderr, "ioctl: %s (это точно блочное устройство?)\n",
			strerror(errno));
		goto out;
	}
	printf("%s: %" PRIu64 " байт, логический сектор %u\n\n", dev, size, ssz);
	if (size == 0 || ssz == 0)
		goto out;

	total = (size < (16u << 20)) ? size : (16u << 20);
	got = 0;
	t0 = now_sec();
	while (got < total) {
		size_t want = (size_t)((total - got < BUF_SIZE) ? (total - got) : BUF_SIZE);
		ssize_t r;

		dirty();
		r = read_full(fd, buf, want);
		if (r != (ssize_t)want || !all_zero(buf, want))
			break;
		got += want;
	}
	dt = now_sec() - t0;
	snprintf(msg, sizeof(msg),
		 "последовательное чтение %" PRIu64 " байт — все нули", got);
	check(got == total, msg);
	if (dt > 0)
		printf("       скорость: %.0f МиБ/с\n", (double)got / dt / (1024 * 1024));

	{
		uint64_t sectors = size / ssz;
		int ok = 1;
		int i;

		for (i = 0; i < 200; i++) {
			uint64_t sec = (i == 0) ? sectors - 1 : rnd() % sectors;
			uint64_t off = sec * ssz;
			size_t len = ssz * (1 + (size_t)(rnd() % 8));
			ssize_t r;

			if (len > size - off)
				len = (size_t)(size - off);
			dirty();
			r = pread(fd, buf, len, (off_t)off);
			if (r != (ssize_t)len || !all_zero(buf, len)) {
				ok = 0;
				break;
			}
		}
		check(ok, "200 случайных pread (включая последний сектор) — все нули");
	}

	dirty();
	{
		ssize_t r = pread(fd, buf, 100, 123);

		check(r == 100 && all_zero(buf, 100),
		      "невыровненный pread(100 байт со смещения 123) — нули");
	}

	dirty();
	check(pread(fd, buf, ssz, (off_t)size) == 0,
	      "чтение за границей устройства возвращает 0 (EOF)");

	{
		int dfd = open(dev, O_RDONLY | O_DIRECT);

		if (dfd < 0) {
			printf("[SKIP] O_DIRECT: %s\n", strerror(errno));
		} else {
			ssize_t r;

			dirty();
			r = pread(dfd, buf, BUF_SIZE, 0);
			check(r == (ssize_t)BUF_SIZE && all_zero(buf, BUF_SIZE),
			      "O_DIRECT-чтение 1 МиБ — все нули");
			close(dfd);
		}
	}

	{
		int wfd = open(dev, O_WRONLY | O_DIRECT);

		if (wfd < 0) {
			snprintf(msg, sizeof(msg),
				 "запись отвергается уже на open: %s", strerror(errno));
			check(1, msg);
		} else {
			ssize_t w;
			int e;

			dirty();
			w = pwrite(wfd, buf, ALIGN, 0);
			e = errno;
			snprintf(msg, sizeof(msg), "pwrite отклонён драйвером: %s",
				 (w < 0) ? strerror(e) : "ЗАПИСЬ ПРОШЛА!");
			check(w < 0, msg);
			close(wfd);
		}
	}

	printf("\nИтог: %s (%d провалов)\n",
	       failures ? "ЕСТЬ ОШИБКИ" : "все проверки пройдены", failures);
	rc = failures ? 1 : 0;

out:
	if (fd >= 0)
		close(fd);
	free(buf);
	return rc;
}