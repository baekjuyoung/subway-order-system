#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netdb.h>
#include <errno.h>

#define PORT 5000
#define DB_HOST "127.0.0.1"
#define DB_PORT "6000"

#define MAX_MENU 100
#define MAX_CART 100

// 클라이언트 연결 정보
typedef struct {
    int sock;
    int client_id;
} ClientInfo;

// 메뉴 이름 및 가격
typedef struct {
    char name[128];
    int price;
} Menu;

// 샌드위치 주문 정보
typedef struct {
    char menu[128];
    char bread[128];
    char cheese[128];
    char vegetables[1024];
    char sauces[512];
    char extras[2048];
    int price;
} Sandwich;

// 장바구니
typedef struct {
    Sandwich sandwiches[MAX_CART];
    int count;
} Cart;

// 클라이언트 번호
int client_number = 0;

// 함수 원형 선언
void* handle_client(void* arg);

int send_all(int sock, const char* message);

int receive_line(int sock, char* buffer, int size);

int connect_db(void);

int request_db_file(const char* filename);

int request_order_number(int client_id);

int send_file(int sock, int client_id,
    const char* filename);

int add_sandwich(int sock, int client_id,
    Cart* cart, char* request);

int send_cart(int sock, int client_id,
    Cart* cart);

int send_delete_list(int sock, int client_id,
    Cart* cart);

int delete_sandwich(int sock, int client_id,
    Cart* cart, char* request);

int confirm_order(int sock, int client_id,
    Cart* cart);

int load_price_file(int client_id,
    const char* filename, Menu menus[]);

int load_option_file(int client_id,
    const char* section, char names[][128]);


// 스레드 풀 설정
#define WORKER_COUNT 3
#define QUEUE_SIZE 64

static ClientInfo *queue[QUEUE_SIZE];

static int head, tail, count;

// 요청 대기열 접근을 위한 Mutex
static pthread_mutex_t queue_lock =
    PTHREAD_MUTEX_INITIALIZER;

static pthread_cond_t not_empty =
    PTHREAD_COND_INITIALIZER;

static pthread_cond_t not_full =
    PTHREAD_COND_INITIALIZER;


// 요청 대기열에 클라이언트 추가
static void enqueue(ClientInfo *job) {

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

        ClientInfo *job = queue[head];

        head = (head + 1) % QUEUE_SIZE;

        count--;

        pthread_cond_signal(&not_full);

        pthread_mutex_unlock(&queue_lock);

        handle_client(job);
    }

    return NULL;
}


// 서버 실행
int main(void) {

    int server_sock;
    int client_sock;
    int reuse = 1;

    struct sockaddr_in server_addr;
    struct sockaddr_in client_addr;

    socklen_t client_addr_size;

    pthread_t threads[WORKER_COUNT];

    // 연결 종료 시 send() 오류 직접 처리
    signal(SIGPIPE, SIG_IGN);

    setvbuf(stdout, NULL, _IOLBF, 0);

    // 1. 서버 소켓 생성
    server_sock = socket(AF_INET, SOCK_STREAM, 0);

    if (server_sock < 0) {

        printf("소켓 생성 실패\n");

        return 1;
    }

    setsockopt(server_sock, SOL_SOCKET,
        SO_REUSEADDR, &reuse, sizeof(reuse));

    // 2. 서버 주소 설정
    memset(&server_addr, 0, sizeof(server_addr));

    server_addr.sin_family = AF_INET;

    server_addr.sin_port = htons(PORT);

    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    // 3. 소켓에 주소 할당
    if (bind(server_sock,
        (struct sockaddr*)&server_addr,
        sizeof(server_addr)) < 0) {

        printf("bind 실패\n");

        close(server_sock);

        return 1;
    }

    // 4. 클라이언트 연결 대기
    if (listen(server_sock, 10) < 0) {

        printf("listen 실패\n");

        close(server_sock);

        return 1;
    }

    printf("서브웨이 서버 실행 중...\n");
    printf("서버 포트: %d\n", PORT);
    printf("클라이언트 연결 대기 중...\n");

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

    // 5. 클라이언트 연결 수락
    while (1) {

        client_addr_size = sizeof(client_addr);

        client_sock = accept(server_sock,
            (struct sockaddr*)&client_addr,
            &client_addr_size);

        if (client_sock < 0) {

            printf("클라이언트 연결 실패\n");

            continue;
        }

        // 클라이언트 번호 부여
        client_number++;

        printf("\n[클라이언트 %d] 연결 성공\n",
            client_number);

        printf("[클라이언트 %d] IP: %s\n",
            client_number,
            inet_ntoa(client_addr.sin_addr));

        // 클라이언트 연결 정보 저장
        ClientInfo* client =
            malloc(sizeof(ClientInfo));

        if (client == NULL) {

            printf("메모리 할당 실패\n");

            close(client_sock);

            continue;
        }

        client->sock = client_sock;

        client->client_id = client_number;

        // 요청 대기열에 추가
        enqueue(client);
    }

    close(server_sock);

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


// DB 서버 연결
int connect_db(void) {

    int db_sock = -1;

    struct addrinfo hints;
    struct addrinfo* result;
    struct addrinfo* address;

    // 환경변수가 있으면 환경변수 사용
    const char* host = getenv("DB_HOST");

    const char* port = getenv("DB_PORT");

    // 환경변수가 없으면 기본값 사용
    if (host == NULL || host[0] == '\0') {

        host = DB_HOST;
    }

    if (port == NULL || port[0] == '\0') {

        port = DB_PORT;
    }

    memset(&hints, 0, sizeof(hints));

    hints.ai_family = AF_INET;

    hints.ai_socktype = SOCK_STREAM;

    // IP 주소 또는 DNS 이름 확인
    if (getaddrinfo(host, port,
        &hints, &result) != 0) {

        printf("[DB] 주소 확인 실패\n");

        return -1;
    }

    // DB 서버 소켓 생성 및 연결
    for (address = result;
        address != NULL;
        address = address->ai_next) {

        db_sock = socket(address->ai_family,
            address->ai_socktype,
            address->ai_protocol);

        if (db_sock < 0) {

            continue;
        }

        if (connect(db_sock,
            address->ai_addr,
            address->ai_addrlen) == 0) {

            break;
        }

        close(db_sock);

        db_sock = -1;
    }

    freeaddrinfo(result);

    if (db_sock < 0) {

        printf("[DB] 연결 실패: %s:%s\n",
            host, port);

        return -1;
    }

    return db_sock;
}


// DB 서버에 파일 요청
int request_db_file(const char* filename) {

    int db_sock;

    char request[256];

    // 1. DB 서버 연결
    db_sock = connect_db();

    if (db_sock < 0) {

        return -1;
    }

    // 2. 파일 요청 메시지 생성
    snprintf(request, sizeof(request),
        "%s\n", filename);

    // 3. DB 서버에 요청 전송
    if (send_all(db_sock, request) < 0) {

        close(db_sock);

        return -1;
    }

    // 파일 내용을 받을 수 있도록 소켓 반환
    return db_sock;
}


// DB 서버에 주문번호 발급 요청
int request_order_number(int client_id) {

    int db_sock;

    int order_number;

    char response[128];

    char extra;

    // 1. DB 서버 연결
    db_sock = connect_db();

    if (db_sock < 0) {

        return -1;
    }

    printf("[클라이언트 %d] DB 서버에 주문번호 요청\n",
        client_id);

    // 2. 주문번호 발급 요청
    if (send_all(db_sock, "ORDER\n") < 0) {

        close(db_sock);

        return -1;
    }

    // 3. 주문번호 수신
    if (receive_line(db_sock,
        response, sizeof(response)) < 0) {

        close(db_sock);

        return -1;
    }

    // DB 요청 완료 후 연결 종료
    close(db_sock);

    // 4. 주문번호 확인
    if (sscanf(response, "ORDER|%d%c",
        &order_number, &extra) != 1 ||
        order_number <= 0) {

        printf("[클라이언트 %d] 주문번호 발급 실패\n",
            client_id);

        return -1;
    }

    printf("[클라이언트 %d] DB 서버에서 주문번호 %d 수신\n",
        client_id, order_number);

    return order_number;
}


// 클라이언트 요청 처리
void* handle_client(void* arg) {

    ClientInfo* client = (ClientInfo*)arg;

    int sock = client->sock;

    int client_id = client->client_id;

    free(client);

    char request[2048];

    int result;

    // 클라이언트별 독립적인 장바구니 생성
    Cart cart = { 0 };

    while (1) {

        // 1. 클라이언트 요청 수신
        if (receive_line(sock,
            request, sizeof(request)) < 0) {

            break;
        }

        printf("\n[클라이언트 %d] 요청: %s\n",
            client_id, request);

        // 2. 샌드위치 메뉴 요청
        if (strcmp(request, "menu.txt") == 0) {

            result = send_file(sock,
                client_id, "menu.txt");
        }

        // 3. 옵션 목록 요청
        else if (strcmp(request, "option.txt") == 0) {

            result = send_file(sock,
                client_id, "option.txt");
        }

        // 4. 추가 메뉴 요청
        else if (strcmp(request, "extra.txt") == 0) {

            result = send_file(sock,
                client_id, "extra.txt");
        }

        // 5. 장바구니 추가
        else if (strncmp(request, "ADD|", 4) == 0) {

            result = add_sandwich(sock,
                client_id, &cart, request);
        }

        // 6. 장바구니 조회
        else if (strcmp(request, "CART") == 0) {

            result = send_cart(sock,
                client_id, &cart);
        }

        // 7. 삭제할 메뉴 목록 요청
        else if (strcmp(request, "DELETE_LIST") == 0) {

            result = send_delete_list(sock,
                client_id, &cart);
        }

        // 8. 장바구니 메뉴 삭제
        else if (strncmp(request, "DELETE|", 7) == 0) {

            result = delete_sandwich(sock,
                client_id, &cart, request);
        }

        // 9. 배달 주문 확정
        else if (strcmp(request, "ORDER") == 0) {

            result = confirm_order(sock,
                client_id, &cart);
        }

        // 10. 클라이언트 종료
        else if (strcmp(request, "QUIT") == 0) {

            printf("[클라이언트 %d] 프로그램 종료 요청\n",
                client_id);

            break;
        }

        else {

            printf("[클라이언트 %d] 잘못된 요청입니다.\n",
                client_id);

            send_all(sock, "ERROR\n");

            break;
        }

        if (result == -1) {

            printf("[클라이언트 %d] 요청 처리 실패\n",
                client_id);

            break;
        }
    }

    // 클라이언트 종료 시 연결 해제
    close(sock);

    printf("[클라이언트 %d] 연결 종료\n",
        client_id);

    return NULL;
}


// DB 서버에서 파일을 받아 클라이언트에 전송
int send_file(int sock, int client_id,
    const char* filename) {

    int db_sock;

    char line[1024];

    char message[1026];

    // 1. DB 서버에 파일 요청
    db_sock = request_db_file(filename);

    if (db_sock < 0) {

        send_all(sock, "ERROR\n");

        return -1;
    }

    printf("[클라이언트 %d] DB 서버에 %s 요청\n",
        client_id, filename);

    // 2. DB 서버에서 파일 내용을 한 줄씩 수신
    while (receive_line(db_sock,
        line, sizeof(line)) > 0) {

        if (strcmp(line, "ERROR") == 0) {

            close(db_sock);

            send_all(sock, "ERROR\n");

            return -1;
        }

        // 3. 파일 내용을 클라이언트에 전달
        snprintf(message, sizeof(message),
            "%s\n", line);

        if (send_all(sock, message) < 0) {

            close(db_sock);

            return -1;
        }

        // 4. 파일 전송 완료
        if (strcmp(line, "END") == 0) {

            close(db_sock);

            printf("[클라이언트 %d] %s 전송 완료\n",
                client_id, filename);

            return 1;
        }
    }

    close(db_sock);

    return -1;
}


// 샌드위치 가격 계산 및 장바구니 저장
int add_sandwich(int sock, int client_id,
    Cart* cart, char* request) {

    Menu menus[MAX_MENU];

    Menu extras[MAX_MENU];

    char bread_names[MAX_MENU][128];

    char cheese_names[MAX_MENU][128];

    char vegetable_names[MAX_MENU][128];

    char sauce_names[MAX_MENU][128];

    char vegetable_choices[128];

    char sauce_choices[128];

    char extra_choices[128];

    int menu_choice;

    int bread_choice;

    int cheese_choice;

    int menu_count;

    int bread_count;

    int cheese_count;

    int vegetable_count;

    int sauce_count;

    int extra_count;

    int choice;

    char* token;

    char* saveptr;

    Sandwich sandwich = { 0 };

    // 1. 장바구니 저장 공간 확인
    if (cart->count >= MAX_CART) {

        printf("[클라이언트 %d] 장바구니 저장 공간 부족\n",
            client_id);

        send_all(sock, "ERROR\n");

        return -1;
    }

    // 2. 클라이언트 선택 번호 분리
    if (sscanf(request,
        "ADD|%d|%d|%d|%127[^|]|%127[^|]|%127s",
        &menu_choice,
        &bread_choice,
        &cheese_choice,
        vegetable_choices,
        sauce_choices,
        extra_choices) != 6) {

        printf("[클라이언트 %d] 주문 정보 수신 실패\n",
            client_id);

        send_all(sock, "ERROR\n");

        return -1;
    }

    // 3. DB 서버에서 메뉴 및 옵션 정보 읽기
    menu_count = load_price_file(client_id,
        "menu.txt", menus);

    extra_count = load_price_file(client_id,
        "extra.txt", extras);

    bread_count = load_option_file(client_id,
        "[BREAD]", bread_names);

    cheese_count = load_option_file(client_id,
        "[CHEESE]", cheese_names);

    vegetable_count = load_option_file(client_id,
        "[VEGETABLE]", vegetable_names);

    sauce_count = load_option_file(client_id,
        "[SAUCE]", sauce_names);

    if (menu_count <= 0 ||
        extra_count <= 0 ||
        bread_count <= 0 ||
        cheese_count <= 0 ||
        vegetable_count <= 0 ||
        sauce_count <= 0) {

        printf("[클라이언트 %d] DB 데이터 읽기 실패\n",
            client_id);

        send_all(sock, "ERROR\n");

        return -1;
    }

    // 4. 샌드위치, 빵, 치즈 선택 번호 확인
    if (menu_choice < 1 ||
        menu_choice > menu_count ||
        bread_choice < 1 ||
        bread_choice > bread_count ||
        cheese_choice < 1 ||
        cheese_choice > cheese_count) {

        printf("[클라이언트 %d] 잘못된 주문 정보입니다.\n",
            client_id);

        send_all(sock, "ERROR\n");

        return -1;
    }

    // 5. 샌드위치, 빵, 치즈 이름 저장
    strcpy(sandwich.menu,
        menus[menu_choice - 1].name);

    strcpy(sandwich.bread,
        bread_names[bread_choice - 1]);

    strcpy(sandwich.cheese,
        cheese_names[cheese_choice - 1]);

    // 기본 가격 저장
    sandwich.price = menus[menu_choice - 1].price;

    // 6. 제외한 야채 저장
    if (strcmp(vegetable_choices, "0") == 0) {

        strcpy(sandwich.vegetables, "없음");
    }

    else {

        int excluded[MAX_MENU] = { 0 };

        token = strtok_r(vegetable_choices,
            ",", &saveptr);

        while (token != NULL) {

            choice = atoi(token);

            if (choice < 1 ||
                choice > vegetable_count ||
                choice > 8 ||
                excluded[choice - 1]) {

                printf("[클라이언트 %d] 잘못된 야채 번호\n",
                    client_id);

                send_all(sock, "ERROR\n");

                return -1;
            }

            excluded[choice - 1] = 1;

            if (strlen(sandwich.vegetables) +
                strlen(vegetable_names[choice - 1]) + 3
                > sizeof(sandwich.vegetables)) {

                send_all(sock, "ERROR\n");

                return -1;
            }

            if (strlen(sandwich.vegetables) > 0) {

                strcat(sandwich.vegetables, ", ");
            }

            strcat(sandwich.vegetables,
                vegetable_names[choice - 1]);

            token = strtok_r(NULL, ",", &saveptr);
        }
    }

    // 7. 선택한 소스 저장
    if (strcmp(sauce_choices, "0") == 0) {

        strcpy(sandwich.sauces, "없음");
    }

    else {

        int selected[MAX_MENU] = { 0 };

        int count = 0;

        token = strtok_r(sauce_choices,
            ",", &saveptr);

        while (token != NULL) {

            choice = atoi(token);

            if (choice < 1 ||
                choice > sauce_count ||
                choice > 14 ||
                count >= 3 ||
                selected[choice - 1]) {

                printf("[클라이언트 %d] 잘못된 소스 번호\n",
                    client_id);

                send_all(sock, "ERROR\n");

                return -1;
            }

            selected[choice - 1] = 1;

            if (strlen(sandwich.sauces) > 0) {

                strcat(sandwich.sauces, ", ");
            }

            strcat(sandwich.sauces,
                sauce_names[choice - 1]);

            count++;

            token = strtok_r(NULL, ",", &saveptr);
        }
    }

    // 8. 추가 메뉴 저장 및 가격 계산
    if (strcmp(extra_choices, "0") == 0) {

        strcpy(sandwich.extras, "없음");
    }

    else {

        int selected[MAX_MENU] = { 0 };

        token = strtok_r(extra_choices,
            ",", &saveptr);

        while (token != NULL) {

            choice = atoi(token);

            if (choice < 1 ||
                choice > extra_count ||
                choice > 11 ||
                selected[choice - 1]) {

                printf("[클라이언트 %d] 잘못된 추가 메뉴 번호\n",
                    client_id);

                send_all(sock, "ERROR\n");

                return -1;
            }

            selected[choice - 1] = 1;

            if (strlen(sandwich.extras) > 0) {

                strcat(sandwich.extras, ", ");
            }

            strcat(sandwich.extras,
                extras[choice - 1].name);

            // 추가 메뉴 가격 합산
            sandwich.price += extras[choice - 1].price;

            token = strtok_r(NULL, ",", &saveptr);
        }
    }

    // 9. 장바구니에 샌드위치 저장
    cart->sandwiches[cart->count] = sandwich;

    cart->count++;

    printf("[클라이언트 %d] %s 샌드위치 저장 완료\n",
        client_id, sandwich.menu);

    printf("[클라이언트 %d] 샌드위치 가격: %d원\n",
        client_id, sandwich.price);

    printf("[클라이언트 %d] 현재 장바구니 수량: %d개\n",
        client_id, cart->count);

    // 10. 저장 결과 전송
    if (send_all(sock, "OK\n") < 0) {

        return -1;
    }

    return 1;
}


// 장바구니 내역 및 총금액 전송
int send_cart(int sock, int client_id, Cart* cart) {

    char message[8192];

    int total_price = 0;

    // 1. 장바구니가 비어 있는 경우
    if (cart->count == 0) {

        if (send_all(sock,
            "장바구니에 담긴 메뉴가 없습니다.\n") < 0) {

            return -1;
        }
    }

    // 2. 장바구니에 담긴 샌드위치 정보 전송
    for (int i = 0; i < cart->count; i++) {

        Sandwich* sandwich = &cart->sandwiches[i];

        snprintf(message, sizeof(message),
            "[%d] %s\n"
            "    빵: %s\n"
            "    치즈: %s\n"
            "    제외 야채: %s\n"
            "    소스: %s\n"
            "    추가 메뉴: %s\n"
            "------------------------------------------\n",
            i + 1,
            sandwich->menu,
            sandwich->bread,
            sandwich->cheese,
            sandwich->vegetables,
            sandwich->sauces,
            sandwich->extras);

        if (send_all(sock, message) < 0) {

            return -1;
        }

        total_price += sandwich->price;
    }

    // 3. 총 주문 수량 및 총금액 전송
    snprintf(message, sizeof(message),
        "총 주문 수량: %d개\n"
        "총 주문 금액: %d원\n",
        cart->count, total_price);

    if (send_all(sock, message) < 0) {

        return -1;
    }

    // 4. 장바구니 전송 완료
    if (send_all(sock, "END\n") < 0) {

        return -1;
    }

    printf("[클라이언트 %d] 장바구니 내역 전송 완료\n",
        client_id);

    return 1;
}


// 삭제할 샌드위치 이름 목록 전송
int send_delete_list(int sock, int client_id,
    Cart* cart) {

    char message[256];

    // 1. 장바구니 메뉴 이름 전송
    for (int i = 0; i < cart->count; i++) {

        snprintf(message, sizeof(message),
            "%s\n", cart->sandwiches[i].menu);

        if (send_all(sock, message) < 0) {

            return -1;
        }
    }

    // 2. 목록 전송 완료
    if (send_all(sock, "END\n") < 0) {

        return -1;
    }

    printf("[클라이언트 %d] 삭제 메뉴 목록 전송 완료\n",
        client_id);

    return 1;
}


// 장바구니 메뉴 삭제
int delete_sandwich(int sock, int client_id,
    Cart* cart, char* request) {

    int choice;

    // 1. 삭제할 메뉴 번호 확인
    if (sscanf(request,
        "DELETE|%d", &choice) != 1) {

        send_all(sock, "ERROR\n");

        return -1;
    }

    if (choice < 1 || choice > cart->count) {

        send_all(sock, "ERROR\n");

        return -1;
    }

    printf("[클라이언트 %d] %s 메뉴 삭제\n",
        client_id,
        cart->sandwiches[choice - 1].menu);

    // 2. 삭제한 메뉴 뒤의 샌드위치들을 앞으로 이동
    for (int i = choice - 1;
        i < cart->count - 1; i++) {

        cart->sandwiches[i] =
            cart->sandwiches[i + 1];
    }

    // 3. 장바구니 수량 감소
    cart->count--;

    // 마지막 샌드위치 정보 초기화
    memset(&cart->sandwiches[cart->count],
        0, sizeof(Sandwich));

    printf("[클라이언트 %d] 현재 장바구니 수량: %d개\n",
        client_id, cart->count);

    // 4. 삭제 결과 전송
    if (send_all(sock, "OK\n") < 0) {

        return -1;
    }

    return 1;
}


// 배달 주문 확정
int confirm_order(int sock, int client_id,
    Cart* cart) {

    char message[128];

    int current_order_number;

    int total_price = 0;

    // 1. 장바구니 확인
    if (cart->count == 0) {

        printf("[클라이언트 %d] 장바구니가 비어 있습니다.\n",
            client_id);

        send_all(sock, "ERROR\n");

        return -1;
    }

    // 2. 최종 주문 금액 계산
    for (int i = 0; i < cart->count; i++) {

        total_price += cart->sandwiches[i].price;
    }

    // 3. DB 서버에 주문번호 발급 요청
    current_order_number =
        request_order_number(client_id);

    if (current_order_number < 0) {

        printf("[클라이언트 %d] 주문번호 발급 실패\n",
            client_id);

        send_all(sock, "ERROR\n");

        return -1;
    }

    // 4. 주문번호를 클라이언트에 전송
    snprintf(message, sizeof(message),
        "ORDER|%d\n", current_order_number);

    if (send_all(sock, message) < 0) {

        return -1;
    }

    printf("\n[클라이언트 %d] ========== 주문 완료 ==========\n"
        "[클라이언트 %d] 주문번호: %d\n"
        "[클라이언트 %d] 총 주문 수량: %d개\n"
        "[클라이언트 %d] 총 주문 금액: %d원\n"
        "[클라이언트 %d] ===============================\n",
        client_id,
        client_id, current_order_number,
        client_id, cart->count,
        client_id, total_price,
        client_id);

    // 5. 주문 완료 후 장바구니 초기화
    memset(cart, 0, sizeof(Cart));

    printf("[클라이언트 %d] 장바구니 초기화 완료\n",
        client_id);

    return 1;
}


// DB 서버에서 메뉴 이름 및 가격 읽기
int load_price_file(int client_id,
    const char* filename, Menu menus[]) {

    int db_sock;

    char line[1024];

    char name[128];

    int price;

    int count = 0;

    // 1. DB 서버에 파일 요청
    db_sock = request_db_file(filename);

    if (db_sock < 0) {

        return -1;
    }

    // 2. 파일 내용을 한 줄씩 수신
    while (receive_line(db_sock,
        line, sizeof(line)) > 0) {

        if (strcmp(line, "ERROR") == 0) {

            close(db_sock);

            return -1;
        }

        if (strcmp(line, "END") == 0) {

            close(db_sock);

            return count;
        }

        // 메뉴 이름과 가격 분리
        if (count < MAX_MENU &&
            sscanf(line, "%127[^|]|%d",
                name, &price) == 2) {

            strcpy(menus[count].name, name);

            menus[count].price = price;

            count++;
        }
    }

    printf("[클라이언트 %d] DB 파일 수신 실패\n",
        client_id);

    close(db_sock);

    return -1;
}


// DB 서버에서 해당 옵션 목록 읽기
int load_option_file(int client_id,
    const char* section, char names[][128]) {

    int db_sock;

    char line[1024];

    int count = 0;

    int section_found = 0;

    // 1. DB 서버에 옵션 파일 요청
    db_sock = request_db_file("option.txt");

    if (db_sock < 0) {

        return -1;
    }

    // 2. 옵션 파일 내용 수신
    while (receive_line(db_sock,
        line, sizeof(line)) > 0) {

        if (strcmp(line, "ERROR") == 0) {

            close(db_sock);

            return -1;
        }

        if (strcmp(line, "END") == 0) {

            close(db_sock);

            return count;
        }

        // 원하는 옵션 항목 시작
        if (strcmp(line, section) == 0) {

            section_found = 1;
        }

        // 다른 옵션 항목 시작
        else if (line[0] == '[') {

            section_found = 0;
        }

        // 옵션 이름 저장
        else if (section_found &&
            strlen(line) > 0 &&
            strlen(line) < sizeof(names[0]) &&
            count < MAX_MENU) {

            strcpy(names[count], line);

            count++;
        }
    }

    printf("[클라이언트 %d] DB 옵션 수신 실패\n",
        client_id);

    close(db_sock);

    return -1;
}
