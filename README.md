# Kubernetes 기반 서브웨이 주문 시스템

TCP 소켓 통신과 멀티스레드를 활용한 서브웨이 주문 및 Kubernetes 기반 분산 서버 시스템입니다.

사용자는 샌드위치와 세부 옵션을 선택하고 장바구니 조회, 메뉴 삭제 및 배달 주문을 진행할 수 있으며, 주문 서버와 DB 서버는 TCP 소켓 통신을 통해 메뉴 정보와 주문번호를 처리합니다.

단순한 클라이언트-서버 프로그램 구현에서 끝내지 않고 Docker와 Kubernetes를 활용하여 다수의 사용자가 동시에 접속할 수 있는 서버 환경을 구축하고, 동시성 제어 및 데이터 영속성을 구현하기 위해 진행한 프로젝트입니다.

---

## Tech Stack

### Network & System
- C
- TCP/IP Socket Programming
- POSIX Threads (pthread)
- Thread Pool
- Mutex
- Condition Variable

### Infrastructure
- Docker
- Kubernetes
- kubeadm
- containerd
- Calico
- VMware Workstation
- Ubuntu

### Storage
- File-based Storage
- PersistentVolume (PV)
- PersistentVolumeClaim (PVC)

### Development
- GCC
- Makefile
- Git / GitHub

---

## 주요 기능

### 사용자
- 샌드위치 메뉴 조회 및 선택
- 빵, 치즈, 야채, 소스 및 추가 메뉴 선택
- 사용자별 장바구니 관리
- 장바구니 내 메뉴 추가 및 삭제
- 주문 수량 및 결제 금액 조회
- 배달 주소 입력 및 결제 시뮬레이션
- 주문번호 발급 및 영수증 출력

### 네트워크 프로그래밍
- TCP 기반 클라이언트-서버 통신
- 주문 서버와 DB 서버 간 TCP 소켓 통신
- 사용자 요청에 따른 메뉴 및 주문 정보 처리
- 요청 단위의 DB 서버 연결 및 종료
- 사용자별 독립적인 장바구니 관리
- 데이터 송수신 및 연결 오류 처리

### 멀티스레드 및 동시성 제어
- Thread Pool 기반 다중 사용자 요청 처리
- 요청 대기열을 활용한 연결 관리
- 주문 서버별 3개의 작업 스레드 구성
- DB 서버 내 3개의 작업 스레드 구성
- Mutex를 활용한 공유 자원 접근 제어
- Condition Variable을 활용한 스레드 동기화
- 동시 주문 시 주문번호 중복 발급 방지

### 컨테이너 및 인프라
- Docker 기반 주문 서버 및 DB 서버 컨테이너 구성
- kubeadm 기반 Kubernetes 클러스터 구축
- Control Plane 및 Worker Node 구성
- Deployment 기반 주문 서버 및 DB 서버 관리
- 주문 서버 Pod 3개를 활용한 연결 분산
- NodePort를 통한 클라이언트 접속
- ClusterIP를 통한 내부 서버 간 통신
- Calico 기반 Pod 네트워크 구성

### 데이터 저장 및 영속성
- 텍스트 파일 기반 메뉴 및 옵션 데이터 관리
- 파일 기반 주문번호 저장 및 관리
- PV 및 PVC를 활용한 영구 저장소 구성
- DB 서버 Pod 재생성 시 주문번호 데이터 유지
- 임시 파일 및 파일 이름 변경을 활용한 주문번호 갱신

---

## 시스템 구조도

```mermaid
flowchart TB

    subgraph CLIENT["Client"]
        direction LR
        C1["Client 1"]
        C2["Client 2"]
        C3["Client 3"]
    end

    subgraph K8S["Kubernetes Cluster"]

        subgraph MASTER["VM 2 - Control Plane"]
            direction LR
            API["API Server"]
            SCH["Scheduler"]
            CM["Controller Manager"]
            ETCD["etcd"]
        end

        subgraph WORKER["VM 1 - Worker Node"]

            NS["Server Service - NodePort<br/>TCP 30080 → 5000"]

            subgraph SERVERS["Order Server Deployment"]
                direction LR
                S1["Server Pod 1<br/>server.c<br/>Thread Pool<br/>T1 · T2 · T3"]
                S2["Server Pod 2<br/>server.c<br/>Thread Pool<br/>T1 · T2 · T3"]
                S3["Server Pod 3<br/>server.c<br/>Thread Pool<br/>T1 · T2 · T3"]
            end

            DS["DB Service - ClusterIP<br/>TCP 6000"]

            subgraph DB["DB Server Pod"]
                direction TB
                TP["db_server.c<br/>Thread Pool<br/>T1 · T2 · T3"]

                MENU["메뉴 및 옵션 조회<br/>menu.txt<br/>option.txt<br/>extra.txt"]

                LOCK["Mutex Lock - 임계 영역<br/>기존 주문번호 읽기<br/>주문번호 + 1<br/>주문번호 저장"]

                TP <--> MENU
                TP <--> LOCK
            end

            subgraph STORAGE["Persistent Storage"]
                PVC["PersistentVolumeClaim"]
                PV["PersistentVolume<br/>1Gi"]
                FILE["order_number.txt"]

                PVC <--> PV
                PV --- FILE
            end

            NS <--> S1
            NS <--> S2
            NS <--> S3

            S1 <--> DS
            S2 <--> DS
            S3 <--> DS

            DS <--> TP
            LOCK <--> PVC

        end

        MASTER -.->|클러스터 관리| WORKER

    end

    C1 <-->|TCP/IP| NS
    C2 <-->|TCP/IP| NS
    C3 <-->|TCP/IP| NS

    style CLIENT fill:#FCE8E8,stroke:#B84444,color:#222222
    style K8S fill:#EAF1FB,stroke:#4778B5,color:#222222
    style MASTER fill:#EDE4F7,stroke:#7653A6,color:#222222
    style WORKER fill:#EFF6E8,stroke:#59843C,color:#222222
    style SERVERS fill:#DDECCF,stroke:#59843C,color:#222222
    style DB fill:#DDECCF,stroke:#59843C,color:#222222
    style STORAGE fill:#FFF4D6,stroke:#C6A04C,color:#222222

    classDef client fill:#F4CDCD,stroke:#B84444,color:#222222
    classDef master fill:#DCD0ED,stroke:#7653A6,color:#222222
    classDef server fill:#D5E8C4,stroke:#59843C,color:#222222
    classDef storage fill:#F5E4AD,stroke:#C6A04C,color:#222222

    class C1,C2,C3 client
    class API,SCH,CM,ETCD master
    class NS,S1,S2,S3,DS,TP,MENU server
    class LOCK,PVC,PV,FILE storage
```

---

## 프로젝트 구조

```text
subway-order-system
├── client.c
├── server.c
├── db_server.c
├── makefile
│
├── menu.txt
├── option.txt
├── extra.txt
│
├── Dockerfile.server
├── Dockerfile.db
│
├── kubernetes
│   ├── custom-resources.yaml
│   ├── db.yaml
│   ├── server.yaml
│   └── storage.yaml
│
├── .gitignore
└── README.md
```

---

## Kubernetes Infrastructure

### Kubernetes 클러스터 구성

| 구분 | 구성 |
|---|---|
| Virtual Machine | 2개 |
| Control Plane | 1개 |
| Worker Node | 1개 |
| 주문 서버 Pod | 3개 |
| DB 서버 Pod | 1개 |
| Container Runtime | containerd |
| Bootstrap Tool | kubeadm |
| CNI | Calico |
| Pod Network CIDR | 10.244.0.0/16 |

### 서버 및 네트워크 구성

| 구분 | 주문 서버 | DB 서버 |
|---|---|---|
| Deployment | subway-server | subway-db |
| Replicas | 3 | 1 |
| Docker Image | subway-server:v1 | subway-db:v1 |
| Service | server-service | db-service |
| Service Type | NodePort | ClusterIP |
| Container Port | 5000 | 6000 |
| NodePort | 30080 | - |
| 작업 스레드 | Pod당 3개 | Pod당 3개 |

### 영구 저장소 구성

| 구분 | 구성 |
|---|---|
| PersistentVolume | subway-db-pv |
| PersistentVolumeClaim | subway-db-pvc |
| Storage Capacity | 1Gi |
| Access Mode | ReadWriteOnce |
| Reclaim Policy | Retain |
| Local Storage Path | /mnt/subway-db |
| Container Mount Path | /data |
| 저장 데이터 | order_number.txt |

---

## Project Preview

### 프로그램 실행 화면
<img width="48%" alt="image" src="https://github.com/user-attachments/assets/efde8ea1-bf91-43f1-af92-01fa91a53ed3" />

