#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

#define MAX_RAND_NUM 4

int main(void)
{
	int wrt, fd;
	char key[100000];

	fd = open("/dev/kmsg", O_WRONLY);
	if(fd == -1) {
		printf("writetest: %s (%d)\n", strerror(errno), __LINE__);
		return EXIT_FAILURE;
	}
	
	wrt = write(fd, "12345", 5);
	if(wrt == -1) {
		printf("writetest: %s (%d)\n", strerror(errno), __LINE__);
		return EXIT_FAILURE;
	}
	
	close(fd);

	fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
	if(fd == -1) {
		printf("writetest: %s (%d)\n", strerror(errno), __LINE__);
		return EXIT_FAILURE;
	}
	for(;;){
		if(read(fd, key, 10000) == -1) {
			printf("writetest: %s (%d)\n", strerror(errno), __LINE__);
			return EXIT_FAILURE;
		}
		printf("%s",key);
	}

	close(fd);
	return EXIT_SUCCESS;
}
