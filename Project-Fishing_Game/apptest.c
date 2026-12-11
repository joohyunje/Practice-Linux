#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <limits.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <signal.h>
#include <time.h>
#include "my_ioctl.h"

#define DEV_NAME "/dev/myfishing"
#define RBUF_MAX 100
#define BITE_TIMEOUT    1000
#define GAME_INTERVAL   20000
#define BREAK_TIMEOUT    700
#define LOOSE_TIMEOUT   3000
#define HP_INTERVAL     200
#define HP_DAMAGE       2
#define HP_RECOVERY     1
#define SUCCESS_TIMEOUT 1500

static pthread_mutex_t g_mutex;

static double g_distance;
static int g_key;
static int g_running;
static int g_distance_valid;

static int g_fish_type = -1;
static int g_fish_force;
static long long g_fish_deadline;

enum game_state {
    GAME_READY,
    GAME_WAITING,
    GAME_NIBBLE,
    GAME_BITE,
    GAME_FIGHT,
    GAME_SUCCESS,
    GAME_FAIL
};

enum tension_state {
    TENSION_NONE,
    TENSION_LOOSE,
    TENSION_GOOD,
    TENSION_DANGER,
    TENSION_BREAK
};

struct fish_info {
    const char *name;
    int hp;
    int score;
    int force[3];
};

static const struct fish_info fish_table[] = {
    {"Nemo", 50, 100, {10, 25, 40}},
    {"KingCrab", 80, 200, {10, 35, 60}},
    {"Shark", 120, 350, {15, 45, 75}},
    {"Whale", 150, 500, {20, 50, 85}}
};

#define FISH_COUNT 4



static volatile sig_atomic_t g_stop = 0;

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s LG ON|OFF / LY ON|OFF / LR ON|OFF|BLINK\n"
        "       %s LB ON|OFF|PULSE\n"
        "       %s Q EN|DIS|GET / D 1\n"
        "       %s B HZ|OFF|SCALE|BITE|LOOSE|DANGER|SUCCESS|FAIL\n"
        "       %s G START\n",
        prog, prog, prog, prog, prog);
}

static void signal_handler(int signo)
{
    g_stop = 1;
}

static int signal_init(void)
{
    if(signal(SIGINT, signal_handler) == SIG_ERR) {
        perror("signal SIGINT");
        return -1;
    }

    if(signal(SIGTERM, signal_handler) == SIG_ERR) {
        perror("signal SIGTERM");
        return -1;
    }

    return 0;
}

static void *sensor_thread(void *arg)
{
    int fd = *(int *)arg;
    int ret, data, running;
    pid_t tid = syscall(__NR_gettid);
    
    printf("[%d] Sensor Thread started\n", tid);
    
    while(1) {
        pthread_mutex_lock(&g_mutex);
        running = g_running;
        pthread_mutex_unlock(&g_mutex);
        
        if(!running) {
            break;
        }

        ret = ioctl(fd, MY_IOCTL_CMD_GET_DIST, &data);
        
        pthread_mutex_lock(&g_mutex);
        
        if(ret == 0) {
            g_distance = data / 58.0;
            g_distance_valid = 1;
        } else {
            g_distance_valid = 0;
        }
        
        pthread_mutex_unlock(&g_mutex);
        
        usleep(20000);
    }
    
    printf("[%d] Sensor Thread finished\n", tid);
    
    return NULL;
}

static void *key_thread(void *arg)
{
    int fd = *(int *)arg;
    int ret, data, running;
    pid_t tid = syscall(__NR_gettid);
    
    printf("[%d] KEY Thread started\n", tid);
    
    while(1) {
        pthread_mutex_lock(&g_mutex);
        running = g_running;
        pthread_mutex_unlock(&g_mutex);
        
        if(!running) {
            break;
        }
        
        ret = ioctl(fd, MY_IOCTL_CMD_GET_KEY, &data);
        
        if(ret == 0 && data == 1) {
            pthread_mutex_lock(&g_mutex);
            
            g_key = 1;
            
            pthread_mutex_unlock(&g_mutex);
        }
        
        usleep(20000);
    }
    
    printf("[%d] KEY Thread finished\n", tid);
    
    return NULL;
}


static long long get_time_ms(void)
{
    struct timespec ts;
    
    clock_gettime(CLOCK_MONOTONIC, &ts);
    
    return (long long)ts.tv_sec * 1000
    + ts.tv_nsec / 1000000;
}

static int get_player_force(double distance)
{
    int force;

    if(distance <= 5.0) {
        force = 0;

    } else if(distance >= 40.0) {
        force = 100;

    } else {
        force = (int)((distance - 5.0) / 35.0 * 100 + 0.5);
    }

    return force;
}

static enum tension_state get_tension_state(int tension)
{
    if(tension < 65) {
        return TENSION_LOOSE;

    } else if(tension <= 100) {
        return TENSION_GOOD;

    } else if(tension <= 125) {
        return TENSION_DANGER;

    } else {
        return TENSION_BREAK;
    }
}

static int fish_start(void)
{
    int type, force;
    
    type = rand() % FISH_COUNT;
    
    force = fish_table[type].force[rand() % 3];
    
    pthread_mutex_lock(&g_mutex);
    
    g_fish_type = type;
    g_fish_force = force;
    
    g_fish_deadline = get_time_ms()
    + 1000 + rand() % 2001;
    
    pthread_mutex_unlock(&g_mutex);
    
    printf("Fish : %s\n", fish_table[type].name);
    printf("Fish HP : %d\n", fish_table[type].hp);

    return type;
}

static void *fish_thread(void *arg)
{
    int running;
    long long now;
    
    pid_t tid = syscall(__NR_gettid);

    unsigned int seed = (unsigned int)time(NULL) ^ tid;
    
    printf("[%d] Fish Thread started\n", tid);
    
    while(1) {
        now = get_time_ms();
        
        pthread_mutex_lock(&g_mutex);
        
        running = g_running;
        
        if(running && g_fish_type >= 0) {
            
            if(now >= g_fish_deadline) {
                
                g_fish_force =
                fish_table[g_fish_type].force[
                    rand_r(&seed) % 3
                ];
                
                g_fish_deadline = get_time_ms()
                + 1000
                + rand_r(&seed) % 2001;
            }
        }
        
        pthread_mutex_unlock(&g_mutex);
        
        if(!running) {
            break;
        }
        
        usleep(20000);
    }
    
    printf("[%d] Fish Thread finished\n", tid);
    
    return NULL;
}
static void game_device_off(int fd)
{
    ioctl(fd, MY_IOCTL_CMD_LED_GREEN_OFF, 0);
    ioctl(fd, MY_IOCTL_CMD_LED_YELLOW_OFF, 0);
    ioctl(fd, MY_IOCTL_CMD_LED_RED_OFF, 0);
    ioctl(fd, MY_IOCTL_CMD_LED_BITE_OFF, 0);
    ioctl(fd, MY_IOCTL_CMD_BUZZER_OFF, 0);
}
static int game_command(int fd, unsigned long cmd)
{
    if(ioctl(fd, cmd, 0) < 0) {
        perror("game ioctl");
        return -1;
    }
    
    return 0;
}

static int game_tension_output(int fd, enum tension_state tension)
{
    /* 기존 LED 및 부저 상태 초기화 */

    if(game_command(fd, MY_IOCTL_CMD_LED_GREEN_OFF) < 0 ||
       game_command(fd, MY_IOCTL_CMD_LED_YELLOW_OFF) < 0 ||
       game_command(fd, MY_IOCTL_CMD_LED_RED_OFF) < 0 ||
       game_command(fd, MY_IOCTL_CMD_BUZZER_OFF) < 0) {
        return -1;
    }

    switch(tension) {

        case TENSION_NONE:
            break;

        case TENSION_LOOSE:
            if(game_command(fd, MY_IOCTL_CMD_LED_YELLOW_ON) < 0 ||
               game_command(fd, MY_IOCTL_CMD_BUZZER_LOOSE) < 0) {
                return -1;
            }
            break;

        case TENSION_GOOD:
            if(game_command(fd, MY_IOCTL_CMD_LED_GREEN_ON) < 0) {
                return -1;
            }
            break;

        case TENSION_DANGER:
            if(game_command(fd, MY_IOCTL_CMD_LED_RED_BLINK) < 0 ||
               game_command(fd, MY_IOCTL_CMD_BUZZER_DANGER) < 0) {
                return -1;
            }
            break;

        case TENSION_BREAK:
            if(game_command(fd, MY_IOCTL_CMD_LED_RED_ON) < 0 ||
            game_command(fd, MY_IOCTL_CMD_BUZZER_DANGER) < 0) {
                return -1;
            }
            break;
    }

    return 0;
}

static int game_loop(int fd)
{
    enum game_state state = GAME_READY;
    enum game_state prev_state;
    
    long long now;
    long long deadline = 0;
    
    int key;
    int nibble_count = 0;

    int fish_force;
    int player_force;
    int tension;
    int fish_type;  
    int fish_hp;
    int fish_max_hp;
    int total_score = 0;

long long next_hp = 0;

    long long break_start = 0;
    long long loose_start = 0;

    double distance;
    int distance_valid;

    enum tension_state tension_status;
    enum tension_state prev_tension = TENSION_NONE;

    long long next_print = 0;

    srand((unsigned int)time(NULL) ^ getpid());

    game_device_off(fd);

    printf("\n========== FISHING GAME ==========\n");
    printf("Press KEY to start fishing!\n");

    while(!g_stop) {
        pthread_mutex_lock(&g_mutex);

        key = g_key;
        g_key = 0;

        pthread_mutex_unlock(&g_mutex);

        now = get_time_ms();
        prev_state = state;

        switch(state) {
            case GAME_READY:
                if(key == 1) {
                    printf("\nFishing started!\n");
                    printf("Waiting for fish...\n");

                    deadline = now + 1500 + rand() % 1501;

                    state = GAME_WAITING;
                }
                break;

            case GAME_WAITING:
                if(now >= deadline) {
                    nibble_count = 5 + rand() % 5;

                    deadline = now;

                    state = GAME_NIBBLE;

                    printf("Fish is approaching!\n");
                }
                break;

            case GAME_NIBBLE:
                if(key == 1) {
                    printf("Too early! Fish escaped!\n");

                    state = GAME_FAIL;

                } else if(now >= deadline) {
                    if(nibble_count > 0) {
                        if(game_command(fd,
                            MY_IOCTL_CMD_LED_BITE_PULSE) < 0) {
                            return EXIT_FAILURE;
                        }

                        printf("Nibble...\n");

                        nibble_count--;

                        deadline = get_time_ms() + 500 + rand() % 1001;

                    } else {
                        if(game_command(fd,
                            MY_IOCTL_CMD_LED_BITE_ON) < 0 ||
                           game_command(fd,
                            MY_IOCTL_CMD_BUZZER_BITE) < 0) {
                            return EXIT_FAILURE;
                        }

                        printf("BITE! Press KEY now!\n");

                        deadline = get_time_ms() + BITE_TIMEOUT;

                        state = GAME_BITE;
                    }
                }
                break;

            case GAME_BITE:
                if(now >= deadline) {
                    printf("Too late! Fish escaped!\n");

                    state = GAME_FAIL;

                } else if(key == 1) {
                    if(game_command(fd,
                        MY_IOCTL_CMD_LED_BITE_OFF) < 0) {
                        return EXIT_FAILURE;
                    }

                    printf("Hook successful!\n");
                    printf("Fight started!\n");

                    fish_type = fish_start();

                    fish_max_hp = fish_table[fish_type].hp;
                    fish_hp = fish_max_hp;

                    next_hp = get_time_ms() + HP_INTERVAL;

                    prev_tension = TENSION_NONE;
                    next_print = 0;

                    break_start = 0;
                    loose_start = 0;

                    state = GAME_FIGHT;
                }
                break;

            case GAME_FIGHT:
                /* 테스트용 READY 복귀 */

                /* 공유변수 가져오기 */

                pthread_mutex_lock(&g_mutex);
                distance = g_distance;
                distance_valid = g_distance_valid;
                fish_force = g_fish_force;
                pthread_mutex_unlock(&g_mutex);

                /* 초음파 센서 측정 실패 처리 */
                if(!distance_valid) {
                    break_start = 0; 
                    loose_start = 0;

                    next_hp = get_time_ms() + HP_INTERVAL;

                    if(prev_tension != TENSION_NONE) {
                        if(game_tension_output(fd, TENSION_NONE) < 0) {
                            return EXIT_FAILURE;
                        }
                        prev_tension = TENSION_NONE;
                        printf("Distance unavailable!\n");
                    }
                    break;
                }

                /* 플레이어 힘 및 장력 계산 */
                player_force = get_player_force(distance);
                tension = player_force + fish_force;
                tension_status = get_tension_state(tension);
                /* 장력 상태가 변경되었을 때만 장치 제어 */

                if(tension_status != prev_tension) {
                    if(game_tension_output(fd, tension_status) < 0) {
                        return EXIT_FAILURE;
                    }
                    prev_tension = tension_status;
                }

                /* 낚싯줄 끊어짐 */
                if(tension_status == TENSION_BREAK) {
                    if(break_start == 0) {
                        break_start = get_time_ms();
                        printf("Warning! Line is about to snap!\n");
                    }
                    if(get_time_ms() - break_start >= BREAK_TIMEOUT) {
                        printf("Line snapped! Tension : %d\n", tension);
                        break_start = 0;
                        state = GAME_FAIL;
                        break;
                    }

                } else {

                    break_start = 0;
                }

                /* 느슨한 상태 처리 */

                if(tension_status == TENSION_LOOSE) {

                    if(loose_start == 0) {
                        loose_start = get_time_ms();
                        printf("Warning! Fishing line is too loose!\n");
                    }
                    if(get_time_ms() - loose_start >= LOOSE_TIMEOUT) {
                        printf("Fish escaped! Line was too loose!\n");
                        loose_start = 0;
                        state = GAME_FAIL;
                        break;
                    }

                } else {

                    loose_start = 0;
                }

                /* 물고기 체력 관리 */

                if(now >= next_hp) {
                    switch(tension_status) {
                        case TENSION_GOOD:
                            fish_hp -= HP_DAMAGE;
                            if(fish_hp < 0) {
                                fish_hp = 0;
                            }
                            break;

                        case TENSION_LOOSE:
                            fish_hp += HP_RECOVERY;
                            if(fish_hp > fish_max_hp) {
                                fish_hp = fish_max_hp;
                            }
                            break;

                        default:
                            break;
                    }

                    next_hp = now + HP_INTERVAL;
                }

                /* 물고기 포획 성공 */

                if(fish_hp == 0) {

                    state = GAME_SUCCESS;

                    break;
                }

                /* 테스트용 200ms 간격 출력 */
                if(now >= next_print) {
                printf("Distance : %.2f cm | Player : %d | Fish : %d | Tension : %d | HP : %d/%d\n",
                    distance, player_force, fish_force,
                    tension, fish_hp, fish_max_hp);

                next_print = now + 200;
            }
                break;

            case GAME_SUCCESS:
                if(now >= deadline) {
                    game_device_off(fd);
                    state = GAME_READY;
                    printf("\nPress KEY to start fishing!\n");
                }

                break;

            case GAME_FAIL:
                 if(now >= deadline) {

                    game_device_off(fd);   

                    state = GAME_READY;

                    printf("\nPress KEY to start fishing!\n");
                }
                break;
        }

        /* SUCCESS 상태로 처음 진입했을 때만 실행 */

        if(state == GAME_SUCCESS &&
        prev_state != GAME_SUCCESS) {

            /* Fish Thread의 물고기 힘 생성 중단 */
            pthread_mutex_lock(&g_mutex);
            g_fish_type = -1;
            g_fish_force = 0;
            pthread_mutex_unlock(&g_mutex);

            /* 점수 획득 */
            total_score += fish_table[fish_type].score;
            printf("\n========== SUCCESS ==========\n");
            printf("Caught Fish : %s\n",
                fish_table[fish_type].name);
            printf("Earned Score : %d\n",
                fish_table[fish_type].score);
            printf("Total Score : %d\n", total_score);

            /* LED 및 부저 제어 */
            if(game_tension_output(fd, TENSION_GOOD) < 0 ||
            game_command(fd, MY_IOCTL_CMD_BUZZER_SUCCESS) < 0) {
                return EXIT_FAILURE;
            }
            deadline = get_time_ms() + SUCCESS_TIMEOUT;
        }

        /* FAIL 상태로 처음 진입했을 때만 실행 */

        if(state == GAME_FAIL &&
        prev_state != GAME_FAIL) {


            pthread_mutex_lock(&g_mutex);

            g_fish_type = -1;
            g_fish_force = 0;

            pthread_mutex_unlock(&g_mutex);

            if(game_command(fd,
                MY_IOCTL_CMD_LED_BITE_OFF) < 0 ||
            game_command(fd,
                MY_IOCTL_CMD_BUZZER_FAIL) < 0) {
                return EXIT_FAILURE;
            }

            deadline = get_time_ms() + 1000;
        }

        usleep(GAME_INTERVAL);
    }

    printf("\nFinal Score : %d\n", total_score);

    return EXIT_SUCCESS;
}

static int game_main(void)
{
    int fd, ret;
    int result = EXIT_FAILURE;
    sigset_t set;

    pthread_t tid_sensor;
    pthread_t tid_key;
    pthread_t tid_fish; ;

    printf("[%d] Game process started\n", getpid());

    fd = open(DEV_NAME, O_RDWR);

    if(fd < 0) {
        perror(DEV_NAME);
        return EXIT_FAILURE;
    }

    printf("[%d] %s opened\n", getpid(), DEV_NAME); 

    ret = pthread_mutex_init(&g_mutex, NULL);

    if(ret != 0) {
        fprintf(stderr, "mutex_init: %s\n", strerror(ret));
        close(fd);
        return EXIT_FAILURE;
    }

    g_running = 1;
    g_key = 0;
    g_distance = 0;
    g_distance_valid = 0;

    g_fish_type = -1;
    g_fish_force = 0;
    g_fish_deadline = 0;

    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);

    ret = pthread_sigmask(SIG_BLOCK, &set, NULL);

    if(ret != 0) {
        fprintf(stderr, "pthread_sigmask: %s\n", strerror(ret));
        goto err1;
    }

    /* Sensor Thread 생성 */

    ret = pthread_create(&tid_sensor, NULL,
                         sensor_thread, &fd);

    if(ret != 0) {
        fprintf(stderr, "sensor_thread: %s\n",
                strerror(ret));
        goto err1;
    }

    /* KEY Thread 생성 */

    ret = pthread_create(&tid_key, NULL,
                         key_thread, &fd);

    if(ret != 0) {
        fprintf(stderr, "key_thread: %s\n",
                strerror(ret));
        goto err2;
    }

    /* Fish Thread - 추가 */

    ret = pthread_create(&tid_fish, NULL,
                        fish_thread, NULL);

    if(ret != 0) {
        fprintf(stderr, "fish_thread: %s\n", strerror(ret));
        goto err3;
    }

    /* Main Thread 시그널 차단 해제 */

    ret = pthread_sigmask(SIG_UNBLOCK, &set, NULL);
    
    if(ret != 0) {
        fprintf(stderr, "pthread_sigmask: %s\n", strerror(ret));
        goto err4;
    }
    result = game_loop(fd);

    printf("[%d] Game stopping...\n", getpid());

    /* 스레드 종료 요청 */

    pthread_mutex_lock(&g_mutex);
    g_running = 0;
    pthread_mutex_unlock(&g_mutex);

    pthread_join(tid_sensor, NULL);
    pthread_join(tid_key, NULL);
    pthread_join(tid_fish, NULL);

    goto err1;

err4:
    pthread_mutex_lock(&g_mutex);
    g_running = 0;
    pthread_mutex_unlock(&g_mutex);

    pthread_join(tid_fish, NULL);

err3:
    pthread_mutex_lock(&g_mutex);
    g_running = 0;
    pthread_mutex_unlock(&g_mutex);

    pthread_join(tid_key, NULL);

err2:
    pthread_mutex_lock(&g_mutex);
    g_running = 0;
    pthread_mutex_unlock(&g_mutex);

    pthread_join(tid_sensor, NULL);

err1:
    pthread_mutex_destroy(&g_mutex);
    close(fd);

    printf("[%d] Game process finished\n", getpid());

    return result;
}

static int game_start(void)
{
    pid_t pid;
    int status, ret;
    int sent = 0;

    printf("[%d] Fishing Game Start\n", getpid());

    if(signal_init() < 0) {
        return EXIT_FAILURE;
    }

    fflush(NULL);

    pid = fork();

    if(pid < 0) {
        perror("fork");
        return EXIT_FAILURE;
    }

    if(pid == 0) {
        /* Child Process */

        ret = game_main();

        fflush(NULL);

        _exit(ret);

    } else {
        /* Parent Process */

        printf("[%d] Child PID : %d\n", getpid(), pid);

        ret = waitpid(pid, &status, 0);

        while(1) {
            if(g_stop && !sent) {
                kill(pid, SIGTERM);
                sent = 1;
            }

            ret = waitpid(pid, &status, WNOHANG);

            if(ret > 0) {
                break;
            }

            if(ret < 0) {
                if(errno == EINTR) {
                    continue;
                }

                perror("waitpid");
                return EXIT_FAILURE;
            }

            usleep(100000);
        }

        if(WIFEXITED(status)) {
            printf("[%d] Child exit status : %d\n",
                   getpid(), WEXITSTATUS(status));

            return WEXITSTATUS(status);

        } else if(WIFSIGNALED(status)) {
            printf("[%d] Child terminated by signal : %d\n",
                   getpid(), WTERMSIG(status));
        }
    }

    return EXIT_FAILURE;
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

    /* 게임 실행 명령어 */
    if(strcmp(argv[1], "G") == 0 &&
       strcmp(argv[2], "START") == 0) {

        return game_start();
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
        }else if(strcmp(argv[2], "BLINK") == 0) {
            ret = ioctl(fd, MY_IOCTL_CMD_LED_RED_BLINK, 0);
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
        } else if(!strcmp(argv[2], "BITE")){
            ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_BITE, 0);
        } else if (!strcmp(argv[2], "LOOSE")) {
            ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_LOOSE, 0);
        } else if (!strcmp(argv[2], "DANGER")) {
            ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_DANGER, 0);
        } else if(!strcmp(argv[2], "SUCCESS")) {
            ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_SUCCESS, 0);

        } else if(!strcmp(argv[2], "FAIL")) {
            ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_FAIL, 0);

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
