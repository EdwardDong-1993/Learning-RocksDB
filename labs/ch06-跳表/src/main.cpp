// 第 6 章演示：跳表（MemTable 骨架）验证
//   ① 插入 10 万个乱序 key → 第 0 层遍历验证全局有序
//   ② 点查：全量命中 + 覆盖更新 + 未命中
//   ③ 层数分布：统计各层节点数，验证"每层约为上一层一半"的抛硬币规律

#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "skiplist.h"

static std::string make_key(uint64_t i) {
    // 8 字节定长 key：字典序 = 数值序（SST 章节会再遇到这个技巧）
    char buf[8];
    for (int b = 0; b < 8; ++b) {
        buf[b] = static_cast<char>((i >> (56 - 8 * b)) & 0xFF);
    }
    return std::string(buf, 8);
}

int main() {
    constexpr int N = 100000;
    std::printf("=== 跳表验证: 插入 %d 个乱序 key ===\n", N);

    SkipList list;
    std::mt19937_64 rng(42);

    // 乱序插入：洗牌
    std::vector<uint64_t> ids(N);
    for (int i = 0; i < N; ++i) ids[i] = static_cast<uint64_t>(i);
    for (int i = N - 1; i > 0; --i) {
        std::swap(ids[i], ids[rng() % static_cast<uint64_t>(i + 1)]);
    }
    for (int i = 0; i < N; ++i) {
        list.insert(make_key(ids[i]), "v" + std::to_string(ids[i]));
    }

    // ① 有序性：第 0 层遍历，prev < curr 恒成立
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
        std::printf("① 有序性: %s (%zu 个节点全部按 key 升序)\n",
                    ordered ? "通过" : "失败!", count);
    }

    // ② 点查：全量命中 + 覆盖更新生效 + 未命中正确拒绝
    {
        int hit = 0;
        for (int i = 0; i < N; ++i) {
            std::string v;
            if (list.get(make_key(i), &v) && v == "v" + std::to_string(i)) ++hit;
        }
        list.insert(make_key(0), "updated");   // 覆盖更新
        std::string v;
        bool upd_ok = list.get(make_key(0), &v) && v == "updated";
        bool miss_ok = !list.get(make_key(0xFFFFFFFFFFFFFFFFULL), &v);
        std::printf("② 点查: 命中 %d/%d, 覆盖更新 %s, 未命中正确拒绝: %s\n",
                    hit, N, upd_ok ? "生效" : "失败!", miss_ok ? "是" : "否");
    }

    // ③ 层数分布：期望每层 ≈ 上一层的一半（p = 1/2）
    {
        std::vector<size_t> levels;
        list.level_counts(&levels);
        std::printf("③ 层数分布 (当前最高层 L%zu, 期望每层≈上层一半):\n", levels.size());
        for (size_t lvl = 0; lvl < levels.size(); ++lvl) {
            std::printf("   L%-2zu: %6zu 个节点%s\n", lvl + 1, levels[lvl],
                        lvl == 0 ? "  (全量)" : "");
        }
    }
    return 0;
}
