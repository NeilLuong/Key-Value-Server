#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/ip.h>

// Simple benchmarking client: sends set/get/del loops and reports throughput/latency.

static void msg(const char *m) { fprintf(stderr, "%s\n", m); }

static void die(const char *m) {
    int err = errno;
    fprintf(stderr, "[%d] %s\n", err, m);
    abort();
}

static int32_t read_full(int fd, char *buf, size_t n) {
    while (n > 0) {
        ssize_t rv = read(fd, buf, n);
        if (rv <= 0) {
            return -1; // error or unexpected EOF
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
            return -1; // error
        }
        assert((size_t)rv <= n);
        n -= (size_t)rv;
        buf += rv;
    }
    return 0;
}

const size_t k_max_msg = 4096;

static uint64_t now_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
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

struct Reply {
    uint32_t code = 0;
    std::string data;
};

struct Stats {
    uint64_t total = 0;
    uint64_t cmd_set = 0;
    uint64_t cmd_get = 0;
    uint64_t cmd_del = 0;
    uint64_t res_ok = 0;
    uint64_t res_err = 0;
    uint64_t res_nx = 0;
    uint64_t io_errors = 0;
    std::vector<double> lats_ns;
    double lat_sum_ns = 0.0;
};

static int32_t read_res(int fd, Reply &out) {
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
        msg("too long");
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

static bool do_cmd(int fd, const std::vector<std::string> &cmd, const char *label, bool verbose, Stats &stats) {
    uint64_t t0 = now_ns();
    Reply rep = {};
    if (send_req(fd, cmd) || read_res(fd, rep)) {
        stats.io_errors++;
        return false;
    }
    uint64_t t1 = now_ns();

    stats.total++;
    if (label[0] == 's') stats.cmd_set++;
    else if (label[0] == 'g') stats.cmd_get++;
    else stats.cmd_del++;

    if (rep.code == 0) stats.res_ok++;
    else if (rep.code == 2) stats.res_nx++;
    else stats.res_err++;

    double dt = (double)(t1 - t0);
    stats.lats_ns.push_back(dt);
    stats.lat_sum_ns += dt;

    if (verbose) {
        fprintf(stdout, "%s response: code=%u data='%s'\n", label, rep.code, rep.data.c_str());
    }
    return true;
}

static double pct(const std::vector<double> &vals, double p) {
    if (vals.empty()) return 0.0;
    double idx = (p / 100.0) * (vals.size() - 1);
    size_t i = (size_t)idx;
    size_t j = std::min(i + 1, vals.size() - 1);
    double frac = idx - i;
    return vals[i] * (1.0 - frac) + vals[j] * frac;
}

int main(int argc, char **argv) {
    double duration_sec = 5.0;
    bool verbose = false;
    bool explain = true;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--verbose") {
            verbose = true;
        } else if (a.rfind("--duration=", 0) == 0) {
            duration_sec = atof(a.c_str() + 11);
        } else if (a == "--duration" && i + 1 < argc) {
            duration_sec = atof(argv[++i]);
        } else if (a == "--no-explain") {
            explain = false;
        }
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        die("socket()");
    }

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(1234);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rv = connect(fd, (const struct sockaddr *)&addr, sizeof(addr));
    if (rv) {
        die("connect");
    }

    Stats stats = {};
    uint64_t key_counter = 0;
    uint64_t t_start = now_ns();
    uint64_t t_end = t_start + (uint64_t)(duration_sec * 1e9);

    while (now_ns() < t_end) {
        std::string key = "k" + std::to_string(key_counter);
        std::string val = "v" + std::to_string(key_counter);

        do_cmd(fd, {"set", key, val}, "set", verbose, stats);
        do_cmd(fd, {"get", key}, "get", verbose, stats);
        do_cmd(fd, {"del", key}, "del", verbose, stats);

        key_counter++;
    }

    close(fd);

    if (stats.total == 0) {
        printf("No operations performed.\n");
        return 0;
    }

    std::vector<double> lats = stats.lats_ns;
    std::sort(lats.begin(), lats.end());
    double dur_ns = (double)(now_ns() - t_start);
    double dur_s = dur_ns / 1e9;

    double p50 = pct(lats, 50.0) / 1000.0;
    double p95 = pct(lats, 95.0) / 1000.0;
    double p99 = pct(lats, 99.0) / 1000.0;
    double lat_min = lats.front() / 1000.0;
    double lat_max = lats.back() / 1000.0;
    double lat_avg = (stats.lat_sum_ns / stats.total) / 1000.0;
    double ops_per_sec = stats.total / dur_s;

    printf("--- benchmark ---\n");
    printf("duration: %.3f s\n", dur_s);
    printf("ops: %llu (set %llu, get %llu, del %llu)\n",
           (unsigned long long)stats.total,
           (unsigned long long)stats.cmd_set,
           (unsigned long long)stats.cmd_get,
           (unsigned long long)stats.cmd_del);
    printf("throughput: %.2f ops/s\n", ops_per_sec);
    printf("responses: ok %llu, nx %llu, err %llu, io_err %llu\n",
           (unsigned long long)stats.res_ok,
           (unsigned long long)stats.res_nx,
           (unsigned long long)stats.res_err,
           (unsigned long long)stats.io_errors);
    printf("latency us: p50 %.2f, p95 %.2f, p99 %.2f, avg %.2f, min %.2f, max %.2f\n",
           p50, p95, p99, lat_avg, lat_min, lat_max);

    if (explain) {
        printf("notes: ops/s is overall throughput; higher is better. On a simple in-memory key-value server on localhost, tens of thousands to a few hundred thousand ops/s on one core is typical; lower values can indicate network or CPU limits.\n");
        printf("notes: p50/p95/p99 are latency percentiles (50th/95th/99th). For local in-memory lookups, single-digit to low-double-digit microseconds are common; higher tails suggest queuing or syscalls stalling.\n");
    }

    if (verbose) {
        printf("(verbose) tested keys: %llu\n", (unsigned long long)key_counter);
    }

    return 0;
}

struct Node {
    int value;
    Node* next = nullptr;  // intrusive link
    Node* prev = nullptr;
};

struct data {
    Node* node;
};
