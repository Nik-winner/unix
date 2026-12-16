#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PROC_PATH "/proc/tsulab"

int main(void)
{
	char buf[512];
	size_t used = 0;
	ssize_t n;
	int fd;
	char *pos;
	long long sec;

	fd = open(PROC_PATH, O_RDONLY);
	if (fd == -1) {
		fprintf(stderr, "Не удалось открыть %s: %s\n",
			PROC_PATH, strerror(errno));
		return EXIT_FAILURE;
	}

	while ((n = read(fd, buf + used, sizeof(buf) - 1 - used)) > 0) {
		used += (size_t)n;
		if (used == sizeof(buf) - 1)
			break;
	}

	if (n == -1) {
		fprintf(stderr, "Ошибка чтения: %s\n", strerror(errno));
		close(fd);
		return EXIT_FAILURE;
	}
	close(fd);

	buf[used] = '\0';
	printf("%s", buf);

	pos = strstr(buf, ": ");
	if (pos != NULL) {
		sec = strtoll(pos + 2, NULL, 10);
		printf("До сессии: %lld дн. %lld ч. %lld мин. %lld с.\n",
		       sec / 86400, (sec % 86400) / 3600,
		       (sec % 3600) / 60, sec % 60);
	}

	return EXIT_SUCCESS;
}