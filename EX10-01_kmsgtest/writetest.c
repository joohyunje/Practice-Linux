#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

#define MAX_RAND_NUM 4

int main(void)
{
	int wrt,rd, fd;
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
		rd = read(fd, key, 10000);
		if(rd == -1) {
			printf("writetest: %s (%d)\n", strerror(errno), __LINE__);
			return EXIT_FAILURE;
		}
		key[rd] = '\0';
		printf("%s",key);
	}

	close(fd);
	return EXIT_SUCCESS;
}
