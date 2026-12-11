#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <limits.h>
#include <sys/ioctl.h>
#include "my_ioctl.h"

#define DEV_NAME "/dev/myfishing"
#define RBUF_MAX 100

static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s LG ON|OFF / LY ON|OFF / LR ON|OFF\n"
                    "       %s LB ON|OFF|PULSE\n"        
                    "       %s Q EN|DIS|GET / D 1 / B HZ|OFF|SCALE\n"
                    "       %s R LENGTH / W TEXT / I 1|2|3\n", prog, prog, prog, prog);
}

int main(int argc, char **argv)
{
    int fd, ret = -1, data = 0;
    char buf[RBUF_MAX];
    char *end;
    long val;
    static const int scale[] = {262, 294, 330, 349, 392, 440, 494, 523};

    if (argc != 3) {
        usage(argv[0]);
        return EXIT_FAILURE;
    }
    fd = open(DEV_NAME, O_RDWR);
    if (fd < 0) {
        perror(DEV_NAME);
        return EXIT_FAILURE;
    }
    printf("apptest: %s opened\n", DEV_NAME);
    errno = EINVAL;
    if(strcmp(argv[1], "LG") == 0) {
        if(strcmp(argv[2], "ON") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_GREEN_ON, 0);
        } else if(strcmp(argv[2], "OFF") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_GREEN_OFF, 0);
        }
    } else if(strcmp(argv[1], "LY") == 0) {
        if(strcmp(argv[2], "ON") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_YELLOW_ON, 0);
        } else if(strcmp(argv[2], "OFF") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_YELLOW_OFF, 0);
        }
    } else if(strcmp(argv[1], "LR") == 0) {
        if(strcmp(argv[2], "ON") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_RED_ON, 0);
        } else if(strcmp(argv[2], "OFF") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_RED_OFF, 0);
        }
    } else if(strcmp(argv[1], "LB") == 0){
        if(strcmp(argv[2], "ON") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_BITE_ON, 0);
        } else if(strcmp(argv[2], "OFF") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_BITE_OFF, 0);
        } else if(strcmp(argv[2], "PULSE") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_BITE_PULSE, 0);
        }
    } else if (!strcmp(argv[1], "Q")) {
        if (!strcmp(argv[2], "EN")){
            ret = ioctl(fd, MY_IOCTL_CMD_IRQ_EN, 0);
        }else if (!strcmp(argv[2], "DIS")){
            ret = ioctl(fd, MY_IOCTL_CMD_IRQ_DIS, 0);
        }else if (!strcmp(argv[2],"GET")){
            int key;
            ret = ioctl(fd,MY_IOCTL_CMD_GET_KEY,&key);
            if(ret ==0){
                printf("KEY : %d\n",key);
            }
        }
    } else if (!strcmp(argv[1], "D") && !strcmp(argv[2], "1")) {
        ret = ioctl(fd, MY_IOCTL_CMD_GET_DIST, &data);
        if (ret >= 0){
            printf("apptest: distance is %d us (%f cm)\n", data, data / 58.0);
        }
    } else if (!strcmp(argv[1], "B")) {
        if (!strcmp(argv[2], "OFF")) {
            ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_OFF, 0);
        } else if (!strcmp(argv[2], "SCALE")) {
            for (size_t i = 0; i < sizeof(scale)/sizeof(scale[0]); i++) {
                data = scale[i];
                printf("apptest: buzzer %d Hz\n", data);
                ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_ON, &data);
                if (ret < 0) break;
                usleep(500000);
            }
            if (ret < 0) {
                int saved = errno;
                ioctl(fd, MY_IOCTL_CMD_BUZZER_OFF, 0);
                errno = saved;
            } else {
                ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_OFF, 0);
            }
        } else {
            errno = 0;
            val = strtol(argv[2], &end, 10);
            if (!errno && *argv[2] && !*end && val > 0 && val <= INT_MAX) {
                data = (int)val;
                ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_ON, &data);
            } else errno = EINVAL;
        }
    } else if (!strcmp(argv[1], "R")) {
        errno = 0;
        val = strtol(argv[2], &end, 10);
        if (!errno && *argv[2] && !*end && val >= 0 && val < RBUF_MAX) {
            ret = (int)read(fd, buf, (size_t)val);
            if (ret >= 0) {
                buf[ret] = '\0';
                printf("apptest: %d bytes read [%s]\n", ret, buf);
            }
        } else errno = EINVAL;
    } else if (!strcmp(argv[1], "W")) {
        ret = (int)write(fd, argv[2], strlen(argv[2]));
        if (ret >= 0){
            printf("apptest: %d bytes written\n", ret);
        }
    } else if (!strcmp(argv[1], "I")) {
        if (!strcmp(argv[2], "1")){
            ret = ioctl(fd, MY_IOCTL_CMD_ONE, 0);
        } else if (!strcmp(argv[2], "2")) {
            data = 12345678;
            ret = ioctl(fd, MY_IOCTL_CMD_TWO, &data);
        } else if (!strcmp(argv[2], "3")){
            ret = ioctl(fd, MY_IOCTL_CMD_THREE, 0);
        }
    }
    printf("apptest: return value is %d\n", ret);
    if (ret < 0) perror("apptest");
    close(fd);
    printf("apptest: %s closed\n", DEV_NAME);
    return ret < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
