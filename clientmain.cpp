// clientmain.cpp
// UDP binary client for Lab1b — works with the provided protocol.h

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <cstdint>

#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <netdb.h>
#include <sys/time.h>

#include "protocol.h"

#define TIMEOUT_SEC 2
#define MAX_RETRIES 3
#define BUFSIZE 2048

static const char *arith_name(int code) {
    switch (code) {
        case 1: return "add";
        case 2: return "sub";
        case 3: return "mul";
        case 4: return "div";
        case 5: return "fadd";
        case 6: return "fsub";
        case 7: return "fmul";
        case 8: return "fdiv";
        default: return "unknown";
    }
}

static void print_error_wrong_size_and_exit() {
    printf("ERROR WRONG SIZE OR INCORRECT PROTOCOL\n");
    fflush(stdout);
    exit(1);
}

static int parse_hostport(const char *arg, char *host, size_t hostlen, char *port, size_t portlen) {
    if (!arg || !host || !port) return -1;
    if (arg[0] == '[') {
        // expect [ipv6]:port
        const char *p = strstr(arg, "]:");
        if (!p) return -1;
        size_t hlen = (size_t)(p - (arg + 1));
        if (hlen >= hostlen) return -1;
        memcpy(host, arg + 1, hlen);
        host[hlen] = '\0';
        strncpy(port, p + 2, portlen - 1);
        port[portlen - 1] = '\0';
        return 0;
    } else {
        const char *p = strrchr(arg, ':');
        if (!p) return -1;
        size_t hlen = (size_t)(p - arg);
        if (hlen >= hostlen) return -1;
        memcpy(host, arg, hlen);
        host[hlen] = '\0';
        strncpy(port, p + 1, portlen - 1);
        port[portlen - 1] = '\0';
        return 0;
    }
}

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <host:port>    (supports [ipv6]:port)\n", argv[0]);
        return 1;
    }

    char host[256], port[32];
    if (parse_hostport(argv[1], host, sizeof(host), port, sizeof(port)) != 0) {
        fprintf(stderr, "Invalid address format. Use host:port or [ipv6]:port\n");
        return 1;
    }

    printf("Host %s, and port %s.\n", host, port);
    fflush(stdout);

    // Resolve server address (allow IPv4/IPv6)
    struct addrinfo hints, *res = NULL, *rp;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;

    int rc = getaddrinfo(host, port, &hints, &res);
    if (rc != 0) {
        // resolution issue
        fprintf(stderr, "ERROR: RESOLVE ISSUE\n");
        return 1;
    }

    int sock = -1;
    struct sockaddr_storage servaddr;
    socklen_t servlen = 0;
    for (rp = res; rp != NULL; rp = rp->ai_next) {
        sock = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (sock < 0) continue;
        memset(&servaddr, 0, sizeof(servaddr));
        memcpy(&servaddr, rp->ai_addr, rp->ai_addrlen);
        servlen = (socklen_t)rp->ai_addrlen;
        break;
    }
    if (sock < 0) {
        freeaddrinfo(res);
        printf("ERROR: CANT CONNECT TO %s\n", host);
        return 1;
    }

    // set recv timeout
    struct timeval tv;
    tv.tv_sec = TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));

    // 1) Send initial calcMessage (client -> server)
    struct calcMessage hello;
    memset(&hello, 0, sizeof(hello));
    hello.type = htons(22);            // client-to-server, binary (per spec)
    hello.message = htonl(0);
    hello.protocol = htons(17);        // UDP
    hello.major_version = htons(1);
    hello.minor_version = htons(0);

    ssize_t recvlen = -1;
    unsigned char inbuf[BUFSIZE];
    int attempt;

    for (attempt = 0; attempt < MAX_RETRIES; ++attempt) {
        ssize_t sent = sendto(sock, &hello, sizeof(hello), 0,
                              (struct sockaddr*)&servaddr, servlen);
        (void)sent; // ignore send error here; will try to recv and timeout

        recvlen = recvfrom(sock, inbuf, sizeof(inbuf), 0, NULL, NULL);
        if (recvlen < 0) {
            if (errno == EWOULDBLOCK || errno == EAGAIN) {
                // timeout, retry
                continue;
            } else {
                // other error
                perror("recvfrom");
                close(sock);
                freeaddrinfo(res);
                return 1;
            }
        }
        // got something -> break
        break;
    }

    if (recvlen < 0) {
        // no response after retries
        printf("No response from server\n");
        close(sock);
        freeaddrinfo(res);
        return 1;
    }

    // Process initial response: either calcMessage (NOT OK) or calcProtocol (assignment)
    if ((size_t)recvlen == sizeof(struct calcMessage)) {
        struct calcMessage cm;
        memcpy(&cm, inbuf, sizeof(cm));
        uint16_t cm_type = ntohs(cm.type);
        uint32_t cm_message = ntohl(cm.message);
        uint16_t cm_proto = ntohs(cm.protocol);
        uint16_t cm_maj = ntohs(cm.major_version);
        uint16_t cm_min = ntohs(cm.minor_version);

        // server responded with calcMessage: if message==2 -> NOT OK
        if (cm_message == 2) {
            printf("Server replied NOT OK\n");
            fflush(stdout);
            close(sock);
            freeaddrinfo(res);
            return 0;
        } else {
            // Unexpected calcMessage content
            print_error_wrong_size_and_exit();
        }
    } else if ((size_t)recvlen == sizeof(struct calcProtocol)) {
        struct calcProtocol task;
        memcpy(&task, inbuf, sizeof(task));

        // extract fields (network->host where needed)
        uint16_t t_type = ntohs(task.type);
        uint16_t t_maj  = ntohs(task.major_version);
        uint16_t t_min  = ntohs(task.minor_version);
        uint32_t t_id   = ntohl(task.id);
        uint32_t t_arith= ntohl(task.arith);
        int32_t  t_in1  = (int32_t) ntohl((uint32_t)task.inValue1);
        int32_t  t_in2  = (int32_t) ntohl((uint32_t)task.inValue2);
        // inResult may be unused from server
        // doubles are used as-is
        double t_f1 = task.flValue1;
        double t_f2 = task.flValue2;

        // Validate version and type
        if (t_type != 1 || t_maj != 1 || t_min != 0) {
            print_error_wrong_size_and_exit();
        }

        // Print ASSIGNMENT line
        if (t_arith >= 1 && t_arith <= 4) {
            printf("ASSIGNMENT: %s %d %d\n", arith_name((int)t_arith), t_in1, t_in2);
        } else if (t_arith >= 5 && t_arith <= 8) {
            char b1[64], b2[64];
            snprintf(b1, sizeof(b1), "%8.8g", t_f1);
            snprintf(b2, sizeof(b2), "%8.8g", t_f2);
            printf("ASSIGNMENT: %s %s %s\n", arith_name((int)t_arith), b1, b2);
        } else {
            print_error_wrong_size_and_exit();
        }
        fflush(stdout);

        // Compute result
        int is_float = (t_arith >= 5 && t_arith <= 8) ? 1 : 0;
        int32_t out_int = 0;
        double out_double = 0.0;

        if (!is_float) {
            if (t_arith == 1) out_int = t_in1 + t_in2;
            else if (t_arith == 2) out_int = t_in1 - t_in2;
            else if (t_arith == 3) out_int = t_in1 * t_in2;
            else if (t_arith == 4) {
                if (t_in2 == 0) out_int = 0;
                else out_int = t_in1 / t_in2; // truncated
            }
        } else {
            if (t_arith == 5) out_double = t_f1 + t_f2;
            else if (t_arith == 6) out_double = t_f1 - t_f2;
            else if (t_arith == 7) out_double = t_f1 * t_f2;
            else if (t_arith == 8) {
                if (t_f2 == 0.0) out_double = 0.0;
                else out_double = t_f1 / t_f2;
            }
        }

        // Prepare reply calcProtocol (client -> server)
        struct calcProtocol reply;
        memset(&reply, 0, sizeof(reply));
        reply.type = htons(2);               // client->server (calcProtocol)
        reply.major_version = htons(1);
        reply.minor_version = htons(0);
        reply.id = htonl(t_id);
        reply.arith = htonl(t_arith);

        // preserve original operands in reply
        reply.inValue1 = htonl(t_in1);
        reply.inValue2 = htonl(t_in2);
        if (!is_float) {
            reply.inResult = htonl(out_int);
            // double fields left zero
        } else {
            // copy doubles as-is (spec: no nto/hton for doubles)
            reply.flValue1 = t_f1;
            reply.flValue2 = t_f2;
            reply.flResult = out_double;
            // integer fields may be left as above
        }

        // Send reply with retransmit and wait for final calcMessage
        ssize_t final_recv = -1;
        unsigned char final_buf[BUFSIZE];
        int final_attempt;
        for (final_attempt = 0; final_attempt < MAX_RETRIES; ++final_attempt) {
            ssize_t sent = sendto(sock, &reply, sizeof(reply), 0,
                                  (struct sockaddr*)&servaddr, servlen);
            (void)sent;
            final_recv = recvfrom(sock, final_buf, sizeof(final_buf), 0, NULL, NULL);
            if (final_recv < 0) {
                if (errno == EWOULDBLOCK || errno == EAGAIN) {
                    // timeout -> retry
                    continue;
                } else {
                    perror("recvfrom");
                    close(sock);
                    freeaddrinfo(res);
                    return 1;
                }
            }
            // got something, break
            break;
        }

        if (final_recv < 0) {
            printf("No response from server after sending result\n");
            close(sock);
            freeaddrinfo(res);
            return 1;
        }

        // validate the final message
        if ((size_t)final_recv != sizeof(struct calcMessage)) {
            print_error_wrong_size_and_exit();
        }
        struct calcMessage finalmsg;
        memcpy(&finalmsg, final_buf, sizeof(finalmsg));
        uint16_t fm_type = ntohs(finalmsg.type);
        uint32_t fm_message = ntohl(finalmsg.message);
        // final message should be calcMessage and message==1 -> OK else 2 -> NOT OK
        if (fm_message == 1) {
            if (!is_float) {
                printf("OK (myresult=%d)\n", out_int);
            } else {
                char outbuf[64];
                snprintf(outbuf, sizeof(outbuf), "%8.8g", out_double);
                printf("OK (myresult=%s)\n", outbuf);
            }
        } else {
            if (!is_float) {
                printf("NOT OK (myresult=%d)\n", out_int);
            } else {
                char outbuf[64];
                snprintf(outbuf, sizeof(outbuf), "%8.8g", out_double);
                printf("NOT OK (myresult=%s)\n", outbuf);
            }
        }
        fflush(stdout);
    } else {
        // Unexpected size -> error
        print_error_wrong_size_and_exit();
    }

    close(sock);
    freeaddrinfo(res);
    return 0;
}