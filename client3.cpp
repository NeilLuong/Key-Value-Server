#include <stdio.h>
#include <sys/socket.h>
#include <errno.h>
#include <stdlib.h>
#include <netinet/ip.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <string.h>
#include <time.h>

const size_t k_max_msg = 8192;

static void msg(const char *m) {
    fprintf(stderr, "%s\n", m);
}

static int32_t read_full(int fd, char *buf, size_t n) {
    while (n > 0) {
        ssize_t rv = read(fd, buf, n);
        if (rv < 0) {
            return rv;
        }
        n -= rv;
        buf += rv;
    }
    return 0;
}

static int32_t write_all(int fd, char *buf, size_t n) {
    while (n > 0) {
        ssize_t rv = write(fd, buf, n);
        if (rv < 0) {
            return rv;
        }
        n -= rv;
        buf += rv;
    }
    return 0;
}

static void die(const char *m) {
    int err = errno;
    fprintf(stderr, "[%d] %s\n", err, m);
    abort();
}

static int32_t send_request(int connfd, const char *text) {
    char wbuf[4 + k_max_msg];
    size_t msg_length = strlen(text);
    memcpy(wbuf, &msg_length, 4);
    memcpy(&wbuf[4], text, msg_length);

    int rv = write_all(connfd, wbuf, 4 + msg_length);
    if (rv < 0) {
        msg("Write to server failed");
        return rv;
    }

    char rbuf[4 + k_max_msg];
    rv = read_full(connfd, rbuf, 4);
    if (rv < 0) {
        msg("read from server failed");
        return rv;
    }

    uint32_t len = 0;
    memcpy(&len, rbuf, 4);
    if (len > k_max_msg) {
        msg("message too long");
        return -1;
    }
    rv = read_full(connfd, &rbuf[4], len);
    if (rv < 0) {
        msg("read from server failed");
        return rv;
    }

    rbuf[4 + len] = '\0';
    printf("Server said: %s\n", &rbuf[4]);
    return 0;
}

static void random_msg(char *out, size_t max_len) {
    // generate a random string length between 4 and max_len (inclusive)
    size_t len = 4 + (rand() % (int)(max_len - 3));
    for (size_t i = 0; i < len; i++) {
        out[i] = (char)('a' + (rand() % 26));
    }
    out[len] = '\0';
}

int main() {
    printf("Client3 is running...\n");

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        die("socket() error");
    }

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(1234);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    int rv = connect(fd, (const sockaddr *)&addr, sizeof(addr));
    if (rv < 0) {
        die("connect() error");
    }

    srand((unsigned)time(NULL));

    int count = 1;
    char msg_buf[128];
    while (1) {
        random_msg(msg_buf, sizeof(msg_buf) - 1);
        printf("Sending #%d: %s\n", count, msg_buf);
        rv = send_request(fd, msg_buf);
        if (rv < 0) {
            die("send_request failed");
        }
        count++;
        sleep(3);
    }

    close(fd);
    return 0;
}
