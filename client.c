#define _XOPEN_SOURCE 700

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <locale.h>
#include <wchar.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <errno.h>

#define PORT 5000
#define SERVER_IP "127.0.0.1"

#define MAX_MENU 100
#define MAX_LINE 8192

typedef struct {
    char names[MAX_MENU][128];
    int prices[MAX_MENU];
    int count;
} MenuList;

int add_sandwich(int sock);
int cart_menu(int sock);
int delete_sandwich(int sock);
int delivery_order(int sock);

int select_menu(int sock);
int select_bread(int sock);
int select_cheese(int sock);
int select_vegetables(int sock, int excluded[]);
int select_sauce(int sock, int sauces[]);
int select_extra(int sock, int selected[]);

int get_text_width(const char *text);


// 메시지 전체 전송
int send_all(int sock, const char *message) {

    size_t total = 0;
    size_t length = strlen(message);

    while (total < length) {

        ssize_t sent = send(
            sock,
            message + total,
            length - total,
            0
        );

        if (sent < 0 && errno == EINTR)
            continue;

        if (sent <= 0)
            return -1;

        total += sent;
    }

    return 1;
}


// 메시지 한 줄 수신
int receive_line(int sock, char *buffer, int size) {

    int pos = 0;
    char ch;

    while (pos < size - 1) {

        ssize_t received = recv(sock, &ch, 1, 0);

        if (received < 0 && errno == EINTR)
            continue;

        if (received <= 0)
            return -1;

        if (ch == '\n') {

            buffer[pos] = '\0';

            return 1;
        }

        if (ch != '\r')
            buffer[pos++] = ch;
    }

    buffer[pos] = '\0';

    return -1;
}


// 사용자 입력 처리
int read_input(char *buffer, int size) {

    if (fgets(buffer, size, stdin) == NULL)
        return -1;

    if (strchr(buffer, '\n') == NULL) {

        int ch;

        while ((ch = getchar()) != '\n' &&
               ch != EOF);

        return 0;
    }

    buffer[strcspn(buffer, "\r\n")] = '\0';

    return 1;
}


// 선택 번호 입력
int read_choice(const char *prompt,
    int min, int max) {

    char input[128];
    char *end;
    long choice;

    while (1) {

        printf("%s", prompt);

        int result = read_input(
            input, sizeof(input));

        if (result < 0)
            return -1;

        if (result == 0) {

            printf("잘못된 번호입니다. 다시 입력하세요.\n");

            continue;
        }

        errno = 0;

        choice = strtol(input, &end, 10);

        if (errno == 0 &&
            end != input &&
            *end == '\0' &&
            choice >= min &&
            choice <= max) {

            return (int)choice;
        }

        printf("잘못된 번호입니다. 다시 입력하세요.\n");
    }
}


// 주문 및 결제 여부 입력
int read_answer(const char *prompt) {

    char answer[128];

    while (1) {

        printf("%s", prompt);

        int result = read_input(
            answer, sizeof(answer));

        if (result < 0)
            return 0;

        if (result == 1) {

            if (strcmp(answer, "Y") == 0 ||
                strcmp(answer, "y") == 0)
                return 1;

            if (strcmp(answer, "N") == 0 ||
                strcmp(answer, "n") == 0)
                return 0;
        }

        printf("Y 또는 N을 입력하세요.\n");
    }
}


// 서버에서 메뉴 및 옵션 목록 수신
int load_list(int sock,
    const char *filename,
    const char *section,
    int has_price,
    MenuList *list) {

    char request[256];
    char line[MAX_LINE];
    char name[128];

    int price;
    int section_found = section == NULL;

    memset(list, 0, sizeof(MenuList));

    snprintf(request, sizeof(request),
        "%s\n", filename);

    if (send_all(sock, request) < 0)
        return -1;

    while (receive_line(sock,
        line, sizeof(line)) > 0) {

        if (strcmp(line, "ERROR") == 0)
            return -1;

        if (strcmp(line, "END") == 0)
            return list->count;

        if (section != NULL &&
            line[0] == '[') {

            section_found =
                strcmp(line, section) == 0;

            continue;
        }

        if (!section_found ||
            line[0] == '\0' ||
            list->count >= MAX_MENU) {

            continue;
        }

        if (has_price) {

            if (sscanf(line,
                "%127[^|]|%d",
                name, &price) == 2) {

                strcpy(
                    list->names[list->count],
                    name
                );

                list->prices[list->count] = price;

                list->count++;
            }
        }

        else if (strlen(line) <
                 sizeof(list->names[0])) {

            strcpy(
                list->names[list->count],
                line
            );

            list->count++;
        }
    }

    return -1;
}


// 메뉴 목록 출력
void print_list(MenuList *list, int has_price) {

    if (has_price) {

        printf("번호  메뉴 이름%*s%7s\n",
            30 - get_text_width("메뉴 이름"),
            "", "가격");

        printf("-------------------------------------------\n");
    }

    for (int i = 0; i < list->count; i++) {

        if (has_price) {

            int space =
                30 - get_text_width(list->names[i]);

            if (space < 1)
                space = 1;

            printf("%2d    %s%*s%5d원\n",
                i + 1,
                list->names[i],
                space,
                "",
                list->prices[i]);
        }

        else {

            printf("%d. %s\n",
                i + 1, list->names[i]);
        }
    }
}


// 클라이언트 실행
int main(int argc, char **argv) {

    const char *host =
        argc > 1 ? argv[1] : SERVER_IP;

    char *end = NULL;

    long port =
        argc > 2 ? strtol(argv[2], &end, 10) : PORT;

    if (argc > 3 ||
        port < 1 ||
        port > 65535 ||
        (end && (*end || end == argv[2]))) {

        fprintf(stderr,
            "사용법: %s [서버 IPv4] [포트]\n",
            argv[0]);

        return 1;
    }

    int sock;
    int choice;
    int order_result;
    int cart_result;

    struct sockaddr_in server_addr;

    setlocale(LC_CTYPE, "");

    signal(SIGPIPE, SIG_IGN);

    // 1. 소켓 생성
    sock = socket(AF_INET, SOCK_STREAM, 0);

    if (sock < 0) {

        printf("소켓 생성 실패\n");

        return 1;
    }

    // 2. 서버 주소 설정
    memset(&server_addr, 0, sizeof(server_addr));

    server_addr.sin_family = AF_INET;

    server_addr.sin_port =
        htons((unsigned short)port);

    if (inet_pton(AF_INET, host,
        &server_addr.sin_addr) != 1) {

        printf("잘못된 IPv4 주소\n");

        close(sock);

        return 1;
    }

    // 3. 서버 연결
    if (connect(sock,
        (struct sockaddr *)&server_addr,
        sizeof(server_addr)) < 0) {

        printf("서버 연결 실패\n");

        close(sock);

        return 1;
    }

    printf("서버 연결 성공!\n");

    // 4. 메인 메뉴
    while (1) {

        printf("\n========== SUBWAY ==========\n");
        printf("1. 메뉴 주문\n");
        printf("2. 장바구니 조회\n");
        printf("0. 종료\n");
        printf("============================\n");

        choice = read_choice("선택: ", 0, 2);

        if (choice < 0)
            break;

        switch (choice) {

        case 1:

            order_result = add_sandwich(sock);

            if (order_result < 0) {

                printf("프로그램을 종료합니다.\n");

                close(sock);

                return 1;
            }

            if (order_result == 1) {

                cart_result = cart_menu(sock);

                if (cart_result < 0) {

                    printf("프로그램을 종료합니다.\n");

                    close(sock);

                    return 1;
                }
            }

            break;

        case 2:

            cart_result = cart_menu(sock);

            if (cart_result < 0) {

                printf("프로그램을 종료합니다.\n");

                close(sock);

                return 1;
            }

            break;

        case 0:

            send_all(sock, "QUIT\n");

            close(sock);

            printf("서브웨이 프로그램 종료\n");

            return 0;
        }
    }

    send_all(sock, "QUIT\n");

    close(sock);

    return 0;
}


// 샌드위치 메뉴 출력 및 선택
int select_menu(int sock) {

    MenuList list;

    if (load_list(sock,
        "menu.txt", NULL, 1, &list) <= 0) {

        printf("메뉴 목록 수신 실패\n");

        return -1;
    }

    printf("\n===== 샌드위치 메뉴 =====\n");

    print_list(&list, 1);

    printf("\n0. 주문 취소\n");

    int choice = read_choice(
        "\n샌드위치를 고르세요: ",
        0, list.count);

    if (choice > 0) {

        printf("%s 샌드위치를 선택했습니다.\n",
            list.names[choice - 1]);
    }

    return choice;
}


// 빵 메뉴 출력 및 선택
int select_bread(int sock) {

    MenuList list;

    if (load_list(sock,
        "option.txt", "[BREAD]",
        0, &list) <= 0) {

        printf("빵 목록 수신 실패\n");

        return -1;
    }

    printf("\n===== 빵 종류 =====\n");

    print_list(&list, 0);

    printf("\n0. 주문 취소\n");

    int choice = read_choice(
        "\n빵을 고르세요: ",
        0, list.count);

    if (choice > 0) {

        printf("%s 빵을 선택했습니다.\n",
            list.names[choice - 1]);
    }

    return choice;
}


// 치즈 메뉴 출력 및 선택
int select_cheese(int sock) {

    MenuList list;

    if (load_list(sock,
        "option.txt", "[CHEESE]",
        0, &list) <= 0) {

        printf("치즈 목록 수신 실패\n");

        return -1;
    }

    printf("\n===== 치즈 종류 =====\n");

    print_list(&list, 0);

    printf("\n0. 주문 취소\n");

    int choice = read_choice(
        "\n치즈를 고르세요: ",
        0, list.count);

    if (choice > 0) {

        printf("%s 치즈를 선택했습니다.\n",
            list.names[choice - 1]);
    }

    return choice;
}


// 야채 선택
int select_vegetables(int sock, int excluded[]) {

    MenuList list;

    int choice;
    int count = 0;

    if (load_list(sock,
        "option.txt", "[VEGETABLE]",
        0, &list) <= 0) {

        printf("야채 목록 수신 실패\n");

        return -1;
    }

    if (list.count > 8)
        list.count = 8;

    while (1) {

        printf("\n===== 야채 종류 =====\n");

        for (int i = 0; i < list.count; i++) {

            printf("%d. %s%s\n",
                i + 1,
                list.names[i],
                excluded[i] ? " (제외)" : "");
        }

        printf("0. 선택 완료\n");
        printf("9. 주문 취소\n");

        choice = read_choice(
            "\n제외할 야채를 선택하세요: ",
            0, 9);

        if (choice < 0 || choice == 9)
            return 0;

        if (choice == 0)
            break;

        if (choice > list.count) {

            printf("잘못된 번호입니다.\n");

            continue;
        }

        if (excluded[choice - 1]) {

            excluded[choice - 1] = 0;

            count--;

            printf("%s 야채를 다시 추가했습니다.\n",
                list.names[choice - 1]);
        }

        else {

            excluded[choice - 1] = 1;

            count++;

            printf("%s 야채를 제외했습니다.\n",
                list.names[choice - 1]);
        }
    }

    printf("제외한 야채: ");

    if (count == 0) {

        printf("없음");
    }

    else {

        int first = 1;

        for (int i = 0; i < list.count; i++) {

            if (excluded[i]) {

                printf("%s%s",
                    first ? "" : ", ",
                    list.names[i]);

                first = 0;
            }
        }
    }

    printf("\n");

    return 1;
}


// 소스 선택
int select_sauce(int sock, int sauces[]) {

    MenuList list;

    int count = 0;
    int choice;

    if (load_list(sock,
        "option.txt", "[SAUCE]",
        0, &list) <= 0) {

        printf("소스 목록 수신 실패\n");

        return -1;
    }

    if (list.count > 14)
        list.count = 14;

    while (1) {

        printf("\n===== 소스 종류 =====\n");

        for (int i = 0; i < list.count; i++) {

            int selected = 0;

            for (int j = 0; j < count; j++) {

                if (sauces[j] == i + 1)
                    selected = 1;
            }

            printf("%d. %s%s\n",
                i + 1,
                list.names[i],
                selected ? " (선택)" : "");
        }

        printf("0. 선택 완료\n");
        printf("15. 주문 취소\n");

        printf("선택한 소스: %d/3개\n", count);

        choice = read_choice(
            "\n소스를 선택하세요: ", 0, 15);

        if (choice < 0 || choice == 15)
            return 0;

        if (choice == 0)
            break;

        if (choice > list.count) {

            printf("잘못된 번호입니다.\n");

            continue;
        }

        int index = -1;

        for (int i = 0; i < count; i++) {

            if (sauces[i] == choice) {

                index = i;

                break;
            }
        }

        // 이미 선택한 소스는 선택 해제
        if (index >= 0) {

            for (int i = index;
                i < count - 1; i++) {

                sauces[i] = sauces[i + 1];
            }

            count--;

            sauces[count] = 0;

            printf("%s 소스 선택을 취소했습니다.\n",
                list.names[choice - 1]);

            continue;
        }

        if (count >= 3) {

            printf("소스는 최대 3개까지 선택할 수 있습니다.\n");

            continue;
        }

        sauces[count++] = choice;

        printf("%s 소스를 선택했습니다.\n",
            list.names[choice - 1]);
    }

    printf("선택한 소스: ");

    if (count == 0) {

        printf("없음");
    }

    else {

        for (int i = 0; i < count; i++) {

            printf("%s%s",
                i == 0 ? "" : ", ",
                list.names[sauces[i] - 1]);
        }
    }

    printf("\n");

    return 1;
}


// 추가 메뉴 선택
int select_extra(int sock, int selected[]) {

    MenuList list;

    int choice;

    if (load_list(sock,
        "extra.txt", NULL,
        1, &list) <= 0) {

        printf("추가 메뉴 목록 수신 실패\n");

        return -1;
    }

    if (list.count > 11)
        list.count = 11;

    while (1) {

        printf("\n===== 추가 메뉴 =====\n");

        for (int i = 0; i < list.count; i++) {

            printf("%2d. %s (%d원)%s\n",
                i + 1,
                list.names[i],
                list.prices[i],
                selected[i] ? " (선택)" : "");
        }

        printf("0. 선택 완료\n");
        printf("12. 주문 취소\n");

        choice = read_choice(
            "\n추가 메뉴를 선택하세요: ",
            0, 12);

        if (choice < 0 || choice == 12)
            return 0;

        if (choice == 0)
            break;

        if (choice > list.count) {

            printf("잘못된 번호입니다.\n");

            continue;
        }

        selected[choice - 1] =
            !selected[choice - 1];

        if (selected[choice - 1]) {

            printf("%s 메뉴를 추가했습니다.\n",
                list.names[choice - 1]);
        }

        else {

            printf("%s 메뉴 추가를 취소했습니다.\n",
                list.names[choice - 1]);
        }
    }

    printf("추가 메뉴: ");

    int first = 1;

    for (int i = 0; i < list.count; i++) {

        if (selected[i]) {

            printf("%s%s",
                first ? "" : ", ",
                list.names[i]);

            first = 0;
        }
    }

    if (first)
        printf("없음");

    printf("\n");

    return 1;
}


// 선택 번호 문자열 생성
void build_choices(char *buffer,
    size_t size, int choices[], int count,
    int is_flag) {

    size_t used = 0;

    buffer[0] = '\0';

    for (int i = 0; i < count; i++) {

        if (choices[i] == 0)
            continue;

        int value = is_flag ?
            i + 1 : choices[i];

        int written = snprintf(
            buffer + used,
            size - used,
            "%s%d",
            used == 0 ? "" : ",",
            value
        );

        if (written < 0 ||
            (size_t)written >= size - used)
            break;

        used += written;
    }

    if (used == 0)
        snprintf(buffer, size, "0");
}


// 주문 정보를 서버에 전송
int send_order_to_server(int sock,
    int menu_choice,
    int bread_choice,
    int cheese_choice,
    int excluded[],
    int sauces[],
    int selected[]) {

    char vegetables[128];
    char sauce_choices[128];
    char extras[128];

    char message[1024];
    char response[128];

    build_choices(vegetables,
        sizeof(vegetables),
        excluded, 8, 1);

    build_choices(sauce_choices,
        sizeof(sauce_choices),
        sauces, 3, 0);

    build_choices(extras,
        sizeof(extras),
        selected, 11, 1);

    snprintf(message, sizeof(message),
        "ADD|%d|%d|%d|%s|%s|%s\n",
        menu_choice,
        bread_choice,
        cheese_choice,
        vegetables,
        sauce_choices,
        extras);

    if (send_all(sock, message) < 0) {

        printf("주문 정보 전송 실패\n");

        return -1;
    }

    if (receive_line(sock,
        response, sizeof(response)) < 0) {

        printf("주문 결과 수신 실패\n");

        return -1;
    }

    if (strcmp(response, "OK") != 0) {

        printf("장바구니 추가 실패\n");

        return -1;
    }

    printf("\n장바구니에 메뉴를 담았습니다.\n");

    return 1;
}


// 샌드위치 주문
int add_sandwich(int sock) {

    int menu_choice;
    int bread_choice;
    int cheese_choice;

    int excluded[100] = { 0 };
    int sauces[3] = { 0 };
    int selected[100] = { 0 };

    int result;

    // 1. 샌드위치 선택
    menu_choice = select_menu(sock);

    if (menu_choice <= 0)
        return menu_choice;

    // 2. 빵 선택
    bread_choice = select_bread(sock);

    if (bread_choice <= 0)
        return bread_choice;

    // 3. 치즈 선택
    cheese_choice = select_cheese(sock);

    if (cheese_choice <= 0)
        return cheese_choice;

    // 4. 야채 선택
    result = select_vegetables(sock, excluded);

    if (result <= 0)
        return result;

    // 5. 소스 선택
    result = select_sauce(sock, sauces);

    if (result <= 0)
        return result;

    // 6. 추가 메뉴 선택
    result = select_extra(sock, selected);

    if (result <= 0)
        return result;

    // 7. 전체 주문 정보 전송
    return send_order_to_server(
        sock,
        menu_choice,
        bread_choice,
        cheese_choice,
        excluded,
        sauces,
        selected
    );
}


// 장바구니 내역 수신
int receive_cart(int sock,
    char *receipt,
    size_t receipt_size,
    int *total_count,
    int *total_price) {

    char line[MAX_LINE];

    size_t used = 0;

    *total_count = -1;
    *total_price = -1;

    receipt[0] = '\0';

    if (send_all(sock, "CART\n") < 0)
        return -1;

    while (receive_line(sock,
        line, sizeof(line)) > 0) {

        if (strcmp(line, "ERROR") == 0)
            return -1;

        if (strcmp(line, "END") == 0) {

            if (*total_count < 0 ||
                *total_price < 0)
                return -1;

            return 1;
        }

        if (strncmp(line,
            "총 주문 수량:",
            strlen("총 주문 수량:")) == 0) {

            sscanf(line + strlen("총 주문 수량:"),
                "%d", total_count);
        }

        if (strncmp(line,
            "총 주문 금액:",
            strlen("총 주문 금액:")) == 0) {

            sscanf(line + strlen("총 주문 금액:"),
                "%d", total_price);
        }

        size_t length = strlen(line);

        if (used + length + 2 > receipt_size)
            return -1;

        memcpy(receipt + used, line, length);

        used += length;

        receipt[used++] = '\n';

        receipt[used] = '\0';
    }

    return -1;
}


// 장바구니 조회
int cart_menu(int sock) {

    char receipt[524288];

    int total_count;
    int total_price;

    int choice;
    int result;

    while (1) {

        if (receive_cart(sock,
            receipt, sizeof(receipt),
            &total_count, &total_price) < 0) {

            printf("장바구니 내역 수신 실패\n");

            return -1;
        }

        printf("\n================ 장바구니 ================\n");

        printf("%s", receipt);

        printf("==========================================\n");

        printf("1. 메뉴 추가\n");
        printf("2. 메뉴 삭제\n");
        printf("3. 배달 주문하기\n");
        printf("0. 메인 메뉴로 돌아가기\n");

        choice = read_choice("\n선택: ", 0, 3);

        if (choice <= 0)
            return 0;

        if ((choice == 2 || choice == 3) &&
            total_count == 0) {

            printf("장바구니에 담긴 메뉴가 없습니다.\n");

            continue;
        }

        switch (choice) {

        case 1:

            result = add_sandwich(sock);

            if (result < 0)
                return -1;

            break;

        case 2:

            result = delete_sandwich(sock);

            if (result < 0)
                return -1;

            break;

        case 3:

            result = delivery_order(sock);

            if (result < 0)
                return -1;

            if (result == 1)
                return 1;

            break;
        }
    }
}


// 장바구니 메뉴 삭제
int delete_sandwich(int sock) {

    char line[MAX_LINE];
    char names[MAX_MENU][128];

    char message[128];
    char response[128];

    int count = 0;
    int end_received = 0;

    if (send_all(sock, "DELETE_LIST\n") < 0) {

        printf("메뉴 목록 요청 실패\n");

        return -1;
    }

    printf("\n========== 메뉴 삭제 ==========\n");

    // 삭제할 메뉴 목록 수신
    while (receive_line(sock,
        line, sizeof(line)) > 0) {

        if (strcmp(line, "ERROR") == 0)
            return -1;

        if (strcmp(line, "END") == 0) {

            end_received = 1;

            break;
        }

        if (count < MAX_MENU &&
            strlen(line) > 0 &&
            strlen(line) < sizeof(names[0])) {

            strcpy(names[count], line);

            printf("%d. %s\n", count + 1, line);

            count++;
        }
    }

    if (!end_received) {

        printf("메뉴 목록 수신 실패\n");

        return -1;
    }

    if (count == 0) {

        printf("장바구니에 담긴 메뉴가 없습니다.\n");

        return 0;
    }

    printf("\n0. 장바구니 돌아가기\n");

    printf("===============================\n");

    int choice = read_choice(
        "\n어떤 메뉴를 삭제하시겠습니까? ",
        0, count);

    if (choice <= 0)
        return 0;

    // 삭제할 메뉴 번호 전송
    snprintf(message, sizeof(message),
        "DELETE|%d\n", choice);

    if (send_all(sock, message) < 0) {

        printf("메뉴 삭제 요청 실패\n");

        return -1;
    }

    // 삭제 결과 수신
    if (receive_line(sock,
        response, sizeof(response)) < 0) {

        printf("메뉴 삭제 결과 수신 실패\n");

        return -1;
    }

    if (strcmp(response, "OK") != 0) {

        printf("메뉴 삭제에 실패했습니다.\n");

        return -1;
    }

    printf("\n%s 메뉴가 삭제되었습니다.\n",
        names[choice - 1]);

    return 1;
}


// 배달 주문
int delivery_order(int sock) {

    char address[256];
    char receipt[524288];
    char response[128];

    int total_count;
    int total_price;
    int order_number;

    char extra;

    // 1. 배달 주소 입력
    printf("\n========== 배달 주문 ==========\n");
    printf("배달 주소를 입력하세요.\n");
    printf("0. 장바구니 돌아가기\n");

    while (1) {

        printf("\n배달 주소: ");

        int result = read_input(
            address, sizeof(address));

        if (result < 0)
            return 0;

        if (result == 0 ||
            address[0] == '\0') {

            printf("배달 주소를 다시 입력하세요.\n");

            continue;
        }

        break;
    }

    if (strcmp(address, "0") == 0)
        return 0;

    // 2. 서버에서 주문 내역 수신
    if (receive_cart(sock,
        receipt, sizeof(receipt),
        &total_count, &total_price) < 0) {

        printf("주문 내역 수신 실패\n");

        return -1;
    }

    if (total_count == 0) {

        printf("장바구니에 담긴 메뉴가 없습니다.\n");

        return 0;
    }

    // 3. 최종 주문 정보 출력
    printf("\n================ 주문 확인 ================\n");

    printf("%s", receipt);

    printf("-------------------------------------------\n");

    printf("배달 주소: %s\n", address);

    printf("===========================================\n");

    // 4. 주문 여부 확인
    if (!read_answer(
        "\n주문하시겠습니까? (Y/N): ")) {

        printf("배달 주문을 취소했습니다.\n");

        return 0;
    }

    // 5. 결제 금액 출력
    printf("\n================ 결제 ================\n");

    printf("%d원을 결제해 주세요.\n",
        total_price);

    printf("======================================\n");

    // 6. 결제 여부 확인
    if (!read_answer(
        "\n결제하시겠습니까? (Y/N): ")) {

        printf("결제를 취소했습니다.\n");

        return 0;
    }

    // 7. 서버에 주문 확정 요청
    if (send_all(sock, "ORDER\n") < 0) {

        printf("주문 확정 요청 실패\n");

        return -1;
    }

    // 8. 주문번호 수신
    if (receive_line(sock,
        response, sizeof(response)) < 0) {

        printf("주문번호 수신 실패\n");

        return -1;
    }

    if (sscanf(response,
        "ORDER|%d%c",
        &order_number, &extra) != 1 ||
        order_number <= 0) {

        printf("주문 처리에 실패했습니다.\n");

        return -1;
    }

    // 9. 결제 완료 및 영수증 출력
    printf("\n결제가 완료되었습니다.\n");

    printf("주문번호: %d\n", order_number);

    printf("주문이 시작되었습니다.\n");

    printf("\n================= 영수증 =================\n");

    printf("주문번호: %d\n", order_number);

    printf("------------------------------------------\n");

    printf("%s", receipt);

    printf("------------------------------------------\n");

    printf("배달 주소: %s\n", address);

    printf("==========================================\n");

    return 1;
}


// 한글 문자열의 실제 터미널 출력 너비 계산
int get_text_width(const char *text) {

    wchar_t wide_text[256];

    size_t length = mbstowcs(
        wide_text,
        text,
        sizeof(wide_text) /
        sizeof(wide_text[0]) - 1
    );

    if (length == (size_t)-1)
        return strlen(text);

    wide_text[length] = L'\0';

    int width = wcswidth(wide_text, length);

    if (width < 0)
        return strlen(text);

    return width;
}
