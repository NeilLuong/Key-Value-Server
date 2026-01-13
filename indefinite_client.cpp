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
#include <assert.h>
#include <string>
#include <vector>

const size_t k_max_msg = 8192;

static void msg(const char *m) {
    fprintf(stderr, "%s\n", m);
}

static int32_t read_full(int fd, char *buf, size_t n) {
    while (n > 0) {
        ssize_t rv = read(fd, buf, n);
        if (rv <= 0) {
            return -1;
        }
        assert((size_t)rv <= n);
        n -= (size_t)rv;
        buf += rv;
    }
    return 0;
}

static int32_t write_all(int fd, const char *buf, size_t n) {
    while (n > 0) {
        ssize_t rv = write(fd, buf, n);
        if (rv <= 0) {
            return -1;
        }
        assert((size_t)rv <= n);
        n -= (size_t)rv;
        buf += rv;
    }
    return 0;
}

static void die(const char *m) {
    int err = errno;
    fprintf(stderr, "[%d] %s\n", err, m);
    abort();
}

static int32_t send_req(int fd, const std::vector<std::string> &cmd) {
    uint32_t len = 4;
    for (const std::string &s : cmd) {
        len += 4 + s.size();
    }
    if (len > k_max_msg) {
        return -1;
    }

    char wbuf[4 + k_max_msg];
    memcpy(&wbuf[0], &len, 4);
    uint32_t n = cmd.size();
    memcpy(&wbuf[4], &n, 4);
    size_t cur = 8;
    for (const std::string &s : cmd) {
        uint32_t p = (uint32_t)s.size();
        memcpy(&wbuf[cur], &p, 4);
        memcpy(&wbuf[cur + 4], s.data(), s.size());
        cur += 4 + s.size();
    }
    return write_all(fd, wbuf, 4 + len);
}

struct Response {
    uint32_t code = 0;
    std::string data;
};

static int32_t read_res(int fd, Response &out) {
    char rbuf[4 + k_max_msg];
    errno = 0;
    int32_t err = read_full(fd, rbuf, 4);
    if (err) {
        if (errno == 0) {
            msg("EOF");
        } else {
            msg("read() error");
        }
        return err;
    }

    uint32_t len = 0;
    memcpy(&len, rbuf, 4);
    if (len > k_max_msg) {
        msg("message too long");
        return -1;
    }

    err = read_full(fd, &rbuf[4], len);
    if (err) {
        msg("read() error");
        return err;
    }

    if (len < 4) {
        msg("bad response");
        return -1;
    }

    memcpy(&out.code, &rbuf[4], 4);
    out.data.assign(&rbuf[8], &rbuf[4 + len]);
    return 0;
}

static double now_sec() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main() {
    printf("Benchmark client is running...\n");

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

    const double duration_sec = 5.0;

    Response resp = {};
    if (send_req(fd, {"set", "bench-key", "bench-val"}) || read_res(fd, resp)) {
        die("initial set failed");
    }
    printf("init: code=%u data='%s'\n", resp.code, resp.data.c_str());

    int64_t sent = 0;
    double start = now_sec();
    while (true) {
        if (send_req(fd, {"get", "bench-key"}) || read_res(fd, resp)) {
            die("request failed");
        }
        sent++;
        printf("resp #%lld: code=%u data='%s'\n", (long long)sent, resp.code, resp.data.c_str());
        double t = now_sec();
        if (t - start >= duration_sec) {
            double rps = sent / (t - start);
            printf("Benchmark complete: %lld requests in %.3f sec (%.2f req/s)\n", (long long)sent, t - start, rps);
            break;
        }
    }

    close(fd);
    return 0;
}
