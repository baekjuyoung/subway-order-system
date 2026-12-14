#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <errno.h>
#include <limits.h>

#define PORT 6000

#define MENU_FILE "menu.txt"
#define OPTION_FILE "option.txt"
#define EXTRA_FILE "extra.txt"

static char ORDER_FILE[4096] = "order_number.txt";
static char temp_file[4096] = "order_number.tmp";

// 일반 서버 연결 정보
typedef struct {
    int sock;
    int server_id;
} ServerInfo;

// 연결된 서버 요청 번호
int server_number = 0;

// 주문번호 파일 접근을 위한 Mutex Lock
pthread_mutex_t order_lock =
    PTHREAD_MUTEX_INITIALIZER;

// 함수 원형 선언
void* handle_server(void* arg);

int send_all(int sock, const char* message);

int receive_line(int sock, char* buffer, int size);

int send_file(int sock, int server_id,
    const char* filename);

int generate_order_number(int server_id);

int send_order_number(int sock, int server_id);


// 스레드 풀 설정
#define WORKER_COUNT 3
#define QUEUE_SIZE 64

static ServerInfo *queue[QUEUE_SIZE];

static int head, tail, count;

static pthread_mutex_t queue_lock =
    PTHREAD_MUTEX_INITIALIZER;

static pthread_cond_t not_empty =
    PTHREAD_COND_INITIALIZER;

static pthread_cond_t not_full =
    PTHREAD_COND_INITIALIZER;


// 요청 대기열에 연결 추가
static void enqueue(ServerInfo *job) {

    pthread_mutex_lock(&queue_lock);

    while (count == QUEUE_SIZE)
        pthread_cond_wait(&not_full, &queue_lock);

    queue[tail] = job;

    tail = (tail + 1) % QUEUE_SIZE;

    count++;

    pthread_cond_signal(&not_empty);

    pthread_mutex_unlock(&queue_lock);
}


// 작업 스레드
static void *worker(void *arg) {

    (void)arg;

    while (1) {

        pthread_mutex_lock(&queue_lock);

        while (count == 0)
            pthread_cond_wait(&not_empty, &queue_lock);

        ServerInfo *job = queue[head];

        head = (head + 1) % QUEUE_SIZE;

        count--;

        pthread_cond_signal(&not_full);

        pthread_mutex_unlock(&queue_lock);

        handle_server(job);
    }

    return NULL;
}


// DB 서버 실행
int main(void) {

    int db_sock;
    int server_sock;
    int reuse = 1;

    struct sockaddr_in db_addr;
    struct sockaddr_in server_addr;

    socklen_t server_addr_size;

    pthread_t threads[WORKER_COUNT];

    // 연결 종료 시 send() 오류 직접 처리
    signal(SIGPIPE, SIG_IGN);

    setvbuf(stdout, NULL, _IOLBF, 0);

    // Kubernetes PVC 저장 경로 설정
    const char *data_dir = getenv("DATA_DIR");

    if (data_dir && *data_dir) {

        int a = snprintf(
            ORDER_FILE,
            sizeof(ORDER_FILE),
            "%s/order_number.txt",
            data_dir
        );

        int b = snprintf(
            temp_file,
            sizeof(temp_file),
            "%s/order_number.tmp",
            data_dir
        );

        if (a < 0 || b < 0 ||
            a >= sizeof(ORDER_FILE) ||
            b >= sizeof(temp_file)) {

            fprintf(stderr,
                "데이터 경로가 너무 깁니다.\n");

            return 1;
        }
    }

    // 1. DB 서버 소켓 생성
    db_sock = socket(AF_INET, SOCK_STREAM, 0);

    if (db_sock < 0) {

        printf("[DB] 소켓 생성 실패\n");

        return 1;
    }

    setsockopt(db_sock, SOL_SOCKET,
        SO_REUSEADDR, &reuse, sizeof(reuse));

    // 2. DB 서버 주소 설정
    memset(&db_addr, 0, sizeof(db_addr));

    db_addr.sin_family = AF_INET;

    db_addr.sin_port = htons(PORT);

    db_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    // 3. 소켓에 주소 할당
    if (bind(db_sock,
        (struct sockaddr*)&db_addr,
        sizeof(db_addr)) < 0) {

        printf("[DB] bind 실패\n");

        close(db_sock);

        return 1;
    }

    // 4. 일반 서버 연결 대기
    if (listen(db_sock, 20) < 0) {

        printf("[DB] listen 실패\n");

        close(db_sock);

        return 1;
    }

    printf("====================================\n");
    printf("서브웨이 DB 서버 실행 중...\n");
    printf("DB 서버 포트: %d\n", PORT);
    printf("일반 서버 연결 대기 중...\n");
    printf("====================================\n");

    // 작업 스레드 3개 생성
    for (int i = 0; i < WORKER_COUNT; i++) {

        if (pthread_create(
            &threads[i],
            NULL,
            worker,
            NULL
        ) != 0) {

            fprintf(stderr,
                "스레드 풀 생성 실패\n");

            return 1;
        }
    }

    // 5. 일반 서버 연결 수락
    while (1) {

        server_addr_size = sizeof(server_addr);

        server_sock = accept(db_sock,
            (struct sockaddr*)&server_addr,
            &server_addr_size);

        if (server_sock < 0) {

            printf("[DB] 일반 서버 연결 실패\n");

            continue;
        }

        // 요청 연결 번호 부여
        server_number++;

        printf("\n[서버 연결 %d] 연결 성공\n",
            server_number);

        printf("[서버 연결 %d] IP: %s\n",
            server_number,
            inet_ntoa(server_addr.sin_addr));

        // 일반 서버 연결 정보 저장
        ServerInfo* server =
            malloc(sizeof(ServerInfo));

        if (server == NULL) {

            printf("[DB] 메모리 할당 실패\n");

            close(server_sock);

            continue;
        }

        server->sock = server_sock;

        server->server_id = server_number;

        // 요청 대기열에 추가
        enqueue(server);
    }

    close(db_sock);

    return 0;
}


// 메시지 전체 전송
int send_all(int sock, const char* message) {

    size_t total = 0;

    size_t length = strlen(message);

    while (total < length) {

        ssize_t sent = send(sock,
            message + total,
            length - total, 0);

        if (sent < 0 && errno == EINTR) {

            continue;
        }

        if (sent <= 0) {

            return -1;
        }

        total += sent;
    }

    return 1;
}


// 메시지 한 줄 수신
int receive_line(int sock, char* buffer, int size) {

    int pos = 0;

    char ch;

    while (pos < size - 1) {

        ssize_t received = recv(sock, &ch, 1, 0);

        if (received < 0 && errno == EINTR) {

            continue;
        }

        if (received <= 0) {

            return -1;
        }

        if (ch == '\n') {

            buffer[pos] = '\0';

            return 1;
        }

        if (ch != '\r') {

            buffer[pos++] = ch;
        }
    }

    buffer[pos] = '\0';

    return -1;
}


// 일반 서버 요청 처리
void* handle_server(void* arg) {

    ServerInfo* server = (ServerInfo*)arg;

    int sock = server->sock;

    int server_id = server->server_id;

    free(server);

    char request[256];

    int result;

    // 1. 일반 서버 요청 수신
    if (receive_line(sock,
        request, sizeof(request)) < 0) {

        close(sock);

        return NULL;
    }

    printf("[서버 연결 %d] 요청: %s\n",
        server_id, request);

    // 2. 메뉴 파일 요청
    if (strcmp(request, "menu.txt") == 0) {

        result = send_file(sock,
            server_id, MENU_FILE);
    }

    // 3. 옵션 파일 요청
    else if (strcmp(request, "option.txt") == 0) {

        result = send_file(sock,
            server_id, OPTION_FILE);
    }

    // 4. 추가 메뉴 파일 요청
    else if (strcmp(request, "extra.txt") == 0) {

        result = send_file(sock,
            server_id, EXTRA_FILE);
    }

    // 5. 주문번호 발급 요청
    else if (strcmp(request, "ORDER") == 0) {

        result = send_order_number(sock,
            server_id);
    }

    // 6. 잘못된 요청
    else {

        printf("[서버 연결 %d] 잘못된 요청입니다.\n",
            server_id);

        send_all(sock, "ERROR\n");

        result = -1;
    }

    if (result < 0) {

        printf("[서버 연결 %d] 요청 처리 실패\n",
            server_id);
    }

    // 요청 처리 완료 후 TCP 연결 종료
    close(sock);

    printf("[서버 연결 %d] 연결 종료\n",
        server_id);

    return NULL;
}


// 메뉴 및 옵션 파일 읽기 및 전송
int send_file(int sock, int server_id,
    const char* filename) {

    FILE* fp;

    char line[1024];

    char message[1026];

    // 1. 파일 열기
    fp = fopen(filename, "r");

    if (fp == NULL) {

        printf("[서버 연결 %d] %s 파일 열기 실패\n",
            server_id, filename);

        send_all(sock, "ERROR\n");

        return -1;
    }

    printf("[서버 연결 %d] %s 파일 읽기 시작\n",
        server_id, filename);

    // 2. 파일 내용을 한 줄씩 읽기
    while (fgets(line, sizeof(line), fp) != NULL) {

        // 지나치게 긴 파일 행 확인
        if (strlen(line) == sizeof(line) - 1 &&
            strchr(line, '\n') == NULL) {

            fclose(fp);

            send_all(sock, "ERROR\n");

            return -1;
        }

        // 개행 문자 제거
        line[strcspn(line, "\r\n")] = '\0';

        // 개행 문자 추가
        snprintf(message, sizeof(message),
            "%s\n", line);

        // 3. 일반 서버에 파일 내용 전송
        if (send_all(sock, message) < 0) {

            printf("[서버 연결 %d] 파일 내용 전송 실패\n",
                server_id);

            fclose(fp);

            return -1;
        }
    }

    if (ferror(fp)) {

        printf("[서버 연결 %d] 파일 읽기 실패\n",
            server_id);

        fclose(fp);

        send_all(sock, "ERROR\n");

        return -1;
    }

    fclose(fp);

    // 4. 파일 전송 완료 메시지 전송
    if (send_all(sock, "END\n") < 0) {

        return -1;
    }

    printf("[서버 연결 %d] %s 파일 전송 완료\n",
        server_id, filename);

    return 1;
}


// 주문번호 파일 읽기 및 새로운 주문번호 저장
int generate_order_number(int server_id) {

    FILE* fp;

    int last_order_number = 0;

    int current_order_number;

    int write_result;

    int close_result;

    // 1. 주문번호 파일 접근을 위한 락 획득
    pthread_mutex_lock(&order_lock);

    printf("[서버 연결 %d] 주문번호 Mutex Lock 획득\n",
        server_id);

    // 2. 기존 주문번호 파일 열기
    fp = fopen(ORDER_FILE, "r");

    // 주문번호 파일이 존재하는 경우
    if (fp != NULL) {

        // 기존 주문번호 읽기
        if (fscanf(fp, "%d", &last_order_number) != 1 ||
            last_order_number < 0 ||
            last_order_number == INT_MAX) {

            printf("[서버 연결 %d] 주문번호 읽기 실패\n",
                server_id);

            fclose(fp);

            pthread_mutex_unlock(&order_lock);

            return -1;
        }

        fclose(fp);

        printf("[서버 연결 %d] 기존 주문번호: %d\n",
            server_id, last_order_number);
    }

    // 주문번호 파일이 존재하지 않는 경우
    else if (errno == ENOENT) {

        printf("[서버 연결 %d] 주문번호 파일 없음\n",
            server_id);

        last_order_number = 0;
    }

    // 파일 열기 오류
    else {

        printf("[서버 연결 %d] 주문번호 파일 열기 실패\n",
            server_id);

        pthread_mutex_unlock(&order_lock);

        return -1;
    }

    // 3. 새로운 주문번호 발급
    current_order_number = last_order_number + 1;

    // 4. 임시 파일에 새로운 주문번호 저장
    // 기존 파일이 손상되는 위험을 줄이기 위한 처리
    fp = fopen(temp_file, "w");

    if (fp == NULL) {

        printf("[서버 연결 %d] 주문번호 파일 생성 실패\n",
            server_id);

        pthread_mutex_unlock(&order_lock);

        return -1;
    }

    write_result = fprintf(fp, "%d\n",
        current_order_number);

    close_result = fclose(fp);

    if (write_result < 0 || close_result == EOF) {

        printf("[서버 연결 %d] 주문번호 저장 실패\n",
            server_id);

        remove(temp_file);

        pthread_mutex_unlock(&order_lock);

        return -1;
    }

    // 5. 기존 주문번호 파일을 새 파일로 교체
    if (rename(temp_file, ORDER_FILE) != 0) {

        printf("[서버 연결 %d] 주문번호 파일 교체 실패\n",
            server_id);

        remove(temp_file);

        pthread_mutex_unlock(&order_lock);

        return -1;
    }

    printf("[서버 연결 %d] 새로운 주문번호: %d\n",
        server_id, current_order_number);

    printf("[서버 연결 %d] 주문번호 파일 저장 완료\n",
        server_id);

    // 6. 주문번호 저장 완료 후 락 해제
    pthread_mutex_unlock(&order_lock);

    printf("[서버 연결 %d] 주문번호 Mutex Lock 해제\n",
        server_id);

    // 7. 새로운 주문번호 반환
    return current_order_number;
}


// 일반 서버에 주문번호 전송
int send_order_number(int sock, int server_id) {

    char message[128];

    int order_number;

    // 1. 주문번호 발급
    order_number = generate_order_number(server_id);

    if (order_number < 0) {

        printf("[서버 연결 %d] 주문번호 발급 실패\n",
            server_id);

        send_all(sock, "ERROR\n");

        return -1;
    }

    // 2. 주문번호 전송 메시지 생성
    snprintf(message, sizeof(message),
        "ORDER|%d\n", order_number);

    // 3. 일반 서버에 주문번호 전송
    if (send_all(sock, message) < 0) {

        printf("[서버 연결 %d] 주문번호 전송 실패\n",
            server_id);

        return -1;
    }

    printf("[서버 연결 %d] 주문번호 %d 전송 완료\n",
        server_id, order_number);

    return 1;
}
