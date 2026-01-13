#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <string>
#include <vector>

struct Record {
    uint32_t id;
    std::string key;
    std::string val;
};

static void append_u8(std::string &out, uint8_t v) {
    out.push_back(static_cast<char>(v));
}

static void append_u32_le(std::string &out, uint32_t v) {
    char buf[4];
    memcpy(buf, &v, 4);
    out.append(buf, 4);
}

static void encode_tlv(const Record &r, std::string &out) {
    out.clear();
    // type=1 id, type=2 key, type=3 val
    append_u8(out, 1);
    append_u32_le(out, 4);
    append_u32_le(out, r.id);

    append_u8(out, 2);
    append_u32_le(out, static_cast<uint32_t>(r.key.size()));
    out.append(r.key);

    append_u8(out, 3);
    append_u32_le(out, static_cast<uint32_t>(r.val.size()));
    out.append(r.val);
}

static void put_varint32(uint32_t v, std::string &out) {
    while (v >= 0x80) {
        out.push_back(static_cast<char>((v & 0x7F) | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<char>(v));
}

static void encode_proto(const Record &r, std::string &out) {
    out.clear();
    // field 1: id (varint)
    uint32_t tag = (1 << 3) | 0; // varint
    put_varint32(tag, out);
    put_varint32(r.id, out);

    // field 2: key (len delimited)
    tag = (2 << 3) | 2;
    put_varint32(tag, out);
    put_varint32(static_cast<uint32_t>(r.key.size()), out);
    out.append(r.key);

    // field 3: val (len delimited)
    tag = (3 << 3) | 2;
    put_varint32(tag, out);
    put_varint32(static_cast<uint32_t>(r.val.size()), out);
    out.append(r.val);
}

struct BenchResult {
    uint64_t ops = 0;
    double duration_s = 0.0;
    double bytes = 0.0;
};

template <typename Fn>
static BenchResult bench(double seconds, Fn encode_fn) {
    using clock = std::chrono::steady_clock;
    const auto end_time = clock::now() + std::chrono::duration<double>(seconds);

    Record rec{123, std::string(16, 'k'), std::string(64, 'v')};
    std::string buf;
    uint64_t ops = 0;
    uint64_t bytes = 0;
    volatile uint64_t sink = 0; // avoid optimizing away

    while (clock::now() < end_time) {
        encode_fn(rec, buf);
        ops++;
        bytes += buf.size();
        sink += static_cast<uint8_t>(buf[buf.size() - 1]);
        rec.id++;
    }

    BenchResult r;
    r.ops = ops;
    r.duration_s = seconds;
    r.bytes = static_cast<double>(bytes);
    (void)sink;
    return r;
}

static void print_result(const char *name, const BenchResult &r) {
    double ops_s = r.ops / r.duration_s;
    double mb_s = (r.bytes / (1024.0 * 1024.0)) / r.duration_s;
    printf("%s: ops=%llu, ops/s=%.2f, MB/s=%.2f (%.0f bytes/op)\n",
           name,
           (unsigned long long)r.ops,
           ops_s,
           mb_s,
           r.bytes / (double)r.ops);
}

int main(int argc, char **argv) {
    double seconds = 3.0;
    for (int i = 1; i < argc; ++i) {
        if (strncmp(argv[i], "--seconds=", 10) == 0) {
            seconds = atof(argv[i] + 10);
        } else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            seconds = atof(argv[++i]);
        }
    }

    printf("Serialize benchmark (duration=%.2fs)\n", seconds);

    auto tlv = bench(seconds, encode_tlv);
    auto pb = bench(seconds, encode_proto);

    print_result("TLV", tlv);
    print_result("Protobuf-wire", pb);

    printf("Notes: TLV here is fixed tags + length headers; Protobuf-wire uses varints and length-delimited strings without external deps. Ops/s measures pure serialize throughput in this process.\n");
    return 0;
}