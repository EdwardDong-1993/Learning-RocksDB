// 第 7 章演示：Arena 内存池
//   ① 微基准：100 万次 16B 分配，new vs arena；释放：逐个 delete vs 整池
//   ② 跳表接入 Arena（10 万节点），功能回归 + 内存统计

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "arena.h"
#include "skiplist.h"

using namespace std::chrono;

static double ms_since(steady_clock::time_point t0) {
    return duration_cast<duration<double, std::milli>>(steady_clock::now() - t0).count();
}

static void bench_alloc() {
    constexpr int N = 1000000;
    constexpr size_t SZ = 16;

    std::printf("=== ① 微基准: %d 次 %zuB 分配/释放 ===\n", N, SZ);

    // new / delete 版
    {
        std::vector<char*> ptrs(N);
        auto t0 = steady_clock::now();
        for (int i = 0; i < N; ++i) ptrs[i] = new char[SZ];
        double t_alloc = ms_since(t0);

        t0 = steady_clock::now();
        for (int i = 0; i < N; ++i) delete[] ptrs[i];
        double t_free = ms_since(t0);

        std::printf("  new/delete : 分配 %.1f ms, 逐个释放 %.1f ms\n", t_alloc, t_free);
    }

    // arena 版
    {
        Arena* arena = new Arena;
        auto t0 = steady_clock::now();
        for (int i = 0; i < N; ++i) arena->allocate(SZ);
        double t_alloc = ms_since(t0);
        size_t used = arena->memory_usage();
        size_t blocks = arena->block_count();

        t0 = steady_clock::now();
        delete arena;    // 整池释放
        double t_free = ms_since(t0);

        std::printf("  arena      : 分配 %.1f ms, 整池释放 %.1f ms\n", t_alloc, t_free);
        std::printf("  统计       : %zu 块, 总内存 %.1f KB\n",
                    blocks, used / 1024.0);
    }
}

static std::string make_key(uint64_t i) {
    char buf[8];
    for (int b = 0; b < 8; ++b) {
        buf[b] = static_cast<char>((i >> (56 - 8 * b)) & 0xFF);
    }
    return std::string(buf, 8);
}

static void bench_skiplist() {
    constexpr int N = 100000;
    std::printf("\n=== ② 跳表接入 Arena: %d 节点 ===\n", N);

    SkipList list;
    std::mt19937_64 rng(42);
    std::vector<uint64_t> ids(N);
    for (int i = 0; i < N; ++i) ids[i] = static_cast<uint64_t>(i);
    for (int i = N - 1; i > 0; --i) {
        std::swap(ids[i], ids[rng() % static_cast<uint64_t>(i + 1)]);
    }

    auto t0 = steady_clock::now();
    for (int i = 0; i < N; ++i) {
        list.insert(make_key(ids[i]), "v" + std::to_string(ids[i]));
    }
    double t_build = ms_since(t0);

    // 功能回归：有序 + 点查
    {
        size_t count = 0;
        std::string prev_key;
        bool ordered = true;
        list.for_each([&](const std::string& k, const std::string& v) {
            if (count > 0 && !(prev_key < k)) ordered = false;
            prev_key = k;
            ++count;
            (void)v;
        });
        int hit = 0;
        for (int i = 0; i < N; i += 997) {     // 抽查约 100 个
            std::string v;
            if (list.get(make_key(i), &v)) ++hit;
        }
        std::printf("  构建 %.1f ms, 有序 %s (%zu 节点), 点查抽查 %d/%d 命中\n",
                    t_build, ordered ? "通过" : "失败!", count, hit, (N + 996) / 997);
    }

    // 内存统计：这就是 MemTable 水位判断的数据源
    {
        size_t used = list.memory_usage();
        size_t blocks = list.block_count();
        // 估算节点净占用: Node(72B) + 平均层高 2 指针 ≈ 88B/节点
        std::printf("  arena 统计: %zu 块, 总内存 %.1f KB (%.1f B/节点, "
                    "含块簿记与对齐损耗)\n",
                    blocks, used / 1024.0, used / static_cast<double>(N));
    }
}

struct LinkNode {
    LinkNode* next;
    uint64_t payload;
};

// ③ 局部性微基准: 同一条链表, 唯一变量是节点的分配来源
//    A. arena —— 分配顺序 = 物理相邻(理想连续)
//    B. new(干净) —— 单尺寸连续申请, malloc 也会给连续内存(对照组)
//    C. new(穿插噪声) —— 每 2 个节点夹一个 512B "噪声"对象不释放,
//       模拟真实系统里"分配器被其他组件穿插"的常态 → 节点物理散落
static void bench_locality() {
    constexpr int N = 1000000;
    constexpr int ROUNDS = 10;
    std::printf("\n=== ③ 局部性: %d 节点链表遍历 x%d 轮, 唯一变量=分配来源 ===\n", N, ROUNDS);

    uint64_t sink = 0;

    // A: arena
    {
        Arena arena;
        LinkNode *head = nullptr, *tail = nullptr;
        for (int i = 0; i < N; ++i) {
            LinkNode* n = new (arena.allocate(sizeof(LinkNode)))
                LinkNode{nullptr, static_cast<uint64_t>(i)};
            if (head == nullptr) {
                head = tail = n;
            } else {
                tail->next = n;
                tail = n;
            }
        }
        auto t0 = steady_clock::now();
        uint64_t s = 0;
        for (int r = 0; r < ROUNDS; ++r) {
            for (LinkNode* p = head; p != nullptr; p = p->next) s += p->payload;
        }
        std::printf("  A arena 连续      : %.1f ms\n", ms_since(t0));
        sink += s;
    }

    // B: new, 干净环境
    {
        LinkNode *head = nullptr, *tail = nullptr;
        std::vector<LinkNode*> nodes(N);
        for (int i = 0; i < N; ++i) {
            nodes[i] = new LinkNode{nullptr, static_cast<uint64_t>(i)};
            if (head == nullptr) {
                head = tail = nodes[i];
            } else {
                tail->next = nodes[i];
                tail = nodes[i];
            }
        }
        auto t0 = steady_clock::now();
        uint64_t s = 0;
        for (int r = 0; r < ROUNDS; ++r) {
            for (LinkNode* p = head; p != nullptr; p = p->next) s += p->payload;
        }
        std::printf("  B new 干净环境   : %.1f ms\n", ms_since(t0));
        sink += s;
        for (int i = 0; i < N; ++i) delete nodes[i];
    }

    // C: new + 穿插噪声(真实系统的常态)
    {
        LinkNode *head = nullptr, *tail = nullptr;
        std::vector<LinkNode*> nodes(N);
        std::vector<char*> noise(N / 2);
        for (int i = 0; i < N; ++i) {
            nodes[i] = new LinkNode{nullptr, static_cast<uint64_t>(i)};
            if (i % 2 == 0) {
                noise[i / 2] = new char[512];   // 其他"组件"的分配, 不释放
            }
            if (head == nullptr) {
                head = tail = nodes[i];
            } else {
                tail->next = nodes[i];
                tail = nodes[i];
            }
        }
        auto t0 = steady_clock::now();
        uint64_t s = 0;
        for (int r = 0; r < ROUNDS; ++r) {
            for (LinkNode* p = head; p != nullptr; p = p->next) s += p->payload;
        }
        std::printf("  C new 穿插噪声   : %.1f ms  ← 真实系统的常态\n", ms_since(t0));
        sink += s;
        for (int i = 0; i < N; ++i) delete nodes[i];
        for (int i = 0; i < N / 2; ++i) delete[] noise[i];
    }
    std::printf("  (校验和 %llu, 防止编译器把遍历删掉)\n",
                (unsigned long long)(sink & 0xFFFF));
}

int main() {
    bench_alloc();
    bench_skiplist();
    bench_locality();
    return 0;
}
