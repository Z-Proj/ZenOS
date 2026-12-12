#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
	(void)argc;
	execv(TARGET, argv);
	fprintf(stderr, "%s: %s\n", TARGET, strerror(errno));
	return 127;
}
